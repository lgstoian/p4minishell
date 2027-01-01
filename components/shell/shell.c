/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file shell.c
 * @brief Shell core implementation for P4MiniShell.
 *
 * Owns the transcript's VIEW/GLUE (LVGL label staging, deferred repaint
 * batching, click regions, scroll-to-end, the USB-Serial-JTAG mirror), history
 * recall, the debug log, the UART console bridge, system info commands and
 * shell utility functions.
 *
 * The hardware-free transcript MODEL (scrollback buffers, text assembly,
 * redirection capture, RAM clipboard) lives in shell_transcript.c and is
 * reached through the optional sink this file registers in shell_init(); the
 * hardware-free shell state (text helpers, statement scanner, history store,
 * abort/busy flags, help registry) lives in shell_core.c and is shared through
 * shell_core_internal.h. Neither core can call into LVGL or USB.
 *
 * Provides the public API that command.c and main.c use for all shell output
 * and state management.
 */

#include "shell.h"
#include "shell_core_internal.h"
#include "shell_debug.h"
#include "shell_key_fifo.h"
#include "shell_transcript_internal.h"
#include "locale.h"
#include "strutil.h"
#include "esp_memory_utils.h"
#include <soc/soc.h>
#include "ansi.h"
#include "ansi_palette.h"
#include "display.h"
#include "header.h"
#include "header_refresh.h"
#include "keyboard.h"
#include "windows.h"
#include "selection.h"
#include "clock.h"
#include "p4minishell_config.h"
#include "board_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_debug_helpers.h"
#if CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME
#include "esp_gdbstub.h"
#endif
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#include "esp_core_dump.h"
#endif
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include <time.h>
#include <driver/gpio.h>
#include <driver/usb_serial_jtag.h>
#include <hal/usb_serial_jtag_ll.h>
#include <esp_vfs_dev.h>
#include <fcntl.h>
#include <esp_lvgl_port.h>
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include <ctype.h>

/* Backward-compatibility aliases */
#define SHELL_TAG                       P4_CONFIG_SHELL_TAG
#define SHELL_BOARD_REQUESTED           BOARD_CFG_NAME
#define SHELL_BOARD_DETECTED            BOARD_CFG_DETECTED_NAME
#define SHELL_BOOT_MESSAGE              P4_CONFIG_BOOT_MESSAGE
#define SHELL_PROMPT                    P4_CONFIG_SHELL_PROMPT
#define SHELL_ASYNC_TRANSCRIPT_BYTES    P4_CONFIG_ASYNC_TRANSCRIPT_BYTES
#define SHELL_COMMAND_BYTES             P4_CONFIG_COMMAND_BYTES
#define SHELL_COMMAND_HISTORY_DEPTH     P4_CONFIG_COMMAND_HISTORY_DEPTH
#define SHELL_HISTORY_TOTAL_BYTES       P4_CONFIG_HISTORY_TOTAL_BYTES
#define SHELL_HEADER_REFRESH_PERIOD_MS  P4_CONFIG_HEADER_REFRESH_PERIOD_MS
#define SHELL_DEBUG_ENTRY_BYTES         P4_CONFIG_DEBUG_ENTRY_BYTES
#define SHELL_WIFI_SSID_BYTES           P4_CONFIG_WIFI_SSID_BYTES
#define SHELL_WIFI_PASSWORD_BYTES       P4_CONFIG_WIFI_PASSWORD_BYTES
#define SHELL_UART_CONSOLE_TASK_STACK_BYTES P4_CONFIG_UART_CONSOLE_TASK_STACK
#define SHELL_KEY_QUEUE_DEPTH           P4_CONFIG_KEY_QUEUE_DEPTH
/** Queue item: one key as a NUL-terminated UTF-8 sequence (4 bytes max). */
#define SHELL_KEY_SEQ_BYTES             5
#define SHELL_PROMPT_TEMPLATE_BYTES     P4_CONFIG_PROMPT_TEMPLATE_BYTES
#define SHELL_PROMPT_RENDER_BYTES       (P4_CONFIG_PROMPT_TEMPLATE_BYTES + P4_CONFIG_PS_PATH_MAX_DISPLAY + 64)
#define SHELL_TITLE_BYTES               P4_CONFIG_TITLE_BYTES

/* ========================================================================
 * BUILD IDENTITY
 * ======================================================================== */

/** One-line build identity: "P4MiniShell v0.31.0 | built <date> <time> | git <hash>". */
void shell_get_build_identity(char *buf, size_t size)
{
    const esp_app_desc_t *d = esp_app_get_description();
    const char *git = (d != NULL) ? d->version : "n/a";
    const char *date = (d != NULL) ? d->date : "n/a";
    const char *time = (d != NULL) ? d->time : "n/a";

    if (buf == NULL || size == 0) {
        return;
    }
    snprintf(buf, size, "%s %s | built %s %s | git %s",
             P4_CONFIG_PRODUCT_NAME,
             P4_CONFIG_VERSION_STRING,
             date, time, git);
}

/* Removed: shell_get_build_details() had no callers; `version`/`about` use the
 * one-line shell_get_build_identity(). */

/* ========================================================================
 * INTERNAL STATE
 * ======================================================================== */

static bool s_initialized = false;

/* The scrollback buffers (plain + ANSI), their cached lengths, the scrollback
 * epoch, the buffer mutex, the redirection capture and the RAM clipboard all
 * live in the hardware-free transcript model (components/shell/shell_transcript.c).
 * This file owns their view: the LVGL label, the deferred repaint batching,
 * the click regions and the USB-Serial-JTAG mirror. */

/* Deferred label repaint batching (see shell_transcript_defer_begin()).
 * Repainting the LVGL span group costs O(buffer): each repaint re-parses the
 * whole ANSI scrollback and rebuilds every span, so per-line repaints make
 * big listings crawl (~1 KB/s at a full 64 KB buffer, measured). While the
 * depth is nonzero, appends mark the label dirty instead of repainting; the
 * serial mirror and the buffers stay live on every line. A time rule keeps
 * slow-printing commands (ping, progress) live on screen. Read/written from
 * the worker (segment begin/end) and the LVGL task (async flush); worst case
 * of a race is one redundant or skipped coalesced repaint, never corruption
 * (buffers are authoritative, the label is derived). */
/* Deferred label repaint batching (see shell_transcript_defer_begin()).
 * Repainting the LVGL span group costs O(buffer): each repaint re-parses the
 * whole ANSI scrollback and rebuilds every span, so per-line repaints make
 * big listings crawl (~1 KB/s at a full 64 KB buffer, measured). While the
 * depth is nonzero, appends mark the label dirty instead of repainting; the
 * serial mirror and the buffers stay live on every line. A time rule keeps
 * slow-printing commands (ping, progress) live on screen.
 *
 * Depth/dirty/bypass are PER WORKER TASK (main + `start` background pool):
 * two tasks interleaving segments must not consume each other's dirty flag,
 * or one task's output would never repaint. Unknown tasks (unit tests, init)
 * use slot 0. The flush timestamp stays global (one screen). */
typedef struct {
    int depth;
    bool dirty;
    /* Async drain bypass: background tasks (Wi-Fi, OTA progress) drain
     * through the same append entry points but must stay live even
     * mid-command, so the flush callback sets this around its appends and
     * the deferral stands down. Cross-task worst case is cosmetic (one
     * coalesced repaint). */
    bool bypass;
} shell_defer_slot_t;

static shell_defer_slot_t s_defer_slots[1 + P4_CONFIG_BG_TASKS];
/* Sized >= 1 even with the pool disabled (loop bounds still use the knob). */
static void *s_bg_tasks[(P4_CONFIG_BG_TASKS > 0) ? P4_CONFIG_BG_TASKS : 1];
static int64_t s_transcript_last_flush_us;

/* Set when a repaint was skipped because the transcript was hidden (gfx canvas
 * / TUI / app mode). The header poll repaints once when it becomes visible
 * again, so the skipped output is not lost. */
static bool s_transcript_repaint_pending;

static shell_defer_slot_t *shell_defer_current(void)
{
    void *me = (void *)xTaskGetCurrentTaskHandle();
    int i;

    if (me != NULL) {
        for (i = 0; i < P4_CONFIG_BG_TASKS; i++) {
            if (s_bg_tasks[i] == me) {
                return &s_defer_slots[1 + i];
            }
        }
    }
    return &s_defer_slots[0];
}

#define s_transcript_defer_depth  (shell_defer_current()->depth)
#define s_transcript_defer_dirty  (shell_defer_current()->dirty)
#define s_transcript_defer_bypass (shell_defer_current()->bypass)

void shell_register_bg_task(void *task)
{
    int i;

    if (task == NULL) {
        return;
    }
    for (i = 0; i < P4_CONFIG_BG_TASKS; i++) {
        if (s_bg_tasks[i] == NULL) {
            s_bg_tasks[i] = task;
            s_defer_slots[1 + i].depth = 0;
            s_defer_slots[1 + i].dirty = false;
            s_defer_slots[1 + i].bypass = false;
            return;
        }
    }
}

void shell_unregister_bg_task(void *task)
{
    int i;

    if (task == NULL) {
        return;
    }
    for (i = 0; i < P4_CONFIG_BG_TASKS; i++) {
        if (s_bg_tasks[i] == task) {
            s_bg_tasks[i] = NULL;
            s_defer_slots[1 + i].depth = 0;
            s_defer_slots[1 + i].dirty = false;
            s_defer_slots[1 + i].bypass = false;
            return;
        }
    }
}

bool shell_is_background_task(void)
{
    void *me = (void *)xTaskGetCurrentTaskHandle();
    int i;

    if (me == NULL) {
        return false;
    }
    for (i = 0; i < P4_CONFIG_BG_TASKS; i++) {
        if (s_bg_tasks[i] == me) {
            return true;
        }
    }
    return false;
}
/* Async staging buffer for `shell_schedule_transcript_appendf*()`: producers
 * outside the LVGL task stage text here and a single LVGL async callback drains
 * it through the normal append path. Part of the view/glue, not the model. */
static char s_async_transcript[SHELL_ASYNC_TRANSCRIPT_BYTES];
static size_t s_async_transcript_len;
static bool s_async_transcript_flush_queued;
static portMUX_TYPE s_async_transcript_lock = portMUX_INITIALIZER_UNLOCKED;

/* The redirection-capture state and functions live with the transcript model
 * (shell_transcript.c); the command-history store lives in shell_core.c and is
 * reached through shell_core_internal.h. */

/* UART console */
static SemaphoreHandle_t s_uart_console_lock;
static bool s_uart_console_running;
static TaskHandle_t s_uart_console_task_handle;
/* Nesting depth of shell_uart_console_rx_begin()/rx_end(): while non-zero the
 * console's raw byte stream belongs to a binary transfer and nothing else may
 * write to it. BOTH mirrors honour the gate: the TUI serial mirror
 * (tui_mirror_rows()) checks it before emitting rows, and the transcript /
 * prompt path drops the text inside shell_uart_console_write_text() under
 * s_uart_console_lock. */
static volatile int s_console_rx_suspended;
/* Timestamp (us) of the first "disconnected" observation in the current streak;
 * 0 while the SOF monitor reports connected. Used to tolerate transient false
 * disconnects without blocking on-device when no host is attached. */
static int64_t s_mirror_disconnected_since_us;
/* True only after shell_uart_console_start() has fully installed the
 * USB-Serial/JTAG driver (TX mux included) and the console lock. Early LVGL
 * UI timers can write the boot banner before that point; mirroring then hits
 * usb_serial_jtag_write_bytes() with a NULL TX mux (assert in
 * xQueueSemaphoreTake) even though the driver's installed flag is already set. */
static volatile bool s_uart_mirror_ready;

/* USB-Serial/JTAG driver ring sizes. The default console ring is tiny
 * (256 bytes) and silently drops input whenever a host bursts faster than the
 * reader drains it; these larger rings make serial input (including the
 * `receive` binary transfer) lossless. Sizes are kept modest because the rings
 * live in internal RAM, which the WiFi/SDIO transport mempool also needs. */
#define SHELL_USJ_RX_BUFFER_BYTES 8192
#define SHELL_USJ_TX_BUFFER_BYTES 4096

/* Serializes command submissions coming from the serial console */
static SemaphoreHandle_t s_shell_command_lock;

/* Interactive keypress wait: queue fed by every input source */
static QueueHandle_t s_key_queue;
static volatile bool s_key_wait_active;
/* Polling key waits (`choice /T:key,0`) stay active across batch frames so a
 * key pressed between polls is not routed to the shell input line or dropped
 * by the next begin(). The poll cancels itself after this idle window. */
#define SHELL_KEY_POLL_TIMEOUT_TICKS pdMS_TO_TICKS(250)
static volatile bool s_key_wait_poll;
static volatile uint32_t s_key_wait_poll_last_tick;
static TimerHandle_t s_key_poll_timer;

/* The poll must expire on time, not on the next key: the only other caller of
 * shell_key_wait_poll_tick() is the input path, so a batch app that stops
 * polling with no further key (GFXTOOL's bounce leg, then `list`) left the
 * wait active forever and the next modal never received a key. A 100 ms
 * FreeRTOS timer releases it 250 ms after the last keepalive; the game loop
 * calls choice every ~23 ms, so a live poll is never cut short. */
static void shell_key_poll_timer_cb(TimerHandle_t timer)
{
    (void)timer;
    shell_key_wait_poll_tick();
}

/* One raw input path: bounded rings + the single TUI-installed sink. */
#define SHELL_RAW_EVENT_RING 16u
#define SHELL_RAW_KEY_RING   32u
static tui_raw_input_event_t s_raw_ring[SHELL_RAW_EVENT_RING];
static volatile unsigned s_raw_head;
static volatile unsigned s_raw_count;
static volatile char s_raw_keys[SHELL_RAW_KEY_RING];
static volatile unsigned s_raw_key_head;
static volatile unsigned s_raw_key_count;
static tui_raw_input_cb_t s_raw_sink;
static void *s_raw_sink_ctx;
static portMUX_TYPE s_raw_lock = portMUX_INITIALIZER_UNLOCKED;
/* Batch-file execution flag, maintained by the batch engine (see shell.h). */
static bool s_batch_active;
/* Runtime prompt template set by the `prompt` command */
static char s_prompt_template[SHELL_PROMPT_TEMPLATE_BYTES] = P4_CONFIG_PROMPT_DEFAULT_TEMPLATE;
/* Session title set by the `title` command (empty until set) */
static char s_title[SHELL_TITLE_BYTES] = "";

/* Boot timestamp */
static int64_t s_boot_timestamp_us;

/* Command module operations, registered by command_init(); the table is
 * defined in shell_core.c (see shell_core_internal.h). */

/* ========================================================================
 * COMMAND MODULE HOOKS
 * ======================================================================== */

void shell_register_command_ops(const shell_command_ops_t *ops)
{
    if (ops == NULL) {
        memset(&shell_core_command_ops, 0, sizeof(shell_core_command_ops));
        return;
    }

    shell_core_command_ops = *ops;
}

/**
 * Current working directory as seen by the shell core.
 * Falls back to the SD mount point before command_init() registers its ops.
 */
static const char *shell_current_cwd(void)
{
    if (shell_core_command_ops.get_cwd == NULL) {
        return BSP_SD_MOUNT_POINT;
    }

    return shell_core_command_ops.get_cwd();
}

/* ========================================================================
 * FORWARD DECLARATIONS
 * ======================================================================== */

static void shell_async_transcript_flush_cb(void *user_data);
static void shell_uart_console_task(void *arg);
static void shell_prompt_expand(char *output, size_t output_size, bool allow_escape);
/* Defined with the click-region table below; the model sink calls it for every
 * plain append. */
void shell_transcript_update_anchor_position(const char *text);

/* ========================================================================
 * TRANSCRIPT MANAGEMENT
 * ======================================================================== */

/**
 * Format a value wrapped in a colour spec into a caller buffer, converting
 * the `@`-specifiers to real SGR escapes. The result is safe to hand to
 * shell_transcript_appendf_ansi() as a %s argument: ansi_vformat() will not
 * touch the already-converted bytes, ansi_strip_to_plain() (used for the LVGL
 * transcript) strips the real escapes back to plain text, and the UART console
 * renders the escapes as colour. Without this helper, callers that pass a
 * coloured value as a %s argument would emit the literal "@G...@R" markers.
 *
 * @param buf       Caller-provided output buffer.
 * @param buf_size  Size of @p buf.
 * @param colour    Palette macro for the value (e.g. SH_OK).
 * @param value     Plain text to colour.
 * @return Pointer to @p buf.
 */
static const char *shell_colour_value(char *buf, size_t buf_size, const char *colour, const char *value)
{
    char spec[P4_CONFIG_ANSI_BUFFER_BYTES];

    if (buf == NULL || buf_size == 0) {
        return buf;
    }

    snprintf(spec, sizeof(spec), "%s%s%s", colour, value != NULL ? value : "", SH_RST);
    ansi_format(buf, buf_size, spec);
    return buf;
}

/* ========================================================================
 * TRANSCRIPT LABEL (LVGL view)
 * ========================================================================
 * Everything below is the on-screen half: staging the ANSI scrollback into
 * the window manager, and batching repaints across a burst of appends.
 */

/**
 * Repaint the transcript label from the ANSI transcript buffer, converting
 * the real SGR escapes into LVGL recolor markup so colours render on screen.
 * No LVGL calls happen here: the copy into the window manager's staging buffer
 * is guarded by the manager's own staging mutex (bugs.md F26), so this runs on
 * the command worker without the port lock. Caller holds the buffer lock.
 */
static void shell_transcript_update_label(void)
{
    lv_obj_t *transcript = windows_get_transcript();

    if (transcript == NULL) {
        return;
    }

    /* While the transcript is hidden (a gfx canvas, TUI, or full-screen app
     * covers it), skip the staging copy + span rebuild: nothing is visible,
     * and doing it per batch line is what made batch/canvas apps slow down as
     * the transcript grew (each line copied the whole up-to-64 KB buffer).
     * Remember to repaint once when it becomes visible again. */
    if (windows_transcript_is_hidden()) {
        s_transcript_repaint_pending = true;
        return;
    }
    s_transcript_repaint_pending = false;

    /* windows_set_transcript_text_len() stages the raw ANSI text (with the
     * scrollback epoch so the render can append incrementally) and hands the
     * widget work to the LVGL task's coalesced apply timer. */
    windows_set_transcript_text_len(shell_transcript_get_ansi_from(0),
                                    shell_transcript_get_ansi_length(),
                                    shell_transcript_model_epoch());
}

/**
 * Repaint the transcript once it is visible again after a hidden-skip. Called
 * from the header poll (LVGL task) so an app that hides the transcript and
 * prints nothing on exit still restores it.
 */
static void shell_transcript_repaint_if_pending(void)
{
    if (!s_transcript_repaint_pending || windows_transcript_is_hidden()) {
        return;
    }
    s_transcript_defer_dirty = true;
    shell_transcript_flush_now();
}

void shell_transcript_defer_begin(void)
{
    s_transcript_defer_depth++;
}

void shell_transcript_flush_now(void)
{
    if (!s_transcript_defer_dirty) {
        return;
    }
    s_transcript_defer_dirty = false;
    s_transcript_last_flush_us = esp_timer_get_time();
    /* Explicit synchronization point (segment end, key waits, screenshots):
     * stage and then run the repaint while holding the port lock, so the
     * caller can render immediately and sees exactly this content. The
     * per-append paths do NOT take this lock (bugs.md F26); only these
     * flushes pay the synchronous apply. Strict order PORT outer, buffer
     * inner. */
    if (windows_get_transcript() != NULL) {
        lvgl_port_lock(0);
        shell_transcript_model_lock();
        shell_transcript_update_label();
        shell_transcript_model_unlock();
        windows_transcript_sync_apply();
        lvgl_port_unlock();
    }
}

void shell_transcript_defer_end(void)
{
    if (s_transcript_defer_depth > 0) {
        s_transcript_defer_depth--;
    }
    if (s_transcript_defer_depth > 0) {
        return;
    }
    /* Segment end: stage the final text but do NOT block for the repaint - the
     * LVGL apply timer consumes it within one tick (bugs.md F26). Consumers
     * that truly need the widgets updated right now (screenshot, key waits,
     * visible-again repaint) call shell_transcript_flush_now() explicitly. */
    if (!s_transcript_defer_dirty) {
        return;
    }
    s_transcript_defer_dirty = false;
    s_transcript_last_flush_us = esp_timer_get_time();
    if (windows_get_transcript() != NULL) {
        shell_transcript_model_lock();
        shell_transcript_update_label();
        shell_transcript_model_unlock();
    }
}

/**
 * Label-update entry point for transcript appends. Outside a deferral window
 * this repaints immediately (historical behavior); inside one it marks the
 * label dirty and repaints at most every P4_CONFIG_TRANSCRIPT_FLUSH_MS, so a
 * burst of lines costs O(1) span rebuilds instead of O(lines) while staying
 * live for slow printers. Takes the buffer lock (the ANSI text must stay
 * consistent while staged); no LVGL port lock is taken on the append path
 * (bugs.md F26).
 */
static void shell_transcript_maybe_update_label(void)
{
    bool immediate = (s_transcript_defer_depth == 0 || s_transcript_defer_bypass);

    if (!immediate) {
        s_transcript_defer_dirty = true;
        if (esp_timer_get_time() - s_transcript_last_flush_us <
            (int64_t)P4_CONFIG_TRANSCRIPT_FLUSH_MS * 1000) {
            return;
        }
        /* Time rule fired: repaint below; dirty stays set so the segment end
         * still reconciles anything appended after this repaint. */
    }
    if (windows_get_transcript() != NULL) {
        shell_transcript_model_lock();
        shell_transcript_update_label();
        shell_transcript_model_unlock();
    }
    s_transcript_last_flush_us = esp_timer_get_time();
}

/* ========================================================================
 * TRANSCRIPT MODEL SINK
 * ========================================================================
 * The model (shell_transcript.c) owns the scrollback buffers and calls these
 * hooks only when they are installed. Registration happens in shell_init().
 * Each body is exactly the code the model used to call inline, at exactly the
 * same point in the append path, so the target keeps the same text, the same
 * ordering and the same flush points. With no sink installed (host tests) the
 * model just fills its buffers: no fake view exists anywhere.
 */

/** Before an append: reclaim scrollback from the internal heap if it is low. */
static void shell_transcript_sink_on_pressure(void *ctx)
{
    (void)ctx;
    shell_transcript_guard_internal();
}

/** After text landed: stage/schedule the LVGL label repaint. */
static void shell_transcript_sink_on_append(void *ctx)
{
    (void)ctx;
    shell_transcript_maybe_update_label();
}

/** Plain text landed: advance the click-region anchor row/column tracker. */
static void shell_transcript_sink_on_text(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    (void)len;   /* text is NUL-terminated */
    shell_transcript_update_anchor_position(text);
}

/** Mirror the appended bytes to the USB-Serial-JTAG console. */
static void shell_transcript_sink_on_mirror(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    (void)len;   /* text is NUL-terminated */
    shell_uart_console_write_text(text);
}

/* Staged async append; defined with the rest of the staging machinery below. */
static void shell_async_transcript_schedule_text(const char *text);

/** Deferred append requested by the hardware-free model (shell_log.c). */
static void shell_transcript_sink_on_schedule(void *ctx, const char *text)
{
    (void)ctx;
    shell_async_transcript_schedule_text(text);
}

static const shell_transcript_sink_t s_transcript_sink = {
    .on_pressure = shell_transcript_sink_on_pressure,
    .on_append = shell_transcript_sink_on_append,
    .on_text = shell_transcript_sink_on_text,
    .on_mirror = shell_transcript_sink_on_mirror,
    .on_schedule = shell_transcript_sink_on_schedule,
};

/* The semantic print helpers (shell_print_heading/field/ok/error/...) live
 * in the hardware-free shell_print.c: they only format a line through the
 * ANSI builder and hand it to shell_transcript_append_ansi(), so they need
 * no LVGL, display, USB or board state. */

/**
 * Stage text in the async buffer, dropping the oldest bytes when full.
 * Caller must hold s_async_transcript_lock.
 */
static void shell_async_transcript_append_pending(const char *text)
{
    size_t text_len;

    if (text == NULL) {
        return;
    }

    text_len = strlen(text);
    if (text_len == 0) {
        return;
    }

    /* A single message larger than the buffer keeps only its tail. */
    if (text_len >= sizeof(s_async_transcript)) {
        text += text_len - (sizeof(s_async_transcript) - 1);
        text_len = strlen(text);
        s_async_transcript_len = 0;
        s_async_transcript[0] = '\0';
    }

    /* Prefer dropping the oldest staged bytes over dropping the newest
     * message, so the most recent module output always reaches the user. */
    if (s_async_transcript_len + text_len + 1 >= sizeof(s_async_transcript)) {
        size_t drop = s_async_transcript_len + text_len + 1 - sizeof(s_async_transcript);

        if (drop >= s_async_transcript_len) {
            s_async_transcript_len = 0;
            s_async_transcript[0] = '\0';
        } else {
            memmove(s_async_transcript, s_async_transcript + drop, s_async_transcript_len - drop);
            s_async_transcript_len -= drop;
            s_async_transcript[s_async_transcript_len] = '\0';
        }
    }

    if (s_async_transcript_len + text_len + 1 >= sizeof(s_async_transcript)) {
        text_len = sizeof(s_async_transcript) - s_async_transcript_len - 1;
    }

    memcpy(s_async_transcript + s_async_transcript_len, text, text_len);
    s_async_transcript_len += text_len;
    s_async_transcript[s_async_transcript_len] = '\0';
}

/**
 * Stage already-formatted text and queue (at most) one flush.
 *
 * Shared by the view's own appendf helpers and the sink's `on_schedule`
 * callback, so the async staging/flush ordering is identical no matter which
 * path produced the line.
 */
static void shell_async_transcript_schedule_text(const char *text)
{
    bool queue_flush = false;

    if (text == NULL || text[0] == '\0') {
        return;
    }

    portENTER_CRITICAL(&s_async_transcript_lock);
    shell_async_transcript_append_pending(text);
    if (!s_async_transcript_flush_queued && s_async_transcript_len > 0) {
        s_async_transcript_flush_queued = true;
        queue_flush = true;
    }
    portEXIT_CRITICAL(&s_async_transcript_lock);

    if (queue_flush) {
        /* The flush callback touches LVGL (the transcript label). Before the
         * UI exists - unit tests, or very early boot - there is no widget, so
         * lv_async_call would allocate from an uninitialized LVGL heap. Flush
         * synchronously instead: the transcript buffers are RAM-backed and the
         * append path is NULL-safe, so the output still lands. */
        if (windows_get_transcript() == NULL) {
            shell_async_transcript_flush_cb(NULL);
        } else {
            /* This helper runs on the command worker (and on HID/event tasks),
             * not on the LVGL task. lv_async_call() creates a one-shot timer
             * and mutates LVGL's global timer list; with CONFIG_LV_OS_NONE the
             * lv_lock() inside it is a no-op. Without the port mutex a concurrent
             * lv_timer_handler can walk a half-updated list and later jump
             * through a freed callback (F53: MEPC 0xcececece). The port mutex is
             * recursive, so an LVGL-task caller stays safe. */
            bool queued = false;
            if (lvgl_port_lock(portMAX_DELAY)) {
                queued = (lv_async_call(shell_async_transcript_flush_cb, NULL)
                          == LV_RESULT_OK);
                lvgl_port_unlock();
            }
            if (!queued) {
                portENTER_CRITICAL(&s_async_transcript_lock);
                s_async_transcript_flush_queued = false;
                portEXIT_CRITICAL(&s_async_transcript_lock);
                ESP_LOGW(SHELL_TAG, "Failed to queue transcript flush");
            }
        }
    }
}

