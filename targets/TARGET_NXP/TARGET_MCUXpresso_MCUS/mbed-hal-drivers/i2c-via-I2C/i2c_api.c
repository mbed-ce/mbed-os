/* mbed Microcontroller Library
 * Copyright (c) 2006-2013 ARM Limited
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "mbed_assert.h"
#include "i2c_api.h"

#if DEVICE_I2C

#include "cmsis.h"
#include "pinmap.h"
#include "fsl_i2c.h"
#include "fsl_port.h"
#include "mbed_wait_api.h"
#include "peripheral_clock_defines.h"
#include "PeripheralPins.h"

/* 7 bit IIC addr - R/W flag not included */
static int i2c_address = 0;
/* Array of I2C peripheral base address. */
static I2C_Type *const i2c_addrs[] = I2C_BASE_PTRS;
/* Array of I2C bus clock frequencies */
static clock_name_t const i2c_clocks[] = I2C_CLOCK_FREQS;

#if STATIC_PINMAP_READY
#define I2C_INIT_DIRECT i2c_init_direct
void i2c_init_direct(i2c_t *obj, const i2c_pinmap_t *pinmap)
#else
#define I2C_INIT_DIRECT _i2c_init_direct
static void _i2c_init_direct(i2c_t *obj, const i2c_pinmap_t *pinmap)
#endif
{
    obj->i2c.instance = (uint32_t) pinmap->peripheral;
    obj->i2c.slave_in_transaction = false;
    MBED_ASSERT((int)obj->i2c.instance != NC);

    i2c_master_config_t master_config;

    I2C_MasterGetDefaultConfig(&master_config);
    I2C_MasterInit(i2c_addrs[obj->i2c.instance], &master_config, CLOCK_GetFreq(i2c_clocks[obj->i2c.instance]));
    I2C_EnableInterrupts(i2c_addrs[obj->i2c.instance], kI2C_GlobalInterruptEnable);

#if FSL_FEATURE_PORT_HAS_OPEN_DRAIN
#define I2C_PIN_MODE OpenDrainPullUp
#else
#define I2C_PIN_MODE PullUp
#endif

    pin_function(pinmap->sda_pin, pinmap->sda_function);
    pin_mode(pinmap->sda_pin, I2C_PIN_MODE);
    pin_function(pinmap->scl_pin, pinmap->scl_function);
    pin_mode(pinmap->scl_pin, I2C_PIN_MODE);
}

void i2c_init(i2c_t *obj, PinName sda, PinName scl)
{
    uint32_t i2c_sda = pinmap_peripheral(sda, PinMap_I2C_SDA, "I2C_SDA");
    uint32_t i2c_scl = pinmap_peripheral(scl, PinMap_I2C_SCL, "I2C_SCL");

    int peripheral = (int)pinmap_merge(i2c_sda, i2c_scl);

    int sda_function = (int)pinmap_find_function(sda, PinMap_I2C_SDA);
    int scl_function = (int)pinmap_find_function(scl, PinMap_I2C_SCL);

    const i2c_pinmap_t explicit_i2c_pinmap = {peripheral, sda, sda_function, scl, scl_function};

    I2C_INIT_DIRECT(obj, &explicit_i2c_pinmap);
}

int i2c_start(i2c_t *obj)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    /* Check if the bus is already in use. */
    if (obj->state == MBED_HAL_I2C_STATE_IDLE) {
        /* Send the START signal. */
        base->C1 |= I2C_C1_MST_MASK | I2C_C1_TX_MASK;
    } else {
        /* Send a repeat START signal. Based on I2C_MasterRepeatedStart(). */
        uint8_t savedMult = base->F;
        base->F   = savedMult & (~(uint8_t)I2C_F_MULT_MASK);
        base->C1 |= I2C_C1_RSTA_MASK;

        /* Restore the multiplier factor. */
        base->F = savedMult;

        /* Add some delay to wait the Re-Start signal. */
        uint8_t timeDelay    = 6;
        while (0U != (timeDelay--))
        {
            __NOP();
        }
    }

#if defined(FSL_FEATURE_I2C_HAS_DOUBLE_BUFFERING) && FSL_FEATURE_I2C_HAS_DOUBLE_BUFFERING
    while (!(base->S2 & I2C_S2_EMPTY_MASK)) {
    }
#endif /* FSL_FEATURE_I2C_HAS_DOUBLE_BUFFERING */

    return 0;
}

int i2c_stop(i2c_t *obj)
{
    if (I2C_MasterStop(i2c_addrs[obj->i2c.instance]) != kStatus_Success) {
        return I2C_ERROR_OTHER;
    }

    return I2C_ERROR_NONE;
}

void i2c_frequency(i2c_t *obj, int hz)
{
    uint32_t busClock;

    busClock = CLOCK_GetFreq(i2c_clocks[obj->i2c.instance]);
    I2C_MasterSetBaudRate(i2c_addrs[obj->i2c.instance], hz, busClock);
}

