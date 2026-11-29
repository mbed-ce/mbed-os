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

#include "FlexcommDefinitions.h"

#include <stdio.h>

#include "mbed_atomic.h"
#include "mbed_error.h"

// Tracks flexcomm allocations
uint8_t flexcommAllocations[MBED_FLEXCOMM_COUNT];

char const * mbed_flexcomm_type_to_string(MbedFlexcommType const type) {
    switch (type) {
        case FCT_I2C:
            return "I2C";
        case FCT_SPI:
            return "SPI";
        case FCT_UART:
            return "UART";
        default:
            return "UNALLOCATED";
    }
}

void mbed_flexcomm_claim(MbedFlexcommName const flexcomm, MbedFlexcommType const type) {

    // Try and claim the type
    uint8_t expectedCurrValueAndActualValue = FCT_UNALLOCATED;
    const bool success = core_util_atomic_cas_u8(flexcommAllocations + flexcomm, &expectedCurrValueAndActualValue, type);

    if (!success) {
        if (expectedCurrValueAndActualValue == type) {
            // Already claimed as the desired type? This is OK, this must not error to support use cases
            // like re-initializing an existing SPI peripheral without explicitly freeing it, which _is_ allowed.
            return;
        }

        char errMsg[128];
        snprintf(errMsg, sizeof(errMsg), "Failed to claim Flexcomm%d as %s, it is already allocated as %s!",
            flexcomm, mbed_flexcomm_type_to_string(type), mbed_flexcomm_type_to_string(expectedCurrValueAndActualValue));
        MBED_ERROR(MBED_MAKE_ERROR(MBED_MODULE_DRIVER_SERIAL, MBED_ERROR_CODE_ALREADY_IN_USE), errMsg);
    }
}

void mbed_flexcomm_release(MbedFlexcommName const flexcomm) {
    flexcommAllocations[flexcomm] = FCT_UNALLOCATED;
}