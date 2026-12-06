/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file shell_debug.h
 * @brief Structured debug event ring, pure formatters and the DEBUG address
 *        parsers/guards.
 *
 * This is the ONE debug telemetry model. The old 5x192 plain-text ring lived
 * in shell_log.c and could only be read back as opaque strings; it is now an
 * array of shell_debug_event_t records carrying a sequence number, a
 * millisecond timestamp, a severity, the originating task, a subsystem tag and
 * the message. Every producer (shell_record_*f, the panic hook, the batch and
 * modal trace seams) pushes the same record, so `debug log`, `debug save` and
 * the host parser all read one schema.
 *
 * The ring and the formatters are pure RAM/string code, so the host unit lane
 * can compile them with no display, storage or radio. The address guards need
 * the SoC memory map and the IDF byte-accessibility probe; they are compiled
 * only when the target provides SOC_IROM_LOW (the linux host target does not,
 * and its address checks stay on-target).
 *
 * @module shell
 * @layer shell
 * @domain core
 * @provides debug event ring, debug formatters, DEBUG hex parsers/address guards
 * @status stable
 * @test test/main/test_shell_debug_proto.c, test/main/test_storage_volumes.c
 * @hard-rule no LVGL, display, USB or board BSP in this file
 */

#ifndef P4MINISHELL_SHELL_DEBUG_H
#define P4MINISHELL_SHELL_DEBUG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "p4minishell_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================
 * TRACE LEVEL
 * ========================================================================
 * Compile-time ceiling for shell_record_tracef(). The runtime `trace /level`
 * can only lower it; a build with the ceiling at 0 compiles every trace call
 * to a no-op, so the feature costs nothing until it is enabled. The value is
 * proposed for p4minishell_config.h as P4_CONFIG_DEBUG_TRACE_LEVEL (0=none,
 * 1=warn, 2=info, 3=debug); the fallback keeps the tree buildable until the
 * macro lands. */
#ifndef P4_CONFIG_DEBUG_TRACE_LEVEL
#define P4_CONFIG_DEBUG_TRACE_LEVEL 0
#endif

/** Number of events held by the ring (the old plain-text ring depth). */
#define SHELL_DEBUG_RING_DEPTH      P4_CONFIG_DEBUG_LOG_DEPTH

/** Maximum bytes in one event message (the old entry capacity). */
#define SHELL_DEBUG_EVENT_BYTES     P4_CONFIG_DEBUG_ENTRY_BYTES

/** Maximum bytes in the task-name field. */
#define SHELL_DEBUG_TASK_BYTES      16

/** Maximum bytes in the subsystem tag field. */
#define SHELL_DEBUG_TAG_BYTES       16

/** Bounded frame count for `debug task` backtraces. */
#ifndef P4_CONFIG_DEBUG_BACKTRACE_MAX
#define P4_CONFIG_DEBUG_BACKTRACE_MAX 8
#endif

/* ========================================================================
 * EVENT MODEL
 * ======================================================================== */

/** Severity of one ring event. The order is the tint order. */
typedef enum {
    SHELL_DEBUG_SEVERITY_INFO = 0,
    SHELL_DEBUG_SEVERITY_WARNING = 1,
    SHELL_DEBUG_SEVERITY_ERROR = 2,
    /* Trace records are below the warning threshold; they only reach the ring
     * while `trace` is on and the runtime level admits them. */
    SHELL_DEBUG_SEVERITY_TRACE = 3
} shell_debug_severity_t;

/** One structured debug record. */
typedef struct {
    uint32_t sequence;                          /**< Monotonic push index. */
    uint32_t timestamp_ms;                      /**< Milliseconds since boot. */
    shell_debug_severity_t severity;            /**< Severity (tint order). */
    char task[SHELL_DEBUG_TASK_BYTES];          /**< Originating task, or "-". */
    char tag[SHELL_DEBUG_TAG_BYTES];            /**< Subsystem tag. */
    char message[SHELL_DEBUG_EVENT_BYTES];      /**< Message body. */
} shell_debug_event_t;

/* ========================================================================
 * RING
 * ======================================================================== */

/**
 * Append one event to the ring, assigning the next sequence number. The event
 * is copied, so the caller's storage can be stack-local. A full ring overwrites
 * the oldest slot; the count stays at the depth.
 */
void shell_debug_event_push(const shell_debug_event_t *event);

/** Number of events currently held (0..SHELL_DEBUG_RING_DEPTH). */
size_t shell_debug_get_count(void);

/** Copy the i-th oldest event (0 = oldest) into @p out.
 *  Returns false when @p index is out of range or @p out is NULL. */
