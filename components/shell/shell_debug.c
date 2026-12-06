/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file shell_debug.c
 * @brief The one structured debug event ring, its pure formatters and the
 *        DEBUG hex parsers/address guards.
 *
 * Kept free of LVGL, display, USB and the board BSP so the host unit lane can
 * compile the ring and the formatters. The address guards are the exception:
 * they need the SoC memory map and the IDF byte-accessibility probe, so they
 * are compiled only when SOC_IROM_LOW exists (every real target; not the linux
 * host target, which has neither the map nor the probe).
 *
 * @module shell
 * @layer shell
 * @domain core
 * @provides debug event ring, debug formatters, DEBUG hex parsers/address guards
 * @status stable
 * @test test/main/test_shell_debug_proto.c
 * @hard-rule no LVGL, display, USB or board BSP in this file
 */

#include "shell_debug.h"

#include "esp_timer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The SoC memory map header is present on the host lane too (soc/linux), but
 * SOC_IROM_LOW is not defined there. That single macro is the honest signal
 * that the IDF byte-accessibility probe and the real memory windows exist. */
#include <soc/soc.h>
#if defined(SOC_IROM_LOW)
#include "esp_memory_utils.h"
#define SHELL_DEBUG_HAVE_ADDR_GUARDS 1
#else
#define SHELL_DEBUG_HAVE_ADDR_GUARDS 0
#endif

/* ========================================================================
 * RING STATE
 * ======================================================================== */

static shell_debug_event_t s_ring[SHELL_DEBUG_RING_DEPTH];
static size_t s_count;
static size_t s_next_index;
static uint32_t s_sequence;

/* Trace switch: runtime gate in front of the compile-time ceiling. */
static bool s_trace_enabled;
static int s_trace_level;

/* ========================================================================
 * SMALL HELPERS
 * ======================================================================== */

static void shell_debug_copy_bounded(char *dst, size_t dst_size,
                                     const char *src, const char *fallback)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }
    if (src == NULL) {
        src = fallback != NULL ? fallback : "";
    }
    snprintf(dst, dst_size, "%s", src);
}

/** Oldest-entry slot: the ring overwrites from next_index, so a full ring
 *  starts there and a partial ring starts at 0. Shared by every reader so the
 *  transcript, `debug save` and the host parser agree on ordering. */
static size_t shell_debug_oldest_slot(void)
{
    return s_count >= SHELL_DEBUG_RING_DEPTH ? s_next_index : 0;
}

/* ========================================================================
 * RING
 * ======================================================================== */

void shell_debug_event_push(const shell_debug_event_t *event)
{
    shell_debug_event_t *slot;
    size_t index;

    if (event == NULL) {
        return;
    }
    index = s_next_index;
    slot = &s_ring[index];
    *slot = *event;
    slot->sequence = s_sequence++;

    s_next_index = (s_next_index + 1) % SHELL_DEBUG_RING_DEPTH;
    if (s_count < SHELL_DEBUG_RING_DEPTH) {
        s_count++;
    }
}

size_t shell_debug_get_count(void)
{
    return s_count;
}

bool shell_debug_get_event(size_t index, shell_debug_event_t *out)
{
    size_t slot;

    if (out == NULL || index >= s_count) {
        return false;
    }
    slot = (shell_debug_oldest_slot() + index) % SHELL_DEBUG_RING_DEPTH;
    *out = s_ring[slot];
    return true;
}

void shell_debug_log_reset(void)
{
    memset(s_ring, 0, sizeof(s_ring));
    s_count = 0;
    s_next_index = 0;
    s_sequence = 0;
}

uint32_t shell_debug_timestamp_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* ========================================================================
 * LEGACY PLAIN-TEXT READ BACK
 * ========================================================================
 * `shell_debug_log_push()` and `shell_debug_get_entry()` are the old API,
 * kept as thin wrappers so the existing test and any external caller keep
 * working. They map onto the same ring; the tint rule (a message containing
 * ERROR/WARN reads as that severity) is preserved so the transcript output is
 * unchanged. */

void shell_debug_log_push(const char *tag, const char *message)
{
    shell_debug_event_t event;

    memset(&event, 0, sizeof(event));
    event.timestamp_ms = shell_debug_timestamp_ms();
    shell_debug_copy_bounded(event.tag, sizeof(event.tag), tag, "log");
    shell_debug_copy_bounded(event.message, sizeof(event.message), message, "");
    /* Preserve the historical substring tint for plain pushes. */
    if (strstr(event.message, "ERROR") != NULL) {
        event.severity = SHELL_DEBUG_SEVERITY_ERROR;
    } else if (strstr(event.message, "WARN") != NULL) {
        event.severity = SHELL_DEBUG_SEVERITY_WARNING;
    } else {
        event.severity = SHELL_DEBUG_SEVERITY_INFO;
    }
    shell_debug_event_push(&event);
}

bool shell_debug_get_entry(size_t index, char *out, size_t out_size)
{
    shell_debug_event_t event;

    if (out == NULL || out_size == 0 ||
        !shell_debug_get_event(index, &event)) {
        return false;
    }
    shell_debug_format_bare(&event, out, out_size);
    return true;
}

