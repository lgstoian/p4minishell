/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include "esp_heap_caps.h"

/**
 * @file p4heap.h
 * @module p4heap
 * @layer leaf
 * @domain core
 * @provides PSRAM-first heap allocator + memory observability
 * @status stable
 * @test tools/host_mem_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Central RAM/PSRAM allocation policy for P4MiniShell.
 *
 * One policy, enforced everywhere (see bugs.md F23):
 *
 * - Bulk data (files, documents, buffers, stacks) goes to PSRAM first
 *   (`MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`). Large allocations must NEVER
 *   silently spill into the internal DMA-capable heap: on the M5Stack Tab5
 *   that pool is small and fragments over a busy session, and once it is
 *   gone hardware consumers (esp-aes GDMA descriptors, SDMMC bounce) fail
 *   even though `mem.internal` still reports free bytes (non-DMA internal
 *   RAM is included in that figure and is not usable for DMA).
 * - DMA consumers (AES chunks, SDMMC scratch, SD bounce buffers) request
 *   `MALLOC_CAP_DMA | MALLOC_CAP_8BIT` explicitly and handle NULL — they
 *   must never be handed a PSRAM pointer (PSRAM is not DMA-capable here:
 *   this P4 build has `dma_spi=0`, so a PSRAM buffer forces an internal
 *   bounce buffer plus a descriptor array and makes pressure worse).
 * - Small control blocks that historically used plain `malloc()` keep doing
 *   so through `p4heap_alloc_any()`; with
 *   `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0` plain malloc is PSRAM-first
 *   anyway, with the 32 KB `RESERVE_INTERNAL` pool kept for DMA/internal
 *   needs.
 *
 * Every allocation made through this header is counted: `p4heap_report()`
 * exposes per-pool free/largest/high-water, alloc/free counts, an
 * outstanding-bytes estimate and the tag-table state. `p4heap_alloc_tagged()`
 * additionally feeds a per-subsystem peak table (the tags in use today are
 * `editor`, `gfx` and `himem`) without copying the tag string. `p4heap_free()`
 * recognises a tagged block and updates the matching subsystem peak
 * automatically.
 *
 * All `p4heap_free()` calls route to `heap_caps_free()` (NULL-safe).
 */

