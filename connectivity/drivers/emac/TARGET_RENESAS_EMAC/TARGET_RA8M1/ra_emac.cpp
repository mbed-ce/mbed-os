#include "ra_emac.h"
#include "r_ioport.h"
#include "rtos/ThisThread.h"
#include <string.h>
#include <chrono>

using namespace std::chrono_literals;

/* The EK-RA8M1 carries an ICS1894-32 PHY at MDIO address 5, driven through
 * the FSP r_ether_phy ICS1894 target support. The 50 MHz RMII reference
 * clock comes from an on-board oscillator and feeds both the PHY and the
 * MCU REF50CK pin.
 *
 * All memory the EDMAC touches (descriptors and frame buffers) lives in the
 * .ram_nocache section, which is mapped non-cacheable on the Cortex-M85
 * (see RA8M1.ld). The driver is used in copy mode (zerocopy disabled), so
 * the lwIP pbufs are only ever touched by the CPU and no cache maintenance
 * is needed anywhere.
 *
 * On the Cortex-M85 the stores that set up a transfer can be posted and
 * reach the EDMAC only after the request register write that triggers it,
 * which made every frame wait for the next one before it went out. The
 * FSP driver therefore issues a __DSB() before writing EDTRR/EDRRR.
 */

#define NOCACHE __attribute__((section(".ram_nocache"), aligned(32)))

ether_instance_ctrl_t s_ether_ctrl;
ether_phy_instance_ctrl_t s_phy_ctrl;
ether_instance_descriptor_t s_rx_descriptors[RA8M1_ETH_RX_DESCRIPTORS] NOCACHE;
ether_instance_descriptor_t s_tx_descriptors[RA8M1_ETH_TX_DESCRIPTORS] NOCACHE;
uint8_t s_ether_buffers[RA8M1_ETH_RX_DESCRIPTORS + RA8M1_ETH_TX_DESCRIPTORS][RA8M1_ETH_BUFFER_SIZE] NOCACHE;

/* The FSP driver indexes this array by descriptor number: receive buffers
 * first, then the transmit buffers. */
static uint8_t *s_pp_ether_buffers[RA8M1_ETH_RX_DESCRIPTORS + RA8M1_ETH_TX_DESCRIPTORS];

static uint8_t s_mac_address[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};

/* Runtime statistics of the driver, for troubleshooting:
 *  0 interrupt callbacks              1 "frame received" callbacks
 *  2 rx thread loop iterations        3 loops woken up by the RX semaphore
 *  4 loops that reached R_ETHER_Read()
 *  5 frames handed to the stack       6 bytes handed to the stack
 *  7 frames dropped (no buffer)       8 last R_ETHER_Read() result
 *  9 link state callbacks            10 link polls
 * 11 frames handed to R_ETHER_Write()   12 last R_ETHER_Write() result
 * 13 rx thread handle                14 link state callbacks returned from */
volatile uint32_t ra8m1_eth_dbg[16];

static const ether_phy_lsi_cfg_t s_phy_lsi_cfg =
{
    .address = 5,
    .type = ETHER_PHY_LSI_TYPE_ICS1894,
};

static const ether_phy_extended_cfg_t s_phy_extended_cfg =
{
    .p_target_init = NULL,
    .p_target_link_partner_ability_get = NULL,
    .p_phy_lsi_cfg_list = { &s_phy_lsi_cfg },
    .default_phy_lsi_cfg_index = 0,
};

static const ether_phy_cfg_t s_phy_cfg =
{
    .channel = 0,
    .phy_lsi_address = 5,
    .phy_reset_wait_time = 0x00020000,
    /* Busy-loop count per MDIO half-cycle. Each iteration is one volatile
     * APB register write; 32 of them keep MDC well below the 2.5 MHz limit
     * of the ICS1894 at the 240 MHz ICLK of this port. */
    .mii_bit_access_wait_time = 32,
    .phy_lsi_type = ETHER_PHY_LSI_TYPE_ICS1894,
    .flow_control = ETHER_PHY_FLOW_CONTROL_DISABLE,
    .mii_type = ETHER_PHY_MII_TYPE_RMII,
    .p_extend = &s_phy_extended_cfg,
};

static const ether_phy_instance_t s_phy_instance =
{
    .p_ctrl = &s_phy_ctrl,
    .p_cfg = &s_phy_cfg,
    .p_api = &g_ether_phy_on_ether_phy,
};

static const ether_extended_cfg_t s_ether_extended_cfg =
{
    .p_rx_descriptors = s_rx_descriptors,
    .p_tx_descriptors = s_tx_descriptors,
    .eesr_event_filter = (ETHER_EESR_EVENT_MASK_RFOF | ETHER_EESR_EVENT_MASK_RDE | ETHER_EESR_EVENT_MASK_FR |
                          ETHER_EESR_EVENT_MASK_TFUF | ETHER_EESR_EVENT_MASK_TDE | ETHER_EESR_EVENT_MASK_TC),
    .ecsr_event_filter = 0,
};

