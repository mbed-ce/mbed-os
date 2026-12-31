/* mbed Microcontroller Library
 * Copyright (c) 2013 ARM Limited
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
#include <math.h>
#include "mbed_assert.h"

#include "spi_api.h"

#if DEVICE_SPI

#include "cmsis.h"
#include "pinmap.h"
#include "mbed_error.h"
#include "fsl_spi.h"
#include "PeripheralPins.h"

/* Array of SPI peripheral base address. */
static SPI_Type *const spi_address[] = SPI_BASE_PTRS;
static int baud_rate = 0;

SPIName spi_get_peripheral_name(PinName mosi, PinName miso, PinName sclk)
{
    uint32_t spi_mosi = pinmap_peripheral(mosi, PinMap_SPI_MOSI, "SPI_MOSI");
    uint32_t spi_miso = pinmap_peripheral(miso, PinMap_SPI_MISO, "SPI_MISO");
    uint32_t spi_sclk = pinmap_peripheral(sclk, PinMap_SPI_SCLK, "SPI_SCLK");
    uint32_t spi_data = pinmap_merge(spi_mosi, spi_miso);

    SPIName spi_instance = pinmap_merge(spi_sclk, spi_data);
    return spi_instance;
}

#if STATIC_PINMAP_READY
#define SPI_INIT_DIRECT spi_init_direct
void spi_init_direct(spi_t *obj, const spi_pinmap_t *pinmap)
#else
#define SPI_INIT_DIRECT _spi_init_direct
static void _spi_init_direct(spi_t *obj, const spi_pinmap_t *pinmap)
#endif
{
    mbed_flexcomm_claim(pinmap->peripheral, FCT_SPI);
    mbed_flexcomm_enable(pinmap->peripheral);

    obj->mosi_pin = pinmap->mosi_pin;
    obj->miso_pin = pinmap->miso_pin;
    obj->sclk_pin = pinmap->sclk_pin;
    obj->ssel_pin = pinmap->ssel_pin;

    obj->instance = pinmap->peripheral;
    MBED_ASSERT((int)obj->instance != NC);
    obj->ssel_num = 0;

    // pin out the spi pins
    if (pinmap->mosi_pin != NC) {
        pin_function(pinmap->mosi_pin, pinmap->mosi_function);
        pin_mode(pinmap->mosi_pin, PullNone);
    }
    if (pinmap->miso_pin != NC) {
        pin_function(pinmap->miso_pin, pinmap->miso_function);
        pin_mode(pinmap->miso_pin, PullNone);
    }
    pin_function(pinmap->sclk_pin, pinmap->sclk_function);
    pin_mode(pinmap->sclk_pin, PullNone);
    if (pinmap->ssel_pin != NC) {
        pin_function(pinmap->ssel_pin, pinmap->ssel_function);
        pin_mode(pinmap->ssel_pin, PullNone);
        obj->ssel_num = (pinmap->ssel_function & MBED_LPC_PIN_FUNCTION_SSELNUM_Msk) >> MBED_LPC_PIN_FUNCTION_SSELNUM_Pos;
    }
}

void spi_init(spi_t *obj, PinName mosi, PinName miso, PinName sclk, PinName ssel)
{
    // determine the SPI to use
    uint32_t spi_mosi = pinmap_peripheral(mosi, PinMap_SPI_MOSI, "SPI_MOSI");
    uint32_t spi_miso = pinmap_peripheral(miso, PinMap_SPI_MISO, "SPI_MISO");
    uint32_t spi_sclk = pinmap_peripheral(sclk, PinMap_SPI_SCLK, "SPI_SCLK");
    uint32_t spi_ssel = pinmap_peripheral(ssel, PinMap_SPI_SSEL, "SPI_SSEL");
    uint32_t spi_data = pinmap_merge(spi_mosi, spi_miso);
    uint32_t spi_cntl = pinmap_merge(spi_sclk, spi_ssel);

    int peripheral = (int)pinmap_merge(spi_data, spi_cntl);

    // pin out the spi pins
    int mosi_function = (int)pinmap_find_function(mosi, PinMap_SPI_MOSI);
    int miso_function = (int)pinmap_find_function(miso, PinMap_SPI_MISO);
    int sclk_function = (int)pinmap_find_function(sclk, PinMap_SPI_SCLK);
    int ssel_function = (int)pinmap_find_function(ssel, PinMap_SPI_SSEL);

    const spi_pinmap_t explicit_spi_pinmap = {peripheral, mosi, mosi_function, miso, miso_function, sclk, sclk_function, ssel, ssel_function};

    SPI_INIT_DIRECT(obj, &explicit_spi_pinmap);
}

