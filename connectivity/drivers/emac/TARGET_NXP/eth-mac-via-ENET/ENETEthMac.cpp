/*
 * Mbed OS zero-copy driver for the ENET peripheral
 * used on NXP Kinetis and iMXRT MCUs.
 *
 * Copyright (c) 2026 Jamie Smith
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ENETEthMac.h"

#include <cmath>

#include "mbed_error.h"
#include "mbed_math_helpers.h"
#include "mbed_power_mgmt.h"
#include "fsl_clock.h"

#define TRACE_GROUP "NXP_ENET"

extern "C" void kinetis_init_eth_hardware(); // Defined in hardware_init.c for your target

namespace mbed
{

// Address & reset definitions
// Copied from MCUX SDK.

/*! @brief Pointers to enet bases for each instance. */
static ENET_Type *const s_enetBases[] = ENET_BASE_PTRS;

const clock_ip_name_t s_enetClock[] = ENET_CLOCKS;
#if defined(FSL_FEATURE_ENET_HAS_EXTRA_CLOCK_GATE) && FSL_FEATURE_ENET_HAS_EXTRA_CLOCK_GATE
const clock_ip_name_t s_enetExtraClock[] = ENET_EXTRA_CLOCKS;
#endif

#if defined(FSL_FEATURE_ENET_HAS_RSTCTL) && (FSL_FEATURE_ENET_HAS_RSTCTL > 0)
static const reset_ip_name_t s_enetResets[] = ENET_RESETS_ARRAY;
#endif

/*! @brief Pointers to enet transmit IRQ number for each instance. */
static const IRQn_Type s_enetTxIrqId[] = ENET_Transmit_IRQS;
/*! @brief Pointers to enet receive IRQ number for each instance. */
static const IRQn_Type s_enetRxIrqId[] = ENET_Receive_IRQS;
/*! @brief Pointers to enet error IRQ number for each instance. */
static const IRQn_Type s_enetErrIrqId[] = ENET_Error_IRQS;

ENETEthMac * ENETEthMac::instances[FSL_FEATURE_SOC_ENET_COUNT + 1]{};

ENETEthMac::ENETEthMac(size_t instanceNumber):
CompositeEMAC(quirks, txDMA, rxDMA, macDriver),
instanceNumber(instanceNumber),
base(s_enetBases[instanceNumber]),
txDMA(base),
rxDMA(base),
macDriver(instanceNumber)
{
    // Set instance pointer
    MBED_ASSERT(instances[instanceNumber] == nullptr);
    instances[instanceNumber] = this;
}

ENETEthMac::~ENETEthMac() {
    instances[instanceNumber] = nullptr;
}

void ENETEthMac::enetIrqHandler() {
    const uint32_t eir = base->EIR;
    if (eir & ENET_EIR_TXB_MASK) {
        base->EIR = ENET_EIR_TXB_MASK;
        txISR();
    }
    if (eir & (ENET_EIR_RXF_MASK | ENET_EIR_BABR_MASK | ENET_EIR_PLR_MASK))
    {
        base->EIR = ENET_EIR_RXF_MASK | ENET_EIR_BABR_MASK | ENET_EIR_PLR_MASK;
        rxISR();
    }
    if (eir & ENET_EIR_EBERR_MASK) {
        MBED_ERROR(MBED_MAKE_ERROR(MBED_MODULE_DRIVER_ETHERNET, EIO), \
                   "ENET EMAC: Hardware reports fatal DMA error\n");
    }
}

// IRQ handlers for each Ethernet
void ENET0_IRQHandler() {
    ENETEthMac::instances[0]->enetIrqHandler();
}

#ifdef ENET2
void ENET2_IRQHandler() {
    ENETEthMac::instances[2]->enetIrqHandler();
}
#endif

static void (* const ENETIRQHandlers[FSL_FEATURE_SOC_ENET_COUNT + 1])() = {
    &ENET0_IRQHandler,
#ifdef ENET2
    nullptr,
    &ENET2_IRQHandler
#endif
};

const uint32_t ALL_USED_INTERRUPTS =
    ENET_EIR_TXB_MASK | // Buffer transmitted
    ENET_EIR_RXF_MASK | // Frame received
    ENET_EIR_EBERR_MASK | // Bus error when DMA tried to access data (fatal)
    ENET_EIR_BABR_MASK | // Babbling receive error
    ENET_EIR_PLR_MASK;// Receive length error