static const ether_cfg_t s_ether_cfg =
{
    .channel = 0,
    .zerocopy = ETHER_ZEROCOPY_DISABLE,
    .multicast = ETHER_MULTICAST_ENABLE,
    .promiscuous = ETHER_PROMISCUOUS_DISABLE,
    .flow_control = ETHER_FLOW_CONTROL_DISABLE,
    .padding = ETHER_PADDING_DISABLE,
    .padding_offset = 0,
    .broadcast_filter = 0,
    .p_mac_address = s_mac_address,
    .num_tx_descriptors = RA8M1_ETH_TX_DESCRIPTORS,
    .num_rx_descriptors = RA8M1_ETH_RX_DESCRIPTORS,
    .pp_ether_buffers = s_pp_ether_buffers,
    .ether_buffer_size = RA8M1_ETH_BUFFER_SIZE,
    .irq = VECTOR_NUMBER_EDMAC0_EINT,
    .interrupt_priority = 12,
    .p_callback = RA_EMAC::ether_isr_cb,
    .p_ether_phy_instance = &s_phy_instance,
    .p_context = nullptr,
    .p_extend = &s_ether_extended_cfg,
};

const ether_instance_t s_ether_instance =
{
    .p_ctrl = &s_ether_ctrl,
    .p_cfg = &s_ether_cfg,
    .p_api = &g_ether_on_ether,
};

/* Which MCU pin group the RMII signals of the PHY are switched to.
 *
 * The EK-RA8M1 routes the RMII signals through bus switches so that either
 * the Ethernet signals or the debug trace / I3C functions can be used
 * (schematic pages 8 and 12, user manual section 6.2):
 *
 *   J61 installed (factory default) -> P115_MPLX_CTRL is pulled low
 *        MDC P3_8, MDIO P3_7, TXD1 P3_5, TXD0 P3_4, TXEN P3_6, RXD1 P3_1,
 *        RXD0 P3_2, RXER P3_0, CRS_DV P1_12, REF50CK P3_3, LINKSTA P1_14
 *   J61 removed -> P115_MPLX_CTRL is pulled high (10k)
 *        MDC P4_1, MDIO P4_2, TXD1 P4_6, TXD0 P7_0, TXEN P4_5, RXD1 P7_3,
 *        RXD0 P7_2, RXER P7_4, CRS_DV P7_5, REF50CK P7_1, LINKSTA P4_3
 *
 * P115 has no other function on the board, so the jumper position can be
 * read from the pin (left as high-impedance input, as required when J61 is
 * used). The same table can be found in PinNames.h (ETH_A_xxx and ETH_B_xxx). */
struct ra8m1_eth_pins
{
    bsp_io_port_pin_t mdc, mdio, txd1, txd0, txen, rxd1, rxd0, rxer, crs_dv, ref50ck;
};

static const struct ra8m1_eth_pins s_eth_pins_a =
{
    .mdc = BSP_IO_PORT_03_PIN_08, .mdio = BSP_IO_PORT_03_PIN_07,
    .txd1 = BSP_IO_PORT_03_PIN_05, .txd0 = BSP_IO_PORT_03_PIN_04, .txen = BSP_IO_PORT_03_PIN_06,
    .rxd1 = BSP_IO_PORT_03_PIN_01, .rxd0 = BSP_IO_PORT_03_PIN_02, .rxer = BSP_IO_PORT_03_PIN_00,
    .crs_dv = BSP_IO_PORT_01_PIN_12, .ref50ck = BSP_IO_PORT_03_PIN_03,
};

static const struct ra8m1_eth_pins s_eth_pins_b =
{
    .mdc = BSP_IO_PORT_04_PIN_01, .mdio = BSP_IO_PORT_04_PIN_02,
    .txd1 = BSP_IO_PORT_04_PIN_06, .txd0 = BSP_IO_PORT_07_PIN_00, .txen = BSP_IO_PORT_04_PIN_05,
    .rxd1 = BSP_IO_PORT_07_PIN_03, .rxd0 = BSP_IO_PORT_07_PIN_02, .rxer = BSP_IO_PORT_07_PIN_04,
    .crs_dv = BSP_IO_PORT_07_PIN_05, .ref50ck = BSP_IO_PORT_07_PIN_01,
};

