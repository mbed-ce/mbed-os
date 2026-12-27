/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MBED_THREADING_ALT_H
#define MBED_THREADING_ALT_H

// Keep the C++ RTOS type out of Mbed TLS's public C headers.
typedef struct mbedtls_threading_mutex_t {
    void *mutex;
} mbedtls_threading_mutex_t;

#endif
