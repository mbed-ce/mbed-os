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
#include "PeripheralPins.h"
#include <stdio.h>

#include "mbed_error.h"

/* Array of I2C peripheral base address. */
static I2C_Type *const i2c_addrs[] = I2C_BASE_PTRS;

#if STATIC_PINMAP_READY
#define I2C_INIT_DIRECT i2c_init_direct
void i2c_init_direct(i2c_t *obj, const i2c_pinmap_t *pinmap)
#else
#define I2C_INIT_DIRECT _i2c_init_direct
static void _i2c_init_direct(i2c_t *obj, const i2c_pinmap_t *pinmap)
#endif
{
    mbed_flexcomm_claim(pinmap->peripheral, FCT_I2C);

    obj->i2c.instance = (uint32_t) pinmap->peripheral;
    obj->i2c.next_repeated_start = 0;
    obj->i2c.issue_start = 0;
    obj->i2c.master_mode = true;
    MBED_ASSERT((int)obj->i2c.instance != NC);

    i2c_master_config_t master_config;

    switch (obj->i2c.instance) {
        case Flexcomm0:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM0);
            RESET_PeripheralReset(kFC0_RST_SHIFT_RSTn);
            break;
        case Flexcomm1:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM1);
            RESET_PeripheralReset(kFC1_RST_SHIFT_RSTn);
            break;
        case Flexcomm2:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM2);
            RESET_PeripheralReset(kFC2_RST_SHIFT_RSTn);
            break;
        case Flexcomm3:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM3);
            RESET_PeripheralReset(kFC3_RST_SHIFT_RSTn);
            break;
        case Flexcomm4:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM4);
            RESET_PeripheralReset(kFC4_RST_SHIFT_RSTn);
            break;
        case Flexcomm5:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM5);
            RESET_PeripheralReset(kFC5_RST_SHIFT_RSTn);
            break;
        case Flexcomm6:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM6);
            RESET_PeripheralReset(kFC6_RST_SHIFT_RSTn);
            break;
        case Flexcomm7:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM7);
            RESET_PeripheralReset(kFC7_RST_SHIFT_RSTn);
            break;
#if (FSL_FEATURE_SOC_I2C_COUNT > 8U)
        case Flexcomm8:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM8);
            RESET_PeripheralReset(kFC8_RST_SHIFT_RSTn);
            break;
#endif
#if (FSL_FEATURE_SOC_I2C_COUNT > 9U)
        case Flexcomm9:
            CLOCK_AttachClk(kFRO12M_to_FLEXCOMM9);
            RESET_PeripheralReset(kFC9_RST_SHIFT_RSTn);
            break;
#endif
    }

    I2C_MasterGetDefaultConfig(&master_config);
    I2C_MasterInit(i2c_addrs[obj->i2c.instance], &master_config, 12000000);

    pin_function(pinmap->sda_pin, pinmap->sda_function);
    pin_mode(pinmap->sda_pin, PullNone);
    pin_function(pinmap->scl_pin, pinmap->scl_function);
    pin_mode(pinmap->scl_pin, PullNone);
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

void i2c_free(i2c_t *obj) {
    if(obj->i2c.master_mode) {
        I2C_MasterDeinit(i2c_addrs[obj->i2c.instance]);
    }
    else {
        I2C_SlaveDeinit(i2c_addrs[obj->i2c.instance]);
    }

    mbed_flexcomm_release(obj->i2c.instance);
}

int i2c_start(i2c_t *obj)
{
    obj->i2c.issue_start = 1;

    return 0;
}

int i2c_stop(i2c_t *obj)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];
    uint32_t status;

    do {
        status = I2C_GetStatusFlags(base);
    } while ((status & I2C_STAT_MSTPENDING_MASK) == 0);

    /* Clear controller state. */
    I2C_MasterClearStatusFlags(base, I2C_STAT_MSTARBLOSS_MASK | I2C_STAT_MSTSTSTPERR_MASK);

    base->MSTCTL = I2C_MSTCTL_MSTSTOP_MASK;

    do {
        status = I2C_GetStatusFlags(base);
    } while ((status & I2C_STAT_MSTPENDING_MASK) == 0);

    obj->i2c.issue_start = 0;

    return 0;
}

