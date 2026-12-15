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

#ifndef MBED_PINNAMES_H
#define MBED_PINNAMES_H

#include "cmsis.h"
#include "PinNamesTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PIN_INPUT,
    PIN_OUTPUT
} PinDirection;

/* R7FA8M1AHECBD, 224-pin BGA package. Renesas port A is mbed port 10 and
 * Renesas port B is mbed port 11 (PA_0 = P10_0). */
typedef enum {
    P0_0 = 0x0000, P0_1, P0_2, P0_3, P0_4, P0_5, P0_6, P0_7, P0_8, P0_9, P0_10, P0_11, P0_12, P0_13, P0_14, P0_15,
    P1_0 = 0x0100, P1_1, P1_2, P1_3, P1_4, P1_5, P1_6, P1_7, P1_8, P1_9, P1_10, P1_11, P1_12, P1_13, P1_14, P1_15,
    P2_0 = 0x0200, P2_1, P2_2, P2_3, P2_4, P2_5, P2_6, P2_7, P2_8, P2_9, P2_10, P2_11, P2_12, P2_13, P2_14, P2_15,
    P3_0 = 0x0300, P3_1, P3_2, P3_3, P3_4, P3_5, P3_6, P3_7, P3_8, P3_9, P3_10, P3_11, P3_12, P3_13, P3_14, P3_15,
    P4_0 = 0x0400, P4_1, P4_2, P4_3, P4_4, P4_5, P4_6, P4_7, P4_8, P4_9, P4_10, P4_11, P4_12, P4_13, P4_14, P4_15,
    P5_0 = 0x0500, P5_1, P5_2, P5_3, P5_4, P5_5, P5_6, P5_7, P5_8, P5_9, P5_10, P5_11, P5_12, P5_13, P5_14, P5_15,
    P6_0 = 0x0600, P6_1, P6_2, P6_3, P6_4, P6_5, P6_6, P6_7, P6_8, P6_9, P6_10, P6_11, P6_12, P6_13, P6_14, P6_15,
    P7_0 = 0x0700, P7_1, P7_2, P7_3, P7_4, P7_5, P7_6, P7_7, P7_8, P7_9, P7_10, P7_11, P7_12, P7_13, P7_14, P7_15,
    P8_0 = 0x0800, P8_1, P8_2, P8_3, P8_4, P8_5, P8_6, P8_7, P8_8, P8_9, P8_10, P8_11, P8_12, P8_13, P8_14, P8_15,
    P9_0 = 0x0900, P9_1, P9_2, P9_3, P9_4, P9_5, P9_6, P9_7, P9_8, P9_9, P9_10, P9_11, P9_12, P9_13, P9_14, P9_15,
    P10_0 = 0x0A00, P10_1, P10_2, P10_3, P10_4, P10_5, P10_6, P10_7, P10_8, P10_9, P10_10, P10_11, P10_12, P10_13, P10_14, P10_15,
    P11_0 = 0x0B00, P11_1, P11_2, P11_3, P11_4, P11_5, P11_6, P11_7, P11_8, P11_9, P11_10, P11_11, P11_12, P11_13, P11_14, P11_15,

    // mbed Pin Names

    /* User LEDs (all active high: MCU pin -> resistor -> LED anode) */
#define LED1 P6_0     /* blue, GTIOC6B */
#define LED2 P4_14    /* green, GTIOC0B */
#define LED3 P1_7     /* red, GTIOC8A */

    /* User switches S2/S1 (active low) */
#define BUTTON0 P0_8  /* S2, IRQ12-DS */
#define BUTTON1 P0_9  /* S1, IRQ13-DS */
#define SW1 P0_9
#define SW2 P0_8

    /* Default serial console: the J-Link On-Board virtual COM port is wired
     * to SCI9 (TXD9/RXD9). */
    CONSOLE_TX = P10_14,
    CONSOLE_RX = P10_15,

    /* Octal SPI flash: Infineon S28HL512TFPBHI010 (64 MB) on OSPI-B unit 0,
     * device select 1. The BSP maps it into the address space as read-only
     * data at boot (OSPI_XIP_WINDOW_BASE, ospi_xip.h). */
    OSPI_FLASH_IO0 = P1_0,
    OSPI_FLASH_IO1 = P8_3,
    OSPI_FLASH_IO2 = P1_3,
    OSPI_FLASH_IO3 = P1_1,
    OSPI_FLASH_IO4 = P1_2,
    OSPI_FLASH_IO5 = P8_0,
    OSPI_FLASH_IO6 = P8_2,
    OSPI_FLASH_IO7 = P8_4,
    OSPI_FLASH_SCLK = P8_8,
    OSPI_FLASH_CSN = P1_4,
    OSPI_FLASH_DQS  = P8_1,
    OSPI_FLASH_INT = P1_5,      /* OSPI_INT# */

 // Ethernet PHY (Renesas ICS1894-32, RMII, MDIO address 5). The RMII signals
 // reach the MCU through bus switches selected by jumper J61 / the P115
 // multiplexing control line (P115 has a 10k pull-up):
 //   J61 installed (P115 low, factory default): "A" pins below
 //   J61 removed  (P115 high):                  "B" pins below
 // The EMAC driver detects the jumper position from the P115 level.
    ETH_A_TXEN  = P3_6,
    ETH_A_TXD1  = P3_5,
    ETH_A_TXD0  = P3_4,
    ETH_A_RXD0  = P3_2,
    ETH_A_RXD1  = P3_1,
    ETH_A_RXER  = P3_0,
    ETH_A_CRSDV = P1_12,
    ETH_A_50REF = P3_3,
    ETH_A_MDC   = P3_8,
    ETH_A_MDIO  = P3_7,
    ETH_A_LINKSTA = P1_14,
    ETH_B_TXEN  = P4_5,
    ETH_B_TXD1  = P4_6,
    ETH_B_TXD0  = P7_0,
    ETH_B_RXD0  = P7_2,
    ETH_B_RXD1  = P7_3,
    ETH_B_RXER  = P7_4,
    ETH_B_CRSDV = P7_5,
    ETH_B_50REF = P7_1,
    ETH_B_MDC   = P4_1,
    ETH_B_MDIO  = P4_2,
    ETH_B_LINKSTA = P4_3,
    ETH_RESET   = P4_4,     /* ET0_RESET#, 10k pull-up on board */
    ETH_MPLX_CTRL = P1_15,  /* P115_MPLX_CTRL, J61: installed = low */
    ETH_IRQ     = P0_0,     /* ET0_INT */

 // CAN FD (NXP TJA1042T/3 transceiver on CAN FD0)
    CAN_TXD  = P3_12,    /* CTX0 */
    CAN_RXD  = P3_11,    /* CRX0 */
    CAN_STBY = P2_7,     /* CAN_STB, 10k pull-down on board (normal mode) */

 // USB Full Speed (USBFS, J11)
    USBFS_VBUS      = P4_7,
    USBFS_VBUS_EN   = P5_0,
    USBFS_OVERCURA  = P5_1,
 // USB High Speed (USBHS, J31)
    USBHS_VBUS      = P11_1,
    USBHS_VBUS_EN   = P4_8,
    USBHS_OVERCURA  = P4_9,

 // Arduino Uno R3 / R4 compatible connector (J18/J19/J23/J24); the digital
 // signals are shared with the mikroBUS socket (J21/J22). Mapping per EK-RA8M1
 // User's Manual R20UT5149EG0115, Table 16. These names are required by the
 // ARDUINO_UNO form factor support (see hal/PinNameAliases.h): D0..D13 map to
 // the digital header, D14/D15 to the dedicated SDA/SCL pins, A0..A5 to the
 // analog header.
    ARDUINO_UNO_D0  = P3_9,    /* RX   (RXD3)          */
    ARDUINO_UNO_D1  = P3_10,   /* TX   (TXD3)          */
    ARDUINO_UNO_D2  = P9_6,    /* INT0 (IRQ9)          */
    ARDUINO_UNO_D3  = P9_7,    /* INT1, PWM (GTIOC13A) */
    ARDUINO_UNO_D4  = P9_5,
    ARDUINO_UNO_D5  = P6_1,    /* PWM (GTIOC6A)        */
    ARDUINO_UNO_D6  = P6_2,    /* PWM (GTIOC7B)        */
    ARDUINO_UNO_D7  = P9_8,
    ARDUINO_UNO_D8  = P9_9,
    ARDUINO_UNO_D9  = P6_3,    /* PWM (GTIOC7A)        */
    ARDUINO_UNO_D10 = P4_13,   /* SPI SS (SSLB0), PWM  */
    ARDUINO_UNO_D11 = P4_11,   /* SPI MOSI (MOSIB), PWM (GTIOC9A) */
    ARDUINO_UNO_D12 = P4_10,   /* SPI MISO (MISOB), PWM (GTIOC9B) */
    ARDUINO_UNO_D13 = P4_12,   /* SPI SCK  (RSPCKB)    */
    ARDUINO_UNO_D14 = P4_1,    /* I2C SDA (I3C_SDA0)   */
    ARDUINO_UNO_D15 = P4_0,    /* I2C SCL (I3C_SCL0)   */
    ARDUINO_UNO_A0  = P0_4,    /* AN000                 */
    ARDUINO_UNO_A1  = P0_3,    /* AN104                 */
    ARDUINO_UNO_A2  = P0_7,    /* AN004                 */
    ARDUINO_UNO_A3  = P0_1,    /* AN107                 */
    ARDUINO_UNO_A4  = P0_14,   /* AN007 / DA0           */
    ARDUINO_UNO_A5  = P0_15,   /* AN105 / DA1           */

    /* Aliases */
    ARDUINO_D0  = P3_9,
    ARDUINO_D1  = P3_10,
    ARDUINO_D2  = P9_6,
    ARDUINO_D3  = P9_7,    /* PWM (GTIOC13A) */
    ARDUINO_D4  = P9_5,
    ARDUINO_D5  = P6_1,    /* PWM (GTIOC6A) */
    ARDUINO_D6  = P6_2,    /* PWM (GTIOC7B) */
    ARDUINO_D7  = P9_8,
    ARDUINO_D8  = P9_9,
    ARDUINO_D9  = P6_3,    /* PWM (GTIOC7A) */
    ARDUINO_D10 = P4_13,   /* PWM, SPI SS   */
    ARDUINO_D11 = P4_11,   /* PWM, SPI MOSI */
    ARDUINO_D12 = P4_10,   /* SPI MISO */
    ARDUINO_D13 = P4_12,   /* SPI SCK  */
    ARDUINO_A0  = P0_4,
    ARDUINO_A1  = P0_3,
    ARDUINO_A2  = P0_7,
    ARDUINO_A3  = P0_1,
    ARDUINO_A4  = P0_14,
    ARDUINO_A5  = P0_15,
    ARDUINO_INT0 = P9_6,
    ARDUINO_RESET = P8_12,
    ARDUINO_SDA = P4_1,
    ARDUINO_SCL = P4_0,
    ARDUINO_SS  = P4_13,
    ARDUINO_MOSI = P4_11,
    ARDUINO_MISO = P4_10,
    ARDUINO_SCK  = P4_12,
    ARDUINO_TX  = P3_10,
    ARDUINO_RX  = P3_9,

 // PMOD1 header (SPI0 / SCI0, default jumpers: SPI on SPI0)
    PMOD1_MISO = P6_9,
    PMOD1_MOSI = P6_10,
    PMOD1_SCK  = P6_11,
    PMOD1_SS   = P6_12,   /* SSLA0 (SPI0) / SSL0 (SCI0) / RTS0 */
    PMOD1_CTS  = P6_13,
    PMOD1_RESET = P10_8,
    PMOD1_INT  = P0_6,    /* IRQ11 */
    PMOD1_GPIO9 = P6_14,
    PMOD1_GPIO10 = P6_15,

 // PMOD2 header (SCI2 in simple SPI mode, default jumpers: SPI)
    PMOD2_MISO = P10_2,
    PMOD2_MOSI = P10_3,
    PMOD2_SCK  = P10_4,
    PMOD2_SS   = P10_5,   /* SSL2 (software controlled) / CTS2 / RTS2 */
    PMOD2_CTS  = P10_6,
    PMOD2_RESET = P8_9,
    PMOD2_INT  = P5_8,    /* IRQ1 */
    PMOD2_GPIO9 = P8_10,
    PMOD2_GPIO10 = P8_11,

 // Grove2 connector (I2C1, footprint J28 not populated)
    GROVE2_SDA = P5_11,
    GROVE2_SCL = P5_12,

 // Grove1 / Qwiic connectors (shared with the Arduino SDA/SCL pins, not populated)
    GROVE1_SDA = P4_1,
    GROVE1_SCL = P4_0,

 // I2C/I3C pull-up enable lines: drive high to enable the pull-ups on the
 // I3C_SCL0 (PB00) and I3C_SDA0 (P711) lines shared by the Arduino,
 // mikroBUS, Grove 1, Qwiic and Pmod 1 connectors.
    I2C_SCL0_PULLUP_EN = P11_0,
    I2C_SDA0_PULLUP_EN = P7_11,

    // Not connected
    NC = (int)0xFFFFFFFF
} PinName;

// RESET# of the octal flash (10k pull-up on board). A macro, so that the
// OSPI HAL can test for it with defined().
#define OSPI_FLASH_RESET P1_6

/* Memory-mapped window of the octal flash (ospi_xip.h): OSPI-B maps device
 * select 1 at 0x90000000, and the window is as large as the 64 MB S28HL512T.
 * bsp_init() maps the flash there as read-only data; the 4 KB sector at
 * 0x2000 holds the data strobe calibration pattern of the controller and
 * must be left alone. */
#define OSPI_XIP_WINDOW_BASE 0x90000000UL
#define OSPI_XIP_WINDOW_SIZE 0x04000000UL

typedef enum {
    PullUp = 0,
    PullDown = 3,
    PullNone = 2,
    OpenDrain = 4,
    PullDefault = PullNone
} PinMode;

#ifdef __cplusplus
}
#endif

#endif
