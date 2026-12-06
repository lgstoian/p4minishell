/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file shell_log.c
 * @brief The shell_record_{error,warning,info}f() family, their _ex()
 *        variants, shell_record_tracef() and the runtime warning counter.
 *
 * The record helpers only need the transcript model and the ESP-IDF log macros,
 * so this half of the shell lives outside the LVGL-coupled shell.c. The ring
 * itself is the structured event ring in shell_debug.c; these helpers are the
 * one producer path, so every record (plain, _ex or trace) carries the same
 * severity/task/tag/message schema.
 *
 * The single view-side dependency - scheduling a transcript repaint - goes
 * through the transcript model's optional sink: shell_transcript_schedule_appendf()
 * hands the line to the view's async staging buffer on the target and appends
 * synchronously when no view exists. Ordering is unchanged: the ring push and
 * the ESP_LOG line happen before the transcript append, exactly as before.
 *
 * @module shell
 * @layer shell
 * @domain core
 * @provides shell_record_*f(), shell_record_*f_ex(), shell_record_tracef(),
 *          warning counter
 * @status stable
 * @test test/main/test_shell_debug_log.c, test/main/test_shell_debug_proto.c
 * @hard-rule no LVGL, display, USB or board BSP in this file
 */

#include "shell.h"
#include "shell_debug.h"
#include "shell_transcript_internal.h"

#include "p4minishell_config.h"

#include "esp_err.h"
#include "esp_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Backward-compatibility aliases (the shell's config knob names). */
#define SHELL_DEBUG_ENTRY_BYTES P4_CONFIG_DEBUG_ENTRY_BYTES

static size_t s_runtime_warning_count;

/* ========================================================================
 * ONE PRODUCER PATH
 * ======================================================================== */

/** Push one formatted message onto the event ring. Task may be NULL ("-"). */
static void shell_record_push(shell_debug_severity_t severity,
                              const char *task, const char *tag,
                              const char *message)
{
    shell_debug_event_t event;

    memset(&event, 0, sizeof(event));
    event.timestamp_ms = shell_debug_timestamp_ms();
    event.severity = severity;
    snprintf(event.task, sizeof(event.task), "%s",
             task != NULL ? task : "-");
    snprintf(event.tag, sizeof(event.tag), "%s",
             tag != NULL ? tag : "log");
    snprintf(event.message, sizeof(event.message), "%s",
             message != NULL ? message : "");
    shell_debug_event_push(&event);
}

/* ========================================================================
 * ERROR / WARNING / INFO
 * ======================================================================== */

void shell_record_errorf(const char *tag, int error, const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    shell_record_push(SHELL_DEBUG_SEVERITY_ERROR, NULL, tag, message);
    ESP_LOGE(tag, "%s (0x%x)", message, (unsigned int)error);

    /* Errors are also surfaced in the transcript so a user working purely
     * from the on-screen shell sees the failure without running `debug`. */
    shell_transcript_schedule_appendf("%s: %s: %s (0x%x)\n",
                                      tag,
                                      message,
                                      esp_err_to_name((esp_err_t)error),
                                      (unsigned int)error);
}

void shell_record_errorf_ex(const char *tag, const char *task, int error,
                            const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    shell_record_push(SHELL_DEBUG_SEVERITY_ERROR, task, tag, message);
    ESP_LOGE(tag, "%s (0x%x)", message, (unsigned int)error);
    shell_transcript_schedule_appendf("%s: %s: %s (0x%x)\n",
                                      tag,
                                      message,
                                      esp_err_to_name((esp_err_t)error),
                                      (unsigned int)error);
}

void shell_record_warningf(const char *tag, const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    s_runtime_warning_count++;
    shell_record_push(SHELL_DEBUG_SEVERITY_WARNING, NULL, tag, message);
    ESP_LOGW(tag, "%s", message);
}

void shell_record_warningf_ex(const char *tag, const char *task,
                              const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    s_runtime_warning_count++;
    shell_record_push(SHELL_DEBUG_SEVERITY_WARNING, task, tag, message);
    ESP_LOGW(tag, "%s", message);
}

void shell_record_infof(const char *tag, const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    shell_record_push(SHELL_DEBUG_SEVERITY_INFO, NULL, tag, message);
    ESP_LOGI(tag, "%s", message);
}

void shell_record_infof_ex(const char *tag, const char *task,
                           const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    shell_record_push(SHELL_DEBUG_SEVERITY_INFO, task, tag, message);
    ESP_LOGI(tag, "%s", message);
}

/* ========================================================================
 * TRACE
 * ========================================================================
 * The compile-time ceiling (P4_CONFIG_DEBUG_TRACE_LEVEL, proposed for the
 * config header) decides whether trace records exist at all: at 0 every call
 * is a no-op and no trace code is linked. When compiled in, the runtime
 * `trace /on` + `trace /level debug` gate still applies, so a production build
 * can carry the capability without paying the ring cost. */

#if P4_CONFIG_DEBUG_TRACE_LEVEL >= 3
void shell_record_tracef(const char *tag, const char *format, ...)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];
    va_list args;

    if (tag == NULL || format == NULL) {
        return;
    }
    if (!shell_debug_trace_is_enabled() || shell_debug_trace_get_level() < 3) {
        return;
    }

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    shell_record_push(SHELL_DEBUG_SEVERITY_TRACE, NULL, tag, message);
    ESP_LOGD(tag, "%s", message);
}
#endif

size_t shell_get_warning_count(void)
{
    return s_runtime_warning_count;
}

void shell_record_panic(const char *task, uint32_t pc, uint32_t sp,
                        uint32_t reset_cause, const char *reason)
{
    char message[SHELL_DEBUG_ENTRY_BYTES];

    snprintf(message, sizeof(message),
             "PANIC task=%s pc=%08X sp=%08X rst=%u %s",
             task != NULL ? task : "-",
             (unsigned int)pc, (unsigned int)sp, (unsigned int)reset_cause,
             reason != NULL ? reason : "");
    shell_record_errorf("panic", ESP_FAIL, "%s", message);
}