void i2c_frequency(i2c_t *obj, int hz)
{
    I2C_MasterSetBaudRate(i2c_addrs[obj->i2c.instance], hz, 12000000);
}

int i2c_read(i2c_t *obj, int address, char *data, int length, int stop)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];
    i2c_master_transfer_t master_xfer;

    memset(&master_xfer, 0, sizeof(master_xfer));
    master_xfer.slaveAddress = address >> 1;
    master_xfer.direction = kI2C_Read;
    master_xfer.data = (uint8_t *)data;
    master_xfer.dataSize = length;
    if (obj->i2c.next_repeated_start) {
        master_xfer.flags |= kI2C_TransferRepeatedStartFlag;
    }
    if (!stop) {
        master_xfer.flags |= kI2C_TransferNoStopFlag;
    }
    obj->i2c.next_repeated_start = master_xfer.flags & kI2C_TransferNoStopFlag ? 1 : 0;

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
        if (I2C_MasterStart(base, address >> 1, kI2C_Write) != kStatus_Success) {
            return I2C_ERROR_NO_SLAVE;
        }

        // Wait for transaction to occur in HW
        uint32_t status;
        while (!((status = I2C_GetStatusFlags(base)) & kI2C_MasterPendingFlag))
        {}

        i2c_stop(obj);

        if (status & kI2C_MasterAddrNackFlag) {
            return I2C_ERROR_NO_SLAVE;
        } else {
            return length;
        }
    }

    memset(&master_xfer, 0, sizeof(master_xfer));
    master_xfer.slaveAddress = address >> 1;
    master_xfer.direction = kI2C_Write;
    master_xfer.data = (uint8_t *)data;
    master_xfer.dataSize = length;
    if (obj->i2c.next_repeated_start) {
        master_xfer.flags |= kI2C_TransferRepeatedStartFlag;
    }
    if (!stop) {
        master_xfer.flags |= kI2C_TransferNoStopFlag;
    }
    obj->i2c.next_repeated_start = master_xfer.flags & kI2C_TransferNoStopFlag ? 1 : 0;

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
    uint32_t status;

    do {
        status = I2C_GetStatusFlags(base);
    } while ((status & I2C_STAT_MSTPENDING_MASK) == 0);

    data = base->MSTDAT;

    if (!last) {
        base->MSTCTL = I2C_MSTCTL_MSTCONTINUE_MASK; //ACK and Continue
    }

    return data;
}

int i2c_byte_write(i2c_t *obj, int data)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];
    uint32_t status;
    int ret_value = 1;

    // write the data
    base->MSTDAT = data;

    do {
        status = I2C_GetStatusFlags(base);
    } while ((status & I2C_STAT_MSTPENDING_MASK) == 0);

    /* Clear controller state. */
    I2C_MasterClearStatusFlags(base, I2C_STAT_MSTARBLOSS_MASK | I2C_STAT_MSTSTSTPERR_MASK);

    if (obj->i2c.issue_start) {
        base->MSTCTL = I2C_MSTCTL_MSTSTART_MASK;
        /* Clear the flag */
        obj->i2c.issue_start = 0;
    } else {
        base->MSTCTL = I2C_MSTCTL_MSTCONTINUE_MASK;
    }

    do {
        status = I2C_GetStatusFlags(base);
    } while ((status & I2C_STAT_MSTPENDING_MASK) == 0);

    /* Check if arbitration lost */
    if (status & kI2C_MasterArbitrationLostFlag) {
        I2C_MasterClearStatusFlags(base, I2C_STAT_MSTARBLOSS_MASK);
        ret_value = 2;
    }

    /* Check if no acknowledgement (NAK) */
    if (status & (kI2C_MasterAddrNackFlag | kI2C_MasterDataNackFlag)) {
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
    slave_config.enableSlave = (bool)enable_slave;

    I2C_SlaveInit(i2c_addrs[obj->i2c.instance], &slave_config, mbed_flexcomm_get_clock(obj->i2c.instance));
    obj->i2c.master_mode = !enable_slave;
}

static void wait_slave_pending(i2c_t *obj) {
    while(!(I2C_GetStatusFlags(i2c_addrs[obj->i2c.instance]) & kI2C_SlavePendingFlag)) {}
}