bool RA_EMAC::pin_set_is_a()
{
    /* Read the multiplexing control line. The pin is not configured here on
     * purpose: configuring P115 (even as an input) would drive its PFS/PDR
     * registers, which is not allowed while jumper J61 is installed. */
    bsp_io_level_t level = BSP_IO_LEVEL_HIGH;
    R_IOPORT_PinRead(NULL, BSP_IO_PORT_01_PIN_15, &level);
    return level == BSP_IO_LEVEL_LOW;
}

RA_EMAC::RA_EMAC()
    : _memory_manager(nullptr), _emac_input_data_cb(nullptr), _emac_link_state_cb(nullptr),
      _rx_thread(nullptr), _rx_sem(0)
{
    _link_state = false;
    _powered_up = false;
    memset(_mac_addr, 0, sizeof(_mac_addr));
}

bool RA_EMAC::get_hwaddr(uint8_t *addr) const
{
    memcpy(addr, s_mac_address, 6);
    return true;
}

void RA_EMAC::set_hwaddr(const uint8_t *addr)
{
    memcpy(s_mac_address, addr, 6);
}

bool RA_EMAC::configure_pins()
{
    const struct ra8m1_eth_pins &pins = pin_set_is_a() ? s_eth_pins_a : s_eth_pins_b;

    /* PHY RESET# on P4_4 is pulled up on the board. Hold it high; do NOT
     * pulse it low - strap options latch on the rising edge and pulsing
     * reset while the RMII pins float may corrupt them. */
    R_IOPORT_PinCfg(NULL, BSP_IO_PORT_04_PIN_04,
                    IOPORT_CFG_PORT_DIRECTION_OUTPUT | IOPORT_CFG_PORT_OUTPUT_HIGH | IOPORT_CFG_DRIVE_HIGH);

    /* The RMII pins run at 50 MHz; use the highest drive strength like the
     * Renesas example does. */
    const bsp_io_port_pin_t eth_pins[] =
    {
        pins.mdc, pins.mdio, pins.txen, pins.txd1, pins.txd0,
        pins.rxd1, pins.rxd0, pins.rxer, pins.crs_dv, pins.ref50ck,
    };

    for(size_t i = 0; i < sizeof(eth_pins) / sizeof(eth_pins[0]); i++)
    {
        R_IOPORT_PinCfg(NULL, eth_pins[i],
                        IOPORT_CFG_PERIPHERAL_PIN | IOPORT_PERIPHERAL_ETHER_RMII | IOPORT_CFG_DRIVE_HIGH);
    }
    return true;
}

bool RA_EMAC::power_up()
{
    if(_powered_up) return true;

    for(size_t i = 0; i < sizeof(s_pp_ether_buffers) / sizeof(s_pp_ether_buffers[0]); i++)
    {
        s_pp_ether_buffers[i] = s_ether_buffers[i];
    }

    configure_pins();

    fsp_err_t err = R_ETHER_Open(&s_ether_ctrl, &s_ether_cfg);
    if(err != FSP_SUCCESS)
    {
        printf("[ETH] R_ETHER_Open failed: %d\r\n", (int)err);
        R_ETHER_Close(&s_ether_ctrl);
        return false;
    }

    /* Note: FSP initializes descriptors lazily via ether_configure_mac()
     * called when the link comes up in R_ETHER_LinkProcess().
     * RX requires link up first. */

    _rx_thread = new rtos::Thread(osPriorityAboveNormal, 2048, nullptr, "eth_rx");
    _rx_thread->start(mbed::callback(this, &RA_EMAC::rx_thread));

    _powered_up = true;
    return true;
}

void RA_EMAC::power_down()
{
    if(!_powered_up) return;

    /* The thread stops first: it must not touch the driver after the close. */
    if(_rx_thread)
    {
        _rx_thread->terminate();
        delete _rx_thread;
        _rx_thread = nullptr;
    }
    R_ETHER_Close(&s_ether_ctrl);

    /* The next power_up() reports the link state afresh. */
    _link_state = false;
    _powered_up = false;
}

void RA_EMAC::ether_callback(ether_callback_args_t *p_args)
{
    ra8m1_eth_dbg[0]++;
    if(p_args->event == ETHER_EVENT_RX_COMPLETE || p_args->event == ETHER_EVENT_RX_MESSAGE_LOST)
    {
        ra8m1_eth_dbg[1]++;
        RA_EMAC &self = get_instance();
        self._rx_sem.release();
    }
}

