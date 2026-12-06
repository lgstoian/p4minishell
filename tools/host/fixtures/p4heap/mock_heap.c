/* Host-only heap model for tools/host_mem_gate.py (test fixture, not firmware).
 *
 * Models PSRAM, internal and DMA pools with exact byte accounting. DMA is a
 * reservation inside the internal pool, matching the ESP32-P4 view where a
 * DMA-capable block also counts as internal RAM. Each block carries a header
 * so heap_caps_get_allocated_size() is exact and frees can be attributed to
 * the pool that allocated them.
 */
#include "esp_heap_caps.h"

#include <stdlib.h>
#include <string.h>

#define MOCK_BLOCK_MAGIC UINT64_C(0x4d4f434b48454150) /* "MOCKHEAP" */

typedef struct {
    uint64_t magic;
    size_t size;
    uint32_t caps;
    void *base;
} mock_block_t;

static const size_t INTERNAL_TOTAL = 512u * 1024u;
static const size_t DMA_TOTAL = 64u * 1024u;
static const size_t PSRAM_TOTAL = 32u * 1024u * 1024u;

static size_t internal_used;
static size_t dma_used;
static size_t psram_used;
static size_t internal_min = INTERNAL_TOTAL;
static size_t dma_min = DMA_TOTAL;
static size_t psram_min = PSRAM_TOTAL;

static void mock_note(size_t *used, size_t *min, size_t total, size_t size)
{
    *used += size;
    if (total - *used < *min) {
        *min = total - *used;
    }
}

static bool mock_take(uint32_t caps, size_t size)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        if (size > PSRAM_TOTAL - psram_used) {
            return false;
        }
        mock_note(&psram_used, &psram_min, PSRAM_TOTAL, size);
        return true;
    }
    if (caps & MALLOC_CAP_DMA) {
        if (size > INTERNAL_TOTAL - internal_used ||
            size > DMA_TOTAL - dma_used) {
            return false;
        }
        mock_note(&internal_used, &internal_min, INTERNAL_TOTAL, size);
        mock_note(&dma_used, &dma_min, DMA_TOTAL, size);
        return true;
    }
    if (size > INTERNAL_TOTAL - internal_used) {
        return false;
    }
    mock_note(&internal_used, &internal_min, INTERNAL_TOTAL, size);
    return true;
}

static void mock_release(uint32_t caps, size_t size)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        if (psram_used >= size) {
            psram_used -= size;
        } else {
            psram_used = 0;
        }
        return;
    }
    if (caps & MALLOC_CAP_DMA) {
        if (internal_used >= size) {
            internal_used -= size;
        } else {
            internal_used = 0;
        }
        if (dma_used >= size) {
            dma_used -= size;
        } else {
            dma_used = 0;
        }
        return;
    }
    if (internal_used >= size) {
        internal_used -= size;
    } else {
        internal_used = 0;
    }
}

static mock_block_t *mock_header_of(void *ptr)
{
    mock_block_t *header;

    if (ptr == NULL) {
        return NULL;
    }
    header = (mock_block_t *)ptr - 1;
    if (header->magic != MOCK_BLOCK_MAGIC) {
        return NULL;
    }
    return header;
}

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    mock_block_t *header;
    void *base;

    if (size == 0) {
        size = 1;
    }
    base = malloc(sizeof(*header) + size);
    if (base == NULL) {
        return NULL;
    }
    if (!mock_take(caps, size)) {
        free(base);
        return NULL;
    }
    header = (mock_block_t *)base;
    header->magic = MOCK_BLOCK_MAGIC;
    header->size = size;
    header->caps = caps;
    header->base = base;
    return (void *)(header + 1);
}

void *heap_caps_calloc(size_t n, size_t size, uint32_t caps)
{
    void *ptr;
    size_t bytes;

    if (n == 0 || size == 0) {
        n = (n == 0) ? 1 : n;
        size = (size == 0) ? 1 : size;
    }
    if (n > SIZE_MAX / size) {
        return NULL;
    }
    bytes = n * size;
    ptr = heap_caps_malloc(bytes, caps);
    if (ptr != NULL) {
        memset(ptr, 0, bytes);
    }
    return ptr;
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    mock_block_t *header;
    size_t old;
    void *out;

    if (size == 0) {
        heap_caps_free(ptr);
        return NULL;
    }
    if (ptr == NULL) {
        return heap_caps_malloc(size, caps);
    }
    header = mock_header_of(ptr);
    if (header == NULL) {
        return NULL;
    }
    old = header->size;
    out = heap_caps_malloc(size, caps);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, ptr, old < size ? old : size);
    heap_caps_free(ptr);
    return out;
}

void *heap_caps_aligned_alloc(size_t align, size_t size, uint32_t caps)
{
    void *base;
    uintptr_t user;
    mock_block_t *header;

    if (size == 0) {
        size = 1;
    }
    if (align < sizeof(void *)) {
        align = sizeof(void *);
    }
    if ((align & (align - 1)) != 0) {
        return NULL;
    }
    base = malloc(sizeof(*header) + size + align);
    if (base == NULL) {
        return NULL;
    }
    user = ((uintptr_t)base + sizeof(*header) + align - 1) & ~(uintptr_t)(align - 1);
    if (!mock_take(caps, size)) {
        free(base);
        return NULL;
    }
    header = (mock_block_t *)user - 1;
    header->magic = MOCK_BLOCK_MAGIC;
    header->size = size;
    header->caps = caps;
    header->base = base;
    return (void *)user;
}

void heap_caps_free(void *ptr)
{
    mock_block_t *header;

    if (ptr == NULL) {
        return;
    }
    header = mock_header_of(ptr);
    if (header == NULL) {
        free(ptr);
        return;
    }
    mock_release(header->caps, header->size);
    free(header->base);
}

size_t heap_caps_get_free_size(uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        return PSRAM_TOTAL - psram_used;
    }
    if (caps == MALLOC_CAP_8BIT) {
        return (INTERNAL_TOTAL - internal_used) + (PSRAM_TOTAL - psram_used);
    }
    if (caps & MALLOC_CAP_DMA) {
        return DMA_TOTAL - dma_used;
    }
    return INTERNAL_TOTAL - internal_used;
}

size_t heap_caps_get_total_size(uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        return PSRAM_TOTAL;
    }
    if (caps == MALLOC_CAP_8BIT) {
        return INTERNAL_TOTAL + PSRAM_TOTAL;
    }
    if (caps & MALLOC_CAP_DMA) {
        return DMA_TOTAL;
    }
    return INTERNAL_TOTAL;
}

size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    return heap_caps_get_free_size(caps);
}

size_t heap_caps_get_minimum_free_size(uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        return psram_min;
    }
    if (caps & MALLOC_CAP_DMA) {
        return dma_min;
    }
    return internal_min;
}

size_t heap_caps_get_allocated_size(void *ptr)
{
    mock_block_t *header = mock_header_of(ptr);
    return header != NULL ? header->size : 0;
}