void spi_free(spi_t *obj)
{
    SPI_Deinit(spi_address[obj->instance]);

    // Reset all pins back to default settings
    pin_function(obj->sclk_pin, 0);
    pin_mode(obj->sclk_pin, PullDefault);
    if (obj->mosi_pin != NC) {
        pin_function(obj->mosi_pin, 0);
        pin_mode(obj->mosi_pin, PullDefault);
    }
    if (obj->miso_pin != NC) {
        pin_function(obj->miso_pin, 0);
        pin_mode(obj->miso_pin, PullDefault);
    }
    if (obj->ssel_pin != NC) {
        pin_function(obj->ssel_pin, 0);
        pin_mode(obj->ssel_pin, PullDefault);
    }

    mbed_flexcomm_release(obj->instance);
}

void spi_format(spi_t *obj, int bits, int mode, int slave)
{
    spi_master_config_t master_config;
    spi_slave_config_t slave_config;

    /* Bits: values between 4 and 16 are valid */
    MBED_ASSERT(bits >= 4 && bits <= 16);
    obj->bits = bits;

    if (slave) {
        /* Slave config */
        SPI_SlaveGetDefaultConfig(&slave_config);
        slave_config.dataWidth = (spi_data_width_t)(bits - 1);
        slave_config.polarity = (mode & 0x2) ? kSPI_ClockPolarityActiveLow : kSPI_ClockPolarityActiveHigh;
        slave_config.phase = (mode & 0x1) ? kSPI_ClockPhaseSecondEdge : kSPI_ClockPhaseFirstEdge;

        SPI_SlaveInit(spi_address[obj->instance], &slave_config);

        // If no MISO pin is provided, preload a data word into the Tx FIFO.
        // If we don't do this, then (in most cases?) the hardware won't be able to receive data
        if (obj->miso_pin == NC) {
            SPI_WriteData(spi_address[obj->instance], 0, 0);
        }

    } else {
        /* Master config */
        SPI_MasterGetDefaultConfig(&master_config);
        master_config.dataWidth = (spi_data_width_t)(bits - 1);
        master_config.polarity = (mode & 0x2) ? kSPI_ClockPolarityActiveLow : kSPI_ClockPolarityActiveHigh;
        master_config.phase = (mode & 0x1) ? kSPI_ClockPhaseSecondEdge : kSPI_ClockPhaseFirstEdge;
        master_config.direction = kSPI_MsbFirst;
        master_config.sselNum = obj->ssel_num;
        if (baud_rate > 0) {
            master_config.baudRate_Bps = baud_rate;
        }
        SPI_MasterInit(spi_address[obj->instance], &master_config, mbed_flexcomm_get_clock(obj->instance));
    }
}

void spi_frequency(spi_t *obj, int hz)
{
    baud_rate = hz;
    SPI_MasterSetBaud(spi_address[obj->instance], (uint32_t)hz, 12000000);
}

static inline int spi_readable(spi_t *obj)
{
    return (SPI_GetStatusFlags(spi_address[obj->instance]) & kSPI_RxNotEmptyFlag);
}

int spi_master_write(spi_t *obj, int value)
{
    uint32_t rx_data;

    SPI_WriteData(spi_address[obj->instance], (uint16_t)value, kSPI_FrameAssert);
    // wait rx buffer full
    while (!spi_readable(obj));
    rx_data = SPI_ReadData(spi_address[obj->instance]);
    return rx_data & 0xffff;
}