void RA_EMAC::rx_thread()
{
    /* R_ETHER_Read (zerocopy disabled) memcpy's into p_buffer, which must be
     * 32-byte aligned and at least ether_buffer_size bytes. */
    static uint8_t read_buf[RA8M1_ETH_BUFFER_SIZE] __attribute__((aligned(32)));

    ra8m1_eth_dbg[13] = (uint32_t)osThreadGetId();
    auto next_poll = rtos::Kernel::Clock::now() + 200ms;

    while(true)
    {
        ra8m1_eth_dbg[2]++;
        bool got_rx = _rx_sem.try_acquire_for(50ms);
        if(got_rx)
        {
            ra8m1_eth_dbg[3]++;
        }

        /* The PHY/link poller runs inside this thread so that it keeps
         * working while the application blocks inside
         * EMACInterface::connect(); the shared event queue is only
         * dispatched by the application. */
        if(rtos::Kernel::Clock::now() >= next_poll)
        {
            ra8m1_eth_dbg[10]++;
            phy_poll();
            next_poll = rtos::Kernel::Clock::now() + 200ms;
        }

        /* Drain the receive ring. This is done on every loop iteration and
         * not only when woken by the interrupt, so that a frame whose
         * interrupt went astray is still picked up within 50 ms. A frame
         * that is not read and released leaves the ring filling up until
         * the receive DMA (EDRRR) stops for good. R_ETHER_Read() itself
         * refuses to run while the link is down. */
        if(s_ether_ctrl.p_rx_descriptor == nullptr ||
           s_rx_descriptors[0].p_buffer == nullptr)
        {
            continue;
        }
        ra8m1_eth_dbg[4]++;

        /* In copy mode R_ETHER_Read() releases the descriptor of the frame
         * it returned by itself, so there is no separate BufferRelease()
         * to call here. */
        uint32_t rx_len = 0;
        fsp_err_t read_err = R_ETHER_Read(&s_ether_ctrl, read_buf, &rx_len);
        ra8m1_eth_dbg[8] = (uint32_t)read_err;
        while(read_err == FSP_SUCCESS && rx_len > 0)
        {
            if(rx_len > RA8M1_ETH_BUFFER_SIZE)
            {
                rx_len = RA8M1_ETH_BUFFER_SIZE;
            }
            if(_memory_manager != nullptr && _emac_input_data_cb)
            {
                emac_mem_buf_t *p = _memory_manager->alloc_pool(rx_len, 0);
                if(p != nullptr)
                {
                    _memory_manager->copy_to_buf(p, read_buf, rx_len);
                    ra8m1_eth_dbg[5]++;
                    ra8m1_eth_dbg[6] += rx_len;
                    _emac_input_data_cb(p);
                }
                else
                {
                    ra8m1_eth_dbg[7]++;
                }
            }
            rx_len = 0;
            read_err = R_ETHER_Read(&s_ether_ctrl, read_buf, &rx_len);
            ra8m1_eth_dbg[8] = (uint32_t)read_err;
        }
    }
}

void RA_EMAC::phy_poll()
{
    fsp_err_t err = R_ETHER_LinkProcess(&s_ether_ctrl);
    if(err != FSP_SUCCESS) return;

    bool new_state = (s_ether_ctrl.link_establish_status == ETHER_LINK_ESTABLISH_STATUS_UP);
    if(new_state != _link_state)
    {
        printf("[ETH] link %s\r\n", new_state ? "UP" : "DOWN");
        _link_state = new_state;
        if(_emac_link_state_cb)
        {
            ra8m1_eth_dbg[9]++;
            _emac_link_state_cb(new_state);
            ra8m1_eth_dbg[14]++; /* returned from the callback */
        }
    }
}

bool RA_EMAC::link_out(emac_mem_buf_t *buf)
{
    if(buf == nullptr || _memory_manager == nullptr || !_powered_up)
    {
        return false;
    }

    static uint8_t frame[RA8M1_ETH_BUFFER_SIZE];
    uint32_t offset = 0;
    emac_mem_buf_t *chain = buf;

    while(chain != nullptr && offset < sizeof(frame))
    {
        uint8_t *ptr = (uint8_t *)_memory_manager->get_ptr(chain);
        uint32_t len = _memory_manager->get_len(chain);
        if(offset + len > sizeof(frame))
        {
            len = sizeof(frame) - offset;
        }
        if(ptr != nullptr && len > 0)
        {
            memcpy(frame + offset, ptr, len);
        }
        offset += len;
        chain = _memory_manager->get_next(chain);
    }

    _memory_manager->free(buf);

    if(offset < 60)
    {
        memset(frame + offset, 0, 60 - offset);
        offset = 60;
    }

    fsp_err_t err = R_ETHER_Write(&s_ether_ctrl, frame, offset);
    ra8m1_eth_dbg[11]++;
    ra8m1_eth_dbg[12] = (uint32_t)err;
    return err == FSP_SUCCESS;
}

/* Weak override: register as the default EMAC */
MBED_WEAK EMAC &EMAC::get_default_instance()
{
    return RA_EMAC::get_instance();
}
