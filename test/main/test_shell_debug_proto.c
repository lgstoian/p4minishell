/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_shell_debug_proto.c
 * @brief Unit tests for the structured debug event ring and its pure
 *        formatters (schema, /b forms, overflow, NULL safety).
 *
 * These exercise the real shell_debug.c translation unit on the host lane:
 * the ring, the severity model, the bare/txt/csv/json formatters, the hex
 * parsers and the trace switch. The address guards stay on-target (they need
 * the SoC memory map) and are covered by test_storage_volumes.c there.
 */

#include "unity.h"
#include "shell_debug.h"

#include <stdio.h>
#include <string.h>

/* ========================================================================
 * HELPERS
 * ======================================================================== */

static shell_debug_event_t make_event(uint32_t seq, uint32_t ts,
                                      shell_debug_severity_t severity,
                                      const char *task, const char *tag,
                                      const char *message)
{
    shell_debug_event_t event;

    memset(&event, 0, sizeof(event));
    event.sequence = seq;
    event.timestamp_ms = ts;
    event.severity = severity;
    snprintf(event.task, sizeof(event.task), "%s", task);
    snprintf(event.tag, sizeof(event.tag), "%s", tag);
    snprintf(event.message, sizeof(event.message), "%s", message);
    return event;
}

static void push_event(uint32_t seq, uint32_t ts, shell_debug_severity_t severity,
                       const char *task, const char *tag, const char *message)
{
    shell_debug_event_t event = make_event(seq, ts, severity, task, tag, message);
    shell_debug_event_push(&event);
}

/* ========================================================================
 * RING SCHEMA
 * ======================================================================== */

void test_debug_event_push_and_get(void)
{
    shell_debug_event_t out;
    uint32_t seq;

    shell_debug_log_reset();
    push_event(0, 10, SHELL_DEBUG_SEVERITY_INFO, "worker", "debug", "first");
    push_event(0, 20, SHELL_DEBUG_SEVERITY_ERROR, "worker", "debug", "second");
    TEST_ASSERT_EQUAL_size_t(2, shell_debug_get_count());

    /* The ring assigns the sequence, oldest first. */
    TEST_ASSERT_TRUE(shell_debug_get_event(0, &out));
    TEST_ASSERT_EQUAL_STRING("first", out.message);
    TEST_ASSERT_EQUAL_STRING("worker", out.task);
    TEST_ASSERT_EQUAL(SHELL_DEBUG_SEVERITY_INFO, out.severity);
    seq = out.sequence;

    TEST_ASSERT_TRUE(shell_debug_get_event(1, &out));
    TEST_ASSERT_EQUAL_STRING("second", out.message);
    TEST_ASSERT_EQUAL(SHELL_DEBUG_SEVERITY_ERROR, out.severity);
    TEST_ASSERT_TRUE(out.sequence > seq);

    TEST_ASSERT_FALSE(shell_debug_get_event(2, &out));
    TEST_ASSERT_FALSE(shell_debug_get_event(0, NULL));
}

void test_debug_ring_overflow(void)
{
    size_t i;
    shell_debug_event_t out;

    shell_debug_log_reset();
    for (i = 0; i < SHELL_DEBUG_RING_DEPTH + 3; i++) {
        char message[16];
        snprintf(message, sizeof(message), "e%u", (unsigned int)i);
        push_event(0, 0, SHELL_DEBUG_SEVERITY_INFO, "t", "tag", message);
    }
    TEST_ASSERT_EQUAL_size_t(SHELL_DEBUG_RING_DEPTH, shell_debug_get_count());

    /* The oldest surviving entry is the 4th push (index 3). */
    TEST_ASSERT_TRUE(shell_debug_get_event(0, &out));
    TEST_ASSERT_EQUAL_STRING("e3", out.message);
    TEST_ASSERT_TRUE(shell_debug_get_event(SHELL_DEBUG_RING_DEPTH - 1, &out));
    TEST_ASSERT_EQUAL_STRING("e7", out.message);
}

void test_debug_reset_clears_sequence(void)
{
    shell_debug_event_t out;

    shell_debug_log_reset();
    push_event(0, 0, SHELL_DEBUG_SEVERITY_INFO, "t", "tag", "a");
    shell_debug_log_reset();
    TEST_ASSERT_EQUAL_size_t(0, shell_debug_get_count());
    push_event(0, 0, SHELL_DEBUG_SEVERITY_INFO, "t", "tag", "b");
    TEST_ASSERT_TRUE(shell_debug_get_event(0, &out));
    TEST_ASSERT_EQUAL_UINT32(0, out.sequence);
}

/* ========================================================================
 * FORMATTERS
 * ======================================================================== */