#ifdef __cplusplus
extern "C" {
#endif

/** Bulk allocation from PSRAM. Returns NULL on failure (never spills to
 *  internal RAM, so a large request cannot starve the DMA pool). */
void *p4heap_alloc_psram(size_t size);

/** Zeroed bulk allocation from PSRAM. NULL on failure, no internal spill. */
void *p4heap_calloc_psram(size_t n, size_t size);

/** General small allocation: PSRAM first, plain-malloc fallback (which is
 *  itself PSRAM-first under the project malloc policy). For control blocks
 *  and short strings, not for bulk or DMA. */
void *p4heap_alloc_any(size_t size);

/** Zeroed general small allocation (see `p4heap_alloc_any()`). */
void *p4heap_calloc_any(size_t n, size_t size);

/** DMA-capable allocation (`MALLOC_CAP_DMA | MALLOC_CAP_8BIT`). Returns NULL
 *  on failure — callers must fall back (software path, PSRAM staging, or a
 *  clear error), never silently use PSRAM for DMA. */
void *p4heap_alloc_dma(size_t size);

/** Zeroed DMA-capable allocation. NULL on failure. */
void *p4heap_calloc_dma(size_t n, size_t size);

/** DMA-capable allocation with @p align byte alignment (power of two).
 *  Crypto/DMA fast paths want cache-line alignment so the peripheral needs
 *  no internal alignment bounce buffer (each bounce buffer is another
 *  internal allocation that can fail on a fragmented Tab5 heap). */
void *p4heap_alloc_dma_aligned(size_t align, size_t size);

/** Grow/shrink a PSRAM block (NULL on failure, old block untouched). */
void *p4heap_realloc_psram(void *ptr, size_t size);

/** Grow/shrink a general block (NULL on failure, old block untouched). */
void *p4heap_realloc_any(void *ptr, size_t size);

/** Duplicate a string into PSRAM. NULL on failure (or if @p s is NULL). */
char *p4heap_strdup_psram(const char *s);

/** Free any `p4heap_*` (or `heap_caps_*`/`malloc()`) block. NULL-safe.
 *  A block returned by a `p4heap_*_tagged()` helper carries a small header;
 *  the header's tag is used to keep the subsystem peak accurate. */
void p4heap_free(void *ptr);

/** Free DMA pool bytes currently available. */
size_t p4heap_dma_free(void);

/** Largest single DMA-capable block available. This is the F23 health
 *  metric: hardware descriptor arrays need one contiguous DMA block. */
size_t p4heap_dma_largest(void);

/** True when the DMA pool can currently satisfy a @p need-byte contiguous
 *  request (largest free DMA block >= @p need). */
bool p4heap_dma_ready(size_t need);

/** Largest single internal-RAM block available (includes non-DMA RAM;
 *  compare with `p4heap_dma_largest()` for the DMA-usable figure). */
size_t p4heap_internal_largest(void);

/** Free internal-RAM bytes currently available (`MALLOC_CAP_INTERNAL`). */
size_t p4heap_internal_free(void);

/** Total internal-RAM heap bytes (`MALLOC_CAP_INTERNAL`). */
size_t p4heap_internal_total(void);

/** Lowest internal-RAM free figure since boot (`MALLOC_CAP_INTERNAL`). */
size_t p4heap_internal_min_free(void);

/** Free PSRAM bytes currently available. */
size_t p4heap_psram_free(void);

/** Largest single PSRAM block available. */
size_t p4heap_psram_largest(void);

/** Total PSRAM heap bytes. */
size_t p4heap_psram_total(void);

/** True when the pool selected by @p caps can currently satisfy a
 *  @p need-byte contiguous request. `p4heap_dma_ready()` is the DMA
 *  specialisation; this is the generic pre-flight probe. */
bool p4heap_ready(uint32_t caps, size_t need);

/** Snapshot of the allocator's per-pool state and allocation counters.
 *  `leaked_estimate` is the outstanding requested-byte total tracked by
 *  `p4heap_alloc_*`/`p4heap_free` (an estimate: blocks freed through raw
 *  `heap_caps_free()` are invisible to it). */
typedef struct {
    size_t psram_free;
    size_t psram_total;
    size_t psram_largest;
    size_t psram_high_water;
    size_t internal_free;
    size_t internal_total;
    size_t internal_largest;
    size_t internal_min_free;
    size_t internal_high_water;
    size_t dma_free;
    size_t dma_largest;
    size_t dma_high_water;
    uint32_t alloc_count;
    uint32_t free_count;
    uint32_t alloc_failures;
    size_t live_bytes;
    size_t leaked_estimate;
    /** Distinct subsystem tags currently held in the tag table. */
    uint32_t tag_count;
    /** Distinct tags dropped because the table reached
     *  `P4HEAP_TAG_HARD_MAX` (or its growth allocation failed). */
    uint32_t tag_overflow;
} p4heap_report_t;

/** Fill @p out with the live allocator report (NULL-safe: zeroes @p out). */
void p4heap_report(p4heap_report_t *out);

/** Reset the per-pool and per-tag high-water peaks to zero. Live bytes and
 *  the alloc/free counters are current state, not peaks, and are kept. */
void p4heap_high_water_reset(void);

/** Starting capacity of the per-subsystem tag table. The table grows by
 *  doubling up to `P4HEAP_TAG_HARD_MAX`; the first `P4HEAP_TAG_MAX` distinct
 *  tags always fit. */
#define P4HEAP_TAG_MAX 8

/** Hard ceiling for the per-subsystem tag table. Once the table holds this
 *  many distinct tags, a further distinct tag increments
 *  `p4heap_report_t::tag_overflow`; the table then keeps the busiest tags by
 *  live bytes (the smallest-live entry is evicted when the newcomer would
 *  carry more). */
#define P4HEAP_TAG_HARD_MAX 16

/** One subsystem's peak allocation state. `tag` points at the caller's
 *  string literal (never copied, never freed). */
typedef struct {
    const char *tag;
    size_t live_bytes;
    size_t high_water;
} p4heap_tag_stat_t;

/** Read the per-subsystem peak table. @p count receives the number of used
 *  slots (0..`P4HEAP_TAG_HARD_MAX`). The returned pointer is valid until the
 *  next `p4heap_*_tagged()` call or `p4heap_tag_reset()` and must not be freed;
 *  it is NULL when no tag has been registered yet. */
const p4heap_tag_stat_t *p4heap_tag_stats(size_t *count);

/** Forget every per-subsystem tag entry and clear the overflow counter.
 *  Intended for diagnostics and tests. Do not call it while tagged blocks are
 *  live: their per-tag live-byte accounting is forgotten (the global
 *  `live_bytes` accounting is unaffected). */
void p4heap_tag_reset(void);

/** Allocate @p size bytes from the pool selected by @p caps
 *  (`MALLOC_CAP_SPIRAM` / `MALLOC_CAP_INTERNAL` / `MALLOC_CAP_DMA`, always
 *  OR-ed with `MALLOC_CAP_8BIT`) and account it to @p tag. @p tag may be
 *  NULL (untagged) or a string literal; it is stored by pointer, never
 *  copied. Free with `p4heap_free()`. */
void *p4heap_alloc_tagged(uint32_t caps, const char *tag, size_t size);

/** Zeroed tagged allocation (see `p4heap_alloc_tagged()`). */
void *p4heap_calloc_tagged(uint32_t caps, const char *tag, size_t n, size_t size);

/** Resize a tagged block, preserving the tag. NULL on failure (the old
 *  block is left untouched). */
void *p4heap_realloc_tagged(uint32_t caps, const char *tag, void *ptr, size_t size);

/** One configured PSRAM ceiling summed by `p4heap_boot_budget_check()`. */
typedef struct {
    const char *name;
    size_t bytes;
} p4heap_ceiling_t;

/** Result of the boot budget check. */
typedef struct {
    size_t configured_bytes;
    size_t psram_total;
    size_t psram_free;
    size_t headroom;
    bool over_budget;
} p4heap_boot_budget_t;

/** Sum the default configured PSRAM ceilings and compare them with the live
 *  PSRAM pool. Returns true when the configured total fits. Proposed call
 *  site: `app_main()` before the first bulk allocation. */
bool p4heap_boot_budget_check(p4heap_boot_budget_t *out);

#ifdef __cplusplus
}
#endif
