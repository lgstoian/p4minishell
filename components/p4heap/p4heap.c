/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file p4heap.c
 * @brief Central RAM/PSRAM allocation policy (see `p4heap.h`).
 */

#include "p4heap.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "p4minishell_config.h"

/* Header placed before a tagged allocation. The tag is a caller-owned string
 * literal: it is stored by pointer and never copied, so tagging costs 16
 * bytes per block and no malloc. */
#define P4HEAP_TAG_MAGIC UINT64_C(0x5034484541505447) /* "P4HEAPT" */

typedef struct {
    uint64_t magic;
    const char *tag;
    size_t size;
} p4heap_tag_block_t;

/* Per-pool high-water peaks and allocation counters. These are the
 * observability state; they live in internal RAM because they are tiny and
 * read on the diagnostic path. */
static size_t s_psram_high_water;
static size_t s_internal_high_water;
static size_t s_dma_high_water;
static uint32_t s_alloc_count;
static uint32_t s_free_count;
static uint32_t s_alloc_failures;
static size_t s_live_bytes;

/* Per-subsystem peak table. Tags are pointers to string literals. The table
 * starts at P4HEAP_TAG_MAX entries and grows by doubling up to
 * P4HEAP_TAG_HARD_MAX; past the ceiling a new distinct tag increments
 * s_tag_overflow and the busiest tags by live bytes are kept. */
static p4heap_tag_stat_t *s_tags;
static size_t s_tag_count;
static size_t s_tag_cap;
static uint32_t s_tag_overflow;

/* Tagged-block pointer registry. A tagged block carries its bookkeeping in a
 * header BEFORE the user pointer, so ``ptr - sizeof(header)`` is only readable
 * for a block we allocated through p4heap_alloc_*_tagged. An untagged
 * heap_caps_malloc block guarantees only its own (smaller) chunk header, and
 * for an mmapped block that read can land on an unmapped page. Keep an explicit
 * set of tagged user pointers instead of sniffing a magic value.
 *
 * The set is open addressing with linear probing, so lookup, insert and remove
 * are O(1). It used to be a flat array: every p4heap_free() scanned it, so
 * freeing a 65k-line editor document (one tagged buffer per line) was O(n^2) -
 * measured at 68 s on the board, which starved IDLE0 long enough to trip the
 * task watchdog (bugs.md V10). Tombstones are compacted by the next rehash.
 * The table lives in PSRAM: the editor alone can hold hundreds of tagged line
 * buffers, so a fixed table would overflow and silently mis-tag a block. */
#define P4HEAP_TAG_TOMBSTONE ((void *)1)
#define P4HEAP_TAG_SET_MIN 256

static void **s_tagged_set;
static size_t s_tagged_cap;      /* power of two */
static size_t s_tagged_count;    /* live entries */
static size_t s_tagged_used;     /* live entries + tombstones */

/** Bytes currently used in the pool selected by @p caps. */
static size_t p4heap_pool_used(uint32_t caps)
{
    size_t total = heap_caps_get_total_size(caps);
    size_t free = heap_caps_get_free_size(caps);

    return (total > free) ? (total - free) : 0;
}

/** Raise the high-water peak for the pool(s) an allocation drew from. */
static void p4heap_sample_high_water(uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        size_t used = p4heap_pool_used(MALLOC_CAP_SPIRAM);
        if (used > s_psram_high_water) {
            s_psram_high_water = used;
        }
    }
    if (caps & (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)) {
        size_t used_internal = p4heap_pool_used(MALLOC_CAP_INTERNAL);
        if (used_internal > s_internal_high_water) {
            s_internal_high_water = used_internal;
        }
        if (caps & MALLOC_CAP_DMA) {
            size_t used_dma = p4heap_pool_used(MALLOC_CAP_DMA);
            if (used_dma > s_dma_high_water) {
                s_dma_high_water = used_dma;
            }
        }
    }
}

/** Count a successful allocation and raise its pool peak. */
static void p4heap_note_alloc(uint32_t caps, size_t size)
{
    s_alloc_count++;
    s_live_bytes += size;
    p4heap_sample_high_water(caps);
}

