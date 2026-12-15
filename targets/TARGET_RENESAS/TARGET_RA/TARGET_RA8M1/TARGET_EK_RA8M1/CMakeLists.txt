# Copyright (c) 2020-2021 ARM Limited. All rights reserved.
# SPDX-License-Identifier: Apache-2.0

add_library(mbed-ek-ra8m1 INTERFACE)
target_include_directories(mbed-ek-ra8m1
    INTERFACE
        .
)
target_sources(mbed-ek-ra8m1
    INTERFACE
        board_init.c
        board_leds.c
        common_data.c
        hal_data.c
        pin_data.c
        hal_warmstart.c
        vector_data.c
        PeripheralPins.c
)
target_link_libraries(mbed-ek-ra8m1 INTERFACE mbed-ra8m1)