int i2c_read(i2c_t *obj, int address, char *data, int length, int stop)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];
    i2c_master_transfer_t master_xfer;

    i2c_address = address >> 1;
    memset(&master_xfer, 0, sizeof(master_xfer));
    master_xfer.slaveAddress = address >> 1;
    master_xfer.direction = kI2C_Read;
    master_xfer.data = (uint8_t *)data;
    master_xfer.dataSize = length;
    if (obj->state != MBED_HAL_I2C_STATE_IDLE) {
        master_xfer.flags |= kI2C_TransferRepeatedStartFlag;
    }
    if (!stop) {
        master_xfer.flags |= kI2C_TransferNoStopFlag;
    }

    /* The below function will issue a STOP signal at the end of the transfer.
     * This is required by the hardware in order to receive the last byte
     */
    if (I2C_MasterTransferBlocking(base, &master_xfer) != kStatus_Success) {
        return I2C_ERROR_NO_SLAVE;
    }

    return length;
}

int i2c_write(i2c_t *obj, int address, const char *data, int length, int stop)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];
    i2c_master_transfer_t master_xfer;

    if (length == 0) {
        i2c_start(obj);
        const int ret = i2c_byte_write(obj, address);

        if(stop) {
            i2c_stop(obj);
        }

        switch(ret) {
            case 1:
                return length;
            case 0:
                return I2C_ERROR_NO_SLAVE;
            case 2:
                return I2C_ERROR_TIMEOUT;
            default:
                return I2C_ERROR_OTHER;
        }
    }

    memset(&master_xfer, 0, sizeof(master_xfer));
    master_xfer.slaveAddress = address >> 1;
    master_xfer.direction = kI2C_Write;
    master_xfer.data = (uint8_t *)data;
    master_xfer.dataSize = length;
    if (obj->state != MBED_HAL_I2C_STATE_IDLE) {
        master_xfer.flags |= kI2C_TransferRepeatedStartFlag;
    }
    if (!stop) {
        master_xfer.flags |= kI2C_TransferNoStopFlag;
    }

    if (I2C_MasterTransferBlocking(base, &master_xfer) != kStatus_Success) {
        return I2C_ERROR_NO_SLAVE;
    }

    return length;
}

void i2c_reset(i2c_t *obj)
{
    i2c_stop(obj);
}

int i2c_byte_read(i2c_t *obj, int last)
{
    uint8_t data;
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    /* Clear the IICIF flag. */
    base->S = (uint8_t)kI2C_IntPendingFlag;

    /* Setup the I2C peripheral to receive data. */
    base->C1 &= ~(I2C_C1_TX_MASK | I2C_C1_TXAK_MASK);

    if (last) {
        base->C1 |= I2C_C1_TXAK_MASK; // NACK
    }

    /* Read dummy to release the bus. */
    data = base->D;

    /* Wait until data transfer complete. */
    while (!(base->S & kI2C_IntPendingFlag)) {
    }

    /* Change direction to Tx to avoid extra clocks. */
    base->C1 |= I2C_C1_TX_MASK;

    data = (base->D & 0xFF);

    return data;
}

int i2c_byte_write(i2c_t *obj, int data)
{
    int ret_value = 1;
    uint8_t statusFlags = 0;
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    /* Clear the IICIF flag. */
    base->S = (uint8_t)kI2C_IntPendingFlag;

    /* Setup the I2C peripheral to transmit data. */
    base->C1 |= I2C_C1_TX_MASK;

    /* Send a byte of data. */
    base->D = data;

    /* Wait until data transfer complete. */
    while (!(base->S & kI2C_IntPendingFlag)) {
    }

    statusFlags = base->S;

    /* Check if arbitration lost */
    if (statusFlags & kI2C_ArbitrationLostFlag) {
        base->S = kI2C_ArbitrationLostFlag;
        ret_value = 2;
    }

    /* Check if no acknowledgement (NAK) */
    if (statusFlags & kI2C_ReceiveNakFlag) {
        base->S = kI2C_ReceiveNakFlag;
        ret_value = 0;
    }

    return ret_value;
}

const PinMap *i2c_master_sda_pinmap()
{
    return PinMap_I2C_SDA;
}

const PinMap *i2c_master_scl_pinmap()
{
    return PinMap_I2C_SCL;
}

const PinMap *i2c_slave_sda_pinmap()
{
    return PinMap_I2C_SDA;
}

const PinMap *i2c_slave_scl_pinmap()
{
    return PinMap_I2C_SCL;
}


#if DEVICE_I2CSLAVE
void i2c_slave_mode(i2c_t *obj, int enable_slave)
{
    i2c_slave_config_t slave_config;
    I2C_SlaveGetDefaultConfig(&slave_config);
    slave_config.slaveAddress = 0;
    slave_config.enableSlave = (bool)enable_slave;
    I2C_SlaveInit(i2c_addrs[obj->i2c.instance], &slave_config, CLOCK_GetFreq(i2c_clocks[obj->i2c.instance]));
    I2C_EnableInterrupts(i2c_addrs[obj->i2c.instance], kI2C_StartStopDetectInterruptEnable);
}