/** Grow the tag table toward @p need slots. Capacity doubles from
 *  P4HEAP_TAG_MAX and never exceeds P4HEAP_TAG_HARD_MAX. */
static bool p4heap_tag_table_grow(size_t need)
{
    p4heap_tag_stat_t *grown;
    size_t cap;

    if (need <= s_tag_cap) {
        return true;
    }
    cap = s_tag_cap ? s_tag_cap * 2 : P4HEAP_TAG_MAX;
    if (cap < need) {
        cap = need;
    }
    if (cap > P4HEAP_TAG_HARD_MAX) {
        return false;
    }
    grown = p4heap_alloc_psram(cap * sizeof(*grown));
    if (grown == NULL) {
        return false;
    }
    if (s_tags != NULL) {
        memcpy(grown, s_tags, s_tag_count * sizeof(*grown));
        p4heap_free(s_tags);
    }
    s_tags = grown;
    s_tag_cap = cap;
    return true;
}

/** Move @p delta bytes into/out of a subsystem's live/peak accounting. */
static void p4heap_tag_note(const char *tag, ptrdiff_t delta)
{
    size_t i;

    if (tag == NULL) {
        return;
    }
    for (i = 0; i < s_tag_count; i++) {
        if (s_tags[i].tag == tag) {
            break;
        }
    }
    if (i < s_tag_count) {
        /* Existing tag: apply the delta below. */
    } else if (delta < 0) {
        /* A free for a tag this table never tracked: nothing to reverse. */
        return;
    } else if (s_tag_count < s_tag_cap || p4heap_tag_table_grow(s_tag_count + 1)) {
        i = s_tag_count++;
        s_tags[i].tag = tag;
        s_tags[i].live_bytes = 0;
        s_tags[i].high_water = 0;
    } else {
        /* At the hard ceiling (or the growth allocation failed): keep the
         * busiest tags by live bytes. Evict the smallest-live entry only when
         * the newcomer would carry more bytes than it. */
        size_t smallest = 0;
        size_t incoming = (size_t)delta;

        for (i = 1; i < s_tag_count; i++) {
            if (s_tags[i].live_bytes < s_tags[smallest].live_bytes) {
                smallest = i;
            }
        }
        s_tag_overflow++;
        if (s_tag_count == 0 || incoming <= s_tags[smallest].live_bytes) {
            return;
        }
        i = smallest;
        s_tags[i].tag = tag;
        s_tags[i].live_bytes = 0;
        s_tags[i].high_water = 0;
    }
    if (delta >= 0) {
        s_tags[i].live_bytes += (size_t)delta;
        if (s_tags[i].live_bytes > s_tags[i].high_water) {
            s_tags[i].high_water = s_tags[i].live_bytes;
        }
    } else {
        size_t decrease = (size_t)(-delta);
        if (s_tags[i].live_bytes >= decrease) {
            s_tags[i].live_bytes -= decrease;
        } else {
            s_tags[i].live_bytes = 0;
        }
    }
}

static size_t p4heap_tag_hash(const void *ptr, size_t cap)
{
    uintptr_t x = (uintptr_t)ptr;

    x ^= x >> 16;
    x *= UINT32_C(0x7feb352d);
    x ^= x >> 15;
    return (size_t)(x & (uintptr_t)(cap - 1));
}

/** Rebuild the set at @p cap slots, dropping tombstones. */
static bool p4heap_tag_set_rehash(size_t cap)
{
    void **fresh;
    size_t i;

    fresh = p4heap_alloc_psram(cap * sizeof(*fresh));
    if (fresh == NULL) {
        return false;
    }
    memset(fresh, 0, cap * sizeof(*fresh));
    for (i = 0; i < s_tagged_cap; i++) {
        void *p = s_tagged_set[i];
        size_t j;

        if (p == NULL || p == P4HEAP_TAG_TOMBSTONE) {
            continue;
        }
        j = p4heap_tag_hash(p, cap);
        while (fresh[j] != NULL) {
            j = (j + 1) & (cap - 1);
        }
        fresh[j] = p;
    }
    p4heap_free(s_tagged_set);
    s_tagged_set = fresh;
    s_tagged_cap = cap;
    s_tagged_used = s_tagged_count;
    return true;
}