void shell_schedule_transcript_appendf(const char *format, ...)
{
    char buffer[512];
    va_list args;

    if (format == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    shell_async_transcript_schedule_text(buffer);
}

void shell_schedule_transcript_appendf_ansi(const char *format, ...)
{
    char buffer[512];
    va_list args;

    if (format == NULL) {
        return;
    }

    va_start(args, format);
    ansi_vformat(buffer, sizeof(buffer), format, args);
    va_end(args);

    shell_async_transcript_schedule_text(buffer);
}

static void shell_async_transcript_flush_cb(void *user_data)
{
    char *pending = NULL;
    bool requeue = false;

    (void)user_data;

    /* Drain the staging buffer under the critical section, then append
     * outside it so LVGL work never runs with interrupts masked. The
     * scratch copy is heap-allocated: it can be up to
     * SHELL_ASYNC_TRANSCRIPT_BYTES, which is far too large for the main task
     * stack when this callback runs synchronously before the UI exists, and
     * wasteful on the LVGL task stack in the normal async path. */
    portENTER_CRITICAL(&s_async_transcript_lock);
    if (s_async_transcript_len == 0) {
        s_async_transcript_flush_queued = false;
        portEXIT_CRITICAL(&s_async_transcript_lock);
        return;
    }

    pending = malloc(s_async_transcript_len + 1);
    if (pending == NULL) {
        /* Cannot drain now; leave the staged text intact and drop the flush
         * request so the next append schedules a fresh flush. */
        s_async_transcript_flush_queued = false;
        portEXIT_CRITICAL(&s_async_transcript_lock);
        return;
    }
    memcpy(pending, s_async_transcript, s_async_transcript_len + 1);
    s_async_transcript_len = 0;
    s_async_transcript[0] = '\0';
    s_async_transcript_flush_queued = false;
    portEXIT_CRITICAL(&s_async_transcript_lock);

    /* Background output stays live even while a worker command defers its
     * own repaints (OTA progress, Wi-Fi events). */
    s_transcript_defer_bypass = true;
    if (ansi_contains_escapes(pending)) {
        shell_transcript_append_ansi(pending);
    } else {
        shell_transcript_append_text(pending);
    }
    s_transcript_defer_bypass = false;
    free(pending);
    shell_history_transcript_scroll_to_end();

    /* Producers may have staged more text while we were appending. */
    portENTER_CRITICAL(&s_async_transcript_lock);
    if (s_async_transcript_len > 0 && !s_async_transcript_flush_queued) {
        s_async_transcript_flush_queued = true;
        requeue = true;
    }
    portEXIT_CRITICAL(&s_async_transcript_lock);

    if (requeue) {
        if (windows_get_transcript() == NULL) {
            /* Still no UI: drain synchronously. The scratch is now heap, so
             * the recursion is stack-light; it terminates as soon as the
             * staging buffer empties. */
            shell_async_transcript_flush_cb(NULL);
        } else if (lv_async_call(shell_async_transcript_flush_cb, NULL) != LV_RESULT_OK) {
            portENTER_CRITICAL(&s_async_transcript_lock);
            s_async_transcript_flush_queued = false;
            portEXIT_CRITICAL(&s_async_transcript_lock);
            ESP_LOGW(SHELL_TAG, "Failed to queue transcript flush");
        }
    }
}

void shell_transcript_reset(void)
{
    lv_obj_t *transcript = windows_get_transcript();

    /* Lock order PORT outer, buffer inner (strict everywhere): the model's
     * recursive scrollback lock nests inside the port lock, exactly as the
     * inline buffer clear used to. */
    if (transcript != NULL) {
        lvgl_port_lock(0);
    }
    shell_transcript_model_clear();
    /* Content was replaced, not appended: no pending repaint can be valid. */
    s_transcript_defer_dirty = false;

    if (transcript != NULL) {
        windows_set_transcript_text("");
        lvgl_port_unlock();
    }
    /* The content is gone: stale link/click targets must not survive `cls`
     * and fire a command from a previous screen (s10 link activation after
     * the display/editor suites). Resets the anchor row/column too. */
    shell_transcript_clear_click_regions();
}

/**
 * Reclaim internal heap from the transcript scrollback when the DMA-capable
 * heap runs low.
 *
 * The on-screen span group holds its coloured history as LVGL span objects
 * whose per-span overhead lives in the internal heap. Over a long session
 * that accumulation can starve the heap until a tiny stdio allocation (a
 * newlib FILE lock mutex created by printf) fails and aborts the board. When
 * free internal RAM drops below P4_CONFIG_TRANSCRIPT_INTERNAL_TRIM_BYTES,
 * drop the oldest half of the text buffers and free the corresponding spans
 * synchronously, keeping the heap above the failure floor.
 *
 * Called at the start of command execution (before any printf of that
 * command) so the reclaimed memory is available before output is emitted.
 */
/* Consecutive-trim rate limit: at most one trim per window, so a burst of
 * appends cannot trim on every line (each trim forces a span rebuild, which
 * is the visible flicker). */
#define SHELL_TRIM_MIN_INTERVAL_US   (2000000LL)
/* Severe-pressure floor: below this, trim harder to guarantee progress. */
#define SHELL_TRIM_SEVERE_BYTES      (8192)

static size_t s_transcript_trim_count = 0;
static int64_t s_transcript_last_trim_us = 0;

size_t shell_transcript_trim_count(void)
{
    return s_transcript_trim_count;
}

/* Defined with the click-region table below; rebases link rows after a trim. */
static void shell_click_regions_trim(int dropped_lines);

void shell_transcript_guard_internal(void)
{
    size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    int64_t now_us = esp_timer_get_time();
    size_t keep;
    size_t dropped_lines = 0;

    /* Span/struct overhead lives in the internal heap and can exhaust it to
     * the point where a newlib lock allocation aborts, so the guard keys on
     * free internal RAM only. It deliberately does NOT key on the DMA pool:
     * the Tab5's DMA-capable internal heap is tiny even when idle (e.g.
     * mem.dma.largest ~1 KB) and trimming spans does not hand it back, so a
     * DMA trigger would trim continuously for no benefit. `crypt` handles a
     * short DMA pool itself via the software fallback (bugs.md F23); see
     * `mem.dma.largest` for that health metric. */
    if (free_internal >= P4_CONFIG_TRANSCRIPT_INTERNAL_TRIM_BYTES) {
        return;
    }

    /* Rate-limit: one trim per window is enough; the freed spans cover the
     * burst that follows. Without this, every append in a long listing
     * re-trims, re-logs, and re-rebuilds spans (the flicker + log spam).
     * Under severe pressure (below the 8 KB floor) the rate limit is bypassed:
     * a fast batch/pkg burst could otherwise exhaust the heap in <2 s and
     * abort in newlib __sfp before the next scheduled trim (F53). */
    if (now_us - s_transcript_last_trim_us < SHELL_TRIM_MIN_INTERVAL_US &&
        free_internal >= SHELL_TRIM_SEVERE_BYTES) {
        return;
    }
    s_transcript_last_trim_us = now_us;

    /* Lock order is LVGL-port outer, buffer inner (strict everywhere: flush,
     * reset, and this guard). The widget tail below needs the port lock;
     * buffer surgery needs the model's scrollback lock. Callers hold no
     * locks. */
    if (!lvgl_port_lock(0)) {
        return;
    }
    shell_transcript_model_lock();

    /* Gentle trim: keep the newest three quarters so a single trim rarely
     * repeats; only under severe internal pressure fall back to keeping
     * half. A DMA-largest shortfall alone trims gently: the software crypto
     * fallback (bugs.md F23) no longer needs the DMA pool, so scrollback
     * is preserved while span pressure is still relieved. */
    if (free_internal < SHELL_TRIM_SEVERE_BYTES) {
        keep = P4_CONFIG_TRANSCRIPT_BYTES / 2;
    } else {
        keep = (P4_CONFIG_TRANSCRIPT_BYTES * 3) / 4;
    }
    if (keep < 512) keep = 512;

    /* The model drops the bytes and reports how many rows disappeared, so
     * click/link regions can be rebased instead of firing a command from a
     * different row. */
    dropped_lines = shell_transcript_model_trim_oldest(keep);

    /* Sync the staging buffer to the newly-trimmed ANSI transcript BEFORE
     * trimming spans. Otherwise windows_transcript_trim() works on stale
     * content, and the subsequent shell_transcript_update_label() overwrites
     * it again, causing a full span rebuild (blue flash). */
    windows_set_transcript_text_len(shell_transcript_get_ansi_from(0),
                                    shell_transcript_get_ansi_length(),
                                    shell_transcript_model_epoch());
    windows_transcript_trim();
    shell_transcript_model_unlock();
    lvgl_port_unlock();

    shell_click_regions_trim((int)dropped_lines);
    s_transcript_trim_count++;
}

void shell_history_transcript_scroll_to_end(void)
{
    /* The transcript label is owned by the LVGL task; the window manager
     * scrolls it directly under lvgl_port_lock. */
    windows_scroll_transcript_to_end();
}

void shell_force_transcript_scroll_to_end(void)
{
    /* Command submission: jump to the newest output even if the user was
     * reading earlier history. Deferred to the LVGL task by the window
     * manager's coalesced repaint. */
    windows_force_scroll_transcript_to_end();
}

/* ========================================================================
 * APP MODE (screen save/restore + full-screen surface)
 * ========================================================================
 * A clean way for batch files (the `appmode` command) and native apps (the
 * applib `app_mode_enter`/`app_mode_exit`) to take over the shell: the current
 * transcript is saved, the shell input widgets can be hidden for a full-screen
 * app surface, and on exit the saved screen is restored. The implementation
 * lives here (below both batch and applib) so nothing is duplicated.
 */

static bool s_app_mode_full_screen = false;

/** Save the current transcript (ANSI form, colours preserved) into a heap
 *  buffer. Returns NULL when the transcript is empty or on allocation failure. */
char *shell_screen_save(void)
{
    size_t length;
    char *copy;

    /* Snapshot atomically: an async append mid-copy would tear the text. */
    shell_transcript_model_lock();
    length = shell_transcript_get_ansi_length();
    if (length == 0) {
        shell_transcript_model_unlock();
        return NULL;
    }
    copy = malloc(length + 1);
    if (copy == NULL) {
        shell_transcript_model_unlock();
        return NULL;
    }
    memcpy(copy, shell_transcript_get_ansi_from(0), length + 1);
    shell_transcript_model_unlock();
    return copy;
}

/** Clear the transcript and re-append the saved screen (no-op on NULL). */
void shell_screen_restore(const char *saved)
{
    shell_transcript_reset();
    if (saved != NULL && saved[0] != '\0') {
        shell_transcript_append_ansi(saved);
    }
}

/** Release a screen copy from `shell_screen_save`. */
void shell_screen_discard(char *saved)
{
    free(saved);
}

/**
 * Enter app mode. With @p full_screen the shell input widgets (input line and
 * the prev/next/scroll buttons) are hidden so the transcript becomes a clean
 * app surface; the on-screen keyboard can still be shown for app input. The
 * caller saves the screen first with `shell_screen_save`.
 */
void shell_app_mode_enter(bool full_screen)
{
    /* Background workers share the one screen: entering app mode here
     * would hide the main task's widgets, so refuse silently (the batch
     * `appmode` verb reports it; native applib apps just render inline). */
    if (shell_is_background_task()) {
        return;
    }
    if (s_app_mode_full_screen) {
        return;
    }
    if (full_screen) {
        /* Only touch LVGL when the window manager is up (transcript is
         * created during windows_init); before that the flag just tracks
         * that app mode was entered. */
        if (windows_get_transcript() != NULL) {
            lvgl_port_lock(0);
            windows_enter_app_mode();
            lvgl_port_unlock();
        }
    }
    s_app_mode_full_screen = true;
}

/** Leave app mode and restore the shell input widgets. */
void shell_app_mode_exit(void)
{
    if (!s_app_mode_full_screen) {
        return;
    }
    if (windows_get_transcript() != NULL) {
        lvgl_port_lock(0);
        windows_exit_app_mode();
        lvgl_port_unlock();
    }
    s_app_mode_full_screen = false;
}

/** Whether the shell is currently in (full-screen) app mode. */
bool shell_app_mode_active(void)
{
    return s_app_mode_full_screen;
}

/* ========================================================================
 * COMMAND HISTORY RECALL
 * ======================================================================== */

/* The store, its byte accounting and the search matcher live in
 * shell_core.c; what raises the recall cursor here is the LVGL input
 * line, which only this file can paint. */
void shell_recall_history(int direction)
{
    char *current_input = malloc(SHELL_COMMAND_BYTES);

    if (shell_core_command_history_count == 0 || current_input == NULL) {
        free(current_input);
        return;
    }

    shell_extract_input_text(current_input, SHELL_COMMAND_BYTES);

    if (shell_core_command_history_cursor < 0) {
        /* Entering recall: remember what the user was typing. */
        snprintf(shell_core_history_draft, sizeof(shell_core_history_draft), "%s", current_input);
        if (direction < 0) {
            shell_core_command_history_cursor = (int)shell_core_command_history_count - 1;
        } else {
            free(current_input);
            return;
        }
    } else {
        shell_core_command_history_cursor += direction;
        if (shell_core_command_history_cursor < 0 ||
            shell_core_command_history_cursor >= (int)shell_core_command_history_count) {
            /* Walked off either end: restore the saved draft. */
            shell_core_command_history_cursor = -1;
            shell_input_line_set_text(shell_core_history_draft);
            free(current_input);
            return;
        }
    }

    shell_input_line_set_text(shell_core_command_history[shell_core_command_history_cursor]);
    free(current_input);
}

const char *shell_get_history_draft(void)
{
    return shell_core_history_draft;
}

void shell_reset_history_cursor(void)
{
    shell_core_command_history_cursor = -1;
    shell_core_history_draft[0] = '\0';
}

/* ========================================================================
 * INPUT LINE
 * ========================================================================
 * The LVGL input line always renders the shell prompt as a literal prefix.
 * These helpers are the single place that knows about that contract, so the
 * prompt can never be corrupted by editing or history recall.
 *
 * Because the `prompt` command can change the template at runtime, the prefix
 * currently painted on the widget is snapshotted here whenever the text is
 * set. Extraction and repair compare against that snapshot rather than
 * re-rendering, so a template or path change between two events can never
 * make the shell mis-parse what the user typed.
 */

static char s_input_line_prompt[SHELL_PROMPT_RENDER_BYTES] = SHELL_PROMPT;

/**
 * Render the active prompt into a single-line form fit for an LVGL textarea.
 * Control characters produced by `$_` or `$e` collapse to spaces because the
 * widget is one line and cannot render them.
 */
static void shell_input_line_render_prompt(char *output, size_t output_size)
{
    const char *rendered = shell_prompt_render_plain();
    size_t index;

    if (output == NULL || output_size == 0) {
        return;
    }

    snprintf(output, output_size, "%s", rendered != NULL ? rendered : SHELL_PROMPT);

    for (index = 0; output[index] != '\0'; index++) {
        if ((unsigned char)output[index] < 0x20) {
            output[index] = ' ';
        }
    }

    if (output[0] == '\0') {
        snprintf(output, output_size, "%s", SHELL_PROMPT);
    }
}

void shell_input_line_set_text(const char *command_text)
{
    char *buffer = malloc(SHELL_PROMPT_RENDER_BYTES + SHELL_COMMAND_BYTES);
    const char *safe_command = command_text != NULL ? command_text : "";
    lv_obj_t *input_line = windows_get_input_line();

    if (input_line == NULL) {
        free(buffer);
        return;
    }
    if (buffer == NULL) {
        return;
    }

    /* The input line is LVGL-backed state; serialize with the render cycle
     * the same way the transcript appends do. The mutex is recursive, so the
     * LVGL event path (which already holds it) nests without deadlock. */
    lvgl_port_lock(0);

    /* Snapshot the prefix actually painted so extraction stays exact. */
    shell_input_line_render_prompt(s_input_line_prompt, sizeof(s_input_line_prompt));

    snprintf(buffer, SHELL_PROMPT_RENDER_BYTES + SHELL_COMMAND_BYTES,
             "%s%s", s_input_line_prompt, safe_command);
    lv_textarea_set_text(input_line, buffer);
    lv_textarea_set_cursor_pos(input_line, LV_TEXTAREA_CURSOR_LAST);
    lvgl_port_unlock();
    free(buffer);
}

void shell_input_line_reset(void)
{
    /* Re-entrancy guard: lv_textarea_set_text() fires LV_EVENT_VALUE_CHANGED,
     * and the input-line handler resets the line again while a keypress wait is
     * active (pause/choice/more). Without this guard that ping-pongs
     * indefinitely and overflows the LVGL task stack (the "Stack protection
     * fault" crash when pressing OK on the OSK mid-prompt). */
    static bool resetting;

    if (resetting) {
        return;
    }
    resetting = true;
    shell_input_line_set_text("");
    resetting = false;
}

void shell_extract_input_text(char *output, size_t output_size)
{
    lv_obj_t *input_line;
    const char *text;

    if (output == NULL || output_size == 0) {
        return;
    }

    /* The port lock asserts when LVGL is not up (unit tests, early boot),
     * so only take it when the widget exists — a NULL widget also implies
     * no port, matching the transcript/input-line convention. The mutex is
     * recursive, so the LVGL event path nests without deadlock, and the
     * textarea pointer stays valid for the whole locked region. */
    input_line = windows_get_input_line();
    if (input_line == NULL) {
        output[0] = '\0';
        return;
    }
    lvgl_port_lock(0);
    text = lv_textarea_get_text(input_line);

    if (text == NULL) {
        output[0] = '\0';
        lvgl_port_unlock();
        return;
    }

    /* Cache prompt lengths so each is computed once instead of twice (once for
     * strncmp, once for the pointer offset). */
    size_t prompt_len = strlen(s_input_line_prompt);
    size_t fallback_len = strlen(SHELL_PROMPT);

    if (strncmp(text, s_input_line_prompt, prompt_len) == 0) {
        snprintf(output, output_size, "%s", text + prompt_len);
    } else if (strncmp(text, SHELL_PROMPT, fallback_len) == 0) {
        /* Fall back to the compile-time prompt so a template change that
         * lands between the set and the submit still parses correctly. */
        snprintf(output, output_size, "%s", text + fallback_len);
    } else {
        snprintf(output, output_size, "%s", text);
    }
    lvgl_port_unlock();

    shell_trim(output);
}

void shell_input_line_repair_prompt(const char *text)
{
    char *repaired = malloc(SHELL_COMMAND_BYTES);
    const char *user_text;
    size_t prompt_len;
    size_t text_len;
    size_t common = 0;

    if (repaired == NULL) {
        return;
    }
    if (text == NULL) {
        free(repaired);
        return;
    }

    /* Nothing to repair while the prompt prefix is intact. */
    if (strncmp(text, s_input_line_prompt, strlen(s_input_line_prompt)) == 0) {
        free(repaired);
        return;
    }

    prompt_len = strlen(s_input_line_prompt);
    text_len = strlen(text);
    while (common < prompt_len && common < text_len && s_input_line_prompt[common] == text[common]) {
        common++;
    }

    if (common > 0 && common < prompt_len) {
        /* Prompt partially deleted: skip whatever prompt characters remain. */
        user_text = text + common;
        while (*user_text == ' ') {
            user_text++;
        }
    } else {
        /* Prompt fully deleted (or never matched): treat all of it as input. */
        user_text = text;
    }

    snprintf(repaired, SHELL_COMMAND_BYTES, "%s", user_text);
    shell_trim(repaired);
    shell_input_line_set_text(repaired);
    free(repaired);
}

void shell_input_line_paste(const char *text)
{
    lv_obj_t *input_line = windows_get_input_line();

    if (input_line == NULL || text == NULL) {
        return;
    }

    /* The input line is LVGL-backed state; serialize with the render cycle
     * the same way the transcript appends and input-line setters do. The
     * mutex is recursive, so the LVGL event path nests without deadlock.
     * add_text inserts at the cursor (DOS-style paste). */
    lvgl_port_lock(0);
    lv_textarea_add_text(input_line, text);
    lvgl_port_unlock();
}

/* ========================================================================
 * TRANSCRIPT CLICK REGIONS (for anchor command)
 * ======================================================================== */

#define SHELL_CLICK_REGION_MAX 32

typedef struct {
    char text[64];
    /* Heap-held (PSRAM-first) command line owned by this slot. It used to be
     * an inline char[P4_CONFIG_COMMAND_BYTES], which put ~128 KB of this table
     * (32 slots x 4 KB) in .bss, overflowed the internal DRAM region, and left
     * no room to place .sbss. */
    char *command;
    bool continue_line;
    int x, y;        /* Approximate position in transcript (line, col) */
    int len;         /* Text length */
    bool active;
    bool confirm;    /* Tap-confirm gate: first tap previews, second runs */
} shell_click_region_t;

static shell_click_region_t s_click_regions[SHELL_CLICK_REGION_MAX];
static int s_click_region_count = 0;

/**
 * Store @p command in one click-region slot (heap copy, PSRAM-first).
 * On allocation failure the slot is left unchanged and false is returned, so
 * the caller can decline to claim the slot.
 */
static bool shell_click_region_set_command(shell_click_region_t *region, const char *command)
{
    char *copy = p4heap_strdup_psram(command);

    if (copy == NULL) {
        return false;
    }
    free(region->command);
    region->command = copy;
    return true;
}

/* Pending tap-confirm: set by the first tap on a confirm-gated link, run by
 * the second tap on the same target (or `link open` / `ui link`). Any other
 * tap replaces it; running or clearing links drops it. No timer: the preview
 * line names the exact target, so staleness is visible, never surprising.
 * Heap-held (BSS stays lean for the boot heap window); NULL means disarmed. */
static char *s_link_pending_cmd = NULL;
static char s_link_pending_label[64];
static bool s_link_pending = false;

/* Track approximate cursor position for anchor placement */
static int s_anchor_line = 0;
static int s_anchor_col = 0;
static bool s_anchor_continue_line = false;

void shell_transcript_add_anchor_region(const char *text, const char *command, bool continue_line)
{
    if (text == NULL || command == NULL || s_click_region_count >= SHELL_CLICK_REGION_MAX) {
        return;
    }

    shell_click_region_t *r = &s_click_regions[s_click_region_count];

    if (!shell_click_region_set_command(r, command)) {
        return;
    }
    s_click_region_count++;
    strncpy(r->text, text, sizeof(r->text) - 1);
    r->text[sizeof(r->text) - 1] = '\0';
    r->continue_line = continue_line;
    r->x = s_anchor_col;
    r->y = s_anchor_line;
    r->len = (int)strlen(r->text);
    r->active = true;
    r->confirm = false;

    if (continue_line) {
        s_anchor_col += (int)strlen(text);
    } else {
        s_anchor_line++;
        s_anchor_col = 0;
    }
}

void shell_transcript_clear_click_regions(void)
{
    int i;

    /* Release every slot's heap command (all slots, not just the live ones,
     * so a partial add can never leak). */
    for (i = 0; i < SHELL_CLICK_REGION_MAX; i++) {
        free(s_click_regions[i].command);
        s_click_regions[i].command = NULL;
        s_click_regions[i].active = false;
    }
    s_click_region_count = 0;
    s_anchor_line = 0;
    s_anchor_col = 0;
    s_anchor_continue_line = false;
    s_link_pending = false;
    free(s_link_pending_cmd);
    s_link_pending_cmd = NULL;
    s_link_pending_label[0] = '\0';
}

/* A transcript trim removed the oldest @p dropped_lines rows. Shift the
 * surviving link rows so `ui link`/taps never fire a command from a different
 * row; links whose row is gone are deactivated. */
static void shell_click_regions_trim(int dropped_lines)
{
    int i;

    if (dropped_lines <= 0) {
        return;
    }
    for (i = 0; i < s_click_region_count; i++) {
        if (!s_click_regions[i].active) {
            continue;
        }
        s_click_regions[i].y -= dropped_lines;
        if (s_click_regions[i].y < 0) {
            s_click_regions[i].active = false;
        }
    }
    s_anchor_line -= dropped_lines;
    if (s_anchor_line < 0) {
        s_anchor_line = 0;
    }
}

static int shell_click_region_hit(int x, int y)
{
    int i;

    if (x < 0 || y < 0) {
        return -1;
    }
    for (i = 0; i < s_click_region_count; i++) {
        shell_click_region_t *r = &s_click_regions[i];
        if (!r->active) continue;

        /* Simple hit-test: check if click falls within the anchor text region */
        if (y == r->y && x >= r->x && x < r->x + r->len) {
            return i;
        }
    }
    return -1;
}

bool shell_transcript_hit_test(int x, int y, const char **action_out)
{
    int hit;

    if (action_out == NULL) {
        return false;
    }
    hit = shell_click_region_hit(x, y);
    if (hit < 0) {
        return false;
    }
    *action_out = s_click_regions[hit].command;
    return true;
}

bool shell_link_hit_test(int x, int y, const char **action_out,
                         const char **label_out, bool *confirm_out)
{
    int hit = shell_click_region_hit(x, y);

    if (hit < 0) {
        return false;
    }
    if (action_out != NULL) {
        *action_out = s_click_regions[hit].command;
    }
    if (label_out != NULL) {
        *label_out = s_click_regions[hit].text;
    }
    if (confirm_out != NULL) {
        *confirm_out = s_click_regions[hit].confirm;
    }
    return true;
}

int shell_link_count(void)
{
    int n = 0;
    int i;

    for (i = 0; i < s_click_region_count; i++) {
        if (s_click_regions[i].active) {
            n++;
        }
    }
    return n;
}

bool shell_link_get(int index, const char **label_out, const char **command_out)
{
    int n = 0;
    int i;

    if (index < 0) {
        return false;
    }
    for (i = 0; i < s_click_region_count; i++) {
        if (!s_click_regions[i].active) {
            continue;
        }
        if (n == index) {
            if (label_out != NULL) {
                *label_out = s_click_regions[i].text;
            }
            if (command_out != NULL) {
                *command_out = s_click_regions[i].command;
            }
            return true;
        }
        n++;
    }
    return false;
}

bool shell_link_gate_get(int index, bool *confirm_out)
{
    int n = 0;
    int i;

    if (index < 0) {
        return false;
    }
    for (i = 0; i < s_click_region_count; i++) {
        if (!s_click_regions[i].active) {
            continue;
        }
        if (n == index) {
            if (confirm_out != NULL) {
                *confirm_out = s_click_regions[i].confirm;
            }
            return true;
        }
        n++;
    }
    return false;
}

void shell_link_register(const char *label, const char *command)
{
    shell_click_region_t *r;

    if (label == NULL || command == NULL || label[0] == '\0' ||
        command[0] == '\0' || s_click_region_count >= SHELL_CLICK_REGION_MAX) {
        return;
    }
    r = &s_click_regions[s_click_region_count];
    if (!shell_click_region_set_command(r, command)) {
        return;
    }
    s_click_region_count++;
    snprintf(r->text, sizeof(r->text), "%s", label);
    r->continue_line = true;
    r->x = s_anchor_col;
    r->y = s_anchor_line;
    r->len = (int)strlen(r->text);
    r->active = true;
    r->confirm = true;
    s_anchor_col += r->len;
}

void shell_transcript_append_link(const char *label, const char *command)
{
    /* OSC 8 target + SH_LINK styled label: capable serial terminals render
     * a native hyperlink, the LVGL transcript keeps the underline + bright
     * cyan span (parsers drop the OSC bytes), and taps resolve through the
     * registered region. Heap buffers: the OSC target is a full command
     * line, far beyond any sane stack local on the LVGL task.
     *
     * These buffers are allocated from internal RAM (not PSRAM) because the
     * LVGL task may read the rendered transcript concurrently while the
     * worker task appends to it; PSRAM is inaccessible during flash writes
     * and can cause Load access faults when touched from the wrong core. */
    char *styled;
    char *out;
    char short_label[64];

    if (label == NULL || command == NULL || label[0] == '\0' ||
        command[0] == '\0') {
        return;
    }
    snprintf(short_label, sizeof(short_label), "%s", label);
    styled = heap_caps_malloc(256, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    out = heap_caps_malloc((size_t)P4_CONFIG_COMMAND_BYTES + 512u,
                           MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (styled == NULL || out == NULL) {
        free(styled);
        free(out);
        shell_link_register(short_label, command);
        shell_transcript_appendf_ansi(SH_LINK "%s" SH_RST, short_label);
        return;
    }
    /* ansi_vformat() takes a va_list, not varargs: passing the label directly
     * made it interpret the string bytes as a va_list and the first %s read
     * "slee"/"powe" as a pointer (load access fault on every `help <cmd>`). */
    ansi_format(styled, 256, SH_LINK "%s" SH_RST, short_label);
    snprintf(out, (size_t)P4_CONFIG_COMMAND_BYTES + 512u,
             ANSI_OSC8_OPEN_FMT "%s" ANSI_OSC8_CLOSE, command, styled);
    shell_link_register(short_label, command);
    shell_transcript_append_ansi(out);
    free(styled);
    free(out);
}

void shell_link_clear_pending(void)
{
    s_link_pending = false;
    free(s_link_pending_cmd);
    s_link_pending_cmd = NULL;
    s_link_pending_label[0] = '\0';
}

bool shell_link_pending_get(char *command_out, size_t command_size,
                            char *label_out, size_t label_size)
{
    if (!s_link_pending) {
        return false;
    }
    if (command_out != NULL && command_size > 0) {
        snprintf(command_out, command_size, "%s",
                 s_link_pending_cmd != NULL ? s_link_pending_cmd : "");
    }
    if (label_out != NULL && label_size > 0) {
        snprintf(label_out, label_size, "%s", s_link_pending_label);
    }
    return true;
}

bool shell_link_tap_command(const char *command, const char *label)
{
    char *copy;

    if (command == NULL || command[0] == '\0') {
        return false;
    }
    if (s_link_pending && s_link_pending_cmd != NULL &&
        strcmp(s_link_pending_cmd, command) == 0) {
        /* Second tap on the same target: confirmed, run it on the worker
         * (never on the LVGL event stack). */
        shell_link_clear_pending();
        copy = malloc(P4_CONFIG_COMMAND_BYTES);
        if (copy == NULL) {
            return true;
        }
        snprintf(copy, P4_CONFIG_COMMAND_BYTES, "%s", command);
        shell_transcript_appendf("%s%s\n", shell_prompt_render_plain(), copy);
        shell_force_transcript_scroll_to_end();
        if (shell_core_command_ops.execute_command_async != NULL) {
            shell_core_command_ops.execute_command_async(copy);
        } else if (shell_core_command_ops.execute_command != NULL) {
            shell_core_command_ops.execute_command(copy);
        }
        free(copy);
        return true;
    }
    /* First tap: arm the confirm and preview the exact target. The pending
     * command is heap-held (full command line); on allocation failure the
     * preview still prints but nothing arms, so the next tap re-previews
     * instead of running a half-stored target. */
    {
        char *held = malloc(P4_CONFIG_COMMAND_BYTES);

        if (held == NULL) {
            shell_transcript_appendf_ansi(SH_LINK "%s" SH_RST SH_MUTE " -> %s (tap again to run)\n" SH_RST,
                                          (label != NULL && label[0] != '\0') ? label : command,
                                          command);
            shell_force_transcript_scroll_to_end();
            return false;
        }
        snprintf(held, P4_CONFIG_COMMAND_BYTES, "%s", command);
        free(s_link_pending_cmd);
        s_link_pending_cmd = held;
    }
    snprintf(s_link_pending_label, sizeof(s_link_pending_label), "%s",
             (label != NULL && label[0] != '\0') ? label : command);
    s_link_pending = true;
    shell_transcript_appendf_ansi(SH_LINK "%s" SH_RST SH_MUTE " -> %s (tap again to run)\n" SH_RST,
                                 s_link_pending_label, s_link_pending_cmd);
    shell_force_transcript_scroll_to_end();
    return false;
}

bool shell_link_fire(const char *command, const char *label, bool confirm)
{
    char *copy;

    if (command == NULL || command[0] == '\0') {
        return false;
    }
    if (confirm) {
        /* Tap-confirm gate: preview first, worker execution on repeat. */
        return shell_link_tap_command(command, label);
    }
    /* Immediate regions (`anchor` contract): echo the line and queue it for
     * the worker. Async from every task (LVGL tap, worker `ui link`): the
     * queue owns ordering, so a fire can never re-enter the executor. A
     * stale preview for another target dies here — the fired line is the
     * one the user just chose. */
    shell_link_clear_pending();
    copy = malloc(P4_CONFIG_COMMAND_BYTES);
    if (copy == NULL) {
        return true;
    }
    snprintf(copy, P4_CONFIG_COMMAND_BYTES, "%s", command);
    shell_transcript_appendf("%s%s\n", shell_prompt_render_plain(), copy);
    shell_force_transcript_scroll_to_end();
    if (shell_core_command_ops.execute_command_async != NULL) {
        shell_core_command_ops.execute_command_async(copy);
    } else if (shell_core_command_ops.execute_command != NULL) {
        shell_core_command_ops.execute_command(copy);
    }
    free(copy);
    return true;
}

/* Update anchor position tracking - called when transcript text is appended */
void shell_transcript_update_anchor_position(const char *text)
{
    if (text == NULL) return;

    const char *p = text;
    while (*p) {
        if (*p == '\n') {
            s_anchor_line++;
            s_anchor_col = 0;
        } else {
            s_anchor_col++;
        }
        p++;
    }
}

/**
 * Shared task-snapshot core: one heap-allocated TaskStatus_t array (capped
 * by P4_CONFIG_TASK_SNAPSHOT_MAX) filled by a single uxTaskGetSystemState()
 * walk. Used by `ps`/`tasks`/`top` and by the task manager's per-slot
 * runtime lookup — one implementation, never two snapshot walks. Free the
 * result with shell_snapshot_free(). Never call from the LVGL/render task
 * (the walk suspends scheduling long enough to underrun the panel) or
 * during an OTA (PSRAM is unavailable).
 */
typedef enum {
    SHELL_SNAPSHOT_OK = 0,
    SHELL_SNAPSHOT_NO_MEM,
    SHELL_SNAPSHOT_EMPTY
} shell_snapshot_rc_t;

static TaskStatus_t *shell_snapshot_alloc(uint32_t *obtained_out,
                                           uint32_t *total_out,
                                           shell_snapshot_rc_t *rc_out)
{
    uint32_t task_count = uxTaskGetNumberOfTasks();
    TaskStatus_t *array;
    uint32_t obtained = 0;
    uint32_t total = 0;

    if (rc_out != NULL) {
        *rc_out = SHELL_SNAPSHOT_OK;
    }
    if (task_count == 0) {
        task_count = 1;
    }
    if (task_count > P4_CONFIG_TASK_SNAPSHOT_MAX) {
        task_count = P4_CONFIG_TASK_SNAPSHOT_MAX;
    }
    /* The TaskStatus_t array can exceed the 8 KB worker stack (one entry is
     * ~40 bytes), so it is always heap-allocated. PSRAM first: `ps` under the
     * full regression suite ran out of internal RAM on the EV board even
     * though the snapshot is never touched by a flash write. */
    array = p4heap_calloc_psram(task_count, sizeof(TaskStatus_t));
    if (array == NULL) {
        array = heap_caps_calloc(task_count, sizeof(TaskStatus_t),
                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (array == NULL) {
        if (rc_out != NULL) {
            *rc_out = SHELL_SNAPSHOT_NO_MEM;
        }
        return NULL;
    }
    obtained = uxTaskGetSystemState(array, task_count, &total);
    if (obtained == 0) {
        heap_caps_free(array);
        if (rc_out != NULL) {
            *rc_out = SHELL_SNAPSHOT_EMPTY;
        }
        return NULL;
    }
    if (obtained_out != NULL) {
        *obtained_out = obtained;
    }
    if (total_out != NULL) {
        *total_out = total;
    }
    return array;
}

static void shell_snapshot_free(TaskStatus_t *array)
{
    heap_caps_free(array);
}

/** State label for the task views (defined with the ps/top block). */
static const char *shell_task_state_label(eTaskState state);

/* ========================================================================
 * DEBUG LOG
 * ======================================================================== */

/* The DEBUG hex parsers and the address guards now live in shell_debug.c
 * (pure parsers + SoC-guarded address checks), so the host lane can compile
 * them beside the event ring. */

/** Print @p len bytes at @p addr as shared-format hex rows. */
static void shell_debug_print_hex(uint32_t base_addr, const uint8_t *data, size_t len)
{
    char row[80];
    size_t offset = 0;

    while (offset < len) {
        size_t row_len = len - offset;

        if (row_len > STRUTIL_HEX_ROW_BYTES) {
            row_len = STRUTIL_HEX_ROW_BYTES;
        }
        if (strutil_format_hex_row(row, sizeof(row), base_addr + (uint32_t)offset,
                                   data + offset, row_len) >= 0) {
            shell_transcript_append_text(row);
        }
        offset += row_len;
    }
}

/** Open the hexview modal for an in-memory dump when interactive. */
static void shell_debug_maybe_show_modal(const char *title, const uint8_t *bytes,
                                         size_t len, uint32_t base_addr)
{
    /* Batch files, pipes, and headless boards get the text dump only: a
     * modal blocks the command worker until dismissed. */
    if (shell_is_batch_active() || !shell_key_input_available()) {
        return;
    }
    if (shell_core_command_ops.debug_show_hexview != NULL) {
        (void)shell_core_command_ops.debug_show_hexview(title, bytes, len, base_addr);
    }
}

static void shell_debug_print_usage(void)
{
    shell_print_usage("Usage: debug [log [n] [/b]|log /clear] | debug save [file] [txt|csv|json] | debug mem <addr> [len] [/b] | debug peek <addr> [/b] | debug poke <addr> <hex..> [/b] | debug disk <lba> [count] [/b] | debug task [name|handle] [/b] | debug snapshot [/b] | debug gdb [on|off|status] | debug coredump [on|off|save|status]");
}

static int shell_debug_do_mem(uint32_t addr, size_t len, bool bare)
{
    uint8_t *heap;
    volatile const uint8_t *src;
    size_t index;

    if (len == 0 || len > P4_CONFIG_DEBUG_DUMP_BYTES) {
        shell_print_error("debug mem: length must be 1..%u bytes",
                          (unsigned int)P4_CONFIG_DEBUG_DUMP_BYTES);
        return 2;
    }
    if (!shell_debug_addr_readable(addr, len)) {
        shell_print_error("debug mem: address range %08X+%u is not readable RAM",
                          (unsigned int)addr, (unsigned int)len);
        shell_record_warningf("debug", "Refused debug mem outside readable RAM");
        return 1;
    }

    /* Snapshot through a heap buffer so the modal and the text dump share
     * one consistent read even if the target is MMIO-adjacent. */
    heap = malloc(len);
    if (heap == NULL) {
        shell_print_error("debug mem: out of memory");
        shell_record_errorf("debug", ESP_ERR_NO_MEM, "Debug mem snapshot failed");
        return 1;
    }
    src = (volatile const uint8_t *)addr;
    for (index = 0; index < len; index++) {
        heap[index] = src[index];
    }

    if (!bare) {
        shell_transcript_appendf_ansi(SH_LBL "debug.mem:" SH_RST " " SH_NUM "%08X" SH_RST " (%u bytes)\n",
                                      (unsigned int)addr, (unsigned int)len);
    }
    shell_debug_print_hex(addr, heap, len);
    if (!bare) {
        shell_debug_maybe_show_modal("Debug mem", heap, len, addr);
    }
    free(heap);
    return 0;
}

static int shell_debug_do_peek(uint32_t addr, bool bare)
{
    uint8_t value;

    if (!shell_debug_addr_readable(addr, 1)) {
        shell_print_error("debug peek: address %08X is not readable RAM",
                          (unsigned int)addr);
        shell_record_warningf("debug", "Refused debug peek outside readable RAM");
        return 1;
    }

    value = *(volatile const uint8_t *)addr;
    if (bare) {
        shell_transcript_appendf("%08X %02X\n",
                                 (unsigned int)addr, (unsigned int)value);
    } else {
        shell_transcript_appendf_ansi(SH_LBL "debug.peek:" SH_RST " " SH_NUM "%08X" SH_RST " = " SH_NUM "%02X" SH_RST "\n",
                                      (unsigned int)addr, (unsigned int)value);
    }
    return 0;
}

static int shell_debug_do_poke(uint32_t addr, uint8_t *bytes, size_t count,
                               bool bare)
{
    volatile uint8_t *dst;
    size_t index;
    char detail[64];

    if (count == 0) {
        shell_print_usage("Usage: debug poke <addr> <hex..>");
        return 2;
    }
    if (!shell_debug_addr_writable(addr, count)) {
        shell_print_error("debug poke: address range %08X+%u is not writable RAM",
                          (unsigned int)addr, (unsigned int)count);
        shell_record_warningf("debug", "Refused debug poke outside writable RAM");
        return 1;
    }

    snprintf(detail, sizeof(detail), "%u byte(s) at %08X",
             (unsigned int)count, (unsigned int)addr);
    if (shell_core_command_ops.debug_confirm_destructive != NULL) {
        if (!shell_core_command_ops.debug_confirm_destructive("debug poke",
                                                     "WARNING: This will write raw bytes to RAM.",
                                                     detail)) {
            shell_print_warning("debug: poke cancelled, memory was not modified");
            return 1;
        }
    } else {
        shell_print_error("debug poke: confirmation unavailable (command layer not registered)");
        shell_record_warningf("debug", "Refused debug poke without confirm hook");
        return 1;
    }

    dst = (volatile uint8_t *)addr;
    for (index = 0; index < count; index++) {
        dst[index] = bytes[index];
    }
    if (bare) {
        shell_transcript_appendf("poked %u %08X\n",
                                 (unsigned int)count, (unsigned int)addr);
    } else {
        shell_print_ok("debug: poked %u byte(s) at %08X",
                       (unsigned int)count, (unsigned int)addr);
    }
    return 0;
}

static int shell_debug_do_disk(uint32_t lba, uint32_t count, bool bare)
{
    uint8_t *heap;
    esp_err_t error;

    if (count == 0 || count > P4_CONFIG_DEBUG_DISK_MAX_SECTORS) {
        shell_print_error("debug disk: count must be 1..%u sectors",
                          (unsigned int)P4_CONFIG_DEBUG_DISK_MAX_SECTORS);
        return 2;
    }
    if (shell_core_command_ops.debug_read_sectors == NULL) {
        shell_print_error("debug disk: sector reader unavailable (command layer not registered)");
        shell_record_warningf("debug", "Refused debug disk without sector hook");
        return 1;
    }

    heap = malloc((size_t)count * 512);
    if (heap == NULL) {
        shell_print_error("debug disk: out of memory");
        shell_record_errorf("debug", ESP_ERR_NO_MEM, "Debug disk snapshot failed");
        return 1;
    }

    error = shell_core_command_ops.debug_read_sectors(lba, heap, count);
    if (error != ESP_OK) {
        shell_print_error("debug disk: sector %lu read failed (%s)",
                          (unsigned long)lba, esp_err_to_name(error));
        shell_record_errorf("debug", error, "Debug disk sector read failed");
        free(heap);
        return 1;
    }

    if (!bare) {
        shell_transcript_appendf_ansi(SH_LBL "debug.disk:" SH_RST " LBA " SH_NUM "%lu" SH_RST " (%lu sectors)\n",
                                      (unsigned long)lba, (unsigned long)count);
    }
    shell_debug_print_hex(lba * 512, heap, (size_t)count * 512);
    if (!bare) {
        shell_debug_maybe_show_modal("Debug disk", heap, (size_t)count * 512, lba * 512);
    }
    free(heap);
    return 0;
}

/** True when the argument list carries a bare machine-readable /b switch. */
static bool shell_debug_has_bare(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++) {
        if (argv[i][0] == '/' && (argv[i][1] == 'b' || argv[i][1] == 'B') &&
            argv[i][2] == '\0') {
            return true;
        }
    }
    return false;
}

/** Copy argv without the bare /b switch so the parsers never see it. */
static int shell_debug_strip_bare(int argc, char **argv, char **out)
{
    int i;
    int count = 0;

    for (i = 0; i < argc; i++) {
        if (i > 0 && argv[i][0] == '/' &&
            (argv[i][1] == 'b' || argv[i][1] == 'B') && argv[i][2] == '\0') {
            continue;
        }
        out[count++] = argv[i];
    }
    return count;
}

/** Print the ring oldest-first. @p last_n limits to the newest N entries
 *  (0 = all). Bare mode emits one CSV row per event. */
static void shell_debug_print_ring(bool bare, size_t last_n)
{
    size_t count = shell_debug_get_count();
    size_t first = 0;
    size_t i;

    if (last_n != 0 && count > last_n) {
        first = count - last_n;
    }
    for (i = first; i < count; i++) {
        shell_debug_event_t event;
        char text[SHELL_DEBUG_EVENT_BYTES * 2 + SHELL_DEBUG_TAG_BYTES * 2 + 64];

        if (!shell_debug_get_event(i, &event)) {
            break;
        }
        if (bare) {
            shell_debug_format_csv(&event, i, text, sizeof(text));
            shell_transcript_append_text(text);
            shell_transcript_append_text("\n");
            continue;
        }
        shell_debug_format_bare(&event, text, sizeof(text));
        switch (event.severity) {
        case SHELL_DEBUG_SEVERITY_ERROR:
            shell_transcript_appendf_ansi("  " SH_MUTE "[%u]" SH_RST " " SH_ERR "%s" SH_RST "\n",
                                          (unsigned int)i, text);
            break;
        case SHELL_DEBUG_SEVERITY_WARNING:
            shell_transcript_appendf_ansi("  " SH_MUTE "[%u]" SH_RST " " SH_WARN "%s" SH_RST "\n",
                                          (unsigned int)i, text);
            break;
        case SHELL_DEBUG_SEVERITY_TRACE:
            shell_transcript_appendf_ansi("  " SH_MUTE "[%u]" SH_RST " " SH_MUTE "%s" SH_RST "\n",
                                          (unsigned int)i, text);
            break;
        case SHELL_DEBUG_SEVERITY_INFO:
        default:
            shell_transcript_appendf_ansi("  " SH_MUTE "[%u]" SH_RST " %s\n",
                                          (unsigned int)i, text);
            break;
        }
    }
}

/** `debug` / `debug log [n] [/b]` - print the event ring. */
static int shell_debug_do_log(int argc, char **argv)
{
    bool bare = shell_debug_has_bare(argc, argv);
    size_t last_n = 0;
    int i;

    for (i = 2; i < argc; i++) {
        char *end;
        unsigned long n;

        if (argv[i][0] == '/') {
            continue;
        }
        n = strtoul(argv[i], &end, 0);
        if (end == argv[i] || *end != '\0') {
            shell_debug_print_usage();
            return 2;
        }
        last_n = (size_t)n;
    }

    if (bare) {
        shell_transcript_appendf("debug.log: %u entries, %u warnings\n",
                                 (unsigned int)shell_debug_get_count(),
                                 (unsigned int)shell_get_warning_count());
    } else {
        shell_transcript_appendf_ansi(SH_LBL "debug.log:" SH_RST " %u entries, " SH_WARN "%u warnings" SH_RST "\n",
                                      (unsigned int)shell_debug_get_count(),
                                      (unsigned int)shell_get_warning_count());
        shell_transcript_appendf_ansi(SH_LBL "transcript trims:" SH_RST " " SH_NUM "%u" SH_RST " (internal guard)\n",
                                      (unsigned int)s_transcript_trim_count);
    }
    if (shell_debug_get_count() == 0) {
        if (!bare) {
            shell_transcript_appendf_ansi(SH_MUTE "debug.log: (empty)" SH_RST "\n");
        }
        return 0;
    }
    if (bare) {
        shell_transcript_append_text("index,severity,task,tag,message\n");
    }
    shell_debug_print_ring(bare, last_n);
    return 0;
}

#if CONFIG_ESP_SYSTEM_USE_EH_FRAME && !CONFIG_IDF_TARGET_ARCH_RISCV
/** Bounded backtrace of the calling task (EH-Frame unwinding, Xtensa). */
static void shell_debug_print_backtrace(void)
{
    esp_backtrace_frame_t frame;
    uint32_t pc;
    uint32_t sp;
    uint32_t next_pc;
    int depth;

    esp_backtrace_get_start(&pc, &sp, &next_pc);
    frame.pc = pc;
    frame.sp = sp;
    frame.next_pc = next_pc;
    frame.exc_frame = NULL;
    shell_transcript_appendf_ansi(SH_LBL "debug.backtrace (calling task):" SH_RST "\n");
    for (depth = 0; depth < P4_CONFIG_DEBUG_BACKTRACE_MAX; depth++) {
        shell_transcript_appendf_ansi("  " SH_NUM "%08X" SH_RST " sp=" SH_NUM "%08X" SH_RST "\n",
                                      (unsigned int)frame.pc, (unsigned int)frame.sp);
        if (frame.next_pc == 0) {
            break;
        }
        if (!esp_backtrace_get_next_frame(&frame)) {
            break;
        }
    }
}
#elif CONFIG_ESP_SYSTEM_USE_EH_FRAME
/* The RISC-V port has no public frame walker: esp_backtrace_get_start() and
 * esp_backtrace_get_next_frame() are Xtensa-only. IDF's own esp_backtrace_print()
 * does the EH-Frame walk and reports on the console, so use it rather than
 * pretending the transcript can walk frames it cannot. */
static void shell_debug_print_backtrace(void)
{
    shell_transcript_appendf_ansi(SH_LBL "debug.backtrace (calling task):" SH_RST
                                  " riscv: see the console (esp_backtrace_print)\n");
    esp_backtrace_print(P4_CONFIG_DEBUG_BACKTRACE_MAX);
}
#else
/** No unwinder compiled in: say so instead of inventing a backtrace. */
static void shell_debug_print_backtrace(void)
{
    shell_transcript_appendf_ansi(SH_LBL "debug.backtrace:" SH_RST
                                  " unavailable (enable CONFIG_ESP_SYSTEM_USE_EH_FRAME"
                                  " or CONFIG_ESP_SYSTEM_USE_FRAME_POINTER)\n");
}
#endif

/** `debug task [name|handle] [/b]` - one task's detail plus a bounded
 *  backtrace, or a compact list. Reuses the one snapshot helper. */
static int shell_debug_do_task(int argc, char **argv, bool bare)
{
    shell_snapshot_rc_t snapshot_rc = SHELL_SNAPSHOT_OK;
    TaskStatus_t *array;
    uint32_t obtained = 0;
    uint32_t total = 0;
    const char *selector = NULL;
    uint32_t handle_addr = 0;
    bool have_handle = false;
    uint32_t i;

    for (i = 2; i < (uint32_t)argc; i++) {
        if (argv[i][0] == '/') {
            continue;
        }
        selector = argv[i];
    }
    if (selector != NULL && shell_debug_parse_hex_addr(selector, &handle_addr)) {
        have_handle = true;
    }

    array = shell_snapshot_alloc(&obtained, &total, &snapshot_rc);
    if (array == NULL) {
        shell_print_error("debug task: snapshot failed (%s)",
                          snapshot_rc == SHELL_SNAPSHOT_NO_MEM
                          ? "out of memory" : "no tasks");
        return 1;
    }

    if (selector == NULL) {
        if (bare) {
            for (i = 0; i < obtained; i++) {
                shell_transcript_appendf("%s %s %u %u\n",
                                         array[i].pcTaskName,
                                         shell_task_state_label(array[i].eCurrentState),
                                         (unsigned int)array[i].uxCurrentPriority,
                                         (unsigned int)(array[i].usStackHighWaterMark
                                                        * sizeof(StackType_t)));
            }
        } else {
            shell_transcript_appendf_ansi(SH_LBL "debug.task:" SH_RST " " SH_NUM "%u" SH_RST " tasks\n",
                                          (unsigned int)obtained);
            for (i = 0; i < obtained; i++) {
                shell_transcript_appendf_ansi("  " SH_LBL "%-16s" SH_RST " %-3s "
                                              SH_LBL "prio=" SH_RST SH_NUM "%u" SH_RST
                                              " " SH_LBL "head=" SH_RST SH_NUM "%u" SH_RST "\n",
                                              array[i].pcTaskName,
                                              shell_task_state_label(array[i].eCurrentState),
                                              (unsigned int)array[i].uxCurrentPriority,
                                              (unsigned int)(array[i].usStackHighWaterMark
                                                             * sizeof(StackType_t)));
            }
        }
        shell_snapshot_free(array);
        return 0;
    }

    for (i = 0; i < obtained; i++) {
        bool match = have_handle
                     ? ((uint32_t)(uintptr_t)array[i].xHandle == handle_addr)
                     : shell_text_equals_ignore_case(array[i].pcTaskName, selector);

        if (!match) {
            continue;
        }
        if (bare) {
            shell_transcript_appendf("%s %s %u %u\n",
                                     array[i].pcTaskName,
                                     shell_task_state_label(array[i].eCurrentState),
                                     (unsigned int)array[i].uxCurrentPriority,
                                     (unsigned int)(array[i].usStackHighWaterMark
                                                    * sizeof(StackType_t)));
        } else {
            shell_transcript_appendf_ansi(SH_LBL "debug.task:" SH_RST " " SH_VAL "%s" SH_RST "\n",
                                          array[i].pcTaskName);
            shell_transcript_appendf_ansi("  " SH_LBL "state=" SH_RST "%s"
                                          " " SH_LBL "prio=" SH_RST SH_NUM "%u" SH_RST
                                          " " SH_LBL "head=" SH_RST SH_NUM "%u" SH_RST "\n",
                                          shell_task_state_label(array[i].eCurrentState),
                                          (unsigned int)array[i].uxCurrentPriority,
                                          (unsigned int)(array[i].usStackHighWaterMark
                                                         * sizeof(StackType_t)));
#if CONFIG_ESP_SYSTEM_USE_EH_FRAME
            shell_debug_print_backtrace();
#else
            shell_transcript_appendf_ansi(SH_MUTE "debug.task: backtrace needs CONFIG_ESP_SYSTEM_USE_EH_FRAME" SH_RST "\n");
#endif
        }
        shell_snapshot_free(array);
        return 0;
    }

    shell_print_error("debug task: no task matching %s", selector);
    shell_snapshot_free(array);
    return 1;
}

/** `debug snapshot [/b]` - compose a one-line-per-fact snapshot from the
 *  existing accessors; no third telemetry implementation. */
static int shell_debug_do_snapshot(bool bare)
{
    size_t free_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t min_free = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
    size_t internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint32_t task_count = uxTaskGetNumberOfTasks();
    uint32_t uptime_sec = (uint32_t)((esp_timer_get_time() - s_boot_timestamp_us) / 1000000);
    const char *wifi = NULL;
    int battery_mv = -1;
    int battery_percent = -1;
    int battery_raw = -1;
    int battery_gpio = -1;
    bool have_battery = false;

    if (shell_core_command_ops.wifi_state_string != NULL) {
        wifi = shell_core_command_ops.wifi_state_string();
    }
    if (shell_core_command_ops.battery_read != NULL) {
        have_battery = (shell_core_command_ops.battery_read(&battery_mv, &battery_percent,
                                                           &battery_raw, &battery_gpio) == ESP_OK);
    }

    if (bare) {
        shell_transcript_appendf("uptime %u\n", (unsigned int)uptime_sec);
        shell_transcript_appendf("free %u\n", (unsigned int)free_heap);
        shell_transcript_appendf("min_free %u\n", (unsigned int)min_free);
        shell_transcript_appendf("internal %u\n", (unsigned int)internal_free);
        shell_transcript_appendf("tasks %u\n", (unsigned int)task_count);
        shell_transcript_appendf("ring %u\n", (unsigned int)shell_debug_get_count());
        shell_transcript_appendf("warnings %u\n", (unsigned int)shell_get_warning_count());
        if (wifi != NULL) {
            shell_transcript_appendf("wifi %s\n", wifi);
        }
        if (have_battery) {
            shell_transcript_appendf("battery %d %d\n", battery_mv, battery_percent);
        }
        return 0;
    }

    shell_print_heading("debug snapshot");
    shell_print_field_num("uptime (s)", (long)uptime_sec);
    shell_print_field_num("heap free", (long)free_heap);
    shell_print_field_num("heap min free", (long)min_free);
    shell_print_field_num("internal free", (long)internal_free);
    shell_print_field_num("tasks", (long)task_count);
    shell_print_field_num("ring entries", (long)shell_debug_get_count());
    shell_print_field_num("warnings", (long)shell_get_warning_count());
    if (wifi != NULL) {
        shell_print_field("wifi", "%s", wifi);
    }
    if (have_battery) {
        shell_print_field_num("battery (mV)", (long)battery_mv);
        shell_print_field_num("battery (%)", (long)battery_percent);
    }
    return 0;
}

/** `debug gdb [on|off|status]` - start the runtime GDB stub. */
static int shell_debug_do_gdb(int argc, char **argv)
{
    const char *verb = (argc >= 2) ? argv[1] : "status";
#if CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME
    static bool s_gdb_started = false;

    if (shell_text_equals_ignore_case(verb, "on")) {
        if (s_gdb_started) {
            shell_transcript_appendf("debug.gdb: already started\n");
            return 0;
        }
        esp_gdbstub_init();
        s_gdb_started = true;
        shell_transcript_appendf("debug.gdb: started (target remote :3333)\n");
        return 0;
    }
    if (shell_text_equals_ignore_case(verb, "off")) {
        /* IDF 5.5 exposes no public runtime stop; the stub runs until reboot. */
        shell_transcript_appendf("debug.gdb: the runtime stub cannot be stopped; reboot to disable\n");
        return 1;
    }
    shell_transcript_appendf("debug.gdb: %s\n", s_gdb_started ? "on" : "off");
    return 0;
#else
    (void)verb;
    shell_transcript_appendf("debug.gdb: needs CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME\n");
    return 1;
#endif
}

/** `debug coredump [on|off|save|status]` - inspect the flash coredump. */
static int shell_debug_do_coredump(int argc, char **argv)
{
    const char *verb = (argc >= 2) ? argv[1] : "status";
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    if (shell_text_equals_ignore_case(verb, "on")) {
        shell_transcript_appendf("debug.coredump: enabled (compile-time, flash)\n");
        return 0;
    }
    if (shell_text_equals_ignore_case(verb, "off")) {
        shell_transcript_appendf("debug.coredump: compile-time; rebuild with CONFIG_ESP_COREDUMP_ENABLE_TO_NONE\n");
        return 1;
    }
    if (shell_text_equals_ignore_case(verb, "save")) {
        size_t addr = 0;
        size_t size = 0;
        esp_err_t error = esp_core_dump_image_check();

        if (error == ESP_ERR_NOT_FOUND) {
            shell_transcript_appendf("debug.coredump: no coredump stored\n");
            return 1;
        }
        if (error != ESP_OK) {
            shell_print_error("debug.coredump: stored image is invalid (%s)",
                              esp_err_to_name(error));
            return 1;
        }
        if (esp_core_dump_image_get(&addr, &size) != ESP_OK) {
            shell_print_error("debug.coredump: cannot locate the stored image");
            return 1;
        }
        shell_transcript_appendf("debug.coredump: valid image at %08X (%u bytes)\n",
                                 (unsigned int)addr, (unsigned int)size);
#if CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
        {
            esp_core_dump_summary_t summary;
            if (esp_core_dump_get_summary(&summary) == ESP_OK) {
                shell_transcript_appendf("debug.coredump: task=%s pc=%08X\n",
                                         summary.exc_task,
                                         (unsigned int)summary.exc_pc);
                shell_record_panic(summary.exc_task, summary.exc_pc, 0, 0,
                                   "stored coredump inspected");
            }
        }
#endif
        return 0;
    }
    shell_transcript_appendf("debug.coredump: flash enabled (compile-time)\n");
    return 0;
#else
    (void)verb;
    shell_transcript_appendf("debug.coredump: needs CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH\n");
    return 1;
#endif
}

int shell_command_debug(int argc, char **argv)
{
    bool bare;

    if (argc >= 2 && shell_text_equals_ignore_case(argv[1], "log")) {
        if (argc >= 3 && shell_text_equals_ignore_case(argv[2], "/clear")) {
            shell_debug_log_reset();
            shell_transcript_appendf("debug.log: cleared\n");
            return 0;
        }
        return shell_debug_do_log(argc, argv);
    }
    if (argc >= 2 && shell_text_equals_ignore_case(argv[1], "/clear")) {
        shell_debug_log_reset();
        shell_transcript_appendf("debug.log: cleared\n");
        return 0;
    }
    if (argc < 2 || shell_text_equals_ignore_case(argv[1], "/b")) {
        return shell_debug_do_log(argc, argv);
    }

    bare = shell_debug_has_bare(argc, argv);

    if (shell_text_equals_ignore_case(argv[1], "mem")) {
        char *clean[8];
        int clean_argc = shell_debug_strip_bare(argc, argv, clean);
        char *end;
        uint32_t addr;
        unsigned long len = 128;

        if (clean_argc < 3 || clean_argc > 4 ||
            !shell_debug_parse_hex_addr(clean[2], &addr)) {
            shell_debug_print_usage();
            return 2;
        }
        if (clean_argc == 4) {
            len = strtoul(clean[3], &end, 0);
            if (end == clean[3] || *end != '\0') {
                shell_debug_print_usage();
                return 2;
            }
        }
        return shell_debug_do_mem(addr, (size_t)len, bare);
    }
    if (shell_text_equals_ignore_case(argv[1], "peek")) {
        char *clean[8];
        int clean_argc = shell_debug_strip_bare(argc, argv, clean);
        uint32_t addr;

        if (clean_argc != 3 || !shell_debug_parse_hex_addr(clean[2], &addr)) {
            shell_debug_print_usage();
            return 2;
        }
        return shell_debug_do_peek(addr, bare);
    }
    if (shell_text_equals_ignore_case(argv[1], "poke")) {
        uint32_t addr;
        uint8_t *bytes;
        int count = 0;
        int payload_args = 0;
        int index;
        int rc;

        if (argc < 4 || !shell_debug_parse_hex_addr(argv[2], &addr)) {
            shell_debug_print_usage();
            return 2;
        }
        /* Count the payload tokens, ignoring a trailing /b. */
        for (index = 3; index < argc; index++) {
            if (argv[index][0] == '/' &&
                (argv[index][1] == 'b' || argv[index][1] == 'B') &&
                argv[index][2] == '\0') {
                continue;
            }
            payload_args++;
        }
        if (payload_args == 0) {
            shell_debug_print_usage();
            return 2;
        }
        if (payload_args > P4_CONFIG_DEBUG_POKE_MAX_BYTES) {
            shell_print_error("debug poke: at most %u bytes per invocation",
                              (unsigned int)P4_CONFIG_DEBUG_POKE_MAX_BYTES);
            return 2;
        }
        bytes = malloc((size_t)payload_args);
        if (bytes == NULL) {
            shell_print_error("debug poke: out of memory");
            return 1;
        }
        for (index = 3; index < argc; index++) {
            if (argv[index][0] == '/' &&
                (argv[index][1] == 'b' || argv[index][1] == 'B') &&
                argv[index][2] == '\0') {
                continue;
            }
            if (!shell_debug_parse_hex_byte(argv[index], &bytes[count])) {
                shell_print_error("debug poke: bad hex byte %s", argv[index]);
                free(bytes);
                return 2;
            }
            count++;
        }
        rc = shell_debug_do_poke(addr, bytes, (size_t)count, bare);
        free(bytes);
        return rc;
    }
    if (shell_text_equals_ignore_case(argv[1], "disk")) {
        char *clean[8];
        int clean_argc = shell_debug_strip_bare(argc, argv, clean);
        char *end;
        unsigned long lba;
        unsigned long count = 1;

        if (clean_argc < 3 || clean_argc > 4) {
            shell_debug_print_usage();
            return 2;
        }
        lba = strtoul(clean[2], &end, 0);
        if (end == clean[2] || *end != '\0') {
            shell_debug_print_usage();
            return 2;
        }
        if (clean_argc == 4) {
            count = strtoul(clean[3], &end, 0);
            if (end == clean[3] || *end != '\0') {
                shell_debug_print_usage();
                return 2;
            }
        }
        return shell_debug_do_disk((uint32_t)lba, (uint32_t)count, bare);
    }
    if (shell_text_equals_ignore_case(argv[1], "task")) {
        return shell_debug_do_task(argc, argv, bare);
    }
    if (shell_text_equals_ignore_case(argv[1], "snapshot")) {
        return shell_debug_do_snapshot(bare);
    }
    if (shell_text_equals_ignore_case(argv[1], "gdb")) {
        return shell_debug_do_gdb(argc, argv);
    }
    if (shell_text_equals_ignore_case(argv[1], "coredump")) {
        return shell_debug_do_coredump(argc, argv);
    }
    shell_debug_print_usage();
    return 2;
}

/* ========================================================================
 * INTERACTIVE KEYPRESS WAIT
 * ========================================================================
 * `pause`, `choice`, and `more` block on a real keystroke instead of a timed
 * delay. Every input source (UART console reader, USB HID bridge, LVGL
 * on-screen keyboard) funnels keys here through shell_key_wait_submit().
 * While a wait is active the sources stop treating input as a command line,
 * so a keypress answering a prompt is never dispatched as a shell command.
 */

void shell_key_wait_begin(void)
{
    if (s_key_queue == NULL) {
        return;
    }

    /* Discard anything typed before the prompt appeared so a stale keystroke
     * cannot satisfy this wait immediately. */
    xQueueReset(s_key_queue);
    s_key_wait_poll = false;
    s_key_wait_active = true;
}

void shell_key_wait_begin_poll(void)
{
    if (s_key_queue == NULL) {
        return;
    }
    if (!s_key_wait_poll) {
        xQueueReset(s_key_queue);
    }
    s_key_wait_poll = true;
    s_key_wait_poll_last_tick = (uint32_t)xTaskGetTickCount();
    s_key_wait_active = true;
}

void shell_key_wait_poll_keepalive(void)
{
    if (s_key_wait_poll) {
        s_key_wait_poll_last_tick = (uint32_t)xTaskGetTickCount();
    }
}

void shell_key_wait_poll_tick(void)
{
    if (!s_key_wait_poll) {
        return;
    }
    if ((uint32_t)xTaskGetTickCount() - s_key_wait_poll_last_tick > SHELL_KEY_POLL_TIMEOUT_TICKS) {
        s_key_wait_poll = false;
        s_key_wait_active = false;
        if (s_key_queue != NULL) {
            xQueueReset(s_key_queue);
        }
    }
}

void shell_key_wait_end(void)
{
    s_key_wait_active = false;
    s_key_wait_poll = false;

    if (s_key_queue != NULL) {
        xQueueReset(s_key_queue);
    }
}

bool shell_key_wait_is_active(void)
{
    shell_key_wait_poll_tick();
    return s_key_wait_active;
}

bool shell_utf8_decode(const char *s, size_t avail, uint32_t *cp_out, size_t *len_out)
{
    unsigned long cp = 0;
    size_t len = strutil_utf8_decode(s, avail, &cp);

    if (len == 0) {
        return false;
    }
    if (cp_out != NULL) {
        *cp_out = (uint32_t)cp;
    }
    if (len_out != NULL) {
        *len_out = len;
    }
    return true;
}

bool shell_key_wait_submit(char key)
{
    char seq[SHELL_KEY_SEQ_BYTES];

    if (!s_key_wait_active || s_key_queue == NULL) {
        return false;
    }

    seq[0] = key;
    seq[1] = '\0';

    /* Never block an input-source task on a full queue; a wait only ever
     * consumes one key, so dropping the overflow is the correct behavior. */
    if (xQueueSend(s_key_queue, &seq, 0) != pdTRUE) {
        return true;
    }

    return true;
}

bool shell_key_wait_submit_utf8(const char *bytes, size_t len)
{
    char seq[SHELL_KEY_SEQ_BYTES];
    uint32_t cp;
    size_t seq_len;

    if (!s_key_wait_active || s_key_queue == NULL) {
        return false;
    }
    if (!shell_utf8_decode(bytes, len, &cp, &seq_len) || seq_len >= SHELL_KEY_SEQ_BYTES) {
        return false;
    }
    memcpy(seq, bytes, seq_len);
    seq[seq_len] = '\0';

    if (xQueueSend(s_key_queue, &seq, 0) != pdTRUE) {
        return true;
    }

    return true;
}

void shell_raw_input_set_sink(tui_raw_input_cb_t sink, void *ctx)
{
    portENTER_CRITICAL(&s_raw_lock);
    s_raw_sink = sink;
    s_raw_sink_ctx = (sink != NULL) ? ctx : NULL;
    portEXIT_CRITICAL(&s_raw_lock);
}

void shell_raw_input_publish(const tui_raw_input_event_t *event)
{
    tui_raw_input_cb_t sink;
    void *ctx;

    if (event == NULL) {
        return;
    }
    portENTER_CRITICAL(&s_raw_lock);
    if (s_raw_count < SHELL_RAW_EVENT_RING) {
        s_raw_ring[(s_raw_head + s_raw_count) % SHELL_RAW_EVENT_RING] = *event;
        s_raw_count++;
    }
    if (event->kind == TUI_RAW_KEY && event->pressed) {
        char ch = (event->code > 0 && event->code < 128u)
                      ? (char)event->code : '\r';
        if (s_raw_key_count < SHELL_RAW_KEY_RING) {
            s_raw_keys[(s_raw_key_head + s_raw_key_count) % SHELL_RAW_KEY_RING] = ch;
            s_raw_key_count++;
        }
    }
    sink = s_raw_sink;
    ctx = s_raw_sink_ctx;
    portEXIT_CRITICAL(&s_raw_lock);

    /* Deliver outside the critical section: subscribers may post to the TUI
     * event queue, which must never be done from an ISR-style critical block. */
    if (sink != NULL) {
        sink(event, ctx);
    }
}

bool shell_key_poll(char *key_out)
{
    bool got = false;

    portENTER_CRITICAL(&s_raw_lock);
    if (s_raw_key_count > 0) {
        if (key_out != NULL) {
            *key_out = (char)s_raw_keys[s_raw_key_head];
        }
        s_raw_key_head = (s_raw_key_head + 1u) % SHELL_RAW_KEY_RING;
        s_raw_key_count--;
        got = true;
    }
    portEXIT_CRITICAL(&s_raw_lock);
    return got;
}

bool shell_event_poll(tui_raw_input_event_t *out)
{
    bool got = false;

    portENTER_CRITICAL(&s_raw_lock);
    if (s_raw_count > 0) {
        if (out != NULL) {
            *out = s_raw_ring[s_raw_head];
        }
        s_raw_head = (s_raw_head + 1u) % SHELL_RAW_EVENT_RING;
        s_raw_count--;
        got = true;
    }
    portEXIT_CRITICAL(&s_raw_lock);
    return got;
}

bool shell_wait_for_key_utf8(uint32_t timeout_ms, char *buf, size_t buf_size)
{
    char seq[SHELL_KEY_SEQ_BYTES];

    if (buf != NULL && buf_size > 0) {
        buf[0] = '\0';
    }

    shell_key_wait_poll_tick();

    /* Background workers never steal console keys: they take the headless
     * path immediately (pause/choice/more fall back to defaults/delays). */
    if (shell_is_background_task()) {
        (void)timeout_ms;
        return false;
    }

    if (s_key_queue == NULL || !s_key_wait_active) {
        return false;
    }

    /* A key wait always presents a prompt first (pause/choice/more/pagers);
     * repaint any deferred output so the user never answers a stale screen. */
    shell_transcript_flush_now();

    if (xQueueReceive(s_key_queue, &seq, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }
    seq[SHELL_KEY_SEQ_BYTES - 1] = '\0';

    if (buf != NULL && buf_size > 0) {
        size_t copy = strlen(seq);
        if (copy > buf_size - 1) {
            copy = buf_size - 1;
        }
        memcpy(buf, seq, copy);
        buf[copy] = '\0';
    }

    return true;
}

bool shell_wait_for_key(uint32_t timeout_ms, char *key_out)
{
    char seq[SHELL_KEY_SEQ_BYTES];

    if (key_out != NULL) {
        *key_out = '\0';
    }

    shell_key_wait_poll_tick();

    /* Background workers never steal console keys (see utf8 variant). */
    if (shell_is_background_task()) {
        (void)timeout_ms;
        return false;
    }

    if (s_key_queue == NULL || !s_key_wait_active) {
        return false;
    }

    /* A key wait always presents a prompt first (pause/choice/more/pagers);
     * repaint any deferred output so the user never answers a stale screen. */
    shell_transcript_flush_now();

    if (xQueueReceive(s_key_queue, &seq, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }
    seq[SHELL_KEY_SEQ_BYTES - 1] = '\0';

    /* ASCII fast path: multibyte keys yield their lead byte, which never
     * equals ASCII, so y/n/ESC compares stay correct. */
    if (key_out != NULL) {
        *key_out = seq[0];
    }

    return true;
}

/**
 * Shared line reader used by `shell_read_line` (echoed) and
 * `shell_read_line_hidden` (password mode, no echo). Collects a line through
 * the key queue with Backspace editing and ESC cancellation.
 *
 * @param echo  When true, each typed key (and the erase) is echoed so the
 *              user sees what they enter; when false nothing is echoed (the
 *              caller still gets the line, e.g. a password).
 */
static bool shell_read_line_mode(char *output, size_t output_size,
                                 uint32_t timeout_ms, bool echo)
{
    size_t length = 0;
    bool completed = false;

    if (output == NULL || output_size == 0) {
        return false;
    }

    output[0] = '\0';

    /* Without a key source the caller must not block; report failure so it
     * can fall back rather than stalling a batch file. */
    if (!shell_key_input_available()) {
        return false;
    }

    shell_key_wait_begin();

    while (true) {
        /* One key as a UTF-8 sequence (ASCII keys are 1 byte + NUL, so the
         * legacy single-char logic below is unchanged for them). */
        char seq[SHELL_KEY_SEQ_BYTES];
        char key;

        if (!shell_wait_for_key_utf8(timeout_ms, seq, sizeof(seq))) {
            break;
        }
        key = seq[0];

        if (key == '\r' || key == '\n') {
            completed = true;
            break;
        }

        /* ESC abandons the line, matching the input-line behavior. */
        if (key == 0x1B) {
            output[0] = '\0';
            length = 0;
            break;
        }

        if (key == '\b' || key == 0x7F) {
            if (length > 0) {
                /* Erase one full codepoint: walk back over continuation
                 * bytes so a multibyte character never tears. */
                do {
                    output[--length] = '\0';
                } while (length > 0 && ((unsigned char)output[length - 1] & 0xC0) == 0x80);
                /* Echo the erase so the transcript matches what is stored. */
                if (echo) {
                    shell_transcript_append_text("\b");
                }
            }
            continue;
        }

        /* Ignore control characters that are not editing keys. */
        if ((unsigned char)key < 0x20) {
            continue;
        }

        if (length + strlen(seq) + 1 >= output_size) {
            continue;
        }

        memcpy(output + length, seq, strlen(seq));
        length += strlen(seq);
        output[length] = '\0';

        /* Echo as typed so the user can see what they are entering, unless
         * the caller requested hidden (password) input. */
        if (echo) {
            shell_transcript_append_text(seq);
        }
    }

    shell_key_wait_end();
    shell_transcript_append_text("\n");

    return completed;
}

bool shell_read_line(char *output, size_t output_size, uint32_t timeout_ms)
{
    return shell_read_line_mode(output, output_size, timeout_ms, true);
}

bool shell_read_line_hidden(char *output, size_t output_size, uint32_t timeout_ms)
{
    return shell_read_line_mode(output, output_size, timeout_ms, false);
}

bool shell_key_input_available(void)
{
    /* The UART console is the always-on key source once started. A USB
     * keyboard is the other one; ask the USB module directly so an
     * on-screen-only session still falls back to the timed path. */
    if (s_uart_console_running) {
        return true;
    }
    if (shell_core_command_ops.usb_is_keyboard_attached != NULL &&
        shell_core_command_ops.usb_is_keyboard_attached()) {
        return true;
    }
    /* Tab5 keyboard / Bluetooth HID are physical key sources too. */
    return shell_core_command_ops.physical_keyboard_present != NULL &&
           shell_core_command_ops.physical_keyboard_present();
}

void shell_set_batch_active(bool active)
{
    s_batch_active = active;
}

bool shell_is_batch_active(void)
{
    return s_batch_active;
}

/* The foreground-break flag lives in shell_core.c beside the abort/busy
 * flags: it is the same kind of hardware-free state, and the sync tables
 * (batch) poll it without pulling in this file's LVGL/display half. */

/* ========================================================================
 * RUNTIME PROMPT TEMPLATE
 * ========================================================================
 * The `prompt` command stores a DOS-style template here. Rendering expands
 * the `$` metacharacters against live state (path, date, time, version) and
 * is shared by the UART console and the LVGL input line, so both surfaces
 * always agree on what the prompt looks like.
 */

/**
 * Expand the prompt template into @p output.
 *
 * @param output       Destination buffer.
 * @param output_size  Size of @p output in bytes.
 * @param allow_escape When false, `$e` (ESC) is dropped instead of emitted.
 *                     The LVGL textarea cannot render escape sequences.
 */
static void shell_prompt_expand(char *output, size_t output_size, bool allow_escape)
{
    size_t out = 0;
    const char *cursor = s_prompt_template;

    if (output == NULL || output_size == 0) {
        return;
    }

    output[0] = '\0';

    while (*cursor != '\0' && out + 1 < output_size) {
        const char *insert = NULL;
        char single[2] = {0, 0};
        char path_buf[P4_CONFIG_PS_PATH_MAX_DISPLAY + 8];

        if (*cursor != '$') {
            output[out++] = *cursor++;
            continue;
        }

        cursor++;
        if (*cursor == '\0') {
            /* Trailing '$' is literal, matching COMMAND.COM. */
            output[out++] = '$';
            break;
        }

        switch (tolower((unsigned char)*cursor)) {
        case 'p':
            shell_get_cwd_for_prompt(path_buf, sizeof(path_buf));
            insert = path_buf;
            break;
        case 'g':
            single[0] = '>';
            insert = single;
            break;
        case 'l':
            single[0] = '<';
            insert = single;
            break;
        case 'b':
            single[0] = '|';
            insert = single;
            break;
        case 'q':
            single[0] = '=';
            insert = single;
            break;
        case 'a':
            single[0] = '&';
            insert = single;
            break;
        case 'c':
            single[0] = '(';
            insert = single;
            break;
        case 'f':
            single[0] = ')';
            insert = single;
            break;
        case 's':
            single[0] = ' ';
            insert = single;
            break;
        case '_':
            single[0] = '\n';
            insert = single;
            break;
        case '$':
            single[0] = '$';
            insert = single;
            break;
        case 'n':
            /* Drive letter. This board has a single SD volume. */
            insert = P4_CONFIG_SD_DRIVE_LETTER;
            break;
        case 'v':
            insert = P4_CONFIG_VERSION_STRING;
            break;
        case 'd':
        case 't': {
            const char *stamp = time_get_formatted();
            /* "YYYY-MM-DD HH:MM:SS" — take the date or the time half. */
            if (stamp != NULL && strlen(stamp) >= 19) {
                static char part[12];
                if (tolower((unsigned char)*cursor) == 'd') {
                    memcpy(part, stamp, 10);
                    part[10] = '\0';
                } else {
                    memcpy(part, stamp + 11, 8);
                    part[8] = '\0';
                }
                insert = part;
            }
            break;
        }
        case 'e':
            if (allow_escape) {
                single[0] = 0x1B;
                insert = single;
            }
            break;
        case 'h':
            /* Destructive backspace: remove the previously rendered char. */
            if (out > 0) {
                out--;
            }
            break;
        default:
            /* Unknown metacharacter renders literally, including the '$'. */
            if (out + 1 < output_size) {
                output[out++] = '$';
            }
            single[0] = *cursor;
            insert = single;
            break;
        }

        cursor++;

        if (insert == NULL) {
            continue;
        }

        while (*insert != '\0' && out + 1 < output_size) {
            output[out++] = *insert++;
        }
    }

    output[out] = '\0';
}

void shell_prompt_set_template(const char *template_text)
{
    if (template_text == NULL || template_text[0] == '\0') {
        shell_prompt_reset();
        return;
    }

    snprintf(s_prompt_template, sizeof(s_prompt_template), "%s", template_text);
}

const char *shell_prompt_get_template(void)
{
    return s_prompt_template;
}

void shell_prompt_reset(void)
{
    snprintf(s_prompt_template, sizeof(s_prompt_template), "%s", P4_CONFIG_PROMPT_DEFAULT_TEMPLATE);
}

void shell_title_set(const char *text)
{
    if (text == NULL) {
        s_title[0] = '\0';
        return;
    }
    snprintf(s_title, sizeof(s_title), "%s", text);
}

const char *shell_title_get(void)
{
    return s_title;
}

void shell_title_reset(void)
{
    s_title[0] = '\0';
}

const char *shell_prompt_render_plain(void)
{
    static char rendered[SHELL_PROMPT_RENDER_BYTES];

    shell_prompt_expand(rendered, sizeof(rendered), false);
    if (rendered[0] == '\0') {
        snprintf(rendered, sizeof(rendered), "%s", SHELL_PROMPT);
    }

    return rendered;
}

/* ========================================================================
 * UART CONSOLE BRIDGE
 * ======================================================================== */

/**
 * Serial console reader. Uses line-buffered fgets() so the shell works over
 * USB-Serial-JTAG (where CONFIG_ESP_CONSOLE_UART_NUM is -1 and there is no
 * UART driver to install) as well as a real UART. The prompt is only redrawn
 * after a submission or an empty line, which avoids prompt spam while idle.
 *
 * stdin is set to unbuffered mode (_IONBF) in shell_uart_console_start(), so
 * fgets() reads character-by-character from the underlying USB CDC or UART
 * driver. On error (e.g. USB disconnect), fgets() returns NULL; the loop
 * clears the error with clearerr(stdin) and retries after a short delay.
 * This is the standard ESP-IDF pattern for console input on USB-Serial-JTAG.
 *
 * While an interactive keypress wait is active the reader stops printing the
 * prompt and forwards the first character of each line into the key queue
 * instead of dispatching it as a command.
 */
static void shell_uart_console_task(void *arg)
{
    /* The line buffer is command-sized (up to P4_CONFIG_COMMAND_BYTES) and
     * would dominate the 12 KB console task stack, so it lives on the heap
     * for the life of the task. */
    char *line = malloc(SHELL_COMMAND_BYTES);
    size_t length = 0;
    bool prompt_visible = false;
    /* Timestamp of the last completed line. The USB-Serial-JTAG VFS maps CR to
     * LF, so a host CRLF arrives as two LFs: the first ends the line, the
     * second is an artifact. A leading LF that arrives within this grace
     * window after a completed line is dropped so it can never satisfy the
     * next key wait (set /p, pause, choice, crypt /ask) as an empty key. */
    int64_t line_done_us = 0;
    const int64_t line_artifact_grace_us = 100000;   /* 100 ms */

    (void)arg;

    if (line == NULL) {
        shell_record_errorf("uart", ESP_ERR_NO_MEM, "Failed to allocate the UART console line buffer");
        vTaskDeleteWithCaps(NULL);
        return;
    }

    shell_uart_console_write_text("\nUART console ready. Type help for commands.\n");

    while (true) {
        char *newline;
        size_t got;

        if (!prompt_visible && !s_key_wait_active) {
            shell_uart_console_print_prompt();
            prompt_visible = true;
        }

        /* Read into the space after any partial line already buffered. The
         * line buffer is heap-allocated, so the size must be the allocation
         * size (not sizeof(line), which would be the pointer size). */
        if (fgets(line + length, SHELL_COMMAND_BYTES - length, stdin) == NULL) {
            vTaskDelay(pdMS_TO_TICKS(20));
            clearerr(stdin);
            continue;
        }

        got = strlen(line + length);
        length += got;

        /* Serial Ctrl+C (ETX, 0x03) is the same foreground break as the USB
         * keyboard/mouse Stop. Abandon the partial line so it is not
         * dispatched, and leave the request set: an open modal polls it and
         * cancels, the batch line loop unwinds with `^C`. */
        if (memchr(line + length - got, 0x03, got) != NULL) {
            length = 0;
            line[0] = '\0';
            shell_request_abort();
            prompt_visible = false;
            continue;
        }

        /* Drop the artifact LF of a CRLF whose first LF just completed a line
         * (the CR->LF mapping makes the host's CRLF two LFs). Only LFs in the
         * brief window right after a completed line are dropped, so a genuine
         * blank line typed by the user is never swallowed. */
        if (got > 0 && (esp_timer_get_time() - line_done_us) < line_artifact_grace_us) {
            while (got > 0 && line[length - got] == '\n') {
                memmove(line + length - got, line + length - got + 1, got);
                length -= 1;
                got -= 1;
            }
        }

        /* A pending keypress wait swallows input before any command lookup,
         * so answering `pause` or `choice` never dispatches a command. The
         * whole freshly-read chunk is forwarded into the key queue (not just
         * its first character), so a confirmation word such as "YES" or a
         * `set /p` value can be typed on one serial line. The queue is reset
         * by shell_key_wait_begin()/shell_key_wait_end(), so stray characters
         * from a one-key wait (pause/choice/more) never leak into the next
         * prompt. This must not wait for a line terminator - a key wait is
         * answered as soon as a key is readable. */
        if (s_key_wait_active) {
            size_t key_index;
            size_t chunk_start = length - got;
            size_t forwarded = 0;

            /* A COMPLETE line that names a console-level action (rotate,
             * screenshot, ui) is still a host command while an app owns the key
             * queue: claim it before forwarding, so a mid-app `rotate 90`
             * reflows the surface instead of being eaten as a keypress. Only a
             * newline-terminated line is probed, so bare keypresses are never
             * stolen. */
            {
                char *nl = memchr(line, '\n', length);
                bool claimed = false;

                if (nl != NULL &&
                    shell_core_command_ops.modal_console_command != NULL) {
                    /* Console actions are short verbs; a longer line is app
                     * input and must be forwarded untouched. Keeps this probe
                     * off the reader task's stack budget. */
                    char probe[192];
                    size_t plen = (size_t)(nl - line);

                    while (plen > 0 &&
                           (line[plen - 1] == '\r' ||
                            line[plen - 1] == ' ' ||
                            line[plen - 1] == '\t')) {
                        plen--;
                    }
                    if (plen < sizeof(probe)) {
                        const char *trimmed;

                        memcpy(probe, line, plen);
                        probe[plen] = '\0';
                        trimmed = shell_trim(probe);
                        if (trimmed[0] != '\0') {
                            claimed = shell_core_command_ops.modal_console_command(trimmed);
                        }
                    }
                    if (claimed) {
                        /* Drop the claimed line, keep any bytes after it. */
                        size_t consumed = (size_t)(nl - line) + 1;

                        if (consumed < length) {
                            memmove(line, line + consumed, length - consumed);
                            length -= consumed;
                        } else {
                            length = 0;
                        }
                        line_done_us = esp_timer_get_time();
                        prompt_visible = false;
                        continue;
                    }
                }
            }

            /* Forward whole UTF-8 codepoints (not bytes): a multibyte key
             * is one queue item, so key waits never see fragments. ASCII
             * keeps the single-char fast path. */
            bool truncated = false;
            for (key_index = chunk_start;
                 key_index < length && forwarded < (size_t)P4_CONFIG_KEY_QUEUE_DEPTH;
                 ) {
                uint32_t cp;
                size_t seq_len;

                if (line[key_index] == '\n' || line[key_index] == '\0') {
                    tui_raw_input_event_t raw = {
                        .kind = TUI_RAW_KEY,.source = TUI_RAW_SRC_UART,
                        .code = '\r',.pressed = true,
                    };
                    shell_raw_input_publish(&raw);
                    shell_key_wait_submit('\r');
                    key_index++;
                    forwarded++;
                    continue;
                }
                if (!shell_utf8_decode(line + key_index, length - key_index,
                                       &cp, &seq_len)) {
                    /* Truncated tail (split USB-Serial-JTAG chunk): keep the
                     * partial bytes at the front so the next read completes
                     * the codepoint instead of dropping it. */
                    truncated = true;
                    break;
                }
                (void)cp;
                {
                    tui_raw_input_event_t raw = {
                        .kind = TUI_RAW_KEY,.source = TUI_RAW_SRC_UART,
                        .code = (uint8_t)line[key_index],.pressed = true,
                    };
                    shell_raw_input_publish(&raw);
                }
                if (seq_len == 1) {
                    shell_key_wait_submit(line[key_index]);
                } else {
                    shell_key_wait_submit_utf8(line + key_index, seq_len);
                }
                key_index += seq_len;
                forwarded++;
            }
            if (truncated) {
                size_t leftover = length - key_index;
                memmove(line, line + key_index, leftover);
                length = leftover;
            } else {
                /* Fully consumed (or dropped on the depth cap, as before). */
                length = 0;
                line_done_us = esp_timer_get_time();
            }
            prompt_visible = false;
            continue;
        }

        /* The USB-Serial-JTAG driver delivers a logical line across several
         * reads (its RX FIFO is 64 bytes), so a chunk without a newline is
         * not a complete command. Buffer it and keep reading until the line
         * terminates, flushing over-long lines so the console never wedges. */
        newline = memchr(line, '\n', length);
        if (newline == NULL) {
            if (length > 0 && line[length - 1] == '\r') {
                /* CR-terminated line (no LF); treat as complete. */
                newline = line + length;
            } else if (length >= SHELL_COMMAND_BYTES - 1) {
                /* No terminator and the buffer is full: flush what we have. */
                newline = line + length;
            } else {
                continue;
            }
        }

        /* A complete line is ready: strip the trailing newline marker(s). */
        {
            size_t line_len = (size_t)(newline - line);

            while (line_len > 0 && (line[line_len - 1] == '\n' || line[line_len - 1] == '\r')) {
                line[--line_len] = '\0';
            }

            if (line_len > 0) {
                const char *trimmed = shell_trim(line);

                /* While a native modal surface is open, serial lines are
                 * routed to that surface instead of being dispatched as shell
                 * commands (the worker is blocked in the modal session). */
                bool modal_active = shell_core_command_ops.modal_is_active != NULL &&
                                    shell_core_command_ops.modal_is_active();
                /* The worker can also be blocked inside a foreground app
                 * (launch TCMD, a batch `key?` loop) without a modal. Commands
                 * that are display-level (rotate) or capture-level (screenshot,
                 * ui) must still be reachable there; the hook claims only its
                 * own tokens and never app input. */
                bool worker_busy = shell_is_command_busy();


                if ((modal_active || worker_busy) &&
                    shell_core_command_ops.modal_console_command != NULL &&
                    shell_core_command_ops.modal_console_command(trimmed)) {
                    length = 0;
                    line_done_us = esp_timer_get_time();
                    prompt_visible = false;
                    continue;
                }

                if (modal_active) {
                    /* The modal OWNS the input while it is open and the worker
                     * is blocked inside it, so a line the hook did not claim
                     * MUST NOT be queued: the worker cannot run it until the
                     * modal closes, and a burst then overflows the command
                     * queue and drops input (including the modal's own quit
                     * line). Route it to the modal and drop it there. */
                    if (shell_core_command_ops.modal_handle_serial_line != NULL) {
                        (void)shell_core_command_ops.modal_handle_serial_line(trimmed);
                    }
                    length = 0;
                    line_done_us = esp_timer_get_time();
                    prompt_visible = false;
                    continue;
                }

                shell_uart_console_submit_command(trimmed);
            }        }

        length = 0;
        line_done_us = esp_timer_get_time();
        prompt_visible = false;
    }
}

void shell_uart_console_start(void)
{
    setvbuf(stdin, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);

    /* On USB-Serial/JTAG boards the console VFS normally runs in polled mode
     * against the 64-byte hardware FIFO, which drops bytes whenever a host
     * bursts faster than the reader polls. Install the interrupt-driven
     * driver with a large RX ring (and put the VFS in driver mode) so serial
     * input - especially the `receive` binary transfer - is buffered reliably
     * instead of silently losing bytes. */
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t usj_cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();

        usj_cfg.rx_buffer_size = SHELL_USJ_RX_BUFFER_BYTES;
        usj_cfg.tx_buffer_size = SHELL_USJ_TX_BUFFER_BYTES;
        if (usb_serial_jtag_driver_install(&usj_cfg) == ESP_OK) {
            /* The non-deprecated spelling lives in a private IDF header; the
             * public alias is deprecated but still the supported call. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
            esp_vfs_usb_serial_jtag_use_driver();
#pragma GCC diagnostic pop
        }
    }
    fcntl(fileno(stdin), F_SETFL, 0);
    fcntl(fileno(stdout), F_SETFL, 0);
#endif

    if (s_uart_console_lock == NULL) {
        s_uart_console_lock = xSemaphoreCreateMutex();
    }

    if (s_shell_command_lock == NULL) {
        s_shell_command_lock = xSemaphoreCreateMutex();
    }

    if (xTaskCreateWithCaps(shell_uart_console_task,
                    "shell_uart",
                    SHELL_UART_CONSOLE_TASK_STACK_BYTES,
                    NULL,
                    /* Priority 3 sits above the command worker (2) so a long
                     * framed stream run on this task (screenshot/send) is not
                     * starved by the app; the console task blocks on the UART
                     * read the rest of the time. */
                    tskIDLE_PRIORITY + 3,
                    &s_uart_console_task_handle,
                    MALLOC_CAP_SPIRAM) != pdPASS) {
        shell_record_errorf("uart", ESP_FAIL, "Failed to start UART console task");
        return;
    }

    /* The console reader is now an interactive key source, so pause, choice,
     * and more can block on a real keystroke instead of a timed delay. */
    s_uart_console_running = true;
    /* Safe point for the transcript mirror: driver + TX mux installed. */
    s_uart_mirror_ready = true;
}

bool shell_uart_console_write_bytes(const void *data, size_t len,
                                    uint32_t total_ms)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t remaining = len;

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    /* usb_serial_jtag_write_bytes() queues what fits and returns that count, so
     * a single call silently drops the tail when the TX ring is full because
     * the host paused reading (the `tx_stress` line loss and a truncated
     * `screenshot`/`send` frame). Loop the remainder under the caller's bounded
     * total wait so transient backpressure cannot truncate a payload. */
    int64_t deadline_us = esp_timer_get_time() + (int64_t)total_ms * 1000;

    while (remaining > 0) {
        size_t chunk = remaining > 1024u ? 1024u : remaining;
        int written = usb_serial_jtag_write_bytes(
            p, chunk, pdMS_TO_TICKS(P4_CONFIG_UART_MIRROR_WRITE_TIMEOUT_MS));

        if (written > 0) {
            p += (size_t)written;
            remaining -= (size_t)written;
            continue;
        }
        if (total_ms == 0 || esp_timer_get_time() >= deadline_us) {
            return false;
        }
        /* The TX ring is full and the budget has not expired: yield one tick
         * instead of spinning. This runs at the caller's (worker) priority,
         * and a hot spin here starves exactly the tasks that would drain the
         * ring, deepening its own backpressure. */
        vTaskDelay(1);
    }
    return true;
#else
    return len == 0 || fwrite(data, 1, len, stdout) == len;
#endif
}

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
/**
 * Mirror text to the USB-Serial/JTAG TX ring through the driver API.
 *
 * The IDF VFS write path (used by printf) drops the whole line when its
 * SOF-based connection monitor reports "disconnected", and that monitor can
 * false-report a disconnect for a few ms under host/load pressure. Writing via
 * usb_serial_jtag_write_bytes() bypasses that check. The VFS would expand LF to
 * CRLF (CONFIG_NEWLIB_STDOUT_LINE_ENDING_CRLF); do it here so the wire format
 * is unchanged.
 *
 * This stays strictly non-blocking per segment: the transcript writer and the
 * console reader share s_uart_console_lock, so retrying a full TX ring here
 * would stall the reader and drop *incoming* commands (and, under sustained
 * host backpressure, wedge the P4 USB-Serial-JTAG peripheral). A short bounded
 * wait is enough to ride out the sub-second SOF-monitor false disconnects the
 * O3 fix targets; a longer stall drops the segment rather than the shell.
 */
static void shell_uart_mirror_write(const char *text, size_t len)
{
    TickType_t ticks = pdMS_TO_TICKS(P4_CONFIG_UART_MIRROR_WRITE_TIMEOUT_MS);

    while (len > 0) {
        const char *nl = memchr(text, '\n', len);
        size_t seg = (nl != NULL) ? (size_t)(nl - text) : len;

        if (seg > 0) {
            (void)usb_serial_jtag_write_bytes(text, seg, ticks);
        }
        if (nl == NULL) {
            break;
        }
        (void)usb_serial_jtag_write_bytes("\r\n", 2, ticks);
        len -= seg + 1;
        text = nl + 1;
    }
}
#endif /* CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG */

/* Common body of the two UART console text writers.
 *
 * @p gate_on_frame selects the V13 frame-ownership behaviour: ordinary text
 * (transcript mirror, prompts, any task's appends) is DROPPED while a framed
 * binary transfer owns the console byte stream (between
 * shell_uart_console_rx_begin()/rx_end()), exactly like the TUI mirror's gate
 * in tui_mirror_rows(). The check sits under the lock so a mirror write that
 * was already pending when the transfer began cannot slip in between the
 * frame writer's chunks. The framed-transfer PROTOCOL markers (RX_READY /
 * TX_DONE, written inside the suspended window by design so the host sees the
 * boundary before the console resumes reading input) pass
 * gate_on_frame=false. (bugs.md V13) */
static void shell_uart_console_write_text_impl(const char *text,
                                               bool gate_on_frame)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    /* With no host attached there is no reader and the TX ring would block.
     * The SOF monitor can also false-report a disconnect for a few ms under
     * load, so only give up after the disconnect has persisted past the grace
     * window; within it every line is still written (the O3 output loss was a
     * transient flip dropping a single line). */
    if (usb_serial_jtag_is_connected()) {
        s_mirror_disconnected_since_us = 0;
    } else {
        int64_t now = esp_timer_get_time();
        if (s_mirror_disconnected_since_us == 0) {
            s_mirror_disconnected_since_us = now;
        } else if (now - s_mirror_disconnected_since_us >
                   (int64_t)P4_CONFIG_UART_MIRROR_DISCONNECT_GRACE_MS * 1000) {
            return;
        }
    }
#endif

    if (s_uart_console_lock != NULL) {
        xSemaphoreTake(s_uart_console_lock, portMAX_DELAY);
    }

    if (gate_on_frame && shell_uart_console_rx_is_suspended()) {
        if (s_uart_console_lock != NULL) {
            xSemaphoreGive(s_uart_console_lock);
        }
        return;
    }

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    if (s_uart_mirror_ready && usb_serial_jtag_is_driver_installed()) {
        shell_uart_mirror_write(text, strlen(text));
    } else {
        printf("%s", text);
    }
#else
    printf("%s", text);
#endif

    if (s_uart_console_lock != NULL) {
        xSemaphoreGive(s_uart_console_lock);
    }
}

void shell_uart_console_write_text(const char *text)
{
    shell_uart_console_write_text_impl(text, true);
}

void shell_uart_console_write_protocol_text(const char *text)
{
    shell_uart_console_write_text_impl(text, false);
}

bool shell_uart_console_rx_is_suspended(void)
{
    return s_console_rx_suspended > 0;
}

void shell_uart_console_rx_begin(void)
{
    /* Suspend the console reader so it cannot consume stdin while this caller
     * reads raw binary bytes. The console task is normally blocked in fgets or
     * about to read; freezing it keeps the raw stream for the caller.
     *
     * When the console task ITSELF is the caller (the streaming `screenshot`
     * runs there so a modal can be captured while the worker is blocked), it
     * must not suspend itself: it is already busy and cannot read stdin until
     * the stream finishes. A self-suspend would never be resumed. */
    s_console_rx_suspended++;
    if (s_uart_console_task_handle != NULL &&
        s_uart_console_task_handle != xTaskGetCurrentTaskHandle()) {
        vTaskSuspend(s_uart_console_task_handle);
    }
}

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
/* Re-arm count from the last shell_uart_console_tx_drain(): 0 for a healthy
 * one-attempt drain, >0 when the ISR/writer RMW race was actually hit and
 * recovered. Surfaced in the screenshot stream's verdict line so the tail
 * behaviour is observable instead of inferred. */
static volatile uint32_t s_uart_tx_drain_rearms = 0;

uint32_t shell_uart_console_tx_drain_rearms(void)
{
    return s_uart_tx_drain_rearms;
}

/**
 * Force the USB-Serial/JTAG TX ring to drain, bounded by @p budget_ms.
 *
 * One usb_serial_jtag_wait_tx_done() attempt per tick; on every timeout the
 * TX interrupt is re-armed so the ISR can drain whatever the RMW race left
 * queued (see shell_uart_console_rx_end for the mechanism). A healthy ring
 * reports idle on the first attempt, so the common cost of this call is one
 * driver semaphore check, not a wait.
 *
 * A stale tx-done signal can also answer OK with the ring still queued (the
 * 2026-12-12 F27 sweep: 13-141 bytes short, then silence - the re-arm never
 * ran because the drain believed it was done). Never trust one OK: re-arm
 * and require a second idle report before returning.
 */
static void shell_uart_console_tx_drain(uint32_t budget_ms)
{
    int64_t deadline_us = esp_timer_get_time() + (int64_t)budget_ms * 1000;

    /* The driver's wait_tx_done has no installed check (it dereferences the
     * driver object directly), and early-boot callers must not crash it. */
    if (!s_uart_mirror_ready || !usb_serial_jtag_is_driver_installed()) {
        return;
    }
    s_uart_tx_drain_rearms = 0;
    /* The IDF driver's tx_idle_sem can be stale: its ISR "no data" branch
     * (which disables SERIAL_IN_EMPTY) races a concurrent write_bytes
     * re-enable, so a wait_tx_done OK is not proof the ring is empty. Re-arm
     * the TX interrupt and yield a few ticks so the ISR drains any ring tail
     * before we finish; then flush the TX FIFO to release a final partial or
     * full USB packet. */
    for (int i = 0; i < 4 && esp_timer_get_time() < deadline_us; i++) {
        usb_serial_jtag_ll_ena_intr_mask(
            USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY);
        vTaskDelay(1);
        s_uart_tx_drain_rearms++;
    }
    /* A last bounded wait: an already-drained ring answers at once. */
    if (usb_serial_jtag_wait_tx_done(
            pdMS_TO_TICKS(P4_CONFIG_UART_TX_DRAIN_TICK_MS)) == ESP_OK) {
        s_uart_tx_drain_rearms++;
    }
    usb_serial_jtag_ll_ena_intr_mask(
        USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY);
    usb_serial_jtag_ll_txfifo_flush();
}
#endif /* CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG */

#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
uint32_t shell_uart_console_tx_drain_rearms(void)
{
    return 0;
}
#endif

void shell_uart_console_rx_end(void)
{
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    /* The IDF USJ TX path can lose a write's interrupt re-enable: the ISR's
     * "no data" branch disables USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY while a
     * concurrent usb_serial_jtag_write_bytes() re-arms it through a
     * read-modify-write on the same register, and one of the two writes can
     * come out last with the ring non-empty (usb_serial_jtag.c documents the
     * same race next to its own re-enable). The queued bytes then only go out
     * when the NEXT console write happens - and a framed stream that ends
     * with a TUI page on the glass produces none (no prompt repaint while the
     * page owns the screen), so the host sees the frame stop bytes short and
     * waits out its whole window (the s25 streaming tail). Every framed
     * transfer ends through rx_end, so force the drain here: wait for the
     * driver to report idle, re-arming the TX interrupt on every timeout. */
    shell_uart_console_tx_drain(P4_CONFIG_UART_TX_DRAIN_BUDGET_MS);
#endif
    if (s_console_rx_suspended > 0) {
        s_console_rx_suspended--;
    }
    if (s_uart_console_task_handle != NULL &&
        s_uart_console_task_handle != xTaskGetCurrentTaskHandle()) {
        vTaskResume(s_uart_console_task_handle);
    }
}

void shell_uart_console_print_prompt(void)
{
    char prompt_buf[P4_CONFIG_ANSI_BUFFER_BYTES];
    int len;

    /* This function is the one place that emits raw SGR rather than palette
     * macros. It writes straight to the serial console instead of the
     * transcript, so there is no ansi_format() pass to expand `@` codes, and
     * the colour numbers are parameterised from the P4_CONFIG_PS_COLOR_*
     * values rather than fixed. Everything that reaches the transcript uses
     * the palette in components/ansi/ansi_palette.h.
     *
     * A user-supplied `prompt` template takes over the whole line. It is
     * expanded with escape support (so `$e` works on a real terminal) and
     * wrapped in the prompt color. */
    if (strcmp(s_prompt_template, P4_CONFIG_PROMPT_DEFAULT_TEMPLATE) != 0) {
        char rendered[SHELL_PROMPT_RENDER_BYTES];

        shell_prompt_expand(rendered, sizeof(rendered), true);
        len = snprintf(prompt_buf, sizeof(prompt_buf),
                       "\x1B[%dm%s\x1B[0m", P4_CONFIG_PS_COLOR_PROMPT, rendered);
        if (len > 0 && (size_t)len < sizeof(prompt_buf)) {
            shell_uart_console_write_text(prompt_buf);
            return;
        }
        shell_uart_console_write_text(rendered);
        return;
    }

    /* Default PowerShell-style colored prompt: "PS " (bright white) + path
     * (bright yellow) + "> " (bright white). On the UART console this renders
     * with ANSI SGR codes for a native PowerShell look. The LVGL input line
     * uses the plain-text form from shell_prompt_render_plain(). */
    {
        char cwd_buf[P4_CONFIG_PS_PATH_MAX_DISPLAY + 8];
        shell_get_cwd_for_prompt(cwd_buf, sizeof(cwd_buf));

        /* Build colored prompt: \e[97mPS \e[93m<path>\e[97m> \e[0m */
        len = snprintf(prompt_buf, sizeof(prompt_buf),
                       "\x1B[%dm" P4_CONFIG_PS_PREFIX "\x1B[%dm%s\x1B[%dm" P4_CONFIG_PS_SUFFIX "\x1B[0m",
                       P4_CONFIG_PS_COLOR_PREFIX,
                       P4_CONFIG_PS_COLOR_PATH, cwd_buf,
                       P4_CONFIG_PS_COLOR_SUFFIX);
        if (len > 0 && (size_t)len < sizeof(prompt_buf)) {
            shell_uart_console_write_text(prompt_buf);
        } else {
            shell_uart_console_write_text(P4_CONFIG_SHELL_PROMPT);
        }
    }
}

/* Capture verbs are meta-commands: their transcript echo is suppressed so a
 * screenshot never contains the harness's own command line. */
static bool shell_command_is_capture_verb(const char *line)
{
    static const char *const verbs[] = {"screenshot", "scr", "capture",
                                       "cls", "clear"};
    char word[16];
    size_t i = 0;

    if (line == NULL) {
        return false;
    }
    while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t' && i < sizeof(word) - 1) {
        word[i] = line[i];
        i++;
    }
    word[i] = '\0';
    for (size_t v = 0; v < sizeof(verbs) / sizeof(verbs[0]); v++) {
        if (shell_text_equals_ignore_case(word, verbs[v])) {
            return true;
        }
    }
    return false;
}

void shell_uart_console_submit_command(const char *command)
{
    /* Both copies are command-sized and would dominate the UART console
     * task's 12 KB stack, so they are heap-allocated here. */
    char *command_copy = malloc(SHELL_COMMAND_BYTES);
    char *transcript_command = malloc(SHELL_COMMAND_BYTES);

    if (command == NULL || command[0] == '\0' || command_copy == NULL || transcript_command == NULL) {
        free(command_copy);
        free(transcript_command);
        return;
    }

    /* A serial command is user activity: reset the power idle clock and wake
     * the display if the idle timer had switched it off. */
    if (shell_core_command_ops.pm_notify_activity != NULL) {
        shell_core_command_ops.pm_notify_activity();
    }

    snprintf(command_copy, SHELL_COMMAND_BYTES, "%s", command);
    shell_format_command_for_transcript(command_copy, transcript_command, SHELL_COMMAND_BYTES);

    /* Serialize UART submissions so two console lines can never interleave
     * their transcript writes. */
    if (s_shell_command_lock != NULL) {
        (void)xSemaphoreTake(s_shell_command_lock, portMAX_DELAY);
    }

    /* The transcript and history are LVGL-backed state, so take the LVGL
     * lock before touching them from this non-LVGL task. */
    if (!lvgl_port_lock(0)) {
        shell_schedule_transcript_appendf("shell: failed to lock LVGL for UART command %s\n", transcript_command);
        shell_record_errorf("uart", ESP_FAIL, "Failed to lock LVGL for UART command %s", transcript_command);
        if (s_shell_command_lock != NULL) {
            xSemaphoreGive(s_shell_command_lock);
        }
        free(command_copy);
        free(transcript_command);
        return;
    }

    /* Echo the submitted line with the SAME prompt the UI and the serial
     * prompt use. The old static SHELL_PROMPT always showed "\" regardless of
     * the cwd, so a serial command's transcript line disagreed with the prompt
     * (and a harness marker could not be found reliably). Build into a local
     * buffer: shell_prompt_render_plain() returns a shared static.
     *
     * The capture verbs are meta-commands: echoing them puts the harness's own
     * `screenshot` line into the very frame it is capturing (a race that makes
     * two captures of the same screen differ) and into a user's scrollback.
     * They run exactly like any other command, only without the echo. */
    if (!shell_command_is_capture_verb(transcript_command)) {
        char prompt_buf[SHELL_PROMPT_RENDER_BYTES];

        shell_prompt_expand(prompt_buf, sizeof(prompt_buf), false);
        if (prompt_buf[0] == '\0') {
            snprintf(prompt_buf, sizeof(prompt_buf), "%s", SHELL_PROMPT);
        }
        shell_transcript_appendf("%s%s\n", prompt_buf, transcript_command);
    }
    if (shell_command_should_store_history(command_copy)) {
        shell_store_command_history(command_copy);
    }
    shell_reset_history_cursor();

    /* Jump to the output of the submitted command even when the user was
     * reading earlier history. */
    shell_force_transcript_scroll_to_end();

    /* Release the LVGL lock BEFORE dispatching to the worker. A command such
     * as `edit` opens the modal editor with an lv_async_call, which the LVGL
     * task services by taking the same lock; if we still held it here, the
     * LVGL task would block on it while this (console) task waits for the
     * worker, deadlocking the LVGL task into a watchdog reboot. */
    lvgl_port_unlock();

    /* Run the command on the worker task when possible. */
    if (shell_core_command_ops.execute_command_async != NULL) {
        shell_core_command_ops.execute_command_async(command_copy);
    } else if (shell_core_command_ops.execute_command != NULL) {
        shell_core_command_ops.execute_command(command_copy);
    }

    if (s_shell_command_lock != NULL) {
        xSemaphoreGive(s_shell_command_lock);
    }

    free(command_copy);
    free(transcript_command);
}

/* ========================================================================
 * POWERSHELL-STYLE PROMPT PATH HELPER
 * ========================================================================
 * Returns the current working directory formatted for the prompt.
 * Truncates long paths with "..." prefix to keep the prompt compact.
 *
 * Thread-safe: writes into the caller-provided @p buf so no shared state
 * exists between the UART console task and the LVGL input-line task, both of
 * which render the prompt.
 */

void shell_get_cwd_for_prompt(char *buf, size_t buf_size)
{
    const char *cwd = shell_current_cwd();

    if (buf == NULL || buf_size == 0) {
        return;
    }

    if (cwd == NULL || cwd[0] == '\0') {
        snprintf(buf, buf_size, "%s", P4_CONFIG_PS_PATH_SEPARATOR);
        return;
    }

    size_t len = strlen(cwd);
    if (len <= P4_CONFIG_PS_PATH_MAX_DISPLAY) {
        snprintf(buf, buf_size, "%s", cwd);
        return;
    }

    /* Truncate: show "..." + last portion */
    const char *last_sep = strrchr(cwd, '\\');
    if (last_sep == NULL) last_sep = strrchr(cwd, '/');
    if (last_sep == NULL) {
        /* No separator found — truncate from beginning */
        size_t keep = P4_CONFIG_PS_PATH_MAX_DISPLAY - 3;
        if (keep > len) keep = len;
        snprintf(buf, buf_size, "...%s", cwd + len - keep);
        return;
    }

    size_t suffix_len = strlen(last_sep);
    if (suffix_len + 3 > P4_CONFIG_PS_PATH_MAX_DISPLAY) {
        /* Even the suffix alone is too long */
        size_t keep = P4_CONFIG_PS_PATH_MAX_DISPLAY - 3;
        if (keep > suffix_len) keep = suffix_len;
        snprintf(buf, buf_size, "...%s", last_sep + suffix_len - keep);
    } else {
        snprintf(buf, buf_size, "...%s", last_sep);
    }
}

/* ========================================================================
 * USB KEYBOARD INPUT BRIDGE
 * ======================================================================== */

/**
 * Inject a USB keyboard event into the shell CLI input line.
 * This function is called from the USB module task context via the
 * registered input callback. It dispatches an LVGL async call to
 * safely manipulate the input line textarea from the LVGL task.
 */

/* FIFO of key events waiting for the LVGL task.
 *
 * `lv_async_call()` must NOT be used once per key: in LVGL 9 every async call
 * is a period-0 timer and `lv_timer_create()` inserts timers at the head of the
 * list, so a burst of async calls runs in *reverse* order. `hid type` sends a
 * key every 6 ms, which is faster than the LVGL handler drains, so a whole
 * burst arrives queued and `vault type` would type a scrambled password
 * ("abcdefghij" came out "abcedfihg"). One async call now drains a FIFO.
 *
 * The control block is heap-allocated on first use, not static: the on-board
 * test image links every component and has no low-SRAM headroom left, and the
 * static array plus its lock/flag made ld discard newlib's .sbss sections. The
 * previous per-key `calloc()` path also used the heap, so this does not add a
 * runtime allocation failure mode that did not exist before. A single pointer
 * stays in BSS; the serialisation uses the scheduler critical section, which
 * needs no static spinlock. */
typedef struct {
    portMUX_TYPE lock;
    bool drain_scheduled;
    shell_key_fifo_t queue;
} shell_usb_key_ctrl_t;

/* Allocated once in shell_init() (single-threaded): the on-board test image
 * links every component and has no low-SRAM headroom, so the block and its
 * lock must not be static. A NULL block means "typing unavailable", which is
 * the same outcome as the old per-key calloc() failure. */
static shell_usb_key_ctrl_t *s_usb_key_ctrl;

/* Tab-completion cycle state: remembers the whole input line being completed
 * and how many times Tab was pressed, so repeated Tab cycles the matches. */
static char s_tab_last_word[SHELL_COMMAND_BYTES];
static int s_tab_match_index;

/* USB HID Ctrl modifier bits (HID standard; see components/usb/usb.h
 * USB_KEY_MOD_*. shell cannot include usb.h (usb already requires shell),
 * so the two stable bit values are mirrored here). */
#define SHELL_USB_MOD_LEFT_CTRL   0x01
#define SHELL_USB_MOD_RIGHT_CTRL  0x10

/**
 * Tab completion: complete the last word of the input line through the command
 * module's `complete_line` provider (help-table command names, aliases,
 * subcommands/flags, installed apps, and SD paths). A unique match fills it
 * in; repeated Tab cycles the matches. Runs on the LVGL task, so the
 * command-sized buffers are heap-allocated.
 */
void shell_input_line_tab_complete(void)
{
    char *input = malloc(SHELL_COMMAND_BYTES);
    char *completion = malloc(384);
    char *rebuilt = malloc(SHELL_COMMAND_BYTES);
    const char *word;
    size_t prefix_len = 0;
    int total;

    if (input == NULL || completion == NULL || rebuilt == NULL) {
        free(input);
        free(completion);
        free(rebuilt);
        return;
    }

    if (shell_core_command_ops.complete_line == NULL) {
        free(input);
        free(completion);
        free(rebuilt);
        return;
    }

    shell_extract_input_text(input, SHELL_COMMAND_BYTES);
    if (input[0] == '\0') {
        free(input);
        free(completion);
        free(rebuilt);
        return;
    }

    /* The word is the last whitespace-delimited token; the prefix is
     * everything before it (including the trailing space). */
    {
        const char *last_space = strrchr(input, ' ');

        word = last_space != NULL ? last_space + 1 : input;
        prefix_len = (size_t)(word - input);
    }

    /* Reset the cycle when the line changes. */
    if (strcmp(input, s_tab_last_word) != 0) {
        snprintf(s_tab_last_word, sizeof(s_tab_last_word), "%s", input);
        s_tab_match_index = 0;
    }

    total = shell_core_command_ops.complete_line(input, s_tab_match_index, completion, 384);
    if (total <= 0) {
        free(input);
        free(completion);
        free(rebuilt);
        shell_input_line_ghost_refresh();
        return;
    }

    /* Fill prefix + completion. */
    if (prefix_len > 0) {
        snprintf(rebuilt, SHELL_COMMAND_BYTES, "%.*s%s", (int)prefix_len, input, completion);
    } else {
        snprintf(rebuilt, SHELL_COMMAND_BYTES, "%s", completion);
    }
    shell_input_line_set_text(rebuilt);

    s_tab_match_index = (s_tab_match_index + 1) % total;

    free(input);
    free(completion);
    free(rebuilt);
    shell_input_line_ghost_refresh();
}

/* ========================================================================
 * INLINE GHOST COMPLETION
 * ======================================================================== */

static void shell_ghost_hide(void)
{
    lv_obj_t *ghost = windows_get_input_ghost();

    if (ghost != NULL) {
        lv_obj_set_hidden(ghost, true);
    }
}

void shell_input_line_ghost_refresh(void)
{
    lv_obj_t *il = windows_get_input_line();
    lv_obj_t *ghost = windows_get_input_ghost();
    char *input = NULL;
    char *best = NULL;
    const char *text;
    const char *last_space;
    const char *word;
    size_t word_len;
    int total;

#if !P4_CONFIG_COMPLETION_GHOST
    (void)il;
    (void)input;
    (void)best;
    (void)text;
    (void)last_space;
    (void)word;
    (void)word_len;
    (void)total;
    shell_ghost_hide();
    return;
#endif

    if (il == NULL || ghost == NULL || shell_core_command_ops.ghost_line == NULL) {
        shell_ghost_hide();
        return;
    }
    if (shell_history_search_active()) {
        shell_ghost_hide();
        return;
    }
    if (shell_core_command_ops.modal_is_active != NULL && shell_core_command_ops.modal_is_active()) {
        shell_ghost_hide();
        return;
    }

    text = lv_textarea_get_text(il);
    if (text == NULL || text[0] == '\0') {
        shell_ghost_hide();
        return;
    }
    /* Ghost only makes sense with the caret at the end of the line. */
    if (lv_textarea_get_cursor_pos(il) != (uint32_t)strlen(text)) {
        shell_ghost_hide();
        return;
    }

    input = malloc(SHELL_COMMAND_BYTES);
    best = malloc(384);
    if (input == NULL || best == NULL) {
        free(input);
        free(best);
        shell_ghost_hide();
        return;
    }

    shell_extract_input_text(input, SHELL_COMMAND_BYTES);
    if (input[0] == '\0') {
        free(input);
        free(best);
        shell_ghost_hide();
        return;
    }

    total = shell_core_command_ops.ghost_line(input, best, 384);
    if (total <= 0) {
        free(input);
        free(best);
        shell_ghost_hide();
        return;
    }

    last_space = strrchr(input, ' ');
    word = last_space != NULL ? last_space + 1 : input;
    word_len = strlen(word);
    if (strncasecmp(best, word, word_len) != 0 || best[word_len] == '\0') {
        free(input);
        free(best);
        shell_ghost_hide();
        return;
    }

    /* Place the muted suffix right after the rendered text. Hide it when the
     * text already fills (and therefore scrolls) the input line. */
    {
        lv_point_t size = {0, 0};
        const lv_font_t *font = lv_obj_get_style_text_font(il, LV_PART_MAIN);

        lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x > lv_obj_get_content_width(il)) {
            free(input);
            free(best);
            shell_ghost_hide();
            return;
        }
        lv_label_set_text(ghost, best + word_len);
        lv_obj_set_pos(ghost, size.x, 0);
    }
    lv_obj_set_hidden(ghost, false);

    free(input);
    free(best);
}

/* ========================================================================
 * REVERSE-HISTORY SEARCH (Ctrl+R)
 * ======================================================================== */

typedef struct {
    bool active;
    char query[96];
    size_t query_len;
    int match;                        /* 0 = newest matching entry */
    char draft[SHELL_COMMAND_BYTES];  /* line before the search began */
} shell_history_search_t;

static shell_history_search_t s_search;

bool shell_history_search_active(void)
{
    return s_search.active;
}

static void shell_history_search_hide_label(void)
{
    lv_obj_t *lbl = windows_get_search_label();

    if (lbl != NULL) {
        lv_obj_set_hidden(lbl, true);
    }
}

static void shell_history_search_show_label(void)
{
    lv_obj_t *lbl = windows_get_search_label();
    lv_obj_t *row = windows_get_input_row();

    if (lbl == NULL) {
        return;
    }
    lv_label_set_text_fmt(lbl, "(reverse-i-search) '%s':", s_search.query);
    if (row != NULL) {
        lv_obj_align_to(lbl, row, LV_ALIGN_OUT_TOP_LEFT, 0, 2);
    }
    lv_obj_set_hidden(lbl, false);
}

/** Show the s_search.match-th newest history entry containing the query. */
static void shell_history_search_apply(void)
{
    size_t count = shell_history_get_count();
    const char *chosen = NULL;
    int seen = 0;
    int i;

    if (count > 0) {
        for (i = (int)count - 1; i >= 0; i--) {
            const char *entry = shell_history_get((size_t)i);

            if (entry == NULL) {
                continue;
            }
            if (s_search.query_len == 0 || shell_history_search_matches(entry, s_search.query)) {
                if (seen == s_search.match) {
                    chosen = entry;
                    break;
                }
                seen++;
            }
        }
    }
    if (chosen != NULL) {
        shell_input_line_set_text(chosen);
    }
    shell_history_search_show_label();
}

static void shell_history_search_begin(void)
{
    char *cur;

    if (s_search.active) {
        s_search.match++;
        shell_history_search_apply();
        return;
    }
    cur = malloc(SHELL_COMMAND_BYTES);
    if (cur != NULL) {
        shell_extract_input_text(cur, SHELL_COMMAND_BYTES);
        snprintf(s_search.draft, sizeof(s_search.draft), "%s", cur);
        free(cur);
    } else {
        s_search.draft[0] = '\0';
    }
    s_search.query[0] = '\0';
    s_search.query_len = 0;
    s_search.match = 0;
    s_search.active = true;
    shell_ghost_hide();
    shell_history_search_apply();
}

static void shell_history_search_cancel(void)
{
    if (!s_search.active) {
        return;
    }
    s_search.active = false;
    shell_input_line_set_text(s_search.draft);
    shell_history_search_hide_label();
    shell_input_line_ghost_refresh();
}

static void shell_history_search_accept(void)
{
    if (!s_search.active) {
        return;
    }
    s_search.active = false;
    shell_history_search_hide_label();
    shell_reset_history_cursor();
    shell_input_line_ghost_refresh();
}

static void shell_history_search_cycle(int dir)
{
    if (!s_search.active) {
        return;
    }
    if (dir < 0) {
        s_search.match++;
    } else if (s_search.match > 0) {
        s_search.match--;
    }
    shell_history_search_apply();
}

/** Consume a USB key while reverse search is active; start it on Ctrl+R. */
static bool shell_history_search_handle_key(uint8_t key_code, uint8_t modifiers, char ch)
{
    bool ctrl = (modifiers & (SHELL_USB_MOD_LEFT_CTRL | SHELL_USB_MOD_RIGHT_CTRL)) != 0;

    if (ctrl && key_code == 0x15) { /* Ctrl+R */
        shell_history_search_begin();
        return true;
    }
    if (!s_search.active) {
        return false;
    }
    if (ch == '\n' || ch == '\r') {
        shell_history_search_accept();
    } else if (ch == '\b') {
        if (s_search.query_len > 0) {
            s_search.query[--s_search.query_len] = '\0';
        }
        shell_history_search_apply();
    } else if (ch == 0x1B) {
        shell_history_search_cancel();
    } else if (ch >= 0x20 && ch <= 0x7E) {
        if (s_search.query_len + 1 < sizeof(s_search.query)) {
            s_search.query[s_search.query_len++] = ch;
            s_search.query[s_search.query_len] = '\0';
        }
        s_search.match = 0;
        shell_history_search_apply();
    } else if (key_code == 0x52) { /* Up: older */
        shell_history_search_cycle(-1);
    } else if (key_code == 0x51) { /* Down: newer */
        shell_history_search_cycle(1);
    }
    return true;
}

/* USB HID Ctrl modifier bits are defined earlier (with the reverse-search
 * handler); kept once to avoid a duplicate macro warning. */

/** Move the input-line cursor one word in @p dir (-1 left, +1 right),
 * emacs-style: skip spaces, then skip a word run. Walks codepoints (not
 * bytes) so multibyte text never tears. Positions are letter indices. */
static void shell_input_cursor_word(lv_obj_t *input_line, int dir)
{
    const char *text;
    /* Offset table is heap-allocated: this runs on the LVGL task, whose
     * stack is far smaller than a command-sized local. */
    uint32_t *offs = NULL;
    uint32_t letters = 0;
    uint32_t pos;
    uint32_t target;

    if (input_line == NULL || (dir != -1 && dir != +1)) {
        return;
    }
    text = lv_textarea_get_text(input_line);
    if (text == NULL) {
        return;
    }
    pos = lv_textarea_get_cursor_pos(input_line);

    /* Pass 1: map every letter index to its byte offset. */
    {
        uint32_t count = 0;
        uint32_t b = 0;
        uint32_t cp;
        size_t len;
        while (text[b] != '\0') {
            if (!shell_utf8_decode(text + b, strlen(text + b), &cp, &len)) {
                len = 1;
            }
            count++;
            b += (uint32_t)len;
        }
        offs = malloc((count + 1) * sizeof(uint32_t));
        if (offs == NULL) {
            return;
        }
        letters = count;
        b = 0;
        for (count = 0; count < letters; count++) {
            uint32_t cp;
            size_t len;
            offs[count] = b;
            if (!shell_utf8_decode(text + b, strlen(text + b), &cp, &len)) {
                len = 1;
            }
            b += (uint32_t)len;
        }
        offs[letters] = b;
    }
    if (pos > letters) {
        pos = letters;
    }
    target = pos;

    /* A word character is anything but ASCII space/tab. */
    if (dir < 0) {
        while (target > 0) {
            uint32_t cp = (unsigned char)text[offs[target - 1]];
            if (cp != ' ' && cp != '\t') {
                break;
            }
            target--;
        }
        while (target > 0) {
            uint32_t cp = (unsigned char)text[offs[target - 1]];
            if (cp == ' ' || cp == '\t') {
                break;
            }
            target--;
        }
    } else {
        while (target < letters) {
            uint32_t cp = (unsigned char)text[offs[target]];
            if (cp != ' ' && cp != '\t') {
                break;
            }
            target++;
        }
        while (target < letters) {
            uint32_t cp = (unsigned char)text[offs[target]];
            if (cp == ' ' || cp == '\t') {
                break;
            }
            target++;
        }
    }
    free(offs);
    lv_textarea_set_cursor_pos(input_line, (int32_t)target);
}

/** Inject one key event into the shell input line. Runs on the LVGL task and
 *  owns no storage: the caller passes a stack copy taken from the FIFO. */
static void shell_usb_keyboard_inject_one(const shell_key_event_t *ctx)
{
    lv_obj_t *input_line;

    /* While a native modal surface is open, every USB key goes to it. */
    if (shell_core_command_ops.modal_is_active != NULL && shell_core_command_ops.modal_is_active()) {
        /* Global chord hotkeys fire in non-editor modals (dialog/list are
         * consumed on close, so the line runs next); the editor keeps its
         * full Ctrl vocabulary and never yields a chord. */
        if (!windows_editor_mode_active() &&
            shell_core_command_ops.bind_lookup_chord != NULL &&
            shell_core_command_ops.execute_command_async != NULL) {
            char *bound = malloc(SHELL_COMMAND_BYTES);
            if (bound != NULL) {
                if (shell_core_command_ops.bind_lookup_chord(ctx->key_code, ctx->modifiers,
                                                    bound, SHELL_COMMAND_BYTES)) {
                    shell_core_command_ops.execute_command_async(bound);
                    free(bound);
                    return;
                }
                free(bound);
            }
        }
        char ch = '\0';
        if (shell_core_command_ops.usb_key_to_ascii != NULL &&
            shell_core_command_ops.usb_key_to_ascii(ctx->key_code, ctx->modifiers, &ch)) {
            /* fall through with the ascii char */
        } else {
            ch = '\0';
        }
        if (shell_core_command_ops.modal_handle_usb_key != NULL) {
            shell_core_command_ops.modal_handle_usb_key(ctx->key_code, ctx->modifiers, ch);
        }
        return;
    }

    input_line = windows_get_input_line();
    if (input_line == NULL) {
        return;
    }

    /* Ctrl+C foreground break (HID 0x06 = 'c'): never typed, never routed
     * to modals (handled above). With no key-wait active it aborts a
     * running command, or clears the idle input line DOS-style. Active
     * waits (term/pause/choice/menu) own their keys through the sync path
     * and the guard below, so a remote `term` session still receives ^C;
     * an active reverse-search keeps its keys too. */
    {
        bool ctrl = (ctx->modifiers & (SHELL_USB_MOD_LEFT_CTRL | SHELL_USB_MOD_RIGHT_CTRL)) != 0;
        if (ctrl && ctx->key_code == 0x06 && !shell_key_wait_is_active() &&
            !shell_history_search_active()) {
            if (shell_is_command_busy()) {
                shell_request_abort();
            } else {
                lv_textarea_set_text(input_line, "");
            }
            return;
        }
    }

    /* Reverse-history search (Ctrl+R) owns the input line while active. */
    {
        char search_ch = '\0';

        if (shell_core_command_ops.usb_key_to_ascii != NULL) {
            (void)shell_core_command_ops.usb_key_to_ascii(ctx->key_code, ctx->modifiers, &search_ch);
        }
        if (shell_history_search_handle_key(ctx->key_code, ctx->modifiers, search_ch)) {
            return;
        }
    }

    /* Ctrl+letter chord hotkeys (`bind ^X`). The ASCII mapper below ignores
     * Ctrl, so chords would otherwise arrive as typed letters; they fire
     * here instead, before printing. ^C is reserved for break (handled
     * above) and never matches. Queued behind a running command like any
     * submission. */
    if (shell_core_command_ops.bind_lookup_chord != NULL &&
        shell_core_command_ops.execute_command_async != NULL) {
        char *bound = malloc(SHELL_COMMAND_BYTES);
        if (bound != NULL) {
            if (shell_core_command_ops.bind_lookup_chord(ctx->key_code, ctx->modifiers,
                                                bound, SHELL_COMMAND_BYTES)) {
                shell_core_command_ops.execute_command_async(bound);
                free(bound);
                return;
            }
            free(bound);
        }
    }

    {
        char ch = '\0';

        if (shell_core_command_ops.usb_key_to_ascii != NULL &&
            shell_core_command_ops.usb_key_to_ascii(ctx->key_code, ctx->modifiers, &ch)) {
            if (ch == '\n' || ch == '\r') {
                /* Enter key: submit the command */
                lv_obj_send_event(input_line, LV_EVENT_READY, NULL);
            } else if (ch == '\b') {
                /* Backspace: delete last character */
                lv_textarea_delete_char(input_line);
            } else if (ch == 0x1B) {
                /* ESC: clear the input line */
                lv_textarea_set_text(input_line, "");
            } else if (ch == '\t') {
                /* Tab: complete the current word (commands, aliases, paths). */
                shell_input_line_tab_complete();
            } else if (ch >= 0x20 && ch <= 0x7E) {
                /* Printable ASCII character */
                lv_textarea_add_char(input_line, (uint8_t)ch);
            }
        } else {
            /* Non-printable key: handle navigation and editing */
            switch (ctx->key_code) {
            case 0x4F: /* Right arrow: move cursor right (Ctrl: word jump) */
                if ((ctx->modifiers & (SHELL_USB_MOD_LEFT_CTRL | SHELL_USB_MOD_RIGHT_CTRL)) != 0) {
                    shell_input_cursor_word(input_line, +1);
                } else {
                    lv_textarea_cursor_right(input_line);
                }
                break;
            case 0x50: /* Left arrow: move cursor left (Ctrl: word jump) */
                if ((ctx->modifiers & (SHELL_USB_MOD_LEFT_CTRL | SHELL_USB_MOD_RIGHT_CTRL)) != 0) {
                    shell_input_cursor_word(input_line, -1);
                } else {
                    lv_textarea_cursor_left(input_line);
                }
                break;
            case 0x51: /* Down arrow: recall newer history */
                shell_recall_history(1);
                break;
            case 0x52: /* Up arrow: recall older history */
                shell_recall_history(-1);
                break;
            case 0x4C: /* Delete: remove char at cursor (forward) */
                lv_textarea_delete_char_forward(input_line);
                break;
            case 0x4B: /* PageUp: scroll the transcript up one page */
                {
                    lv_obj_t *transcript = windows_get_transcript();
                    int32_t page = transcript != NULL ? lv_obj_get_height(transcript) : 0;
                    windows_scroll_transcript_by(-page);
                }
                break;
            case 0x4E: /* PageDown: scroll the transcript down one page */
                {
                    lv_obj_t *transcript = windows_get_transcript();
                    int32_t page = transcript != NULL ? lv_obj_get_height(transcript) : 0;
                    windows_scroll_transcript_by(page);
                }
                break;
            case 0x4A: /* Home: move to beginning */
                lv_textarea_set_cursor_pos(input_line, 0);
                break;
            case 0x4D: /* End: move to end */
                lv_textarea_set_cursor_pos(input_line, LV_TEXTAREA_CURSOR_LAST);
                break;
            default:
                /* Bound function keys (F1..F12 via `bind`) fire their line
                 * onto the command worker. Modals and key waits never reach
                 * here (they are claimed earlier), so a bind cannot hijack
                 * a prompt. The line buffer is heap-sized: the LVGL task
                 * stack is no place for a command-sized local. */
                if (shell_core_command_ops.bind_lookup_fkey != NULL &&
                    shell_core_command_ops.execute_command_async != NULL) {
                    char *bound = malloc(P4_CONFIG_COMMAND_BYTES);
                    if (bound != NULL) {
                        if (shell_core_command_ops.bind_lookup_fkey(ctx->key_code, bound,
                                                           P4_CONFIG_COMMAND_BYTES)) {
                            shell_core_command_ops.execute_command_async(bound);
                            free(bound);
                            return;
                        }
                        free(bound);
                    }
                }
                break;
            }
        }
    }

    shell_input_line_ghost_refresh();
}

/* Drain the key FIFO on the LVGL task, oldest first. One async call serves a
 * whole burst, so ordering does not depend on LVGL's head-inserted timers. */
static void shell_usb_keyboard_drain_cb(void *user_data)
{
    (void)user_data;

    for (;;) {
        shell_key_event_t event;
        bool have_event = false;
        shell_usb_key_ctrl_t *ctrl;

        ctrl = s_usb_key_ctrl;
        if (ctrl != NULL) {
            portENTER_CRITICAL(&ctrl->lock);
            have_event = shell_key_fifo_pop(&ctrl->queue, &event);
            if (!have_event) {
                ctrl->drain_scheduled = false;
            }
            portEXIT_CRITICAL(&ctrl->lock);
        }

        if (!have_event) {
            break;
        }
        shell_usb_keyboard_inject_one(&event);
    }
}

void shell_usb_keyboard_input(uint8_t key_code, uint8_t modifiers, bool pressed)
{
    tui_raw_input_event_t raw = {
        .kind = TUI_RAW_KEY,
        .source = TUI_RAW_SRC_USB,
        .code = key_code,
        .modifiers = modifiers,
        .pressed = pressed,
    };

    /* USB and BLE keyboards both arrive here: publish on the one raw path
     * before the CLI/key-wait handling so subscribers never miss a release. */
    shell_key_wait_poll_tick();
    shell_raw_input_publish(&raw);

    /* Only process key press events (not releases) for CLI injection */
    if (!pressed) {
        return;
    }

    /* An active keypress wait consumes the key directly and never reaches
     * the input line, so answering `pause` or `choice` cannot leave stray
     * characters at the prompt. Handled synchronously here rather than in
     * the LVGL async callback because the wait runs on the command worker
     * task and must not depend on an LVGL round trip. */
    if (s_key_wait_active) {
        char ch = '\0';

        if (shell_core_command_ops.usb_key_to_ascii != NULL &&
            shell_core_command_ops.usb_key_to_ascii(key_code, modifiers, &ch)) {
            if (ch == '\n') {
                ch = '\r';
            }
        } else {
            /* Non-printable keys still satisfy an "any key" wait. */
            ch = '\r';
        }

        shell_key_wait_submit(ch);
        return;
    }

    /* Queue the event and make sure exactly one drain call is pending. The
     * queue is FIFO: LVGL 9's `lv_async_call()` inserts timers at the head of
     * its list, so one call per key would replay a burst backwards. */
    bool need_schedule = false;
    shell_usb_key_ctrl_t *ctrl = s_usb_key_ctrl;

    if (ctrl == NULL) {
        return;
    }
    portENTER_CRITICAL(&ctrl->lock);
    if (shell_key_fifo_push(&ctrl->queue, key_code, modifiers)) {
        if (!ctrl->drain_scheduled) {
            ctrl->drain_scheduled = true;
            need_schedule = true;
        }
    }
    portEXIT_CRITICAL(&ctrl->lock);

    if (!need_schedule) {
        return;
    }

    /* Runs on the USB HID/event task, so the timer-list mutation must be
     * serialised against lv_timer_handler() exactly like every other
     * lv_async_call from a foreign task (F53: MEPC 0xcececece). */
    if (!lvgl_port_lock(portMAX_DELAY)) {
        portENTER_CRITICAL(&ctrl->lock);
        ctrl->drain_scheduled = false;
        portEXIT_CRITICAL(&ctrl->lock);
        return;
    }
    bool queued = (lv_async_call(shell_usb_keyboard_drain_cb, NULL) == LV_RESULT_OK);
    lvgl_port_unlock();

    if (!queued) {
        /* OOM in lv_async_call(): leave the events queued and clear the flag so
         * the next key press retries the drain. Retrying keeps the order; the
         * queue is bounded, so a persistent failure cannot grow it. */
        portENTER_CRITICAL(&ctrl->lock);
        ctrl->drain_scheduled = false;
        portEXIT_CRITICAL(&ctrl->lock);
    }
}

/* ========================================================================
 * SYSTEM INFO COMMANDS
 * ======================================================================== */

/* The command table itself lives in shell_core.c (see the accessors in
 * shell.h); its size is the public entry count. */
#define SHELL_HELP_ENTRY_COUNT ((int)shell_help_entry_count())

/** Print one help entry with the given label prefix. The command name is a
 *  tap-confirm hyperlink (`help <name>`); padding is applied to the plain
 *  label first so the summary column stays aligned. */
static void shell_help_print_entry(const shell_help_entry_t *e)
{
    char label[16];
    char target[32];

    if (e == NULL) {
        return;
    }
    snprintf(label, sizeof(label), "%-12s", e->name);
    snprintf(target, sizeof(target), "help %s", e->name);
    shell_transcript_appendf_ansi("  ");
    /* Only register a click region if there's room; once the table is full the
     * label still prints but is not tappable. The region limit is small (32)
     * because each slot owns a heap-allocated command string and the table
     * lives in .bss. */
    if (s_click_region_count < SHELL_CLICK_REGION_MAX) {
        shell_transcript_append_link(label, target);
    } else {
        shell_transcript_appendf_ansi(SH_LINK "%s" SH_RST, label);
    }
    shell_transcript_appendf_ansi(" %s\n", e->summary);
}

void shell_command_help(int argc, char **argv)
{
    /* help <cmd> - print one entry */
    if (argc >= 2 && argv[1] != NULL &&
        argv[1][0] != '\0' && argv[1][0] != '/') {
        int i;
        for (i = 0; i < SHELL_HELP_ENTRY_COUNT; i++) {
            if (shell_text_equals_ignore_case(argv[1], shell_core_help_entries[i].name)) {
                shell_transcript_appendf_ansi(SH_SUBHEAD SH_BOLD "P4MiniShell: %s" SH_RST "\n",
                                              shell_core_help_entries[i].name);
                shell_help_print_entry(&shell_core_help_entries[i]);
                shell_transcript_appendf_ansi(SH_MUTE "Run " SH_EXE "help /all" SH_RST
                                              SH_MUTE " to list every command.\n" SH_RST);
                return;
            }
        }
        shell_transcript_appendf_ansi(SH_ERR "help: unknown command '%s'\n" SH_RST,
                                      argv[1]);
        shell_transcript_appendf_ansi(SH_MUTE "Try " SH_EXE "help /all" SH_RST
                                      SH_MUTE " for the full command list.\n" SH_RST);
        return;
    }

    /* help /all - full offline command reference */
    if (argc >= 2 && argv[1] != NULL &&
        (shell_text_equals_ignore_case(argv[1], "/all") ||
         shell_text_equals_ignore_case(argv[1], "/?"))) {
        int i;
        shell_transcript_appendf_ansi(SH_SUBHEAD SH_BOLD "P4MiniShell Command Reference (" SH_RST
                                      SH_NUM "%d" SH_RST SH_SUBHEAD " commands)" SH_RST "\n",
                                      SHELL_HELP_ENTRY_COUNT);
        for (i = 0; i < SHELL_HELP_ENTRY_COUNT; i++) {
            shell_transcript_appendf_ansi("  " SH_LINK "%-12s" SH_RST " %s\n",
                                          shell_core_help_entries[i].name,
                                          shell_core_help_entries[i].summary);
        }
        shell_transcript_appendf_ansi(SH_MUTE "Offline reference: every command above is runnable. "
                                      "Run " SH_EXE "help <command>" SH_RST SH_MUTE
                                      " for a single line.\n" SH_RST);
        return;
    }

    /* help - quick summary (existing curated list) */
    shell_transcript_appendf_ansi(SH_SUBHEAD SH_BOLD "P4MiniShell Commands:" SH_RST "\n");
    if (shell_core_command_ops.sd_is_mounted != NULL && !shell_core_command_ops.sd_is_mounted()) {
        shell_transcript_appendf_ansi(SH_MUTE "No SD card detected - insert a microSD card to use files, "
                                      "config, and scripts.\n" SH_RST);
    }
    shell_transcript_appendf_ansi("  " SH_EXE "help" SH_RST " | sysinfo | clear/cls | reboot | version/ver | about | debug | mem\n");
    shell_transcript_appendf_ansi("  " SH_EXE "ps" SH_RST " | " SH_EXE "tasks" SH_RST " | " SH_EXE "top" SH_RST " [/b] - FreeRTOS task list (name, state, priority, core, stack, CPU%)\n");
    shell_transcript_appendf_ansi("  " SH_EXE "brightness" SH_RST " <0-100> | " SH_EXE "rotate" SH_RST " <0|90|180|270> | " SH_EXE "battery" SH_RST " | " SH_EXE "volume" SH_RST " <0-100>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "config" SH_RST " [KEY=VALUE|save|reset [key]|factory] - persistent settings (CONFIG.SYS)\n");
    shell_transcript_appendf_ansi("  " SH_EXE "gpio" SH_RST " list | status | read <pin> | set <pin> <0|1>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "cd" SH_RST " [path] | " SH_EXE "copy" SH_RST " <src> <dst> | " SH_EXE "move" SH_RST " <src> <dst>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "dir" SH_RST " [path] [/W] [/P] [/S] [/B] [/L] [/A:attrs] [/O:order]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "del" SH_RST " <path> | " SH_EXE "ren" SH_RST " <src> <dst> | " SH_EXE "md" SH_RST " <path> | " SH_EXE "rd" SH_RST " <path>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "type" SH_RST " <path> | " SH_EXE "write" SH_RST " <path> <text> | " SH_EXE "append" SH_RST " <path> <text> | " SH_EXE "touch" SH_RST " <path>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "set" SH_RST " [NAME=VALUE] | " SH_EXE "set /a" SH_RST " NAME=<expr> | " SH_EXE "set /p" SH_RST " NAME=<prompt>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "calc" SH_RST " [NAME=] <expr> | " SH_EXE "calc" SH_RST " /deg | /rad | /angle | /hex - float calculator (ABS SIN COS TAN PI RAN# LEN HEX$ ...)\n");
    shell_transcript_appendf_ansi("  " SH_EXE "alias" SH_RST " [name[=value]] | " SH_EXE "alias /save" SH_RST " [/load] [file] | " SH_EXE "unalias" SH_RST " <name>  (DOSKEY-style macros)\n");
    shell_transcript_appendf_ansi("  " SH_EXE "path" SH_RST " [dirs] | " SH_EXE "echo" SH_RST " <text> | " SH_EXE "echo" SH_RST " on|off | " SH_EXE "call" SH_RST " <file.bat>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "attrib" SH_RST " [+-RHSA] <path> | " SH_EXE "label" SH_RST " [name] | " SH_EXE "xcopy" SH_RST " <src> <dst> [/S]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "chkdsk" SH_RST " [path] [/F] | " SH_EXE "format" SH_RST " [/FS:FAT|FAT32] [/A:size] [/V:label] [/Q]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "if" SH_RST " [not] errorlevel|exist|\"a\"==\"b\" cmd | " SH_EXE "goto" SH_RST " <label> | " SH_EXE "shift" SH_RST " | " SH_EXE "exit" SH_RST " [/b] [code]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "pause" SH_RST " | " SH_EXE "choice" SH_RST " [/C:keys] [/N] [/T:c,secs] [/S] [text] | " SH_EXE "setlocal" SH_RST " | " SH_EXE "endlocal" SH_RST "\n");
    shell_transcript_appendf_ansi("  " SH_EXE "launch" SH_RST " | " SH_EXE "launch" SH_RST " <name> [args] | " SH_EXE "launch" SH_RST " /list | " SH_EXE "apps" SH_RST " | " SH_EXE "delay" SH_RST " <ms>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "prompt" SH_RST " [template] | " SH_EXE "date" SH_RST " [MM-DD-YYYY] | " SH_EXE "time" SH_RST " [HH:MM[:SS]]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "find" SH_RST " <text> [file] [/I] [/N] [/C] [/V] | " SH_EXE "more" SH_RST " [file] | " SH_EXE "fc" SH_RST " <f1> <f2>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "find" SH_RST " [path] [/NAME:pat] [/SIZE:spec] [/NEWER:date] [/OLDER:date] [/DIRS] [/B] - recursive file discovery\n");
    shell_transcript_appendf_ansi("  " SH_EXE "tree" SH_RST " [path] [/F] [/A] | " SH_EXE "sort" SH_RST " [file] [/R] [/I] [/U]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "sd" SH_RST " info | ls [path] | stat <path> | cat <path> [bytes] | " SH_EXE "sdeject" SH_RST "\n");
    shell_transcript_appendf_ansi("  " SH_EXE "disk" SH_RST " list | detail | clean | create partition primary [size=N] | delete partition N | format\n");
    shell_transcript_appendf_ansi("  " SH_EXE "wifi" SH_RST " status | scan [/b] | diag | connect [ssid pass] | setup [on|off]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "ping" SH_RST " <host-or-ip> [count] | " SH_EXE "dns" SH_RST " <hostname> (nslookup)\n");
    shell_transcript_appendf_ansi("  " SH_EXE "httpget" SH_RST " <url> [localfile]  (alias " SH_EXE "wget" SH_RST ")\n");
    shell_transcript_appendf_ansi("  " SH_EXE "bluetooth" SH_RST " status | scan [limit] | advertise <on [name]|off> | connect <addr> | disconnect\n");
    shell_transcript_appendf_ansi("  " SH_EXE "usb" SH_RST " status | ls [path] | keyboard <on|off> | mouse <on|off>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "c6ota" SH_RST " <sd:/path|http[s]://url|default>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "display" SH_RST " info | resolution | refresh | power <on|sleep|off>\n");
    shell_transcript_appendf_ansi("  " SH_EXE "keyboard" SH_RST " show | hide | toggle | status\n");
    shell_transcript_appendf_ansi("  " SH_EXE "windows" SH_RST " info\n");
    shell_transcript_appendf_ansi("  " SH_EXE "certs" SH_RST " info | list | add <file> | remove <name> | rebuild | reload\n");
    shell_transcript_appendf_ansi("  " SH_EXE "hostname" SH_RST " [name] | " SH_EXE "uptime" SH_RST " | " SH_EXE "df" SH_RST
                                  " | " SH_EXE "himem" SH_RST " info|alloc|free|lock|unlock|fill|load|save|crc\n");
    shell_transcript_appendf_ansi("  " SH_EXE "service" SH_RST " install|remove|list|start|stop | " SH_EXE "lock" SH_RST
                                  " <name> | " SH_EXE "unlock" SH_RST " <name> | " SH_EXE "signal" SH_RST
                                  " <name> | " SH_EXE "wait" SH_RST " <name> [/t:secs]\n");
    shell_transcript_appendf_ansi("  " SH_EXE "menu" SH_RST " <items...> | " SH_EXE "form" SH_RST " <fields...>"
                                  " - modal choice and input surfaces\n");
    shell_transcript_appendf_ansi(SH_MUTE "History recall:" SH_RST " Prev/Next buttons above the keyboard\n");
    shell_transcript_appendf_ansi(SH_MUTE "Redirection:" SH_RST " > file (overwrite) | >> file (append) | < file (input)\n");
    shell_transcript_appendf_ansi(SH_MUTE "Pipes:" SH_RST " cmd1 | cmd2 | cmd3 (up to %d stages)\n", P4_CONFIG_PIPE_STAGE_MAX);
    shell_transcript_appendf_ansi(SH_MUTE "Chaining:" SH_RST " a & b (both) | a && b (if a works) | a || b (if a fails)\n");
    shell_transcript_appendf_ansi(SH_MUTE "Quoting:" SH_RST " \"text\" groups, 'text' is literal, ^c escapes one character\n");
    shell_transcript_appendf_ansi(SH_SUBHEAD "Getting started:" SH_RST " " SH_EXE "dir" SH_RST " | " SH_EXE "cd" SH_RST " <path> | "
                                  SH_EXE "write" SH_RST " <file> <text> | " SH_EXE "type" SH_RST " <file> | "
                                  SH_EXE "edit" SH_RST " <file> | " SH_EXE "config" SH_RST " | "
                                  SH_EXE "wifi connect" SH_RST " <ssid> <pass>\n");
    shell_transcript_appendf_ansi(SH_MUTE "Full offline reference: " SH_EXE "help /all" SH_RST
                                  SH_MUTE " | one command: " SH_EXE "help <command>" SH_RST "\n");
}

void shell_command_sysinfo(void)
{
    uint32_t task_count = uxTaskGetNumberOfTasks();
    uint32_t uptime_sec = time_get_uptime_sec();
    size_t free_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t total_heap = heap_caps_get_total_size(MALLOC_CAP_8BIT);
    size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    uint32_t days = uptime_sec / 86400;
    uint32_t hours = (uptime_sec % 86400) / 3600;
    uint32_t mins = (uptime_sec % 3600) / 60;
    uint32_t secs = uptime_sec % 60;
    unsigned int heap_pct = (unsigned int)(total_heap > 0 ? (free_heap * 100 / total_heap) : 0);

    shell_transcript_appendf_ansi(SH_SUBHEAD SH_BOLD "P4MiniShell System Information:" SH_RST "\n");
    /* Machine-readable identity line: host tools grep `board.id: <slug>` to map
     * a COM port to a board profile (tools/board_ports.py). */
    shell_transcript_appendf_ansi("  " SH_LBL "board.id:" SH_RST " %s\n", BOARD_CFG_ID);
    shell_transcript_appendf_ansi("  " SH_LBL "board.requested_name:" SH_RST " %s\n", SHELL_BOARD_REQUESTED);
    shell_transcript_appendf_ansi("  " SH_LBL "board.detected_name:" SH_RST " %s\n", SHELL_BOARD_DETECTED);
    shell_transcript_appendf_ansi("  " SH_LBL "version:" SH_RST " %d.%d.%d\n",
                             P4_CONFIG_VERSION_MAJOR,
                             P4_CONFIG_VERSION_MINOR,
                             P4_CONFIG_VERSION_PATCH);
    shell_transcript_appendf_ansi("  " SH_LBL "title:" SH_RST " %s\n", s_title);
    {
        const esp_app_desc_t *d = esp_app_get_description();
        const char *date = (d != NULL) ? d->date : "n/a";
        const char *time = (d != NULL) ? d->time : "n/a";
        const char *git  = (d != NULL) ? d->version : "n/a";
        shell_transcript_appendf_ansi("  " SH_LBL "build:" SH_RST " %s %s\n", date, time);
        shell_transcript_appendf_ansi("  " SH_LBL "git:" SH_RST " %s\n", git);
    }
    if (time_is_synchronized()) {
        shell_transcript_appendf_ansi("  " SH_LBL "time:" SH_RST " %s %s " SH_OK "(synced)" SH_RST "\n",
                                 time_get_formatted(),
                                 time_get_timezone());
    } else {
        shell_transcript_appendf_ansi("  " SH_LBL "time:" SH_RST " %s %s " SH_WARN "(unsynced)" SH_RST "\n",
                                 time_get_formatted(),
                                 time_get_timezone());
    }

    /* Display info from the display manager */
    {
        display_info_t disp_info = display_get_info();
        shell_transcript_appendf_ansi("  " SH_LBL "display:" SH_RST " %" PRId32 " x %" PRId32 " (native %" PRId32 " x %" PRId32
                                 "), %s, reset GPIO %d, backlight GPIO %d\n",
                                 disp_info.resolution.current_width,
                                 disp_info.resolution.current_height,
                                 disp_info.resolution.native_width,
                                 disp_info.resolution.native_height,
                                 disp_info.panel_driver,
                                 BOARD_CFG_LCD_RST_GPIO,
                                 BOARD_CFG_LCD_BACKLIGHT_GPIO);
        char power_str[24];
        shell_colour_value(power_str, sizeof(power_str),
                           disp_info.power_state == DISPLAY_POWER_ON ? SH_OK :
                           disp_info.power_state == DISPLAY_POWER_SLEEP ? SH_WARN : SH_ERR,
                           disp_info.power_state == DISPLAY_POWER_ON ? "on" :
                           disp_info.power_state == DISPLAY_POWER_SLEEP ? "sleep" : "off");
        shell_transcript_appendf_ansi("  " SH_LBL "display.state:" SH_RST " brightness=%d%% rotation=%s power=%s refresh=%" PRIu32 "Hz\n",
                                 disp_info.brightness_percent,
                                 display_rotation_to_string(disp_info.rotation),
                                 power_str,
                                 disp_info.refresh.current_hz);
        shell_transcript_appendf_ansi("  " SH_LBL "display.timing:" SH_RST " pclk=%" PRIu32 "MHz, lanes=%d, bitrate=%" PRIu32
                                 "Mbps, hsync=%" PRIu32 " hbp=%" PRIu32 " hfp=%" PRIu32
                                 " vsync=%" PRIu32 " vbp=%" PRIu32 " vfp=%" PRIu32 "\n",
                                 disp_info.refresh.pixel_clock_mhz,
                                 disp_info.mipi_lane_num,
                                 disp_info.refresh.dsi_lane_bitrate_mbps,
                                 disp_info.hsync, disp_info.hbp, disp_info.hfp,
                                 disp_info.vsync, disp_info.vbp, disp_info.vfp);
        shell_transcript_appendf_ansi("  " SH_LBL "display.buffer:" SH_RST " draw=%" PRIu32 ", double=%d, dma=%d, spiram=%d, sw_rotate=%d\n",
                                 disp_info.draw_buffer_size,
                                 disp_info.double_buffer ? 1 : 0,
                                 disp_info.buffer_dma ? 1 : 0,
                                 disp_info.buffer_spiram ? 1 : 0,
                                 disp_info.sw_rotate ? 1 : 0);
        shell_transcript_appendf_ansi("  " SH_LBL "touch:" SH_RST " %s on I2C%d, SDA GPIO %d, SCL GPIO %d, %dHz, pullup=%d\n",
                                 disp_info.touch_driver,
                                 BOARD_CFG_I2C_PORT,
                                 BOARD_CFG_I2C_SDA_GPIO,
                                 BOARD_CFG_I2C_SCL_GPIO,
                                 BOARD_CFG_I2C_CLK_SPEED_HZ,
                                 BOARD_CFG_I2C_ENABLE_INTERNAL_PULLUP);
    }

    shell_transcript_appendf_ansi("  " SH_LBL "audio:" SH_RST " I2S%d BCLK=%d WS=%d DOUT=%d MCLK=%d amp=%d volume=%d%%\n",
                             BOARD_CFG_I2S_PORT,
                             BSP_I2S_SCLK,
                             BSP_I2S_LCLK,
                             BSP_I2S_DOUT,
                             BSP_I2S_MCLK,
                             BSP_POWER_AMP_IO,
                             shell_core_command_ops.get_volume_percent != NULL
                                 ? shell_core_command_ops.get_volume_percent() : 0);
    shell_transcript_appendf_ansi("  " SH_LBL "battery:" SH_RST " adc_gpio=%d divider=%d:%d range=%dmV..%dmV\n",
                             BOARD_CFG_BATTERY_ADC_GPIO,
                             BOARD_CFG_BATTERY_DIVIDER_NUMERATOR,
                             BOARD_CFG_BATTERY_DIVIDER_DENOMINATOR,
                             BOARD_CFG_BATTERY_EMPTY_MV,
                             BOARD_CFG_BATTERY_FULL_MV);
    shell_transcript_appendf_ansi("  " SH_LBL "hardware.rgb:" SH_RST " gpio=%d ws2812=%d\n",
                             BOARD_CFG_RGB_LED_GPIO,
                             BOARD_CFG_RGB_LED_IS_WS2812);
    shell_transcript_appendf_ansi("  " SH_LBL "hardware.camera:" SH_RST " supported=%d\n", BOARD_CFG_CAMERA_SUPPORTED);
    shell_transcript_appendf_ansi("  " SH_LBL "hardware.imu:" SH_RST " supported=%d\n", BOARD_CFG_IMU_SUPPORTED);
    shell_transcript_appendf_ansi("  " SH_LBL "storage:" SH_RST " spiffs=%s, sd=%s\n", BSP_SPIFFS_MOUNT_POINT, BSP_SD_MOUNT_POINT);
    shell_transcript_appendf_ansi("  " SH_LBL "c6.hosted_transport:" SH_RST " sdio reset_gpio=%d\n",
                                 BOARD_CFG_C6_HOST_RESET_GPIO);
    if (shell_core_command_ops.c6ota_is_busy != NULL && shell_core_command_ops.c6ota_is_busy()) {
        shell_transcript_appendf_ansi("  " SH_LBL "c6.hosted_transport.busy:" SH_RST " " SH_WARN "yes" SH_RST "\n");
    } else {
        shell_transcript_appendf_ansi("  " SH_LBL "c6.hosted_transport.busy:" SH_RST " " SH_OK "no" SH_RST "\n");
    }
        shell_transcript_appendf_ansi("  " SH_LBL "idf:" SH_RST " %s\n", esp_get_idf_version());
        shell_transcript_appendf_ansi("  " SH_LBL "freertos:" SH_RST " tasks=%" PRIu32 " uptime=%" PRIu32 "d %" PRIu32 "h %" PRIu32 "m %" PRIu32 "s\n",
                                 task_count, days, hours, mins, secs);
        shell_transcript_appendf_ansi("  " SH_LBL "heap:" SH_RST " free=%u bytes, internal_free=%u bytes, total=%u bytes (",
                                 (unsigned int)free_heap, (unsigned int)free_internal,
                                 (unsigned int)total_heap);
        if (heap_pct < P4_CONFIG_HEADER_MEM_LOW_PCT) {
            shell_transcript_appendf_ansi(SH_ERR "%u%%" SH_RST ")\n", heap_pct);
        } else {
            shell_transcript_appendf_ansi(SH_OK "%u%%" SH_RST ")\n", heap_pct);
        }
#if CONFIG_SPIRAM
    shell_transcript_appendf_ansi("  " SH_LBL "psram:" SH_RST " " SH_OK "enabled" SH_RST ", total=%u bytes, free=%u bytes\n",
                             (unsigned int)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
                             (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
#else
    shell_transcript_appendf_ansi("  " SH_LBL "psram:" SH_RST " " SH_MUTE "disabled" SH_RST "\n");
#endif

    if (shell_core_command_ops.append_sysinfo_summary != NULL) {
        shell_core_command_ops.append_sysinfo_summary();
    }
}

void shell_command_version(void)
{
    uint32_t task_count = uxTaskGetNumberOfTasks();
    uint32_t uptime_sec = time_get_uptime_sec();
    size_t free_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t total_heap = heap_caps_get_total_size(MALLOC_CAP_8BIT);
    const char *idf_ver = esp_get_idf_version();
    unsigned int heap_pct = (unsigned int)(total_heap > 0 ? (free_heap * 100 / total_heap) : 0);

    shell_transcript_appendf_ansi(SH_HEAD "%s" SH_RST "\n", SHELL_BOOT_MESSAGE);
    shell_transcript_appendf_ansi("  " SH_LBL "version:" SH_RST " %d.%d.%d\n",
                             P4_CONFIG_VERSION_MAJOR,
                             P4_CONFIG_VERSION_MINOR,
                             P4_CONFIG_VERSION_PATCH);
    {
        const esp_app_desc_t *d = esp_app_get_description();
        const char *date = (d != NULL) ? d->date : "n/a";
        const char *time = (d != NULL) ? d->time : "n/a";
        const char *git  = (d != NULL) ? d->version : "n/a";
        shell_transcript_appendf_ansi("  " SH_LBL "build:" SH_RST " %s %s\n", date, time);
        shell_transcript_appendf_ansi("  " SH_LBL "git:" SH_RST " %s\n", git);
    }
    if (idf_ver != NULL) {
        shell_transcript_appendf_ansi("  " SH_LBL "idf:" SH_RST " %s\n", idf_ver);
    } else {
        shell_transcript_appendf_ansi("  " SH_LBL "idf:" SH_RST " " SH_ERR "unknown" SH_RST "\n");
    }
    shell_transcript_appendf_ansi("  " SH_LBL "board:" SH_RST " %s (%s)\n", SHELL_BOARD_REQUESTED, SHELL_BOARD_DETECTED);
    shell_transcript_appendf_ansi("  " SH_LBL "chip:" SH_RST " %s rev %d, %d cores\n",
                             CONFIG_IDF_TARGET, 1, 2);
    char synced_str[24];
    shell_colour_value(synced_str, sizeof(synced_str),
                       time_is_synchronized() ? SH_OK : SH_WARN,
                       time_is_synchronized() ? "(synced)" : "(unsynced)");
    shell_transcript_appendf_ansi("  " SH_LBL "time:" SH_RST " %s %s " SH_RST "%s\n",
                             time_get_formatted(),
                             time_get_timezone(),
                             synced_str);
    shell_transcript_appendf_ansi("  " SH_LBL "uptime:" SH_RST " %" PRIu32 "s\n", uptime_sec);
    shell_transcript_appendf_ansi("  " SH_LBL "heap:" SH_RST " %u/%u bytes free (",
                             (unsigned int)free_heap, (unsigned int)total_heap);
    if (heap_pct < P4_CONFIG_HEADER_MEM_LOW_PCT) {
        shell_transcript_appendf_ansi(SH_ERR "%u%%" SH_RST ")\n", heap_pct);
    } else {
        shell_transcript_appendf_ansi(SH_OK "%u%%" SH_RST ")\n", heap_pct);
    }
    shell_transcript_appendf_ansi("  " SH_LBL "tasks:" SH_RST " %" PRIu32 "\n", task_count);
}

void shell_command_about(void)
{
    uint32_t task_count = uxTaskGetNumberOfTasks();
    int64_t uptime_us = esp_timer_get_time() - s_boot_timestamp_us;
    uint32_t uptime_sec = (uint32_t)(uptime_us / 1000000ULL);
    const char *idf_ver = esp_get_idf_version();

    shell_transcript_appendf_ansi(SH_HEAD SH_BOLD "%s" SH_RST " - Embedded DOS-style command shell\n", P4_CONFIG_PRODUCT_NAME);
    shell_transcript_appendf_ansi("  " SH_LBL "about.version:" SH_RST " %d.%d.%d\n",
                             P4_CONFIG_VERSION_MAJOR,
                             P4_CONFIG_VERSION_MINOR,
                             P4_CONFIG_VERSION_PATCH);
    {
        const esp_app_desc_t *d = esp_app_get_description();
        const char *date = (d != NULL) ? d->date : "n/a";
        const char *time = (d != NULL) ? d->time : "n/a";
        const char *git  = (d != NULL) ? d->version : "n/a";
        shell_transcript_appendf_ansi("  " SH_LBL "about.build:" SH_RST " %s %s\n", date, time);
        shell_transcript_appendf_ansi("  " SH_LBL "about.git:" SH_RST " %s\n", git);
    }
    shell_transcript_appendf_ansi("  " SH_LBL "about.board:" SH_RST " %s (%s)\n", SHELL_BOARD_REQUESTED, SHELL_BOARD_DETECTED);
    if (idf_ver != NULL) {
        shell_transcript_appendf_ansi("  " SH_LBL "about.idf:" SH_RST " %s\n", idf_ver);
    } else {
        shell_transcript_appendf_ansi("  " SH_LBL "about.idf:" SH_RST " " SH_ERR "unknown" SH_RST "\n");
    }
    {
        /* Report the live panel/touch instead of a baked-in reference string,
         * so a port (e.g. the M5Stack Tab5) never advertises the wrong panel. */
        display_info_t display = display_get_info();
        shell_transcript_appendf_ansi("  " SH_LBL "about.display:" SH_RST " %s %ldx%ld MIPI-DSI, %s touch\n",
                                      display.panel_driver != NULL ? display.panel_driver : "panel",
                                      (long)display.resolution.native_width,
                                      (long)display.resolution.native_height,
                                      display.touch_driver != NULL ? display.touch_driver : "touch");
    }
    shell_transcript_appendf_ansi("  " SH_LBL "about.ui:" SH_RST " locked transcript with touch keyboard, history buttons, and command prompt\n");
    shell_transcript_appendf_ansi("  " SH_LBL "about.header:" SH_RST " real-time status bar (WiFi, BT, USB, SD, MEM, CPU, BAT) from FreeRTOS\n");
    shell_transcript_appendf_ansi("  " SH_LBL "about.uptime:" SH_RST " %" PRIu32 "d %" PRIu32 "h %" PRIu32 "m %" PRIu32 "s\n",
                             uptime_sec / 86400,
                             (uptime_sec % 86400) / 3600,
                             (uptime_sec % 3600) / 60,
                             uptime_sec % 60);
    shell_transcript_appendf_ansi("  " SH_LBL "about.tasks:" SH_RST " %" PRIu32 "\n", task_count);

    /* License: MIT notice + third-party summary (always surfaced). */
    shell_transcript_appendf_ansi(SH_SUBHEAD "License" SH_RST "\n");
    shell_transcript_appendf_ansi("  " SH_LBL "license:" SH_RST " %s\n", P4_CONFIG_COPYRIGHT_NOTICE);
    shell_transcript_appendf_ansi("  " SH_MUTE "P4MiniShell is open-source software released under the MIT "
                                  "License. See LICENSE for the full text.\n" SH_RST);
    shell_transcript_appendf_ansi(SH_SUBHEAD "Third-party components" SH_RST "\n");
    shell_transcript_appendf_ansi("  ESP-IDF / esp_app_format (Espressif) - Apache-2.0\n");
    shell_transcript_appendf_ansi("  LVGL (LVGL Kft) - MIT\n");
    shell_transcript_appendf_ansi("  esp_lvgl_port, esp_hosted, esp_wifi_remote, led_strip, board BSP (Espressif) - Apache-2.0\n");
    shell_transcript_appendf_ansi("  FreeRTOS kernel - MIT | lwIP - BSD-3-Clause | FatFs - BSD-1-Clause\n");
    shell_transcript_appendf_ansi("  protobuf-c - BSD-2-Clause | usb host stack (Espressif) - Apache-2.0\n");
    shell_transcript_appendf_ansi("  " SH_MUTE "Full license texts ship in the project's managed_components/ "
                                  "directories.\n" SH_RST);
}

void shell_command_mem(void)
{
    /* One report, two renderers: `mem` and `os mem` read the same p4heap
     * snapshot, so the human and machine surfaces can never disagree on a
     * pool. `mem.heap` stays the whole-heap figure (internal + PSRAM). */
    p4heap_report_t rep;
    p4heap_report(&rep);
    size_t free_heap = rep.internal_free + rep.psram_free;
    size_t total_heap = rep.internal_total + rep.psram_total;
    size_t min_free = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
    uint32_t task_count = uxTaskGetNumberOfTasks();
    unsigned int heap_pct = (unsigned int)(total_heap > 0 ? (free_heap * 100 / total_heap) : 0);

    shell_transcript_appendf_ansi("  " SH_LBL "mem.heap:" SH_RST " free=%u bytes, total=%u bytes (",
                             (unsigned int)free_heap, (unsigned int)total_heap);
    if (heap_pct < P4_CONFIG_HEADER_MEM_LOW_PCT) {
        shell_transcript_appendf_ansi(SH_ERR "%u%%" SH_RST ")\n", heap_pct);
    } else {
        shell_transcript_appendf_ansi(SH_OK "%u%%" SH_RST ")\n", heap_pct);
    }
    shell_transcript_appendf_ansi("  " SH_LBL "mem.heap_min:" SH_RST " %u bytes\n", (unsigned int)min_free);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.internal:" SH_RST " %u bytes free\n",
                             (unsigned int)rep.internal_free);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.internal.largest:" SH_RST " %u bytes\n",
                             (unsigned int)rep.internal_largest);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.internal.high:" SH_RST " %u bytes\n",
                             (unsigned int)rep.internal_high_water);
    /* DMA pool detail (bugs.md F23): `mem.internal` includes non-DMA RAM,
     * so hardware consumers (esp-aes descriptors, SDMMC bounce) go by
     * `mem.dma.largest` — one contiguous DMA block is what they allocate. */
    shell_transcript_appendf_ansi("  " SH_LBL "mem.dma.free:" SH_RST " %u bytes\n",
                             (unsigned int)rep.dma_free);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.dma.largest:" SH_RST " %u bytes\n",
                             (unsigned int)rep.dma_largest);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.dma.high:" SH_RST " %u bytes\n",
                             (unsigned int)rep.dma_high_water);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.tasks:" SH_RST " %" PRIu32 "\n", task_count);
#if CONFIG_SPIRAM
    shell_transcript_appendf_ansi("  " SH_LBL "mem.psram.free:" SH_RST " %u bytes\n",
                             (unsigned int)rep.psram_free);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.psram.total:" SH_RST " %u bytes\n",
                             (unsigned int)rep.psram_total);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.psram.largest:" SH_RST " %u bytes\n",
                             (unsigned int)rep.psram_largest);
    shell_transcript_appendf_ansi("  " SH_LBL "mem.psram.high:" SH_RST " %u bytes\n",
                             (unsigned int)rep.psram_high_water);
#else
    shell_transcript_appendf_ansi("  " SH_LBL "mem.psram:" SH_RST " " SH_MUTE "disabled" SH_RST "\n");
#endif
}

/* ========================================================================
 * LOCALE (lightweight internationalization)
 * ======================================================================== */
int shell_command_locale(int argc, char **argv)
{
    locale_id_t id;

    if (argc == 1) {
        char date_buf[16], time_buf[16], num_buf[24];
        struct tm lt = time_get_local();

        id = locale_get();
        locale_format_date(lt.tm_mon + 1, lt.tm_mday, lt.tm_year + 1900, date_buf, sizeof(date_buf));
        locale_format_time(lt.tm_hour, lt.tm_min, lt.tm_sec, time_buf, sizeof(time_buf));
        locale_format_number(1234567, num_buf, sizeof(num_buf));

        shell_transcript_appendf("locale: %s\n", locale_name(id));
        shell_transcript_appendf("  date sample: %s\n", date_buf);
        shell_transcript_appendf("  time sample: %s\n", time_buf);
        shell_transcript_appendf("  num  sample: %s\n", num_buf);
        return 0;
    }

    if (argc == 2) {
        if (strcmp(argv[1], "list") == 0) {
            shell_transcript_appendf("available locales: US UK DE FR\n");
            shell_transcript_appendf("current: %s\n", locale_name(locale_get()));
            return 0;
        }
        if (shell_text_equals_ignore_case(argv[1], "US")) {
            locale_set(LOCALE_US);
        } else if (shell_text_equals_ignore_case(argv[1], "UK")) {
            locale_set(LOCALE_UK);
        } else if (shell_text_equals_ignore_case(argv[1], "DE")) {
            locale_set(LOCALE_DE);
        } else if (shell_text_equals_ignore_case(argv[1], "FR")) {
            locale_set(LOCALE_FR);
        } else {
            shell_print_error("locale: unknown locale '%s' (valid: US UK DE FR)", argv[1]);
            return 2;
        }
        shell_print_ok("locale: set to %s", argv[1]);
        return 0;
    }

    shell_print_usage("Usage: locale [US|UK|DE|FR|list]  (show/set locale)");
    return 2;
}
/* ========================================================================

 * TASK INTROSPECTION (ps / tasks / top)
 * ========================================================================
 * Read-only FreeRTOS task listing surfaced by `ps`, `tasks`, and `top`. It
 * reads a uxTaskGetSystemState() snapshot (heap-allocated, capped by
 * P4_CONFIG_TASK_SNAPSHOT_MAX) and prints each task's name, state, priority,
 * core, stack high-water mark (minimum free stack since creation) and, for
 * `top`, the CPU share since the previous sample. No task is modified, so the
 * feature is inherently read-only and safe from the command worker task.
 */

/** One entry of the previous-runtime bookkeeping used to compute per-task CPU
 *  share between two `ps`/`top` samples. Keyed by the task's unique
 *  xTaskNumber so a deleted-and-recreated task is treated as a fresh sample. */
typedef struct {
    UBaseType_t task_number;   /**< xTaskNumber at the last sample. */
    uint32_t runtime;          /**< ulRunTimeCounter at the last sample. */
} shell_task_runtime_sample_t;

static shell_task_runtime_sample_t s_task_runtime_samples[P4_CONFIG_TASK_SNAPSHOT_MAX];
static int s_task_runtime_sample_count;
static uint32_t s_task_runtime_total;
static bool s_task_runtime_sample_valid;

/** Map a FreeRTOS eTaskState to a short three-letter label for the table. */
static const char *shell_task_state_label(eTaskState state)
{
    switch (state) {
    case eRunning:    return "RUN";
    case eReady:      return "RDY";
    case eBlocked:    return "BLK";
    case eSuspended:  return "SUS";
    case eDeleted:    return "DEL";
    default:          return "?";
    }
}

/**
 * Compute the CPU share (%) of one task since the previous `ps`/`top` sample
 * by diffing its run-time counter against the stored value (both are monotonic
 * unsigned counters, so wrapping deltas are still correct). Returns 0 when
 * there is no previous sample, the total runtime did not advance, or the task
 * is new.
 */
static int shell_task_cpu_percent(UBaseType_t task_number, uint32_t runtime,
                                  uint32_t total_runtime)
{
    int index;

    if (!s_task_runtime_sample_valid || total_runtime <= s_task_runtime_total) {
        return 0;
    }
    for (index = 0; index < s_task_runtime_sample_count; index++) {
        if (s_task_runtime_samples[index].task_number == task_number) {
            uint32_t task_delta = runtime - s_task_runtime_samples[index].runtime;
            uint32_t total_delta = total_runtime - s_task_runtime_total;
            if (total_delta == 0) {
                return 0;
            }
            return (int)((task_delta * 100) / total_delta);
        }
    }
    return 0;
}

/**
 * Compare two task rows for `/O:` sorting. Numeric keys compare numerically,
 * state compares the three-letter label; the name is the deterministic
 * tie-breaker for every key. Exposed (non-static) for the unit tests.
 */
int shell_task_row_compare(const shell_task_row_t *a, const shell_task_row_t *b,
                           shell_task_sort_key_t key, bool reverse)
{
    int result = 0;

    if (a == NULL || b == NULL) {
        return 0;
    }

    switch (key) {
    case SHELL_TASK_SORT_CPU:
        if (a->cpu_percent < b->cpu_percent) result = -1;
        else if (a->cpu_percent > b->cpu_percent) result = 1;
        break;
    case SHELL_TASK_SORT_STACK:
        if (a->highwater_bytes < b->highwater_bytes) result = -1;
        else if (a->highwater_bytes > b->highwater_bytes) result = 1;
        break;
    case SHELL_TASK_SORT_PRIORITY:
        if (a->priority < b->priority) result = -1;
        else if (a->priority > b->priority) result = 1;
        break;
    case SHELL_TASK_SORT_STATE:
        result = strcmp(a->state, b->state);
        break;
    case SHELL_TASK_SORT_NAME:
    default:
        result = 0;
        break;
    }

    /* Name is the tie-breaker so the order is deterministic. */
    if (result == 0) {
        result = strcmp(a->name, b->name);
    }

    return reverse ? -result : result;
}

/* qsort() takes no user pointer; the active sort settings live here on the
 * single command worker task, exactly like the `dir /O:` comparator. */
static shell_task_sort_key_t s_task_sort_key;
static bool s_task_sort_reverse;

static int shell_task_row_qsort_cmp(const void *left, const void *right)
{
    return shell_task_row_compare((const shell_task_row_t *)left,
                                  (const shell_task_row_t *)right,
                                  s_task_sort_key, s_task_sort_reverse);
}

/**
 * Parse a `/O:` value the same way `dir` does: each sort letter overwrites the
 * active key (last wins), a `-` prefix selects descending order. Returns false
 * on an unknown letter.
 */
static bool shell_task_parse_sort(const char *value, shell_task_sort_key_t *key,
                                  bool *reverse)
{
    while (*value != '\0') {
        if (*value == '-') {
            *reverse = true;
            value++;
            continue;
        }
        switch (toupper((unsigned char)*value)) {
        case 'N': *key = SHELL_TASK_SORT_NAME;     break;
        case 'C': *key = SHELL_TASK_SORT_CPU;      break;
        case 'S': *key = SHELL_TASK_SORT_STACK;    break;
        case 'P': *key = SHELL_TASK_SORT_PRIORITY; break;
        case 'T': *key = SHELL_TASK_SORT_STATE;    break;
        default:
            return false;
        }
        value++;
    }
    return true;
}

/**
 * Look up one task's runtime counter plus the snapshot total by handle.
 * Backs the task manager's per-slot CPU% (anchored at job spawn in the
 * command layer). Returns false when the handle is gone, the snapshot
 * fails, or a counter pointer is NULL.
 */
bool shell_task_runtime_for_handle(void *task_handle, uint32_t *runtime_out,
                                   uint32_t *total_out)
{
    TaskStatus_t *array;
    uint32_t obtained = 0;
    uint32_t total = 0;
    uint32_t i;

    if (task_handle == NULL || runtime_out == NULL || total_out == NULL) {
        return false;
    }
    array = shell_snapshot_alloc(&obtained, &total, NULL);
    if (array == NULL) {
        return false;
    }
    for (i = 0; i < obtained; i++) {
        if (array[i].xHandle == (TaskHandle_t)task_handle) {
            *runtime_out = (uint32_t)array[i].ulRunTimeCounter;
            *total_out = total;
            shell_snapshot_free(array);
            return true;
        }
    }
    shell_snapshot_free(array);
    return false;
}

/**
 * `ps` / `tasks` / `top` — list FreeRTOS tasks and their CPU usage.
 *
 * Usage: ps|tasks|top [/b] [/O:key]
 *   - no argument: colour-coded table (name, state, priority, core, stack
 *     high-water bytes, CPU% since the previous sample). `top` also prints a
 *     summary line with the task count, free heap, and uptime.
 *   - `/b`: uncoloured machine-parsable rows ("name state prio core headb cpu")
 *     suitable for redirection / pipes.
 *   - `/O:key`: sort by N (name), C (CPU), S (stack), P (priority), or T
 *     (state); a `-` prefix reverses. `top` defaults to CPU descending, while
 *     `ps`/`tasks` keep the FreeRTOS order unless `/O:` is given.
 *
 * Returns an ERRORLEVEL: 0 ok, 1 snapshot failure, 2 usage.
 */
int shell_command_ps(int argc, char **argv)
{
#if CONFIG_FREERTOS_USE_TRACE_FACILITY
    TaskStatus_t *task_status_array;
    shell_task_row_t *rows;
    uint32_t total_runtime = 0;
    uint32_t obtained = 0;
    bool bare = false;
    bool is_top = false;
    bool have_sort = false;
    shell_task_sort_key_t sort_key = SHELL_TASK_SORT_NAME;
    bool sort_reverse = false;
    uint32_t i;

    for (i = 1; i < (uint32_t)argc; i++) {
        if (argv[i][0] == '/' && (argv[i][1] == 'b' || argv[i][1] == 'B') && argv[i][2] == '\0') {
            bare = true;
            continue;
        }
        if (argv[i][0] == '/' && (argv[i][1] == 'o' || argv[i][1] == 'O')) {
            const char *value = argv[i] + 2;

            if (*value == ':' || *value == '=') {
                value++;
            }
            if (*value == '\0') {
                sort_key = SHELL_TASK_SORT_NAME;
            } else if (!shell_task_parse_sort(value, &sort_key, &sort_reverse)) {
                shell_print_error("ps: unknown /O key in %s", argv[i]);
                shell_print_usage("Usage: ps|tasks|top [/b] [/O:N|C|S|P|T]  (- prefix reverses)");
                return 2;
            }
            have_sort = true;
            continue;
        }
        shell_print_error("ps: unknown option %s", argv[i]);
        shell_print_usage("Usage: ps|tasks|top [/b] [/O:N|C|S|P|T]  (- prefix reverses)");
        return 2;
    }
    if (argc > 0) {
        is_top = shell_text_equals_ignore_case(argv[0], "top");
    }

    /* `top` behaves like real `top`: CPU-descending unless overridden. */
    if (!have_sort && is_top) {
        sort_key = SHELL_TASK_SORT_CPU;
        sort_reverse = true;
    }

    {
        shell_snapshot_rc_t snapshot_rc = SHELL_SNAPSHOT_OK;

        task_status_array = shell_snapshot_alloc(&obtained, &total_runtime,
                                                 &snapshot_rc);
        if (task_status_array == NULL) {
            if (snapshot_rc == SHELL_SNAPSHOT_NO_MEM) {
                shell_print_error("ps: out of memory for the task snapshot");
            } else {
                shell_print_error("ps: uxTaskGetSystemState returned no tasks");
            }
            return 1;
        }
    }

    /* Normalize the snapshot into lightweight rows so /O: can sort them with
     * a simple qsort (the CPU% is computed once per task here). */
    rows = calloc(obtained, sizeof(*rows));
    if (rows == NULL) {
        heap_caps_free(task_status_array);
        shell_print_error("ps: out of memory for the task rows");
        return 1;
    }

    for (i = 0; i < obtained; i++) {
        const TaskStatus_t *task = &task_status_array[i];
        int cpu = shell_task_cpu_percent(task->xTaskNumber,
                                         (uint32_t)task->ulRunTimeCounter,
                                         total_runtime);
        uint32_t highwater_bytes = task->usStackHighWaterMark * (uint32_t)sizeof(StackType_t);
        int core = -1;

#if configTASKLIST_INCLUDE_COREID
        core = (int)task->xCoreID;
#endif
        /* Unpinned tasks report tskNO_AFFINITY (0x7FFFFFFF); show that as "-"
         * in the table and -1 in the machine-readable form. */
        if (core == (int)tskNO_AFFINITY) {
            core = -1;
        }

        snprintf(rows[i].name, sizeof(rows[i].name), "%s", task->pcTaskName);
        snprintf(rows[i].state, sizeof(rows[i].state), "%s",
                 shell_task_state_label(task->eCurrentState));
        rows[i].priority = (unsigned int)task->uxCurrentPriority;
        rows[i].core = core;
        rows[i].highwater_bytes = highwater_bytes;
        rows[i].cpu_percent = cpu;
    }

    if (have_sort || is_top) {
        s_task_sort_key = sort_key;
        s_task_sort_reverse = sort_reverse;
        qsort(rows, (size_t)obtained, sizeof(rows[0]), shell_task_row_qsort_cmp);
    }

    if (is_top && !bare) {
        size_t free_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        uint32_t uptime_sec = (uint32_t)((esp_timer_get_time() - s_boot_timestamp_us) / 1000000);
        shell_transcript_appendf_ansi(SH_HEAD "Tasks (%u)" SH_RST " | "
                                      SH_LBL "heap free=" SH_RST SH_NUM "%u" SH_RST " | "
                                      SH_LBL "uptime=" SH_RST SH_NUM "%us" SH_RST "\n",
                                      (unsigned int)obtained,
                                      (unsigned int)free_heap,
                                      (unsigned int)uptime_sec);
    }

    if (!bare) {
        shell_transcript_appendf_ansi("  " SH_HEAD "%-16s" SH_RST " " SH_HEAD "%-3s" SH_RST " "
                                      SH_HEAD "Prio" SH_RST " " SH_HEAD "Core" SH_RST " "
                                      SH_HEAD "HeadB" SH_RST " " SH_HEAD "CPU%%" SH_RST "\n",
                                      "Name", "Sta");
    }

    for (i = 0; i < obtained; i++) {
        const shell_task_row_t *row = &rows[i];
        char core_label[16];

        snprintf(core_label, sizeof(core_label), "%d", row->core);

        if (bare) {
            shell_transcript_appendf("%s %s %u %s %u %d\n",
                                     row->name,
                                     row->state,
                                     row->priority,
                                     core_label,
                                     (unsigned int)row->highwater_bytes,
                                     row->cpu_percent);
        } else {
            shell_transcript_appendf_ansi("  " SH_VAL "%-16s" SH_RST " " SH_CMD "%-3s" SH_RST " "
                                          SH_NUM "%4u" SH_RST " " SH_VAL "%4s" SH_RST " "
                                          SH_NUM "%6u" SH_RST " " SH_NUM "%3d%%" SH_RST "\n",
                                          row->name,
                                          row->state,
                                          row->priority,
                                          core_label,
                                          (unsigned int)row->highwater_bytes,
                                          row->cpu_percent);
        }
    }

    /* Store the runtime bookkeeping for the next sample. */
    {
        int store = (int)obtained;
        if (store > P4_CONFIG_TASK_SNAPSHOT_MAX) {
            store = P4_CONFIG_TASK_SNAPSHOT_MAX;
        }
        for (i = 0; i < (uint32_t)store; i++) {
            s_task_runtime_samples[i].task_number = task_status_array[i].xTaskNumber;
            s_task_runtime_samples[i].runtime = (uint32_t)task_status_array[i].ulRunTimeCounter;
        }
        s_task_runtime_sample_count = store;
        s_task_runtime_total = total_runtime;
        s_task_runtime_sample_valid = true;
    }

    free(rows);
    heap_caps_free(task_status_array);
    return 0;
#else
    (void)argc;
    (void)argv;
    shell_print_muted("ps: FreeRTOS trace facility is disabled (CONFIG_FREERTOS_USE_TRACE_FACILITY)");
    return 0;
#endif
}

/* ========================================================================
 * HEADER STATUS
 * ======================================================================== */

/**
 * Compute instantaneous CPU load from the FreeRTOS idle-task runtime counter.
 * Returns 0 on the first call (no previous sample to diff against) and when
 * runtime stats are unavailable.
 */
static int shell_sample_cpu_percent(void)
{
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    /* Lightweight load estimate: the run-time stats clock is esp_timer (us), so
     * CPU% = 100 * (1 - idle_delta / wall_delta) using the idle counter of the
     * calling core. This deliberately AVOIDS uxTaskGetSystemState(): that full
     * task-list walk suspends scheduling long enough to delay the MIPI-DSI DMA
     * refill ISR and flashes the panel blue (the "BSOD" underrun). The `ps` /
     * `top` commands still use the full snapshot on demand. */
    static uint32_t s_last_idle_us;
    static int64_t s_last_total_us;
    /* Sum BOTH cores' idle counters: the P4 is dual-core, and using only the
     * calling core's idle counter against wall time reported near-zero CPU on
     * a busy board (the header bar and the LED2 CPU gauge both stayed green).
     * Two cores advance wall time twice as fast, hence the factor 2. */
    uint32_t idle_us = (uint32_t)(ulTaskGetIdleRunTimeCounterForCore(0) +
                                  ulTaskGetIdleRunTimeCounterForCore(1));
    int64_t total_us = esp_timer_get_time();
    int cpu_percent = 0;

    if (s_last_total_us != 0 && total_us > s_last_total_us) {
        uint32_t wall_delta = (uint32_t)(total_us - s_last_total_us);
        uint64_t total_delta = (uint64_t)wall_delta * 2u;
        uint32_t idle_delta = (idle_us >= s_last_idle_us)
                              ? (idle_us - s_last_idle_us) : 0;
        if (total_delta > 0) {
            cpu_percent = 100 - (int)((uint64_t)idle_delta * 100 / total_delta);
            if (cpu_percent < 0) cpu_percent = 0;
            if (cpu_percent > 100) cpu_percent = 100;
        }
    }

    s_last_idle_us = idle_us;
    s_last_total_us = total_us;
    return cpu_percent;
#else
    /* Without runtime stats, approximate load from heap pressure. */
    size_t free_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t total_heap = heap_caps_get_total_size(MALLOC_CAP_8BIT);
    int heap_pct = (total_heap > 0) ? (int)((free_heap * 100) / total_heap) : 100;
    int cpu_percent = 100 - heap_pct;

    if (cpu_percent < 0) cpu_percent = 0;
    if (cpu_percent > 100) cpu_percent = 100;
    return cpu_percent;
#endif
}

/* Telemetry cache: sampled by a dedicated low-priority task
 * (shell_telemetry_task), NOT on the LVGL task. The expensive work in this
 * block is uxTaskGetSystemState() (a full task-list walk) and the battery ADC
 * read; running them on the LVGL task every telemetry period stalled the
 * MIPI-DSI framebuffer fetch and flashed the panel blue (the "BSOD" DSI
 * underrun). The render task now reads only these cached values. */
static uint32_t s_tlm_free_heap;
static uint32_t s_tlm_total_heap;
static uint32_t s_tlm_task_count;
static int s_tlm_cpu_percent;
static int s_tlm_battery_percent;
static bool s_tlm_battery_ok;
static bool s_tlm_battery_charging;
static TaskHandle_t s_tlm_task;

/** Sample the expensive telemetry once. Runs on the telemetry task. */
static void shell_telemetry_sample(void)
{
    /* Skip during a C6 OTA: PSRAM is unavailable while the flash is written, so
     * the snapshot would only add contention, and the header is not updated. */
    if (shell_core_command_ops.c6ota_is_busy != NULL && shell_core_command_ops.c6ota_is_busy()) {
        return;
    }

    s_tlm_free_heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    s_tlm_total_heap = heap_caps_get_total_size(MALLOC_CAP_8BIT);
    s_tlm_task_count = uxTaskGetNumberOfTasks();
    s_tlm_cpu_percent = shell_sample_cpu_percent();

    /* Battery: record failure too so the panel can show "BAT N/C" instead of a
     * stale percentage. */
    s_tlm_battery_ok = false;
    if (shell_core_command_ops.battery_read != NULL &&
        shell_core_command_ops.battery_read(NULL, &s_tlm_battery_percent, NULL, NULL) == ESP_OK) {
        s_tlm_battery_ok = true;
    }
    s_tlm_battery_charging = shell_core_command_ops.battery_is_charging != NULL &&
                             shell_core_command_ops.battery_is_charging();
}

static void shell_telemetry_task(void *arg)
{
    (void)arg;
    for (;;) {
        shell_telemetry_sample();
        vTaskDelay(pdMS_TO_TICKS(P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS));
    }
}

/** Start the telemetry sampler. Idempotent; called after command_init() so the
 *  shell ops table (heap/battery/c6ota accessors) is registered. The task stack
 *  is internal because it must survive a C6 OTA (PSRAM unavailable) and it never
 *  touches host flash. */
void shell_start_telemetry(void)
{
    if (s_tlm_task != NULL) {
        return;
    }
    /* Pinned to core 0: ulTaskGetIdleRunTimeCounter() reports the calling
     * core's idle time, so pinning keeps the CPU% delta consistent (a migrating
     * task would mix per-core counters). */
    if (xTaskCreatePinnedToCore(shell_telemetry_task, "sheltlm",
                                P4_CONFIG_TELEMETRY_TASK_STACK, NULL,
                                tskIDLE_PRIORITY + 1, &s_tlm_task, 0) != pdPASS) {
        s_tlm_task = NULL;
        ESP_LOGW(SHELL_TAG, "telemetry task not started; header stats stay static");
    }
}

void shell_header_status_refresh(void)
{
    bool wifi_connected = shell_core_command_ops.wifi_is_connected != NULL && shell_core_command_ops.wifi_is_connected();
    int wifi_rssi = P4_CONFIG_HEADER_RSSI_UNKNOWN;
    bool sd_mounted = shell_core_command_ops.sd_is_mounted != NULL && shell_core_command_ops.sd_is_mounted();
    uint32_t uptime_sec = (uint32_t)((esp_timer_get_time() - s_boot_timestamp_us) / 1000000);
    char clock_text[16];

    /* Network clock bootstrap: once associated, detect the local timezone and
     * start SNTP. The hook is cheap and idempotent (it only kicks off a task);
     * the blocking HTTP work never runs here on the LVGL task. Must happen
     * before the display-off early-return so time is set even while dark. */
    if (wifi_connected && shell_core_command_ops.time_auto_sync != NULL) {
        (void)shell_core_command_ops.time_auto_sync();
    }

    /* Idle display-off: do no LVGL work while the backlight is off; the power
     * tick and the fast wake poll still run from main. */
    if (display_get_power_state() != DISPLAY_POWER_ON) {
        return;
    }

    /* Signal strength comes through the networking module's accessor, so no
     * esp_wifi_* call escapes components/networking/. */
    if (shell_core_command_ops.wifi_get_rssi != NULL) {
        (void)shell_core_command_ops.wifi_get_rssi(&wifi_rssi);
    }

    /* Restore the transcript if a hidden-skip (gfx canvas / TUI / app mode)
     * left it stale and it is visible again. */
    shell_transcript_repaint_if_pending();

    /* Idle center content: the local clock ("--:--" while unsynchronized). */
    (void)time_format_hm(clock_text, sizeof(clock_text));

    /* Batch every header field into one async render. Individual
     * header_update_*() calls would each schedule their own render and
     * produce visible flicker on each refresh period. */
    header_batch_t batch = {
        .wifi_connected = wifi_connected,
        .wifi_rssi = wifi_rssi,
        .battery_percent = s_tlm_battery_percent,
        .battery_adc_ready = s_tlm_battery_ok,
        .battery_charging = s_tlm_battery_charging,
        .bt_enabled = shell_core_command_ops.bluetooth_is_enabled != NULL && shell_core_command_ops.bluetooth_is_enabled(),
        .bt_connected = shell_core_command_ops.bluetooth_is_connected != NULL && shell_core_command_ops.bluetooth_is_connected(),
        .usb_connected = shell_core_command_ops.usb_is_connected != NULL && shell_core_command_ops.usb_is_connected(),
        .sd_state = sd_mounted ? HEADER_SD_MOUNTED : HEADER_SD_NONE,
        .free_heap = s_tlm_free_heap,
        .total_heap = s_tlm_total_heap,
        .cpu_percent = s_tlm_cpu_percent,
        .task_count = s_tlm_task_count,
        .uptime_seconds = uptime_sec,
        .clock_text = clock_text,
        .c6ota_busy = shell_core_command_ops.c6ota_is_busy != NULL && shell_core_command_ops.c6ota_is_busy(),
        .bg_jobs_running = shell_core_command_ops.bg_jobs_running != NULL && shell_core_command_ops.bg_jobs_running(),
    };
    header_update_batch(&batch);

    /* Publish the SAME CPU sample to the LED engine (leaf, no reverse
     * dependency): LED2 becomes the CPU gauge on two-LED boards. */
    if (shell_core_command_ops.led_cpu_usage != NULL) {
        shell_core_command_ops.led_cpu_usage((uint8_t)s_tlm_cpu_percent);
    }

    /* Physical keyboard auto-detect: hide the on-screen keyboard while ANY
     * physical keyboard is present (USB HID, a connected Bluetooth HID
     * keyboard, or the M5Stack Tab5 keyboard) and restore it on removal.
     * Edge-triggered so the keyboard is not forced on every refresh tick. */
    {
        static bool s_last_physical_kb = false;
        bool physical_kb = shell_core_command_ops.physical_keyboard_present != NULL &&
                           shell_core_command_ops.physical_keyboard_present();

        if (physical_kb != s_last_physical_kb) {
            s_last_physical_kb = physical_kb;
            keyboard_set_external_input(physical_kb);
            shell_header_notify(physical_kb ? "Physical keyboard detected" : "Physical keyboard removed",
                                P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS);
        }
    }

    /* SD insert/remove notifications, suppressed for the first sample so
     * boot does not emit a spurious "SD card unmounted" message. */
    {
        static bool s_sd_state_known = false;
        static bool s_sd_last_mounted = false;

        if (!s_sd_state_known) {
            s_sd_state_known = true;
            s_sd_last_mounted = sd_mounted;
        } else if (sd_mounted != s_sd_last_mounted) {
            shell_header_notify(sd_mounted ? "SD card mounted" : "SD card unmounted",
                                P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS);
            s_sd_last_mounted = sd_mounted;
        }
    }

    /* header_update_batch() schedules the async render itself. Never call
     * header_force_render() here: a synchronous full redraw on every refresh
     * period causes visible screen flashes. */

    /* Low/critical battery notification: fires once when the battery drops
     * below the warn or critical threshold, then stays quiet until the next
     * state change (e.g. charger plugged in resets the flag). Runs on the
     * LVGL task so header_notify() is safe. */
    {
        static bool s_bat_warned = false;
        static bool s_bat_crit = false;
        bool bat_ok = s_tlm_battery_ok;
        int bat_pct = s_tlm_battery_percent;

        if (bat_ok) {
            if (bat_pct <= P4_CONFIG_HEADER_BAT_CRIT_PCT && !s_bat_crit) {
                s_bat_crit = true;
                s_bat_warned = true;
                shell_header_notify("Battery CRITICAL", P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS);
            } else if (bat_pct <= P4_CONFIG_HEADER_BAT_LOW_PCT && !s_bat_warned) {
                s_bat_warned = true;
                shell_header_notify("Battery low", P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS);
            }
            /* Reset flags when battery recovers (charger plugged in). */
            if (bat_pct > P4_CONFIG_HEADER_BAT_LOW_PCT) {
                s_bat_warned = false;
                s_bat_crit = false;
            }
        }
    }
}

uint32_t shell_header_refresh_interval_ms(void)
{
    header_refresh_state_t state = { 0 };

    state.display_off = (display_get_power_state() != DISPLAY_POWER_ON);
    state.busy = (shell_core_command_ops.c6ota_is_busy != NULL && shell_core_command_ops.c6ota_is_busy()) ||
                 (shell_core_command_ops.bg_jobs_running != NULL && shell_core_command_ops.bg_jobs_running());

    if (!state.busy && !state.display_off) {
        bool connected = shell_core_command_ops.wifi_is_connected != NULL &&
                         shell_core_command_ops.wifi_is_connected();
        const char *wifi_state = (shell_core_command_ops.wifi_state_string != NULL)
                                     ? shell_core_command_ops.wifi_state_string()
                                     : NULL;
        /* Only the stack bring-up window ("starting"); an associated link is
         * excluded by !connected, and terminal states fall back to idle. */
        state.wifi_connecting = !connected && wifi_state != NULL &&
                                strcmp(wifi_state, "starting") == 0;
    }

    state.startup = ((uint32_t)((esp_timer_get_time() - s_boot_timestamp_us) / 1000000) <
                     P4_CONFIG_HEADER_STARTUP_GRACE_S);

    state.clock_enabled = time_is_set();
    if (state.clock_enabled) {
        struct tm ti = time_get_local();
        state.seconds_to_next_minute = 60 - ti.tm_sec; /* 1..60 */
    }

    state.ms_to_idle_off = (shell_core_command_ops.pm_ms_until_idle_off != NULL)
                               ? shell_core_command_ops.pm_ms_until_idle_off()
                               : 0;

    return header_refresh_interval_ms(&state);
}

int64_t shell_get_boot_timestamp_us(void)
{
    return s_boot_timestamp_us;
}

/* ========================================================================
 * SHELL UTILITIES
 * ========================================================================
 * The text helpers and the quote/escape statement scanner live in
 * shell_core.c (hardware-free; exercised by the host unit-test lane).
 */

bool shell_parse_size_arg(const char *text, size_t min_value, size_t max_value, size_t *value_out)
{
    char *endptr;
    unsigned long value;

    if (text == NULL || value_out == NULL) {
        return false;
    }

    value = strtoul(text, &endptr, 10);
    if (endptr == text || *endptr != '\0' || value < min_value || value > max_value) {
        return false;
    }

    *value_out = (size_t)value;
    return true;
}

/* shell_join_args() and the header-notification forwarders live in
 * shell_core.c: they are pure C and are used by the batch/host-callable half
 * of the shell, which must not pull in this file's LVGL/display half. */

/* ========================================================================
 * LIFECYCLE
 * ======================================================================== */

/** Right-click (HID button 2): deliver Esc, the cancel/back key every modal,
 *  pager, browser and the editor already honour. Installed in shell_init(). */
static void shell_mouse_secondary(void *ctx)
{
    (void)ctx;
    shell_usb_keyboard_input(0x29u, 0u, true);
}

/**
 * The selection core's commit sink: one clipboard for every text surface.
 *
 * The TUI page, the transcript scrollback and the modal pagers all assemble
 * their selection through components/selection, so they all land here and thus
 * in the same buffer `clip`/`paste` use. There is no second clipboard and no
 * second "copied" notice.
 */
static void shell_selection_commit(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }
    shell_clipboard_set(text);
    header_notify(HEADER_NOTIFY_INFO, "selection copied", 1500);
}

void shell_init(void)
{
    if (s_initialized) {
        return;
    }

    /* HID key FIFO control block. Heap-allocated because the on-board test
     * image links every component and has no low-SRAM headroom left; a NULL
     * block means HID typing is unavailable (the old per-key calloc() path
     * had the same failure mode). */
    s_usb_key_ctrl = calloc(1, sizeof(*s_usb_key_ctrl));
    if (s_usb_key_ctrl != NULL) {
        portMUX_INITIALIZE(&s_usb_key_ctrl->lock);
    }

    /* Release a polling `choice /T:key,0` wait on time even when no key ever
     * arrives (see shell_key_poll_timer_cb). */
    if (s_key_poll_timer == NULL) {
        s_key_poll_timer = xTimerCreate("keypoll", pdMS_TO_TICKS(100), pdTRUE, NULL,
                                        shell_key_poll_timer_cb);
        if (s_key_poll_timer != NULL) {
            (void)xTimerStart(s_key_poll_timer, 0);
        }
    }

    /* Install the header-notification sink: shell_header_notify_level() is
     * implemented in the hardware-free core (shell_core.c) and forwards here,
     * so every notifier keeps reaching the header widget. The host unit-test
     * lane installs nothing and stays silent - the same optional-sink contract
     * the transcript model uses. */
    shell_core_set_header_notify(header_notify);

    /* A mouse's right button has no pointer meaning in LVGL: route it to Esc
     * so it dismisses a modal/pager and cancels input instead of vanishing. */
    display_mouse_set_secondary_handler(shell_mouse_secondary, NULL);

    /* Initialize ANSI/VT color palette */
    ansi_init();

    /* Capture boot timestamp */
    s_boot_timestamp_us = esp_timer_get_time();

    /* Initialize UART console lock */
    if (s_uart_console_lock == NULL) {
        s_uart_console_lock = xSemaphoreCreateMutex();
    }

    /* Allocate the transcript model's scrollback and clipboard buffers from
     * PSRAM (the model owns the sizing and the scrollback mutex) and install
     * the view sink: from here on every append reaches the LVGL label, the
     * click-region tracker, the internal-heap guard and the USB-Serial-JTAG
     * mirror. Without this registration the model is text-only, which is what
     * the host unit-test lane relies on. */
    if (!shell_transcript_model_init()) {
        shell_record_errorf("shell", ESP_ERR_NO_MEM,
                            "Failed to allocate transcript/clipboard buffers");
        // Continuing would dereference NULL below; boot cannot proceed
        // without the transcript buffers.
        return;
    }
    shell_transcript_set_sink(&s_transcript_sink, NULL);

    /* Point the shared selection core at this shell's clipboard: a selection
     * made on the TUI page, the transcript or a modal pager is committed here
     * (shell_clipboard_set + the header notice). */
    sel_set_commit(shell_selection_commit);

    /* Interactive keypress queue used by pause, choice, and more. Created
     * before any input source starts so no keystroke can be lost. */
    if (s_key_queue == NULL) {
        s_key_queue = xQueueCreate(SHELL_KEY_QUEUE_DEPTH, SHELL_KEY_SEQ_BYTES);
        if (s_key_queue == NULL) {
            shell_record_errorf("shell", ESP_ERR_NO_MEM, "Failed to create keypress queue");
        }
    }
    s_key_wait_active = false;

    /* Restore the default DOS prompt template */
    shell_prompt_reset();

    /* Clear the session title */
    shell_title_reset();

    /* Clear state (the model cleared its own buffers in model_init) */
    s_async_transcript[0] = '\0';
    s_async_transcript_len = 0;
    s_async_transcript_flush_queued = false;
    shell_core_command_history_count = 0;
    shell_core_command_history_cursor = -1;
    shell_core_history_draft[0] = '\0';
    shell_debug_log_reset();

    s_initialized = true;

    ESP_LOGI(SHELL_TAG, "Shell module initialized");
}

bool shell_is_initialized(void)
{
    return s_initialized;
}
