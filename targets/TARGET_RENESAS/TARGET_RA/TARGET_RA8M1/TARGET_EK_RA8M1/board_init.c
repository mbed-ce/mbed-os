/*
* Copyright (c) 2020 - 2025 Renesas Electronics Corporation and/or its affiliates
*
* SPDX-License-Identifier: BSD-3-Clause
*/

/*******************************************************************************************************************//**
 * @addtogroup BOARD_RA8M1_EK
 *
 * @{
 **********************************************************************************************************************/

/***********************************************************************************************************************
 * Includes   <System Includes> , "Project Includes"
 **********************************************************************************************************************/
#include "bsp_api.h"

#if defined(BOARD_RA8M1_EK)

#if DEVICE_OSPI && MBED_CONF_TARGET_OSPI_FLASH_BOOT_MAP
#include "ospi_xip.h"
#endif

/***********************************************************************************************************************
 * Macro definitions
 **********************************************************************************************************************/

/***********************************************************************************************************************
 * Typedef definitions
 **********************************************************************************************************************/

/***********************************************************************************************************************
 * Exported global variables (to be accessed by other files)
 **********************************************************************************************************************/

/***********************************************************************************************************************
 * Private global variables and functions
 **********************************************************************************************************************/

/*******************************************************************************************************************//**
 * @brief      Performs any initialization specific to this BSP.
 *
 * @param[in]  p_args         Pointer to arguments of the user's choice.
 **********************************************************************************************************************/
void bsp_init (void * p_args)
{
    FSP_PARAMETER_NOT_USED(p_args);

#if DEVICE_OSPI && MBED_CONF_TARGET_OSPI_FLASH_BOOT_MAP
    /* The octal flash of the board holds read-only data: switch it to its
     * octal DTR mode, at the fastest clock the controller samples reliably,
     * and map it into the address space at OSPI_XIP_WINDOW_BASE (ospi_xip.h).
     * An application that wants to modify the flash takes the bus over with
     * the OSPI HAL (ospi_init()). */
    (void) ospi_xip_boot_map(OSPI_FLASH_IO0, OSPI_FLASH_IO1, OSPI_FLASH_IO2, OSPI_FLASH_IO3,
                             OSPI_FLASH_IO4, OSPI_FLASH_IO5, OSPI_FLASH_IO6, OSPI_FLASH_IO7,
                             OSPI_FLASH_SCLK, OSPI_FLASH_CSN, OSPI_FLASH_DQS);
#endif
}

#endif

/** @} (end addtogroup BOARD_RA8M1_EK) */
