/*
 * Copyright (c) 2017, ARM Limited, All Rights Reserved
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed under the Apache License, Version 2.0 (the "License"); you may
 * not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#if !defined(MBED_CONF_RTOS_PRESENT)
#error [NOT_SUPPORTED] EMAC test cases require a RTOS to run
#else

#define ETHERNET 1
#define WIFI 2

#include "greentea-client/test_env.h"
#include "unity.h"
#include "utest.h"

#include "emac_tests.h"
#include "emac_util.h"
#include "emac_ctp.h"
#include "OnboardNetworkStack.h"
#include "EmacTestNetworkStack.h"
#include "BufferedSerial.h"
#include "FileHandle.h"

using namespace utest::v1;

// Use a BufferedSerial for this test to reduce issues where debug prints impact the timing of the test
static mbed::BufferedSerial buffered_serial_obj(
    CONSOLE_TX, CONSOLE_RX, MBED_CONF_PLATFORM_STDIO_BAUD_RATE
);

mbed::FileHandle *mbed::mbed_override_console(int fd)
{
    return &buffered_serial_obj;
}

// Test setup
utest::v1::status_t test_setup(const size_t number_of_cases)
{
#ifdef MBED_GREENTEA_TEST_EMAC_TIMEOUT_S
    GREENTEA_SETUP(MBED_GREENTEA_TEST_EMAC_TIMEOUT_S, "default_auto");
#else
    GREENTEA_SETUP(1400, "default_auto");
#endif // #ifdef MBED_GREENTEA_TEST_EMAC_TIMEOUT_S

    return verbose_test_setup_handler(number_of_cases);
}

// Helper to convert template args into regular args
template<int ctp_options>
void test_emac_unicast_with_options()
{
    test_emac_unicast(ctp_options);
}

Case cases[] = {
    Case("EMAC initialize", test_emac_initialize),
    Case("EMAC broadcast", test_emac_broadcast), // note: this test case has the side effect of finding the CTP server MAC address and saving it
    Case("EMAC unicast", test_emac_unicast_with_options<0>),
    Case("EMAC unicast Tx unaligned", test_emac_unicast_with_options<CTP_OPT_NON_ALIGNED>),
    Case("EMAC unicast frame length", test_emac_unicast_frame_len),
    Case("EMAC unicast burst", test_emac_unicast_burst),
    Case("EMAC unicast long", test_emac_unicast_long),
    Case("EMAC memory", test_emac_memory),
    Case("EMAC cycle power", test_emac_cycle_power),
    Case("EMAC unicast again after power cycle", test_emac_unicast_with_options<0>),
    Case("EMAC cycle link state", test_emac_cycle_link_state),
    Case("EMAC unicast again after link cycle", test_emac_unicast_with_options<0>),
#if !((MBED_CONF_NETWORK_EMAC_NO_SUPPORT_FOR_MULTICAST_FILTER == 1) && \
    (MBED_CONF_TARGET_NETWORK_DEFAULT_INTERFACE_TYPE == WIFI))
    Case("EMAC multicast filter", test_emac_multicast_filter),
#endif // !(MBED_CONF_NETWORK_EMAC_NO_SUPPORT_FOR_MULTICAST_FILTER == 1)
};

Specification specification(test_setup, cases);

int main()
{
    return !Harness::run(specification);
}

// Override network stack selection to return the EmacTest network stack
OnboardNetworkStack &OnboardNetworkStack::get_default_instance()
{
    return EmacTestNetworkStack::get_instance();
}

#endif // !defined(MBED_CONF_RTOS_PRESENT)