bool shell_debug_get_event(size_t index, shell_debug_event_t *out);

/** Clear the ring and reset the sequence counter. */
void shell_debug_log_reset(void);

/** Milliseconds since boot for event timestamps (0 when the clock is absent). */
uint32_t shell_debug_timestamp_ms(void);

/* ========================================================================
 * PURE FORMATTERS
 * ========================================================================
 * One formatter per export shape, so `debug log`, `debug save` and the host
 * parser never re-derive the schema. All of them are bounded, NULL-safe and
 * never append a newline (the caller owns line framing). */

/** Legacy one-line form: "tag: message". */
void shell_debug_format_bare(const shell_debug_event_t *event,
                             char *out, size_t out_size);

/** Transcript/save text form: "[index] tag: message". */
void shell_debug_format_txt(const shell_debug_event_t *event, size_t index,
                            char *out, size_t out_size);

/** CSV row: "index,severity,task,tag,message" (fields escaped). */
void shell_debug_format_csv(const shell_debug_event_t *event, size_t index,
                            char *out, size_t out_size);

/** JSON object: {"seq":N,"ts":N,"level":"...","task":"...","tag":"...",
 *  "msg":"..."}. */
void shell_debug_format_json(const shell_debug_event_t *event,
                             char *out, size_t out_size);

/** Stable severity label ("info"/"warning"/"error"/"trace"). */
const char *shell_debug_severity_label(shell_debug_severity_t severity);

/* ========================================================================
 * RECORD HELPERS (implemented in shell_log.c)
 * ========================================================================
 * The plain shell_record_*f() signatures are unchanged; the _ex() variants
 * add the originating task. shell_record_tracef() is compiled out when the
 * trace ceiling is below 3 (see above). */

/** Record an error with an explicit task name. */
void shell_record_errorf_ex(const char *tag, const char *task, int error,
                            const char *format, ...);

/** Record a warning with an explicit task name. */
void shell_record_warningf_ex(const char *tag, const char *task,
                              const char *format, ...);

/** Record an informational message with an explicit task name. */
void shell_record_infof_ex(const char *tag, const char *task,
                           const char *format, ...);

/**
 * Append a structured panic record to the ring (faulting task, PC/SP, reset
 * cause, reason) through the one shell_record_errorf() path. Called when a
 * stored coredump is inspected; IDF 5.5 exposes no public panic-hook
 * registration, so the panic-time call site is a documented follow-up.
 */
void shell_record_panic(const char *task, uint32_t pc, uint32_t sp,
                        uint32_t reset_cause, const char *reason);

#if P4_CONFIG_DEBUG_TRACE_LEVEL >= 3
/** Record a trace message (runtime-gated by `trace /on` + level). */
void shell_record_tracef(const char *tag, const char *format, ...);
#else
/** Trace compiled out: every call is a no-op and no trace code is linked. */
#define shell_record_tracef(tag, format, ...) ((void)0)
#endif

/* ========================================================================
 * TRACE SWITCH
 * ======================================================================== */

/** Enable/disable trace recording (runtime; the compile-time ceiling still
 *  applies). */
void shell_debug_trace_set_enabled(bool enabled);

/** True when trace recording is enabled. */
bool shell_debug_trace_is_enabled(void);

/** Set the runtime trace level (0 none .. 3 debug); clamped. */
void shell_debug_trace_set_level(int level);

/** Current runtime trace level. */
int shell_debug_trace_get_level(void);

/* ========================================================================
 * HEX PARSERS (pure)
 * ======================================================================== */

/** Parse a DEBUG-style hex address (`0x...` or bare hex like `4FF01000`).
 *  Pure, unit-tested. */
bool shell_debug_parse_hex_addr(const char *text, uint32_t *addr_out);

/** Parse one hex byte token (`00`-`FF`, optional `0x` prefix).
 *  Pure, unit-tested. */
bool shell_debug_parse_hex_byte(const char *text, uint8_t *byte_out);

/* ========================================================================
 * ADDRESS GUARDS (target only)
 * ========================================================================
 * Compiled only when the SoC memory map is present (SOC_IROM_LOW). The linux
 * host target has no such map and no IDF byte-accessibility probe, so these
 * stay out of the host lane rather than growing a host-only duplicate. */

/** True when every byte of [@p addr, @p addr + @p len) is readable RAM. */
bool shell_debug_addr_readable(uint32_t addr, size_t len);

/** True when a `debug poke` may write [@p addr, @p addr + @p len). */
bool shell_debug_addr_writable(uint32_t addr, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_SHELL_DEBUG_H */
