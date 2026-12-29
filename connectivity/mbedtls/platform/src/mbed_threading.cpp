/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "mbedtls/threading.h"

#if defined(MBEDTLS_THREADING_ALT)
#include "rtos/Mutex.h"
#include <new>

namespace {

void mutex_init(mbedtls_threading_mutex_t *m)
{
    // Mbed TLS 3.x reports allocation failure on the first lock, not here.
    m->mutex = new (std::nothrow) rtos::Mutex;
}

void mutex_free(mbedtls_threading_mutex_t *m)
{
    delete static_cast<rtos::Mutex *>(m->mutex);
    m->mutex = nullptr;
}

int mutex_lock(mbedtls_threading_mutex_t *m)
{
    if (!m->mutex) {
        return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
    }
    static_cast<rtos::Mutex *>(m->mutex)->lock();
    return 0;
}

int mutex_unlock(mbedtls_threading_mutex_t *m)
{
    if (!m->mutex) {
        return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
    }
    static_cast<rtos::Mutex *>(m->mutex)->unlock();
    return 0;
}

} // namespace

// Mbed runs constructors on the main thread after RTOS startup. Register
// before ordinary application constructors, which may already use TLS.
extern "C" __attribute__((constructor(101))) void mbed_tls_threading_init()
{
    mbedtls_threading_set_alt(mutex_init, mutex_free, mutex_lock, mutex_unlock);
}
#endif