int spi_master_block_write(spi_t *obj, const char *tx_buffer, int tx_length,
                           char *rx_buffer, int rx_length, char write_fill)
{
    int bytes_per_word = obj->bits > 8 ? 2 : 1;
    const int total = ((tx_length > rx_length) ? tx_length : rx_length) / bytes_per_word;

    for (int i = 0; i < total; i++) {

        if (bytes_per_word == 2) {
            const uint16_t out = (i < tx_length / bytes_per_word) ?
                ((uint16_t *)tx_buffer)[i] :
                ((uint16_t)write_fill << 8) | write_fill;
            const uint16_t in = spi_master_write(obj, out);
            if (i < rx_length / bytes_per_word) {
                ((uint16_t *)rx_buffer)[i] = in;
            }
        }
        else {
            const uint8_t out = (i < tx_length) ? tx_buffer[i] : write_fill;
            const uint8_t in = spi_master_write(obj, out);
            if (i < rx_length) {
                rx_buffer[i] = in;
            }
        }
    }

    return total;
}

int spi_slave_receive(spi_t *obj)
{
    return spi_readable(obj);
}

int spi_slave_read(spi_t *obj)
{
    uint32_t rx_data;

    while (!spi_readable(obj));
    rx_data = SPI_ReadData(spi_address[obj->instance]);

    if (obj->miso_pin == NC) {
        // Preload more dummy data,
        SPI_WriteData(spi_address[obj->instance], 0, 0);
    }

    return rx_data & 0xffff;
}

void spi_slave_write(spi_t *obj, int value)
{
    // Ignore writes if in Rx-only mode
    if (obj->miso_pin == NC) {
        return;
    }

    SPI_WriteData(spi_address[obj->instance], (uint16_t)value, 0);
}

void spi_get_capabilities(PinName ssel, bool slave, spi_capabilities_t *cap)
{
    MBED_ASSERT(cap);

    uint32_t ssel_flexcomm = pinmap_find_peripheral(ssel, PinMap_SPI_SSEL);

    // Min clock divider = 1, max clock divider = 65536.
    // The clock speed can theoretically vary based on flexcomm instance (though in practice it is the same so far)
    // so try to use the ssel pin as a hint if provided.
    cap->minimum_frequency = mbed_flexcomm_get_clock(ssel_flexcomm != (uint32_t)NC ? ssel_flexcomm : Flexcomm0) / 65536;
    cap->maximum_frequency = mbed_flexcomm_get_clock(ssel_flexcomm != (uint32_t)NC ? ssel_flexcomm : Flexcomm0);

    cap->word_length = 0b1111111111111000; // 4 through 16 bits
    cap->slave_delay_between_symbols_ns = 0;
    cap->clk_modes = 0x0F;
    cap->support_slave_mode = true;
    cap->hw_cs_handle = ssel_flexcomm != (uint32_t)NC;
    cap->async_mode = false;
    cap->tx_rx_buffers_equal_length = false;
}

const PinMap *spi_master_mosi_pinmap()
{
    return PinMap_SPI_MOSI;
}

const PinMap *spi_master_miso_pinmap()
{
    return PinMap_SPI_MISO;
}

const PinMap *spi_master_clk_pinmap()
{
    return PinMap_SPI_SCLK;
}

const PinMap *spi_master_cs_pinmap()
{
    return PinMap_SPI_SSEL;
}

const PinMap *spi_slave_mosi_pinmap()
{
    return PinMap_SPI_MOSI;
}

const PinMap *spi_slave_miso_pinmap()
{
    return PinMap_SPI_MISO;
}

const PinMap *spi_slave_clk_pinmap()
{
    return PinMap_SPI_SCLK;
}

const PinMap *spi_slave_cs_pinmap()
{
    return PinMap_SPI_SSEL;
}

#endif
