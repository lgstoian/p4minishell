/* Host-only heap_caps shim for tools/host_mem_gate.py.
 *
 * This is a test fixture, not firmware. It models the three pools p4heap
 * distinguishes (PSRAM, internal, DMA) with exact per-pool byte accounting
 * and a block header so heap_caps_get_allocated_size() is exact. The gate
 * links the REAL components/p4heap/p4heap.c against this shim.
 */
#ifndef P4HEAP_GATE_ESP_HEAP_CAPS_H
#define P4HEAP_GATE_ESP_HEAP_CAPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MALLOC_CAP_8BIT     (1u << 0)
#define MALLOC_CAP_INTERNAL (1u << 1)
#define MALLOC_CAP_DMA      (1u << 2)
#define MALLOC_CAP_SPIRAM   (1u << 3)

void *heap_caps_malloc(size_t size, uint32_t caps);
void *heap_caps_calloc(size_t n, size_t size, uint32_t caps);
void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps);
void *heap_caps_aligned_alloc(size_t align, size_t size, uint32_t caps);
void heap_caps_free(void *ptr);
size_t heap_caps_get_free_size(uint32_t caps);
size_t heap_caps_get_total_size(uint32_t caps);
size_t heap_caps_get_largest_free_block(uint32_t caps);
size_t heap_caps_get_minimum_free_size(uint32_t caps);
size_t heap_caps_get_allocated_size(void *ptr);

#endif /* P4HEAP_GATE_ESP_HEAP_CAPS_H */