int i2c_slave_receive(i2c_t *obj)
{
    if(I2C_GetStatusFlags(i2c_addrs[obj->i2c.instance]) & kI2C_SlavePendingFlag) {
        // Addressed, currently stretching clock. Advance to next state
        i2c_addrs[obj->i2c.instance]->SLVCTL = I2C_SLVCTL_SLVCONTINUE_MASK;

        // Wait for next step
        wait_slave_pending(obj);

        if(I2C_GetStatusFlags(i2c_addrs[obj->i2c.instance]) & kI2C_SlaveReceiveFlag) {
            // write addressed
            return 3;
        }
        else {
            // read addressed
            return 1;
        }
    }

    // slave not addressed
    return 0;
}

int i2c_slave_read(i2c_t *obj, char *data, int length)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    // Note: The below logic is adapted from I2C_SlaveReadBlocking(). This function mostly
    // works correctly but is not smart enough to handle the case where the master ends the transaction
    // early (creates an infinite hang). So it had to be adapted.

    // Are we in the correct state to initiate a slave read?
    uint32_t stat = I2C_GetStatusFlags(base);
    if(!(stat & kI2C_SlavePendingFlag) || !(stat & kI2C_SlaveReceiveFlag)) {
        MBED_ERROR(MBED_MAKE_ERROR(MBED_MODULE_DRIVER_I2C, MBED_ERROR_CODE_INVALID_OPERATION),
            "i2c_slave_read() may only be called after i2c_slave_receive() returns write addressed!");
    }

    /* receive bytes up to length */
    int bytesRead = 0;
    while(true) {

        // Wait until the pending flag sets or the slave selected flag clears
        while(!((stat = I2C_GetStatusFlags(base)) & kI2C_SlavePendingFlag) && (stat & kI2C_SlaveSelected))
        {}

        if(!(stat & kI2C_SlaveSelected)) {
            // Master ended transaction
            return bytesRead;
        }

        if(bytesRead < length) {
            /* Read 8 bits of data from the SLVDAT register */
            data[bytesRead] = (uint8_t)base->SLVDAT;
            ++bytesRead;
        }

        /* continue transaction */
        base->SLVCTL = I2C_SLVCTL_SLVCONTINUE_MASK;
    }
}

int i2c_slave_write(i2c_t *obj, const char *data, int length)
{
    I2C_Type *base = i2c_addrs[obj->i2c.instance];

    // Are we in the correct state to initiate a slave write?
    uint32_t stat = I2C_GetStatusFlags(base);
    if(!(stat & kI2C_SlavePendingFlag) || !(stat & kI2C_SlaveTransmitFlag)) {
        MBED_ERROR(MBED_MAKE_ERROR(MBED_MODULE_DRIVER_I2C, MBED_ERROR_CODE_INVALID_OPERATION),
            "i2c_slave_write() may only be called after i2c_slave_receive() returns read addressed!");
    }

    // Write bytes up to the desired length
    int bytesWritten = 0;
    while(true) {
        // Wait until the pending flag sets or the slave selected flag clears
        while(!((stat = I2C_GetStatusFlags(base)) & kI2C_SlavePendingFlag) && (stat & kI2C_SlaveSelected))
        {}

        if(!(stat & kI2C_SlaveSelected)) {
            // Master ended transaction
            return bytesWritten;
        }

        // Write next byte
        if(bytesWritten < length) {
            base->SLVDAT = data[bytesWritten];
            ++bytesWritten;
        }
        else {
            // Fallback: send zeros if master keeps trying to read
            base->SLVDAT = 0;
        }

        /* continue transaction */
        base->SLVCTL = I2C_SLVCTL_SLVCONTINUE_MASK;
    }

    return length;
}

void i2c_slave_address(i2c_t *obj, int idx, uint32_t address, uint32_t mask)
{
    if ((idx >= 0) && (idx <= 3)) {
        I2C_SlaveSetAddress(i2c_addrs[obj->i2c.instance], (i2c_slave_address_register_t)idx, address >> 1, false);
    }
}
#endif

// Report I2C capabilities
static const i2c_capabilities_t i2c_caps = {
    .single_byte_start_cond_delayed = true,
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
