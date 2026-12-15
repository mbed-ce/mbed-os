/* Copyright (c) 2024 Renesas Electronics Corporation
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* generated configuration header file - do not edit */
#ifndef BSP_CFG_H_
#define BSP_CFG_H_
#ifdef __cplusplus
            extern "C" {
            #endif

            #include "bsp_clock_cfg.h"
            #include "bsp_mcu_family_cfg.h"
            #include "bsp_mcu_ofs_cfg.h"
            #include "board_cfg.h"
            #include "vector_data.h"
            #define RA_NOT_DEFINED 0
            #ifndef BSP_CFG_RTOS
             #if (RA_NOT_DEFINED) != (RA_NOT_DEFINED)
              #define BSP_CFG_RTOS (2)
             #elif (RA_NOT_DEFINED) != (RA_NOT_DEFINED)
              #define BSP_CFG_RTOS (1)
             #else
              #define BSP_CFG_RTOS (0)
             #endif
            #endif
            #ifndef BSP_CFG_RTC_USED
             #define BSP_CFG_RTC_USED (1)
            #endif
            #undef RA_NOT_DEFINED
            #if defined(_RA_BOOT_IMAGE)
             #define BSP_CFG_BOOT_IMAGE (1)
            #endif
            #define BSP_CFG_MCU_VCC_MV (3300)
			#if MBED_CONF_RTOS_PRESENT
            #define BSP_CFG_STACK_MAIN_BYTES (MBED_CONF_TARGET_BOOT_STACK_SIZE)
			#else
            #define BSP_CFG_STACK_MAIN_BYTES (MBED_CONF_RTOS_MAIN_THREAD_STACK_SIZE)
			#endif
            #define BSP_CFG_HEAP_BYTES (0)
            #ifdef MBED_DEBUG
            #define BSP_CFG_PARAM_CHECKING_ENABLE (1)
            #else
            #define BSP_CFG_PARAM_CHECKING_ENABLE (0)
            #endif
            #define BSP_CFG_ASSERT (0)

            #define BSP_CFG_PFS_PROTECT ((1))

            #define BSP_CFG_C_RUNTIME_INIT ((1))
            #define BSP_CFG_EARLY_INIT     ((0))

            #define BSP_CFG_STARTUP_CLOCK_REG_NOT_RESET ((0))

            /* A 20 MHz main crystal is populated on the EK-RA8M1 and the PLL
             * is sourced from it. This must be 1 or bsp_clock_init()
             * dead-waits for the main oscillator stabilization counter. */
            #ifndef BSP_CLOCK_CFG_MAIN_OSC_POPULATED
            #define BSP_CLOCK_CFG_MAIN_OSC_POPULATED (1)
            #endif

            #ifndef BSP_CLOCK_CFG_MAIN_OSC_CLOCK_SOURCE
            #define BSP_CLOCK_CFG_MAIN_OSC_CLOCK_SOURCE (0)
            #endif
            #ifndef BSP_CLOCK_CFG_SUBCLOCK_DRIVE
            #define BSP_CLOCK_CFG_SUBCLOCK_DRIVE (0)
            #endif
            #ifndef BSP_CLOCK_CFG_SUBCLOCK_POPULATED
            #define BSP_CLOCK_CFG_SUBCLOCK_POPULATED (1)
            #endif
            #ifndef BSP_CLOCK_CFG_SUBCLOCK_STABILIZATION_MS
            #define BSP_CLOCK_CFG_SUBCLOCK_STABILIZATION_MS 1000
            #endif

            #ifdef __cplusplus
            }
            #endif
#endif /* BSP_CFG_H_ */
