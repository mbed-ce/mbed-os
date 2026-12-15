/* mbed Microcontroller Library
 * Copyright (c) 2026 ARM Limited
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

/* Renesas RA OSPI_B memory-mapped window (XIP) extension.
 *
 * This header is a target-specific extension to the mbed OSPI HAL
 * (hal/ospi_api.h); it does not replace or modify it. It maps the OSPI_B
 * flash of a board into the CPU address space as read-only data while the
 * BSP of the board initializes, without an application doing anything
 * (TARGET_EK_RA8M1/board_init.c calls ospi_xip_boot_map()).
 *
 * While the flash is mapped, the data at OSPI_XIP_WINDOW_BASE (PinNames.h
 * of the board) is read like any other const data: by the CPU, which
 * caches it, and by other bus masters such as the DMAC. The mapping is
 * read-only: the controller refuses writes to the window with a bus
 * error (a BusFault for the CPU), so the flash cannot be programmed by
 * accident.
 *
 * Typical usage:
 *
 *     #include "ospi_xip.h"
 *
 *     if (OSPI_XIP_UNMAPPED != ospi_xip_mode()) {
 *         const uint8_t *asset = (const uint8_t *) (OSPI_XIP_WINDOW_BASE + ASSET_OFFSET);
 *         ...
 *     }
 *
 * An application that wants to modify the flash uses the OSPI HAL as on
 * any other target: ospi_init() takes the bus over from the mapping (the
 * window stops answering) and hands out the device in its reset state,
 * and the last ospi_free() establishes the mapping again. Code that
 * reads the window, in threads or in interrupts, must not run from the
 * ospi_init() of the first user to the ospi_free() of the last.
 *
 * The memory mapped reads go through the D-cache of the CPU. Data the
 * application programmed into the flash itself, with the HAL, is dropped
 * from the cache by the HAL; data programmed by other means while the MCU
 * runs (another bus master, a debugger) has to be dropped by the reader
 * (SCB_InvalidateDCache_by_Addr()).
 */

#ifndef MBED_OSPI_XIP_H
#define MBED_OSPI_XIP_H

#include "ospi_api.h"
#include "PinNames.h"

#if DEVICE_OSPI

#ifdef __cplusplus
extern "C" {
#endif

/** How the OSPI_B flash is mapped into the address space
 */
typedef enum ospi_xip_mode {
    OSPI_XIP_UNMAPPED = 0,   /**< Not mapped: accesses to the window fault */
    OSPI_XIP_SPI,            /**< Mapped in SPI mode (1S-1S-1S) */
    OSPI_XIP_OCTA_DTR,       /**< Mapped in octal DTR mode (8D-8D-8D), at the fastest clock at which the controller samples the data strobe with a margin */
} ospi_xip_mode_t;

/** Map the OSPI_B flash as read-only data.
 *
 * Called by the BSP of a board whose OSPI_B flash holds read-only data
 * (bsp_init), with the pins the flash is wired to. The device is switched
 * to its fastest read mode and left memory mapped at
 * OSPI_XIP_WINDOW_BASE. The data strobe calibration pattern of the
 * controller (ospi_api_b.c) is programmed into the flash when its 4 KB
 * erase unit is blank; nothing is written when the erase unit holds other
 * data, and the flash is then mapped in SPI mode. The 4 KB sector at
 * 0x2000 is reserved for the pattern and must not hold data of the
 * application.
 *
 * Calling this again later re-establishes the mapping (after the last
 * ospi_free() of the HAL did that already).
 *
 * @param io0 Data pin 0
 * @param io1 Data pin 1
 * @param io2 Data pin 2
 * @param io3 Data pin 3
 * @param io4 Data pin 4
 * @param io5 Data pin 5
 * @param io6 Data pin 6
 * @param io7 Data pin 7
 * @param sclk The clock pin
 * @param ssel The chip select pin
 * @param dqs The data strobe pin
 * @return OSPI_STATUS_OK on success (in the mode ospi_xip_mode() reports)
 *         OSPI_STATUS_INVALID_PARAMETER if the pins do not belong to one OSPI_B controller
 *         OSPI_STATUS_ERROR if the controller cannot be opened, or the device at the pins is not one the
 *         mapping is known for (Infineon SEMPER Octal flash)
 */
ospi_status_t ospi_xip_boot_map(PinName io0, PinName io1, PinName io2, PinName io3,
                                PinName io4, PinName io5, PinName io6, PinName io7,
                                PinName sclk, PinName ssel, PinName dqs);

/** How the OSPI_B flash is mapped at present
 *
 * @return OSPI_XIP_UNMAPPED while a user of the OSPI HAL holds the bus (between ospi_init() and the last
 *         ospi_free()), or when the board does not map the flash; the mode of the window otherwise
 */
ospi_xip_mode_t ospi_xip_mode(void);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_OSPI */

#endif /* MBED_OSPI_XIP_H */
