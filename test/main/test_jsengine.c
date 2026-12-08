/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_jsengine.c
 * @brief JS engine allocator contract: usable size == requested size.
 *
 * QuickJS treats ``js_malloc_usable_size()`` as writable slack: the parser's
 * string buffer grows by that amount and stores into it. The reported size must
 * therefore be exactly the requested size. ESP-IDF's
 * ``heap_caps_get_allocated_size()`` reports the rounded-up TLSF block instead,
 * so a live page script with a long non-ASCII literal overwrote the poisoning
 * tail canary and aborted the firmware into the gdb stub (bugs.md V9).
 *
 * The check is allocator-only, so it runs without an initialised runtime and
 * fails on the exact regression that the host lane cannot see (glibc's
 * ``malloc_usable_size`` is honest).
 */

#include "unity.h"
#include "jsengine.h"

void test_jsengine_allocator_usable_size_matches_request(void)
{
    TEST_ASSERT_TRUE(jsengine_allocator_selfcheck());
}
