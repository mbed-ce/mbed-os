# Copyright (c) 2020 ARM Limited. All rights reserved.
# SPDX-License-Identifier: Apache-2.0

list(
    APPEND 
        TEST_SOURCE_LIST
            main.cpp
            synchronous_dns_multiple.cpp
            synchronous_dns_multi_ip.cpp
            synchronous_dns_invalid.cpp
            synchronous_dns.cpp
            synchronous_dns_cache.cpp
            asynchronous_dns_timeouts.cpp
            asynchronous_dns_simultaneous_repeat.cpp
            asynchronous_dns_simultaneous.cpp
            asynchronous_dns_simultaneous_cache.cpp
            asynchronous_dns_non_async_and_async.cpp
            asynchronous_dns_multi_ip.cpp
            asynchronous_dns_invalid_host.cpp
            asynchronous_dns_external_event_queue.cpp
            asynchronous_dns.cpp
            asynchronous_dns_cancel.cpp
            asynchronous_dns_cache.cpp
)

if(APPLICATION_PROFILE_CONFIG_BAREMETAL)
    set(TEST_SKIPPED "This test requires an RTOS!")
endif()

set(TEST_SKIPPED_LWIP ${TEST_SKIPPED})
set(TEST_SKIPPED_NANOSTACK ${TEST_SKIPPED})

if("MBED_CONF_TARGET_NETWORK_DEFAULT_INTERFACE_TYPE=MESH" IN_LIST MBED_CONFIG_DEFINITIONS)
    set(TEST_SKIPPED_LWIP "LwIP does not support mesh networking.")
endif()

if(NOT NETWORK_SUPPORTS_IPV6)
    set(TEST_SKIPPED_NANOSTACK "This test requires an IPv6 internet connection!")
endif()

mbed_greentea_add_test(
    TEST_NAME
        mbed-connectivity-netsocket-nanostack-dns
    TEST_SOURCES
        ${TEST_SOURCE_LIST}
    TEST_REQUIRED_LIBS
        ${MBED_NETSOCKET_TEST_COMMON_LIBS_NANOSTACK}
    TEST_SKIPPED
        ${TEST_SKIPPED_NANOSTACK}
)

mbed_greentea_add_test(
    TEST_NAME
        mbed-connectivity-netsocket-lwipstack-dns
    TEST_SOURCES
        ${TEST_SOURCE_LIST}
    TEST_REQUIRED_LIBS
        ${MBED_NETSOCKET_TEST_COMMON_LIBS_LWIPSTACK}
    TEST_SKIPPED
        ${TEST_SKIPPED_LWIP}
)
