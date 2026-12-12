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

#include "clock_config.h"

void mbed_flexcomm_enable(MbedFlexcommName flexcomm) {
    switch (flexcomm) {
        case Flexcomm0:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM0);
            RESET_PeripheralReset(kFC0_RST_SHIFT_RSTn);
            break;
        case Flexcomm1:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM1);
            RESET_PeripheralReset(kFC1_RST_SHIFT_RSTn);
            break;
        case Flexcomm2:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM2);
            RESET_PeripheralReset(kFC2_RST_SHIFT_RSTn);
            break;
        case Flexcomm3:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM3);
            RESET_PeripheralReset(kFC3_RST_SHIFT_RSTn);
            break;
        case Flexcomm4:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM4);
            RESET_PeripheralReset(kFC4_RST_SHIFT_RSTn);
            break;
        case Flexcomm5:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM5);
            RESET_PeripheralReset(kFC5_RST_SHIFT_RSTn);
            break;
        case Flexcomm6:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM6);
            RESET_PeripheralReset(kFC6_RST_SHIFT_RSTn);
            break;
        case Flexcomm7:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM7);
            RESET_PeripheralReset(kFC7_RST_SHIFT_RSTn);
            break;
        case Flexcomm8:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM8);
            RESET_PeripheralReset(kFC8_RST_SHIFT_RSTn);
            break;
        case Flexcomm9:
            CLOCK_AttachClk(kFRO_HF_to_FLEXCOMM9);
            RESET_PeripheralReset(kFC9_RST_SHIFT_RSTn);
            break;
    }
}

uint32_t mbed_flexcomm_get_clock(MbedFlexcommName flexcomm) {
    (void)flexcomm;

    const uint32_t fro_freq = SYSCON->FROCTRL & SYSCON_FROCTRL_SEL_MASK ? 96000000 : 48000000;
    const uint32_t fro_div = (SYSCON->FROHFCLKDIV & SYSCON_FROHFCLKDIV_DIV_MASK) + 1;
    return fro_freq / fro_div;
}
