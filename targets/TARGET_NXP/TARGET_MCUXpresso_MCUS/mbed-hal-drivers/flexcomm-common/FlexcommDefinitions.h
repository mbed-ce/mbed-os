/* mbed Microcontroller Library
 * Copyright (c) 2026 Jamie Smith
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

#pragma once

#include "fsl_device_registers.h"

#define MBED_FLEXCOMM_COUNT FSL_FEATURE_SOC_FLEXCOMM_COUNT

/// Enumeration of flexcomms on the device
typedef enum {
    Flexcomm0 = 0,
#if MBED_FLEXCOMM_COUNT > 1
    Flexcomm1,
#endif
#if MBED_FLEXCOMM_COUNT > 2
    Flexcomm2,
#endif
#if MBED_FLEXCOMM_COUNT > 3
    Flexcomm3,
#endif
#if MBED_FLEXCOMM_COUNT > 4
    Flexcomm4,
#endif
#if MBED_FLEXCOMM_COUNT > 5
    Flexcomm5,
#endif
#if MBED_FLEXCOMM_COUNT > 6
    Flexcomm6,
#endif
#if MBED_FLEXCOMM_COUNT > 7
    Flexcomm7,
#endif
#if MBED_FLEXCOMM_COUNT > 8
    Flexcomm8,
#endif
#if MBED_FLEXCOMM_COUNT > 9
    Flexcomm9,
#endif
} MbedFlexcommName;

typedef enum {
    FCT_UNALLOCATED,
    FCT_UART,
    FCT_I2C,
    FCT_SPI
} MbedFlexcommType;

/// Get the string name of a FlexcommType
char const * mbed_flexcomm_type_to_string(MbedFlexcommType type);

/// Atomically claim a flexcomm instance as the given type.
/// Produces an assert failure if the flexcomm instance is already claimed.
void mbed_flexcomm_claim(MbedFlexcommName flexcomm, MbedFlexcommType type);

/// Release the flexcomm instance back to unallocated
void mbed_flexcomm_release(MbedFlexcommName flexcomm);

/// Enable a flexcomm instance by enabling its clock and bringing it out of reset
void mbed_flexcomm_enable(MbedFlexcommName flexcomm);

/// Get the source clock for a flexcomm
uint32_t mbed_flexcomm_get_clock(MbedFlexcommName flexcomm);