/* ========================================================================
 * FORMATTERS
 * ======================================================================== */

const char *shell_debug_severity_label(shell_debug_severity_t severity)
{
    switch (severity) {
    case SHELL_DEBUG_SEVERITY_ERROR:   return "error";
    case SHELL_DEBUG_SEVERITY_WARNING: return "warning";
    case SHELL_DEBUG_SEVERITY_TRACE:   return "trace";
    case SHELL_DEBUG_SEVERITY_INFO:
    default:                           return "info";
    }
}

void shell_debug_format_bare(const shell_debug_event_t *event,
                             char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if (event == NULL) {
        out[0] = '\0';
        return;
    }
    snprintf(out, out_size, "%s: %s",
             event->tag[0] != '\0' ? event->tag : "-",
             event->message);
}

void shell_debug_format_txt(const shell_debug_event_t *event, size_t index,
                            char *out, size_t out_size)
{
    char bare[SHELL_DEBUG_EVENT_BYTES + SHELL_DEBUG_TAG_BYTES + 8];

    if (out == NULL || out_size == 0) {
        return;
    }
    if (event == NULL) {
        out[0] = '\0';
        return;
    }
    shell_debug_format_bare(event, bare, sizeof(bare));
    snprintf(out, out_size, "[%u] %s", (unsigned int)index, bare);
}

/** Append one CSV field, quoting it when it contains a comma, quote, CR or LF.
 *  Returns the number of bytes written (excluding the NUL). */
static size_t shell_debug_csv_field(const char *text, char *out, size_t out_size)
{
    size_t pos = 0;
    const char *p;
    bool quote = false;

    if (out == NULL || out_size == 0) {
        return 0;
    }
    for (p = text; *p != '\0'; p++) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            quote = true;
            break;
        }
    }
    if (quote && pos + 1 < out_size) {
        out[pos++] = '"';
    }
    for (p = text; *p != '\0' && pos + 2 < out_size; p++) {
        if (*p == '"') {
            if (pos + 2 >= out_size) {
                break;
            }
            out[pos++] = '"';
            out[pos++] = '"';
        } else if (*p == '\n' || *p == '\r') {
            out[pos++] = ' ';
        } else {
            out[pos++] = *p;
        }
    }
    if (quote && pos + 1 < out_size) {
        out[pos++] = '"';
    }
    out[pos] = '\0';
    return pos;
}

void shell_debug_format_csv(const shell_debug_event_t *event, size_t index,
                            char *out, size_t out_size)
{
    char task[SHELL_DEBUG_TASK_BYTES * 2 + 4];
    char tag[SHELL_DEBUG_TAG_BYTES * 2 + 4];
    char message[SHELL_DEBUG_EVENT_BYTES * 2 + 4];

    if (out == NULL || out_size == 0) {
        return;
    }
    if (event == NULL) {
        out[0] = '\0';
        return;
    }
    shell_debug_csv_field(event->task[0] != '\0' ? event->task : "-",
                          task, sizeof(task));
    shell_debug_csv_field(event->tag[0] != '\0' ? event->tag : "-",
                          tag, sizeof(tag));
    shell_debug_csv_field(event->message, message, sizeof(message));
    snprintf(out, out_size, "%u,%s,%s,%s,%s",
             (unsigned int)index,
             shell_debug_severity_label(event->severity),
             task, tag, message);
}

/** Append one JSON string literal (with surrounding quotes). */
static size_t shell_debug_json_string(const char *text, char *out, size_t out_size)
{
    size_t pos = 0;
    const char *p;

    if (out == NULL || out_size == 0) {
        return 0;
    }
    if (pos + 1 < out_size) {
        out[pos++] = '"';
    }
    for (p = text; *p != '\0' && pos + 6 < out_size; p++) {
        if (*p == '"' || *p == '\\') {
            out[pos++] = '\\';
            out[pos++] = *p;
        } else if (*p == '\n') {
            out[pos++] = '\\';
            out[pos++] = 'n';
        } else if (*p == '\r') {
            out[pos++] = '\\';
            out[pos++] = 'r';
        } else if ((unsigned char)*p < 0x20) {
            snprintf(out + pos, out_size - pos, "\\u%04x", (unsigned)*p);
            pos += 6;
        } else {
            out[pos++] = *p;
        }
    }
    if (pos + 1 < out_size) {
        out[pos++] = '"';
    }
    out[pos] = '\0';
    return pos;
}

void shell_debug_format_json(const shell_debug_event_t *event,
                             char *out, size_t out_size)
{
    char task[SHELL_DEBUG_TASK_BYTES * 2 + 4];
    char tag[SHELL_DEBUG_TAG_BYTES * 2 + 4];
    char message[SHELL_DEBUG_EVENT_BYTES * 2 + 8];

    if (out == NULL || out_size == 0) {
        return;
    }
    if (event == NULL) {
        out[0] = '\0';
        return;
    }
    shell_debug_json_string(event->task[0] != '\0' ? event->task : "-",
                            task, sizeof(task));
    shell_debug_json_string(event->tag[0] != '\0' ? event->tag : "-",
                            tag, sizeof(tag));
    shell_debug_json_string(event->message, message, sizeof(message));
    snprintf(out, out_size,
             "{\"seq\":%u,\"ts\":%u,\"level\":\"%s\",\"task\":%s,\"tag\":%s,\"msg\":%s}",
             (unsigned int)event->sequence,
             (unsigned int)event->timestamp_ms,
             shell_debug_severity_label(event->severity),
             task, tag, message);
}

