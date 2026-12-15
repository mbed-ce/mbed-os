# Copyright (c) 2020-2021 ARM Limited. All rights reserved.
# SPDX-License-Identifier: Apache-2.0

if("RZ_A1XX" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_RZ_A1XX)
elseif("RZ_A2XX" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_RZ_A2XX)
elseif("RA6M3" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_RA6M3)
elseif("RA6M5" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_RA6M5)
elseif("RA8M1" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_RA8M1)
elseif("RA8P1" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_RA8P1)
endif()
