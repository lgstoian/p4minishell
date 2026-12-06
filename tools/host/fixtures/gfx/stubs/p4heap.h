/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * Host-only stub: the real allocator lives in components/p4heap. */
#ifndef P4_HOST_STUB_P4HEAP_H
#define P4_HOST_STUB_P4HEAP_H
#include <stddef.h>
void *p4heap_alloc_psram(size_t size);
void *p4heap_realloc_psram(void *p, size_t size);
#endif
