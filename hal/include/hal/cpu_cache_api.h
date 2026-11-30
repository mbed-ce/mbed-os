/*
 * mbed Microcontroller Library
 * Copyright (c) 2026 Jamie Smith
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#if DEVICE_CPU_CACHE

#include "mbed_toolchain.h"

// Target-provided header meeting the below specification
#include "mbed_device_cpu_cache.h"

/**
 * @file
 * \addtogroup hal
 * @{
 */


/**
 * \defgroup hal_cpu_cache CPU Cache Control
 *
 * This header defines the CPU cache API. This allows Mbed programs, and other drivers within Mbed, to
 * learn about and manipulate the CPU cache.
 *
 * This API shall control all levels of caching present on the device. Correctly used cache push and invalidate
 * operations shall allow data to be written back to main memory and allow the current core to see the latest
 * copy of data from main memory.
 *
 * All cache operations shall be "blocking" / "synchronous", meaning that the function call does not return until
 * the given cache operation has been completed.
 * @{
 */

/// Name of the section where non-cached data is stored. Default provided here but may be overridden by target header.
#ifndef MBED_NONCACHED_SECTION_NAME
#define MBED_NONCACHED_SECTION_NAME ".noncached"
#endif

/// Attach to a global variable to put it in the noncached section.
/// Note that this section is always zero-initialized at boot, and any initial value assigned to
/// noncached values is ignored.
#define MBED_NONCACHED MBED_SECTION(MBED_NONCACHED_SECTION_NAME)

#ifndef MBED_ICACHE_PRESENT
/// Whether the current MCU has an instruction cache present on at least some areas of its memory.
#define MBED_ICACHE_PRESENT /* target specific */
#endif

#if MBED_ICACHE_PRESENT
#ifndef MBED_ICACHE_LINE_SIZE
/// Size in bytes of the instruction cache lines (the smallest unit of operations on the instruction cache)
#define MBED_ICACHE_LINE_SIZE /* target specific */
#endif

/**
 * @brief Set whether the instruction cache is enabled.
 *
 * When enabling, all current data in the cache shall be invalidated to prevent stale data from being used.
 *
 * @param enabled Whether the I-Cache should be enabled
 */
static inline void mbed_icache_set_enabled(bool enabled);

/// Get whether the I-Cache is enabled.
static inline bool mbed_icache_is_enabled(void);

/**
 * @brief Invalidate the entire I-Cache, marking the cache entries as out-of-date relative to main memory.
 *
 * This should cause all data in the I-Cache to be reloaded the next time it's needed from main memory.
 *
 * @note The CPU core may choose to load data into the cache again at any time after this function is called.
 *    So, this should be called after any expected updates to the value in main memory have completed.
 *    If the data is changed again in main memory after this call, it's undefined whether you will see the
 *    new or the old version.
 */
static inline void mbed_icache_invalidate_all(void);

/**
 * @brief Invalidate a region of the I-Cache, marking the cache entries as out-of-date relative to main memory.
 *
 * This should cause all data in the I-Cache to be reloaded the next time it's needed from main memory.
 *
 * @note The CPU core may choose to load data into the cache again at any time after this function is called.
 *    So, this should be called after any expected updates to the value in main memory have completed.
 *    If the data is changed again in main memory after this call, it's undefined whether you will see the
 *    new or the old version.
 *
 * @param start_address Memory address of the first byte that should be pushed. Guaranteed to be
 *    a multiple of MBED_ICACHE_LINE_SIZE.
 * @param size Size in bytes of region to push. Guaranteed to be a multiple of MBED_ICACHE_LINE_SIZE.
 */
static inline void mbed_icache_invalidate(void* start_address, size_t size);

#endif

#if MBED_DCACHE_PRESENT
#ifndef MBED_DCACHE_LINE_SIZE
/// Size in bytes of the data cache lines (the smallest unit of operations on the data cache)
#define MBED_DCACHE_LINE_SIZE /* target specific */
#endif

/**
 * @brief Set whether the data cache is enabled.
 *
 * When enabling, all current data in the cache shall be invalidated to prevent stale data from being used.
 *
 * When disabling, all data in the cache shall be pushed back to main memory in order to prevent it from being lost.
 *
 * @param enabled Whether the D-Cache should be enabled
 */
static inline void mbed_dcache_set_enabled(bool enabled);

/// Get whether the D-Cache is enabled.
static inline bool mbed_dcache_is_enabled(void);

/**
 * @brief Push all pending writes from the D-Cache back to main memory.
 *
 * This function may or may not clear existing cache lines in the D-Cache.
 */
static inline void mbed_dcache_push_all(void);

/**
 * @brief Push data from the D-Cache back to main memory for this address range.
 *
 * Cache lines may or may not be cleared from the cache for this address range,
 *
 * @param start_address Memory address of the first byte that should be pushed. Guaranteed to be
 *    a multiple of MBED_DCACHE_LINE_SIZE.
 * @param size Size in bytes of region to push. Guaranteed to be a multiple of MBED_DCACHE_LINE_SIZE.
 */
static inline void mbed_dcache_push(void* start_address, size_t size);

/**
 * @brief Invalidate the entire D-Cache, marking the cache entries as out-of-date relative to main memory.
 *
 * This should cause all data in the D-Cache to be reloaded the next time it's needed from main memory.
 *
 * @note The CPU core may choose to load data into the cache again at any time after this function is called.
 *    So, this should be called after any expected updates to the value in main memory have completed.
 *    If the data is changed again in main memory after this call, it's undefined whether you will see the
 *    new or the old version.
 */
static inline void mbed_dcache_invalidate_all(void);

/**
 * @brief Invalidate a region of the D-Cache, marking the cache entries as out-of-date relative to main memory.
 *
 * This should cause all data in the D-Cache to be reloaded the next time it's needed from main memory.
 *
 * @note The CPU core may choose to load data into the cache again at any time after this function is called.
 *    So, this should be called after any expected updates to the value in main memory have completed.
 *    If the data is changed again in main memory after this call, it's undefined whether you will see the
 *    new or the old version.
 *
 * @param start_address Memory address of the first byte that should be pushed. Guaranteed to be
 *    a multiple of MBED_DCACHE_LINE_SIZE.
 * @param size Size in bytes of region to push. Guaranteed to be a multiple of MBED_DCACHE_LINE_SIZE.
 */
static inline void mbed_dcache_invalidate(void* start_address, size_t size);
#endif
/// @}

#else

// empty define for compatibility
#define MBED_NONCACHED

#endif

/// @}