/* ========================================================================
 * TRACE SWITCH
 * ======================================================================== */

void shell_debug_trace_set_enabled(bool enabled)
{
    s_trace_enabled = enabled;
}

bool shell_debug_trace_is_enabled(void)
{
    return s_trace_enabled;
}

void shell_debug_trace_set_level(int level)
{
    if (level < 0) {
        level = 0;
    }
    if (level > 3) {
        level = 3;
    }
    s_trace_level = level;
}

int shell_debug_trace_get_level(void)
{
    return s_trace_level;
}

/* ========================================================================
 * HEX PARSERS
 * ======================================================================== */

bool shell_debug_parse_hex_addr(const char *text, uint32_t *addr_out)
{
    char *end;
    unsigned long value;

    if (text == NULL || addr_out == NULL || *text == '\0') {
        return false;
    }
    /* DOS DEBUG numbers are hex; accept an optional 0x prefix. */
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        text += 2;
    }
    if (*text == '\0') {
        return false;
    }
    /* strtoul wraps on 32-bit long, so cap the digit count first: more than
     * 8 hex digits cannot fit a 32-bit address (a 9-digit "100000000" would
     * otherwise wrap to 0 and read as valid). */
    if (strlen(text) > 8) {
        return false;
    }
    value = strtoul(text, &end, 16);
    if (end == text || *end != '\0' || value > UINT32_MAX) {
        return false;
    }
    *addr_out = (uint32_t)value;
    return true;
}

bool shell_debug_parse_hex_byte(const char *text, uint8_t *byte_out)
{
    char *end;
    unsigned long value;

    if (text == NULL || byte_out == NULL || *text == '\0') {
        return false;
    }
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        text += 2;
    }
    if (*text == '\0') {
        return false;
    }
    /* Same wraparound guard as the address parser: a byte is 1-2 digits. */
    if (strlen(text) > 2) {
        return false;
    }
    value = strtoul(text, &end, 16);
    if (end == text || *end != '\0' || value > 0xFF) {
        return false;
    }
    *byte_out = (uint8_t)value;
    return true;
}

/* ========================================================================
 * ADDRESS GUARDS
 * ======================================================================== */

#if SHELL_DEBUG_HAVE_ADDR_GUARDS

/** True for address windows that hold code but never writable data: flash
 *  (IROM cache and mask ROM) and RTC fast memory. Used by the poke guard. */
static bool shell_debug_addr_known_code(uint32_t addr)
{
    intptr_t ip = (intptr_t)addr;

    if (ip >= SOC_IROM_LOW && ip < SOC_IROM_HIGH) {
        return true;
    }
    if (ip >= SOC_IROM_MASK_LOW && ip < SOC_IROM_MASK_HIGH) {
        return true;
    }
#if SOC_RTC_FAST_MEM_SUPPORTED
    if (ip >= SOC_RTC_IRAM_LOW && ip < SOC_RTC_IRAM_HIGH) {
        return true;
    }
#endif
    return false;
}

bool shell_debug_addr_readable(uint32_t addr, size_t len)
{
    uint64_t end;

    if (len == 0) {
        return false;
    }
    end = (uint64_t)addr + (uint64_t)len;
    if (end > (uint64_t)UINT32_MAX + 1ULL) {
        return false;
    }
    /* Probe both ends: the IDF memory regions are contiguous ranges, so a
     * fully-inside range reads without faulting. */
    if (!esp_ptr_byte_accessible((const void *)addr)) {
        return false;
    }
    return esp_ptr_byte_accessible((const void *)(addr + len - 1));
}

bool shell_debug_addr_writable(uint32_t addr, size_t len)
{
    uint64_t end;

    if (len == 0) {
        return false;
    }
    end = (uint64_t)addr + (uint64_t)len;
    if (end > (uint64_t)UINT32_MAX + 1ULL) {
        return false;
    }
    /* Writable RAM only: known code windows (flash IROM, RTC fast memory)
     * stay read-only. esp_ptr_executable() is deliberately NOT used here: on
     * ESP32-P4 the IRAM0/DRAM0 SRAM window is unified (SOC_IRAM_* ==
     * SOC_DRAM_*), so it reports true for every RAM byte and would make
     * `debug poke` refuse everything. The YES gate and the audit log remain
     * the protection for ordinary RAM. */
    if (shell_debug_addr_known_code(addr) ||
        shell_debug_addr_known_code((uint32_t)(end - 1))) {
        return false;
    }
    return shell_debug_addr_readable(addr, len);
}

#endif /* SHELL_DEBUG_HAVE_ADDR_GUARDS */