void test_debug_format_bare_and_txt(void)
{
    char out[256];
    shell_debug_event_t event = make_event(0, 5, SHELL_DEBUG_SEVERITY_WARNING,
                                            "worker", "debug", "hello");

    shell_debug_format_bare(&event, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("debug: hello", out);

    shell_debug_format_txt(&event, 4, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("[4] debug: hello", out);
}

void test_debug_format_csv_escapes(void)
{
    char out[512];
    shell_debug_event_t event = make_event(0, 5, SHELL_DEBUG_SEVERITY_WARNING,
                                            "worker", "debug",
                                            "a,b\"c\nd");

    shell_debug_format_csv(&event, 3, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("3,warning,worker,debug,\"a,b\"\"c d\"", out);
}

void test_debug_format_json(void)
{
    char out[512];
    shell_debug_event_t event = make_event(7, 123, SHELL_DEBUG_SEVERITY_ERROR,
                                            "worker", "debug", "hi");

    shell_debug_format_json(&event, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING(
        "{\"seq\":7,\"ts\":123,\"level\":\"error\",\"task\":\"worker\","
        "\"tag\":\"debug\",\"msg\":\"hi\"}", out);
}

void test_debug_format_null_safety(void)
{
    char out[64];

    out[0] = 'x';
    shell_debug_format_bare(NULL, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("", out);

    out[0] = 'x';
    shell_debug_format_txt(NULL, 0, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("", out);

    out[0] = 'x';
    shell_debug_format_csv(NULL, 0, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("", out);

    out[0] = 'x';
    shell_debug_format_json(NULL, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("", out);

    /* A zero-sized buffer must not be touched. */
    shell_debug_format_bare(NULL, out, 0);
    shell_debug_format_json(NULL, NULL, 0);
}

void test_debug_severity_labels(void)
{
    TEST_ASSERT_EQUAL_STRING("info", shell_debug_severity_label(SHELL_DEBUG_SEVERITY_INFO));
    TEST_ASSERT_EQUAL_STRING("warning", shell_debug_severity_label(SHELL_DEBUG_SEVERITY_WARNING));
    TEST_ASSERT_EQUAL_STRING("error", shell_debug_severity_label(SHELL_DEBUG_SEVERITY_ERROR));
    TEST_ASSERT_EQUAL_STRING("trace", shell_debug_severity_label(SHELL_DEBUG_SEVERITY_TRACE));
}

/* ========================================================================
 * TRACE SWITCH
 * ======================================================================== */

void test_debug_trace_switch(void)
{
    shell_debug_trace_set_enabled(false);
    TEST_ASSERT_FALSE(shell_debug_trace_is_enabled());
    shell_debug_trace_set_enabled(true);
    TEST_ASSERT_TRUE(shell_debug_trace_is_enabled());

    shell_debug_trace_set_level(2);
    TEST_ASSERT_EQUAL_INT(2, shell_debug_trace_get_level());
    shell_debug_trace_set_level(99);
    TEST_ASSERT_EQUAL_INT(3, shell_debug_trace_get_level());
    shell_debug_trace_set_level(-5);
    TEST_ASSERT_EQUAL_INT(0, shell_debug_trace_get_level());

    shell_debug_trace_set_enabled(false);
    shell_debug_trace_set_level(0);
}

/* ========================================================================
 * HEX PARSERS (pure half; the address guards are on-target)
 * ======================================================================== */

void test_debug_hex_parsers(void)
{
    uint32_t addr;
    uint8_t byte;

    TEST_ASSERT_TRUE(shell_debug_parse_hex_addr("0x4FF01000", &addr));
    TEST_ASSERT_EQUAL_UINT32(0x4FF01000u, addr);
    TEST_ASSERT_TRUE(shell_debug_parse_hex_addr("4FF01000", &addr));
    TEST_ASSERT_EQUAL_UINT32(0x4FF01000u, addr);
    TEST_ASSERT_FALSE(shell_debug_parse_hex_addr("100000000", &addr));
    TEST_ASSERT_FALSE(shell_debug_parse_hex_addr("0x", &addr));
    TEST_ASSERT_FALSE(shell_debug_parse_hex_addr(NULL, &addr));
    TEST_ASSERT_FALSE(shell_debug_parse_hex_addr("12", NULL));

    TEST_ASSERT_TRUE(shell_debug_parse_hex_byte("FF", &byte));
    TEST_ASSERT_EQUAL_UINT8(0xFF, byte);
    TEST_ASSERT_TRUE(shell_debug_parse_hex_byte("0x0a", &byte));
    TEST_ASSERT_EQUAL_UINT8(0x0A, byte);
    TEST_ASSERT_FALSE(shell_debug_parse_hex_byte("1FF", &byte));
    TEST_ASSERT_FALSE(shell_debug_parse_hex_byte("GG", &byte));
    TEST_ASSERT_FALSE(shell_debug_parse_hex_byte(NULL, &byte));
}