/** Keep the probe chains short: rehash at a 70 % load, compacting tombstones.
 *  The load counts tombstones, so a stable alloc/free churn cannot fill the set
 *  with deleted slots and degrade every lookup. */
static bool p4heap_tag_set_reserve(void)
{
    size_t cap = s_tagged_cap;

    if (cap == 0) {
        return p4heap_tag_set_rehash(P4HEAP_TAG_SET_MIN);
    }
    if ((s_tagged_used + 1) * 10 >= cap * 7) {
        do {
            cap *= 2;
        } while ((s_tagged_used + 1) * 10 >= cap * 7);
        return p4heap_tag_set_rehash(cap);
    }
    return true;
}

static bool p4heap_tag_register(void *user_ptr)
{
    size_t i;

    if (user_ptr == NULL) {
        return true;
    }
    if (!p4heap_tag_set_reserve()) {
        s_tag_overflow++;
        return false;
    }
    i = p4heap_tag_hash(user_ptr, s_tagged_cap);
    while (s_tagged_set[i] != NULL && s_tagged_set[i] != P4HEAP_TAG_TOMBSTONE) {
        if (s_tagged_set[i] == user_ptr) {
            return true;    /* already registered */
        }
        i = (i + 1) & (s_tagged_cap - 1);
    }
    if (s_tagged_set[i] == NULL) {
        s_tagged_used++;
    }
    s_tagged_set[i] = user_ptr;
    s_tagged_count++;
    return true;
}

static int p4heap_tag_index(void *user_ptr)
{
    size_t i;

    if (user_ptr == NULL || s_tagged_cap == 0) {
        return -1;
    }
    i = p4heap_tag_hash(user_ptr, s_tagged_cap);
    for (;;) {
        void *p = s_tagged_set[i];

        if (p == NULL) {
            return -1;
        }
        if (p == user_ptr) {
            return (int)i;
        }
        i = (i + 1) & (s_tagged_cap - 1);
    }
}

static void p4heap_tag_unregister(void *user_ptr)
{
    int i = p4heap_tag_index(user_ptr);

    if (i < 0) {
        return;
    }
    s_tagged_set[i] = P4HEAP_TAG_TOMBSTONE;
    s_tagged_count--;
    /* Give PSRAM back when the set is mostly empty (never below the minimum). */
    if (s_tagged_cap > P4HEAP_TAG_SET_MIN && s_tagged_count * 4 < s_tagged_cap) {
        (void)p4heap_tag_set_rehash(s_tagged_cap / 2);
    }
}

/** The tagged header for @p user_ptr, or NULL when it is not a tagged block.
 *  The header is read only after the registry confirms the block is ours. */
static p4heap_tag_block_t *p4heap_tag_header(void *user_ptr)
{
    if (p4heap_tag_index(user_ptr) < 0) {
        return NULL;
    }
    return (p4heap_tag_block_t *)user_ptr - 1;
}

void *p4heap_alloc_psram(size_t size)
{
    void *p;

    if (size == 0) {
        size = 1;
    }
    p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    p4heap_note_alloc(MALLOC_CAP_SPIRAM, size);
    return p;
}

void *p4heap_calloc_psram(size_t n, size_t size)
{
    void *p;

    if (n == 0 || size == 0) {
        n = (n == 0) ? 1 : n;
        size = (size == 0) ? 1 : size;
    }
    if (n > SIZE_MAX / size) {
        s_alloc_failures++;
        return NULL;
    }
    p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    p4heap_note_alloc(MALLOC_CAP_SPIRAM, n * size);
    return p;
}