void ENETEthMac::MACDriver::setupMDIOClocking(uint32_t sourceClock) {
    // Calculate clock divider. 2*this divider must divide the clock down to 2.5MHz or less (but closer is better).
    // That is the same as saying this divider must divide the clock down to 5MHz or less.
    const uint8_t mdioClkDivider = mbed_integer_div_round_up<uint32_t>(sourceClock, (2500000 * 2));
    MBED_ASSERT(mdioClkDivider > 0 && mdioClkDivider < 64); // 6-bit field -> max value 63

    // Calculate hold time. Need to determine the number of clock cycles needed to obtain
    // 10ns or greater hold time.
    const float nsPerSourceClock = 1e9f / static_cast<float>(sourceClock);
    const uint8_t holdTimeSourceClkCycles = std::ceil(10 / nsPerSourceClock);

    // Register fields are off by 1 so subtract 1
    base->MSCR = ENET_MSCR_MII_SPEED(mdioClkDivider - 1) | ENET_MSCR_HOLDTIME(holdTimeSourceClkCycles - 1);

}

uint8_t ENETEthMac::MACDriver::getMacAddrCRC(MACAddress const & address) {
    uint32_t crc            = 0xFFFFFFFFU;
    uint32_t bitCount       = 0;

    /* Calculates the CRC-32 polynomial on the multicast group address. */
    for (uint8_t c : address)
    {
        for (bitCount = 0; bitCount < 0x08U; bitCount++)
        {
            if (0U != ((c ^ crc) & 1U))
            {
                crc >>= 1U;
                c >>= 1U;
                crc ^= 0xEDB88320U;
            }
            else
            {
                crc >>= 1U;
                c >>= 1U;
            }
        }
    }

    crc = crc >> 26U;

    return crc;
}

void ENETEthMac::MACDriver::writeMcastHashTable() {
    base->GAUR = mcastMacHashTable[1];
    base->GALR = mcastMacHashTable[0];
}

