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

#include "MbedCRC.h"

extern "C" void mbed_mac_address(char *mac) {
#if TARGET_EVK

#if TARGET_MIMXRT1060
#define MAC_ADDR2_REG_NAME MAC2
#else
#define MAC_ADDR2_REG_NAME GP3
#endif

    /* Check if a valid MAC address is programmed to the fuse bank */
    if ((OCOTP->MAC0 != 0) &&
        (OCOTP->MAC1 != 0) &&
        (OCOTP->MAC_ADDR2_REG_NAME != 0)) {
        uint16_t MAC[3];  // 3 16 bits words for the MAC

        // Read the MAC address from the OCOTP MAC registers
        MAC[0] = (uint16_t)OCOTP->MAC0;  // most significant half-word
        MAC[1] = (uint16_t)OCOTP->MAC1;
        MAC[2] = (uint16_t)OCOTP->MAC_ADDR2_REG_NAME;  // least significant half word

        // The network stack expects an array of 6 bytes
        // so we copy, and shift and copy from the half-word array to the byte array
        mac[0] = MAC[0] >> 8;
        mac[1] = MAC[0];
        mac[2] = MAC[1] >> 8;
        mac[3] = MAC[1];
        mac[4] = MAC[2] >> 8;
        mac[5] = MAC[2];

        return;
        }
#endif

#if TARGET_TEENSY_4X
    if(OCOTP->MAC0 != 0 || OCOTP->MAC1 != 0)
    {
        mac[0] = OCOTP->MAC1 >> 8;
        mac[1] = OCOTP->MAC1 >> 0;
        mac[2] = OCOTP->MAC0 >> 24;
        mac[3] = OCOTP->MAC0 >> 16;
        mac[4] = OCOTP->MAC0 >> 8;
        mac[5] = OCOTP->MAC0 >> 0;

        return 1;
    }
#endif

    // Fallback: Generate a random MAC address using the chip's 4 word unique ID.
    // This is not suitable for production use, but will ensure there are
    // no MAC conflicts.

    // The unique ID is 64 bits, but we need a unique ID no more
    // than 48 bits long. So, use a CRC.
    mbed::MbedCRC<POLY_32BIT_ANSI, 32, mbed::CrcMode::BITWISE> crcCalc;
    uint32_t crc;
    crcCalc.compute_partial_start(&crc);
    crcCalc.compute_partial(const_cast<uint32_t *>(&OCOTP->CFG0), sizeof(uint32_t), &crc);
    crcCalc.compute_partial(const_cast<uint32_t *>(&OCOTP->CFG1), sizeof(uint32_t), &crc);
    crcCalc.compute_partial_stop(&crc);

    // Build the MAC address
    mac[0] = 2; // Locally administered, unicast
    mac[1] = 0;
    mac[2] = crc >> 24;
    mac[3] = (crc >> 16) & 0xFF;
    mac[4] = (crc >> 8) & 0xFF;
    mac[5] = crc & 0xFF;
}