void *p4heap_alloc_any(size_t size)
{
    void *p;

    if (size == 0) {
        size = 1;
    }
    p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p != NULL) {
        p4heap_note_alloc(MALLOC_CAP_SPIRAM, size);
        return p;
    }
    /* Plain malloc is PSRAM-first under
     * CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0; this only helps when the
     * SPIRAM-explicit request raced another task. */
    p = malloc(size);
    if (p != NULL) {
        p4heap_note_alloc(MALLOC_CAP_INTERNAL, size);
    } else {
        s_alloc_failures++;
    }
    return p;
}

void *p4heap_calloc_any(size_t n, size_t size)
{
    void *p;

    if (n == 0 || size == 0) {
        n = (n == 0) ? 1 : n;
        size = (size == 0) ? 1 : size;
    }
    if (n > SIZE_MAX / size) {
        s_alloc_failures++;
        return NULL;
    }
    p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p != NULL) {
        p4heap_note_alloc(MALLOC_CAP_SPIRAM, n * size);
        return p;
    }
    p = calloc(n, size);
    if (p != NULL) {
        p4heap_note_alloc(MALLOC_CAP_INTERNAL, n * size);
    } else {
        s_alloc_failures++;
    }
    return p;
}

void *p4heap_alloc_dma(size_t size)
{
    void *p;

    if (size == 0) {
        size = 1;
    }
    p = heap_caps_malloc(size, MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (p == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    p4heap_note_alloc(MALLOC_CAP_DMA, size);
    return p;
}

void *p4heap_calloc_dma(size_t n, size_t size)
{
    void *p;

    if (n == 0 || size == 0) {
        n = (n == 0) ? 1 : n;
        size = (size == 0) ? 1 : size;
    }
    if (n > SIZE_MAX / size) {
        s_alloc_failures++;
        return NULL;
    }
    p = heap_caps_calloc(n, size, MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (p == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    p4heap_note_alloc(MALLOC_CAP_DMA, n * size);
    return p;
}

void *p4heap_alloc_dma_aligned(size_t align, size_t size)
{
    void *p;

    if (size == 0) {
        size = 1;
    }
    if (align < sizeof(void *)) {
        align = sizeof(void *);
    }
    p = heap_caps_aligned_alloc(align, size, MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (p == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    p4heap_note_alloc(MALLOC_CAP_DMA, size);
    return p;
}

void *p4heap_realloc_psram(void *ptr, size_t size)
{
    p4heap_tag_block_t *header;
    size_t old = 0;
    void *out;

    if (size == 0) {
        size = 1;
    }
    if (ptr != NULL) {
        header = p4heap_tag_header(ptr);
        if (header != NULL) {
            /* Tagged blocks must keep their subsystem accounting. */
            return p4heap_realloc_tagged(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                         header->tag, ptr, size);
        }
        old = heap_caps_get_allocated_size(ptr);
    }
    out = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (out == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    s_alloc_count++;
    s_free_count++;
    if (s_live_bytes >= old) {
        s_live_bytes -= old;
    } else {
        s_live_bytes = 0;
    }
    s_live_bytes += size;
    p4heap_sample_high_water(MALLOC_CAP_SPIRAM);
    return out;
}

void *p4heap_realloc_any(void *ptr, size_t size)
{
    p4heap_tag_block_t *header;
    size_t old = 0;
    void *out;

    if (size == 0) {
        size = 1;
    }
    if (ptr != NULL) {
        header = p4heap_tag_header(ptr);
        if (header != NULL) {
            return p4heap_realloc_tagged(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                         header->tag, ptr, size);
        }
        old = heap_caps_get_allocated_size(ptr);
    }
    out = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (out == NULL && ptr != NULL) {
        /* heap_caps_realloc leaves @p ptr valid on failure; fall back to a
         * plain realloc (PSRAM-first under the project malloc policy). */
        out = realloc(ptr, size);
    } else if (out == NULL) {
        out = realloc(NULL, size);
    }
    if (out == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    s_alloc_count++;
    s_free_count++;
    if (s_live_bytes >= old) {
        s_live_bytes -= old;
    } else {
        s_live_bytes = 0;
    }
    s_live_bytes += size;
    p4heap_sample_high_water(MALLOC_CAP_SPIRAM);
    return out;
}

char *p4heap_strdup_psram(const char *s)
{
    size_t len;
    char *out;

    if (s == NULL) {
        return NULL;
    }
    len = strlen(s) + 1;
    out = p4heap_alloc_psram(len);
    if (out != NULL) {
        memcpy(out, s, len);
    }
    return out;
}

void p4heap_free(void *ptr)
{
    p4heap_tag_block_t *header;
    size_t block;

    if (ptr == NULL) {
        return;
    }
    header = p4heap_tag_header(ptr);
    if (header != NULL) {
        p4heap_tag_note(header->tag, -(ptrdiff_t)header->size);
        s_free_count++;
        if (s_live_bytes >= header->size) {
            s_live_bytes -= header->size;
        } else {
            s_live_bytes = 0;
        }
        heap_caps_free(header);
        p4heap_tag_unregister(ptr);
        return;
    }
    block = heap_caps_get_allocated_size(ptr);
    s_free_count++;
    if (s_live_bytes >= block) {
        s_live_bytes -= block;
    } else {
        s_live_bytes = 0;
    }
    heap_caps_free(ptr);
}

size_t p4heap_dma_free(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_DMA);
}

size_t p4heap_dma_largest(void)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
}

bool p4heap_dma_ready(size_t need)
{
    return p4heap_ready(MALLOC_CAP_DMA | MALLOC_CAP_8BIT, need);
}

size_t p4heap_internal_largest(void)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
}

size_t p4heap_internal_free(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

size_t p4heap_internal_total(void)
{
    return heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
}

size_t p4heap_internal_min_free(void)
{
    return heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
}

size_t p4heap_psram_free(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

size_t p4heap_psram_largest(void)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
}

size_t p4heap_psram_total(void)
{
    return heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
}

bool p4heap_ready(uint32_t caps, size_t need)
{
    return heap_caps_get_largest_free_block(caps) >= need;
}

void p4heap_report(p4heap_report_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->psram_free = p4heap_psram_free();
    out->psram_total = p4heap_psram_total();
    out->psram_largest = p4heap_psram_largest();
    out->psram_high_water = s_psram_high_water;
    out->internal_free = p4heap_internal_free();
    out->internal_total = p4heap_internal_total();
    out->internal_largest = p4heap_internal_largest();
    out->internal_min_free = p4heap_internal_min_free();
    out->internal_high_water = s_internal_high_water;
    out->dma_free = p4heap_dma_free();
    out->dma_largest = p4heap_dma_largest();
    out->dma_high_water = s_dma_high_water;
    out->alloc_count = s_alloc_count;
    out->free_count = s_free_count;
    out->alloc_failures = s_alloc_failures;
    out->live_bytes = s_live_bytes;
    out->leaked_estimate = s_live_bytes;
    out->tag_count = (uint32_t)s_tag_count;
    out->tag_overflow = s_tag_overflow;
}

void p4heap_high_water_reset(void)
{
    size_t i;

    s_psram_high_water = 0;
    s_internal_high_water = 0;
    s_dma_high_water = 0;
    for (i = 0; i < s_tag_count; i++) {
        s_tags[i].high_water = 0;
    }
}

const p4heap_tag_stat_t *p4heap_tag_stats(size_t *count)
{
    if (count != NULL) {
        *count = s_tag_count;
    }
    return s_tags;
}

void p4heap_tag_reset(void)
{
    if (s_tags != NULL) {
        p4heap_free(s_tags);
        s_tags = NULL;
    }
    s_tag_count = 0;
    s_tag_cap = 0;
    s_tag_overflow = 0;
    if (s_tagged_set != NULL) {
        p4heap_free(s_tagged_set);
        s_tagged_set = NULL;
    }
    s_tagged_cap = 0;
    s_tagged_count = 0;
    s_tagged_used = 0;
}

static void *p4heap_alloc_tagged_internal(uint32_t caps, const char *tag,
                                           size_t size, bool zero)
{
    p4heap_tag_block_t *header;
    void *base;
    void *user;

    if (size == 0) {
        size = 1;
    }
    base = heap_caps_malloc(size + sizeof(*header), caps | MALLOC_CAP_8BIT);
    if (base == NULL) {
        s_alloc_failures++;
        return NULL;
    }
    header = (p4heap_tag_block_t *)base;
    header->magic = P4HEAP_TAG_MAGIC;
    header->tag = tag;
    header->size = size;
    if (zero) {
        memset((uint8_t *)base + sizeof(*header), 0, size);
    }
    user = (uint8_t *)base + sizeof(*header);
    if (!p4heap_tag_register(user)) {
        /* Never publish a tagged block the registry cannot track: it would be
         * freed as untagged and abort the process. Fail the allocation. The
         * accounting below is deliberately after the registry succeeds, so a
         * failure cannot inflate live_bytes / the tag table. */
        heap_caps_free(base);
        return NULL;
    }
    p4heap_note_alloc(caps, size);
    p4heap_tag_note(tag, (ptrdiff_t)size);
    return user;
}

void *p4heap_alloc_tagged(uint32_t caps, const char *tag, size_t size)
{
    return p4heap_alloc_tagged_internal(caps, tag, size, false);
}

void *p4heap_calloc_tagged(uint32_t caps, const char *tag, size_t n, size_t size)
{
    if (n == 0 || size == 0) {
        n = (n == 0) ? 1 : n;
        size = (size == 0) ? 1 : size;
    }
    if (n > SIZE_MAX / size) {
        s_alloc_failures++;
        return NULL;
    }
    return p4heap_alloc_tagged_internal(caps, tag, n * size, true);
}

void *p4heap_realloc_tagged(uint32_t caps, const char *tag, void *ptr, size_t size)
{
    p4heap_tag_block_t *header;
    size_t old = 0;
    void *out;

    if (size == 0) {
        p4heap_free(ptr);
        return NULL;
    }
    if (ptr != NULL) {
        header = p4heap_tag_header(ptr);
        if (header != NULL) {
            old = header->size;
        }
    }
    out = p4heap_alloc_tagged_internal(caps, tag, size, false);
    if (out == NULL) {
        return NULL;
    }
    if (ptr != NULL) {
        size_t copy = (old < size) ? old : size;
        memcpy(out, ptr, copy);
        p4heap_free(ptr);
    }
    return out;
}

/* Configured PSRAM ceilings summed by the boot budget check. The set is the
 * worst-case concurrent bulk footprint; counts (browser slots, modal tables)
 * are covered by their owning component's own budget, not here. */
static const p4heap_ceiling_t s_default_ceilings[] = {
    { "transcript", P4_CONFIG_TRANSCRIPT_BYTES },
    { "transcript_recolor", P4_CONFIG_TRANSCRIPT_RECOLOR_BYTES },
    { "transcript_work", P4_CONFIG_TRANSCRIPT_WORK_BYTES },
    { "dom_arena", P4_CONFIG_DOM_ARENA_LIMIT_BYTES },
    { "spell_dict", P4_CONFIG_SPELL_MAX_BYTES },
    { "image_max", P4_CONFIG_IMAGE_MAX_BYTES },
    { "http_body", P4_CONFIG_HTTP_MAX_BODY_BYTES },
    { "html_render", P4_CONFIG_HTML_RENDER_MAX_BYTES },
    { "async_transcript", P4_CONFIG_ASYNC_TRANSCRIPT_BYTES },
};

bool p4heap_boot_budget_check(p4heap_boot_budget_t *out)
{
    size_t sum = 0;
    size_t total;
    size_t i;

    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    for (i = 0; i < sizeof(s_default_ceilings) / sizeof(s_default_ceilings[0]); i++) {
        sum += s_default_ceilings[i].bytes;
    }
    total = p4heap_psram_total();
    if (out != NULL) {
        out->configured_bytes = sum;
        out->psram_total = total;
        out->psram_free = p4heap_psram_free();
        out->headroom = (total > sum) ? (total - sum) : 0;
        out->over_budget = (sum > total);
    }
    return sum <= total;
}