ENETEthMac::MACDriver::MACDriver(size_t enetNumber):
enetNumber(enetNumber),
base(s_enetBases[enetNumber])
{
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::init() {
    CLOCK_EnableClock(s_enetClock[enetNumber]);
#if defined(FSL_FEATURE_ENET_HAS_EXTRA_CLOCK_GATE) && FSL_FEATURE_ENET_HAS_EXTRA_CLOCK_GATE
    /* Ungate ENET extra clock. */
    (void)CLOCK_EnableClock(s_enetExtraClock[instance]);
#endif

    passingAllMcasts = false;
    memset(mcastMacHashTable, 0, sizeof(mcastMacHashTable));

    // Mux pins
    kinetis_init_eth_hardware();

    // Configure ECR
    base->ECR |=
        ENET_ECR_DBSWP_MASK | // Descriptor byte-swap for little-endian devices
        ENET_ECR_EN1588_MASK; // Use enhanced buffer descriptors with option for PTP timestamp

    // Configure RCR
    base->RCR =
        ENET_RCR_MII_MODE_MASK | // Should always be set
        ENET_RCR_RMII_MODE_MASK | // Use RMII mode always (for now)
        ENET_RCR_PADEN_MASK | // Remove padding on Rx
        ENET_RCR_MAX_FL(1518); // Max frame length (including CRC)

    // Configure max frame limit again to ensure frames over the limit are truncated in addition
    // to being considered an error.
    base->FTRL = 1518;

    // Configure TCR
    base->TCR = 0; // No options needed for now

    // Configure accelerators. Note that Mbed currently doesn't generally support checksum offloading at this time.
    base->TACC = 0;
    base->RACC =
        ENET_RACC_PADREM_MASK | // Remove padding from short IP frames
        ENET_RACC_IPDIS_MASK | // Discard frames with an invalid IP checksum
        ENET_RACC_PRODIS_MASK | // Discard frames with an invalid protocol checksums
        ENET_RACC_LINEDIS_MASK; // Discard frames with Rx errors

    // FIFO thresholds for Rx cut-through operation.
    // The datasheet doesn't give a lot of info about the best values for these so making some guesses

    // Receive Almost-Empty threshold. Rx DMA pauses when only this many 64-bit words are left in the FIFO from the
    // MAC. One part of the datasheet says set to at least 6 but reg description says at least 4.
    base->RAEM = 6; // = 24 bytes

    // Rx Section FIFO Level. DMA begins transferring bytes from the FIFO when there are at least this many 64-bit words
    // (or end-of-frame) in the FIFO. Must be greater than RAEM.
    base->RSFL = 16; // = 128 bytes

    // For Tx use store and forward, for now.
    // IMO, using cut-through on Tx is riskier because if there is a lot of contention on the MCU's
    // internal bus, the Eth DMA might not be able to grab the entire packet in time, which would likely
    // result in a garbled transmission.
    // Much better to have it wait until it has transferred the entire packet into the Tx FIFO
    // before beginning transmission.
    base->TFWR = ENET_TFWR_STRFWD_MASK;

    // Set up the MDIO clocking
#if TARGET_MCU_KINETIS_K_SERIES
    const uint32_t mdioSourceClock = CLOCK_GetFreq(kCLOCK_CoreSysClk); // AKA internal module clock / peripheral bus clock / IPG clock (classic NXP)
#else
    const uint32_t mdioSourceClock = CLOCK_GetFreq(kCLOCK_IpgClk);
#endif
    setupMDIOClocking(mdioSourceClock);

    // For now do not enable interrupt coalescing. In the future, we could turn this on to
    // prevent the CPU core from being spammed with interrupts from every Rxed/Txed frame and instead
    // only trigger the interrupt after a certain number of frames and/or timeout.

    // Enable interrupts (and clear if pending)
    base->EIR = ALL_USED_INTERRUPTS;
    base->EIMR = ALL_USED_INTERRUPTS;

    // Enable Ethernet counters (useful for debugging)
    base->MIBC = ENET_MIBC_MIB_DIS(0);

    // Enable IRQs.
    // Note that on Kinetis these are different IRQs but on MIMXRT they have been combined
    // into one. So, we just point all of them to the same handler.
    for (auto irq : {s_enetTxIrqId[enetNumber], s_enetRxIrqId[enetNumber], s_enetErrIrqId[enetNumber]}) {
        NVIC_SetVector(irq, reinterpret_cast<uint32_t>(ENETIRQHandlers[enetNumber]));
        NVIC_SetPriority(irq, ((0x01 << 3) | 0x01));
        NVIC_ClearPendingIRQ(irq); // in case pending from previous time the MAC was used
        NVIC_EnableIRQ(irq);
    }

    sleep_manager_lock_deep_sleep();

    return ErrCode::SUCCESS;
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::deinit() {

    sleep_manager_unlock_deep_sleep();

    // Put the ENET under reset, clearing all settings.
    base->ECR |= ENET_ECR_RESET_MASK;

    // Disable interrupts
    for (auto irq : {s_enetTxIrqId[enetNumber], s_enetRxIrqId[enetNumber], s_enetErrIrqId[enetNumber]}) {
        NVIC_DisableIRQ(irq);
    }

    return ErrCode::SUCCESS;
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::enable(LinkSpeed speed, Duplex duplex) {

    // Set speed
    if (speed == LinkSpeed::LINK_10MBIT) {
        base->RCR |= ENET_RCR_RMII_10T_MASK;
    }
    else {
        base->RCR &= ~ENET_RCR_RMII_10T_MASK;
    }

    if (base->ECR & ENET_ECR_ETHEREN_MASK) {
        // Not the first initialization, not allowed to change duplex settings. Just bring out of sleep.
        // The quirks configuration will ensure that if the duplex is changed the MAC will be re-initialized.
        base->ECR &= ~ENET_ECR_SLEEP_MASK;
    }
    else {
        // First initialization, configure the duplex and enable the Ethernet peripheral
        if (duplex == Duplex::HALF) {
            base->RCR |= ENET_RCR_DRT_MASK;
            base->TCR &= ~ENET_TCR_FDEN_MASK;
        }
        else {
            base->RCR &= ~ENET_RCR_DRT_MASK;
            base->TCR |= ENET_TCR_FDEN_MASK;
        }

        base->ECR = (base->ECR & ~ENET_ECR_SLEEP_MASK) | ENET_ECR_ETHEREN_MASK;
    }

    // Poke Rx DMA to ensure it sees the available descriptors
    base->RDAR = 0;

    return ErrCode::SUCCESS;
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::disable() {
    // Put the MAC to sleep. This stops operations without erasing any configuration.
    base->ECR |= ENET_ECR_SLEEP_MASK;

    return ErrCode::SUCCESS;
}

void ENETEthMac::MACDriver::setOwnMACAddr(const MACAddress &ownAddress) {
    // Based on ENET_SetMacAddr().
    // MAC address is in "backwards" order in memory (probably some endian related nonsense)
    base->PALR =
        (static_cast<uint32_t>(ownAddress[0]) << 24U) |
        (static_cast<uint32_t>(ownAddress[1]) << 16U) |
        (static_cast<uint32_t>(ownAddress[2]) << 8U) |
        ownAddress[3];
    base->PAUR = ENET_PAUR_PADDR2((static_cast<uint32_t>(ownAddress[4]) << 8U) | ownAddress[5]);
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::mdioRead(uint8_t devAddr, uint8_t regAddr, uint16_t &result) {
    // Trigger MDIO Read operation.
    // Note that oddly the "TA" field says in the datasheet that it must be set to 10, but MCUX SDK
    // used 2. Not sure what's up there...
    base->MMFR =
        ENET_MMFR_ST(1U) | ENET_MMFR_OP(0b10) | ENET_MMFR_PA(devAddr) | ENET_MMFR_RA(regAddr) | ENET_MMFR_TA(10);

    // Wait for transfer to finish
    while (!(base->EIR & ENET_EIR_MII_MASK)) {}

    // Grab data
    result = base->MMFR & ENET_MMFR_DATA_MASK;

    // Clear interrupt
    base->EIR = ENET_EIR_MII_MASK;

    tr_debug("MDIO read: dev 0x%" PRIx8 " reg 0x%" PRIx8 " -> 0x%" PRIx16, devAddr, regAddr, result);

    return ErrCode::SUCCESS;
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::mdioWrite(uint8_t devAddr, uint8_t regAddr, uint16_t data) {

    tr_debug("MDIO write: dev 0x%" PRIx8 " reg 0x%" PRIx8 " value 0x%" PRIx16, devAddr, regAddr, data);

    // Trigger MDIO Write operation.
    // Note that oddly the "TA" field says in the datasheet that it must be set to 10, but MCUX SDK
    // used 2. Not sure what's up there...
    base->MMFR =
        ENET_MMFR_ST(1U) | ENET_MMFR_OP(0b01) | ENET_MMFR_PA(devAddr) | ENET_MMFR_RA(regAddr) | ENET_MMFR_TA(10) | ENET_MMFR_DATA(data);

    // Wait for transfer to finish
    while (!(base->EIR & ENET_EIR_MII_MASK)) {}

    // Clear interrupt
    base->EIR = ENET_EIR_MII_MASK;

    return ErrCode::SUCCESS;
}

PinName ENETEthMac::MACDriver::getPhyResetPin() {
    // Currently none of the boards that use this MAC have a reset pin that we need to control
    return NC;
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::addMcastMAC(MACAddress mac) {
    uint8_t crc = getMacAddrCRC(mac);

    // The CRC is 6 bits and maps to the 64 bits of GALR and GAUR.
    mcastMacHashTable[crc >= 32] |= 1 << (crc % 32);

    if (!passingAllMcasts) {
        writeMcastHashTable();
    }

    return ErrCode::SUCCESS;
}

CompositeEMAC::ErrCode ENETEthMac::MACDriver::clearMcastFilter() {
    memset(mcastMacHashTable, 0, sizeof(mcastMacHashTable));

    if (!passingAllMcasts) {
        writeMcastHashTable();
    }

    return ErrCode::SUCCESS;
}

void ENETEthMac::MACDriver::setPassAllMcast(bool pass) {
    passingAllMcasts = pass;

    // This EMAC does not have a dedicated pass-all-multicast bit. So, instead, we must
    // set all bits of the multicast hash filter to 1s to enable pass-all-multicast,
    // and write the remembered hash filter values back when disabling.
    if (pass) {
        base->GAUR = 0xFFFFFFFF;
        base->GALR = 0xFFFFFFFF;
    }
    else {
        writeMcastHashTable();
    }
}

void ENETEthMac::MACDriver::setPromiscuous(bool enable) {
    if (enable) {
        base->RCR |= ENET_RCR_PROM_MASK;
    }
    else {
        base->RCR &= ~ENET_RCR_PROM_MASK;
    }
}

void ENETEthMac::TxDMA::startDMA() {
    base->TDSR = reinterpret_cast<uint32_t>(&txDescs[0]);
}

void ENETEthMac::TxDMA::stopDMA() {
    // No-op, DMA is disabled by disabling ECR.ETHEREN at the MAC level
}

bool ENETEthMac::TxDMA::descOwnedByDMA(size_t descIdx) {
    return txDescs[descIdx].ready;
}

#if __DCACHE_PRESENT
void ENETEthMac::TxDMA::cacheInvalidateDescriptor(size_t descIdx) {
    SCB_InvalidateDCache_by_Addr(&txDescs[descIdx], sizeof(NXP_ENET::EthTxDescriptor));
}
#endif

bool ENETEthMac::TxDMA::isDMAReadableBuffer(uint8_t const *start, size_t size) const {
    // This is more or less undocumented, but the ENET seems to be totally unable to read Tx buffers
    // whose start address is not a multiple of 8.
    (void)size;

    if(reinterpret_cast<uintptr_t>(start) % 8 != 0) {
        return false;
    }

    return true;
}

void ENETEthMac::TxDMA::giveToDMA(size_t descIdx, uint8_t const *buffer, size_t len, bool firstDesc, bool lastDesc) {
    txDescs[descIdx].dataBuffer = buffer;
    txDescs[descIdx].dataLength = len;
    txDescs[descIdx].transmitCRC = lastDesc;
    txDescs[descIdx].lastDescriptor = lastDesc;
    txDescs[descIdx].wrapToStartOfRing = descIdx >= TX_NUM_DESCS - 1;
    txDescs[descIdx].lastDescUpdateDone = false; // A bit unclear but datasheet implies this should be reset to false by the application

    // For now only generate an interrupt when the last buffer is transmitted.
    // If your device is very constrained on network stack memory it may be worth setting this to true always,
    // which will free up memory sooner at the cost of more CPU usage from the ISR.
    txDescs[descIdx].interruptOnTx = lastDesc;

    // Give to DMA!
    txDescs[descIdx].ready = true;

    // Flush descriptor to main memory
    __DMB();
#if __DCACHE_PRESENT
    SCB_CleanDCache_by_Addr(&txDescs[descIdx], sizeof(NXP_ENET::EthTxDescriptor));
#endif

    // Poke DMA to indicate that we have made a new frame available
    base->TDAR = 0;
}

void ENETEthMac::RxDMA::startDMA() {
    base->RDSR = reinterpret_cast<uint32_t>(&rxDescs[0]);
    base->MRBR = rxPoolPayloadSize;
}

void ENETEthMac::RxDMA::stopDMA() {
    // No-op, DMA is disabled by disabling ECR.ETHEREN at the MAC level
}

#if __DCACHE_PRESENT
void ENETEthMac::RxDMA::cacheInvalidateDescriptor(size_t descIdx) {
    SCB_InvalidateDCache_by_Addr(&rxDescs[descIdx], sizeof(NXP_ENET::EthRxDescriptor));
}
#endif

bool ENETEthMac::RxDMA::descOwnedByDMA(size_t descIdx) {
    return rxDescs[descIdx].empty;
}

bool ENETEthMac::RxDMA::isFirstDesc(size_t descIdx) {
    return false; // Not supported
}

bool ENETEthMac::RxDMA::isLastDesc(size_t descIdx) {
    return rxDescs[descIdx].last;
}

bool ENETEthMac::RxDMA::isErrorDesc(size_t descIdx) {
    // Generally the error flags are not valid for non-last descriptors
    if (!rxDescs[descIdx].last) {
        return false;
    }

    // Note: We are going to ignore the protChksumErr and ipChksumErr fields here, for now.
    // These also trigger for frames that are not IP or TCP/UDP/ICMP, so we'd also need to detect the Rx frame's type
    // in order to correctly use them.
    // Instead we rely on the MAC being configured to drop frames that have invalid IP and protocol checksums.
    return rxDescs[descIdx].lengthViolation || rxDescs[descIdx].nonOctetAligned || rxDescs[descIdx].phyOrCRCError || rxDescs[descIdx].truncated ||
        rxDescs[descIdx].macErr || rxDescs[descIdx].phyErr || rxDescs[descIdx].collision;
}

void ENETEthMac::RxDMA::returnDescriptor(size_t descIdx, uint8_t *buffer) {
    memset(const_cast<void*>(reinterpret_cast<volatile void*>(rxDescs + descIdx)), 0, sizeof(NXP_ENET::EthRxDescriptor));

    rxDescs[descIdx].dataBuffer = buffer;

    rxDescs[descIdx].interrupt = true;
    rxDescs[descIdx].lastDescUpdateDone = false; // A bit unclear but datasheet implies this should be reset to false by the application
    rxDescs[descIdx].wrap = descIdx >= RX_NUM_DESCS - 1;

    // Give to DMA!
    rxDescs[descIdx].empty = true;

    // Flush descriptor to main memory
    __DMB();
#if __DCACHE_PRESENT
    SCB_CleanDCache_by_Addr(&rxDescs[descIdx], sizeof(NXP_ENET::EthRxDescriptor));
#endif

    // Poke DMA to indicate that we have made a new frame available
    base->RDAR = 0;
}

size_t ENETEthMac::RxDMA::getTotalLen(size_t firstDescIdx, size_t lastDescIdx) {
    // Conveniently, the last buffer descriptor contains the frame's total len.
    (void)firstDescIdx;
    return rxDescs[lastDescIdx].dataLength;
}

}

// Provide default EMAC driver
MBED_WEAK EMAC &EMAC::get_default_instance()
{
    static mbed::ENETEthMac emac(0);
    return emac;
}