int i2c_slave_receive(i2c_t *obj) {
    I2C_Type *base = i2c_addrs[obj->i2c.instance];
    uint32_t status_flags = I2C_SlaveGetStatusFlags(base);

    // Wait until address match. Alternately if slave_in_transaction is true it means we are in a repeated
    // start condition and can proceed immediately.
    if((status_flags & kI2C_IntPendingFlag && status_flags & kI2C_AddressMatchFlag) || obj->i2c.slave_in_transaction) {
        I2C_SlaveClearStatusFlags(base, kI2C_StartDetectFlag | kI2C_IntPendingFlag);

        obj->i2c.slave_in_transaction = true;

        if(I2C_SlaveGetStatusFlags(base) & kI2C_TransferDirectionFlag) {
            // read addressed

            // Set Tx mode
            base->C1 = (base->C1 & ~(I2C_C1_TXAK_MASK)) | I2C_C1_TX_MASK;

            return 1;
        }
        else {
            // write addressed

            // Set Rx mode
            base->C1 &= ~(I2C_C1_TX_MASK | I2C_C1_TXAK_MASK);

            // Read dummy to release the bus.
            base->D;
            return 3;
        }
    }

    // slave not addressed
    return 0;
}

int i2c_slave_read(i2c_t *obj, char *data, int length)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    // The first byte from the I2C peripheral will be the slave address. Read it and throw it away.
    while (!(base->S & kI2C_IntPendingFlag)) {
    }
    I2C_SlaveClearStatusFlags(base, kI2C_IntPendingFlag);
    base->D;

    int rxSize = 0;
    while(true) {
        // Wait for interrupt flag
        while (!(base->S & kI2C_IntPendingFlag)) {
        }

        // Stop or restart detected?
        if(I2C_SlaveGetStatusFlags(base) & (kI2C_StopDetectFlag | kI2C_StartDetectFlag)) {
            bool stop = I2C_SlaveGetStatusFlags(base) & kI2C_StopDetectFlag;
            obj->i2c.slave_in_transaction = !stop;
            if(stop) {
                I2C_SlaveClearStatusFlags(base, kI2C_StopDetectFlag | kI2C_IntPendingFlag);
            }

            return rxSize;
        }

        // Transfer next byte
        I2C_SlaveClearStatusFlags(base, kI2C_IntPendingFlag);
        if(rxSize < length) {
            data[rxSize] = base->D;
            ++rxSize;
        }
        else {
            base->D; // Dummy read, throw away
        }
    }
}

int i2c_slave_write(i2c_t *obj, const char *data, int length)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    int txSize = 0;
    while(true) {
        // Wait for interrupt flag
        while (!(base->S & kI2C_IntPendingFlag)) {
        }

        // NAK detected (indicating transfer end)
        if(I2C_SlaveGetStatusFlags(base) & kI2C_ReceiveNakFlag) {
            // Per Figure 51-6, switch to Rx mode
            base->C1 &= ~I2C_C1_TX_MASK;

            // Dummy read
            base->D;

            // Wait for stop to be detected
            while (!(I2C_SlaveGetStatusFlags(base) & kI2C_StopDetectFlag)) {
            }
            I2C_SlaveClearStatusFlags(base, kI2C_StopDetectFlag | kI2C_IntPendingFlag);

            obj->i2c.slave_in_transaction = false;

            return txSize;
        }

        // Stop or restart detected?
        if(I2C_SlaveGetStatusFlags(base) & (kI2C_StopDetectFlag | kI2C_StartDetectFlag)) {
            bool stop = I2C_SlaveGetStatusFlags(base) & kI2C_StopDetectFlag;
            obj->i2c.slave_in_transaction = !stop;
            if(stop) {
                I2C_SlaveClearStatusFlags(base, kI2C_StopDetectFlag | kI2C_IntPendingFlag);
            }
            return txSize;
        }

        // Transfer next byte
        I2C_SlaveClearStatusFlags(base, kI2C_IntPendingFlag);
        if(txSize < length) {
            base->D = data[txSize];
        }
        else {
            base->D = 0;
        }
        ++txSize;
    }
}

void i2c_slave_address(i2c_t *obj, int idx, uint32_t address, uint32_t mask)
{
    i2c_addrs[obj->i2c.instance]->A1 = address & 0xfe;
}
#endif

// Report I2C capabilities
static const i2c_capabilities_t i2c_caps = {
    .single_byte_start_cond_delayed = false,
    .single_byte_address_delayed = false,
    .supports_single_byte = true,
    .supports_zero_length_transfer_single_byte = true,
    .supports_zero_length_transfer_transaction = true
};
MBED_WEAK i2c_capabilities_t const * i2c_get_capabilities()
{
    return &i2c_caps;
}

#endif
