# Copyright (c) 2020 ARM Limited. All rights reserved.
# SPDX-License-Identifier: Apache-2.0

if("NXP_ENET_EMAC" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(eth-mac-via-ENET)
    # add_subdirectory(TARGET_IMX_KINETIS)
elseif("LPCTarget" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_LPCTarget)
elseif("MCU_LPC546XX" IN_LIST MBED_TARGET_LABELS)
    add_subdirectory(TARGET_MCU_LPC546XX)
endif()

