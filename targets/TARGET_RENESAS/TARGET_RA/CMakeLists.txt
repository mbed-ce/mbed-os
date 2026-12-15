# Copyright (c) 2020-2021 ARM Limited. All rights reserved.
# SPDX-License-Identifier: Apache-2.0

# The OSPI HAL depends on the OSPI peripheral generation of the MCU: ospi_api.c
# drives the legacy xSPI (OSPI) peripheral, ospi_api_b.c the OSPI_B one (shared
# by every target with that controller). Targets override this in their
# subdirectory with the file (path relative to this directory) that matches
# their MCU.
set(MBED_RA_OSPI_HAL_SOURCE ospi_api.c)

add_subdirectory(TARGET_RA4E1 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA4M1 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA6E2 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA8E1 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA8M1 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA6M3 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA4T1 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA6M5 EXCLUDE_FROM_ALL)
add_subdirectory(TARGET_RA8P1 EXCLUDE_FROM_ALL)

add_library(mbed-renesas-ra INTERFACE)

target_include_directories(mbed-renesas-ra
    INTERFACE
        .
        ./ra/fsp/inc
        ./ra/fsp/inc/api
        ./ra/fsp/inc/instances
        ./ra/fsp/src/bsp/cmsis/Device/RENESAS/Include
        ./ra/fsp/src/bsp/mcu/all
)

target_sources(mbed-renesas-ra
    INTERFACE
		./ra/fsp/src/bsp/cmsis/Device/RENESAS/Source/startup.c
		./ra/fsp/src/bsp/cmsis/Device/RENESAS/Source/system.c
        ./ra/fsp/src/bsp/mcu/all/bsp_clocks.c
        ./ra/fsp/src/bsp/mcu/all/bsp_common.c
        ./ra/fsp/src/bsp/mcu/all/bsp_delay.c
        ./ra/fsp/src/bsp/mcu/all/bsp_group_irq.c
        ./ra/fsp/src/bsp/mcu/all/bsp_guard.c
        ./ra/fsp/src/bsp/mcu/all/bsp_io.c
        ./ra/fsp/src/bsp/mcu/all/bsp_ipc.c
        ./ra/fsp/src/bsp/mcu/all/bsp_irq.c
        ./ra/fsp/src/bsp/mcu/all/bsp_macl.c
        ./ra/fsp/src/bsp/mcu/all/bsp_ospi_b.c
        ./ra/fsp/src/bsp/mcu/all/bsp_register_protection.c
        ./ra/fsp/src/bsp/mcu/all/bsp_sdram.c
        ./ra/fsp/src/bsp/mcu/all/bsp_security.c
		gpio_api.c
		gpio_irq_api.c
		port_api.c
		us_ticker.c
        analog_api.c
        analogout_api.c
        trng_api.c
        watchdog_api.c
        pwmout_api.c
        crc_api.c
        flash_api.c
        rtc_api.c
        serial_api.c
        spi_api.c
        i2c_api.c
        can_api.c
        qspi_api.c
        ${MBED_RA_OSPI_HAL_SOURCE}
        reset_reason.c
        pinmap.c
        mbed_overrides.cpp
)

target_link_libraries(mbed-renesas-ra INTERFACE mbed-cmsis-cortex-m)
