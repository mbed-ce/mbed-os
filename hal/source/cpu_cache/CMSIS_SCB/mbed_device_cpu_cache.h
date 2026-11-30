/*
 * mbed Microcontroller Library
 * Copyright (c) 2026 Jamie Smith
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "device.h"

// Instruction cache

#define MBED_ICACHE_PRESENT __ICACHE_PRESENT

#if MBED_ICACHE_PRESENT
#define MBED_ICACHE_LINE_SIZE __SCB_ICACHE_LINE_SIZE

static inline void mbed_icache_set_enabled(bool enabled) {
    if (enabled) {
        SCB_EnableICache();
    }
    else {
        SCB_DisableICache();
    }
}

static inline bool mbed_icache_is_enabled(void) {
    return SCB->CCR & SCB_CCR_IC_Msk;
}

static inline void mbed_icache_invalidate_all(void) {
    SCB_InvalidateICache();
}

static inline void mbed_icache_invalidate(void* start_address, size_t size) {
    SCB_InvalidateICache_by_Addr(start_address, size);
}
#endif

#define MBED_DCACHE_PRESENT __DCACHE_PRESENT

#if MBED_DCACHE_PRESENT
#define MBED_DCACHE_LINE_SIZE __SCB_DCACHE_LINE_SIZE

static inline void mbed_dcache_set_enabled(bool enabled) {
    if (enabled) {
        SCB_EnableDCache();
    }
    else {
        SCB_DisableDCache();
    }
}

static inline bool mbed_dcache_is_enabled(void) {
    return SCB->CCR & SCB_CCR_DC_Msk;
}

static inline void mbed_dcache_invalidate_all(void) {
    SCB_InvalidateDCache();
}

static inline void mbed_dcache_invalidate(void* start_address, size_t size) {
    SCB_InvalidateDCache_by_Addr(start_address, size);
}
#endif