/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file shell_key_fifo.h
 * @brief Bounded FIFO for HID key events waiting for the LVGL task.
 *
 * Physical and injected keyboards (USB HID, the Tab5 keyboard module and the
 * BLE HID host path) all funnel through `shell_usb_keyboard_input()`, which
 * runs on the USB/BLE task and must hand the key to the LVGL task before it
 * touches a textarea. A single `lv_async_call()` per key is not safe: in LVGL 9
 * every async call is a period-0 timer and `lv_timer_create()` inserts timers
 * at the head of its list, so a burst queued between two `lv_timer_handler()`
 * passes runs in *reverse* order. `hid type` and `vault type` send one key per
 * 6 ms, faster than the handler drains, which made a typed password come out
 * scrambled ("abcdefghij" -> "abcedfihg").
 *
 * This FIFO is the one ordering point: producers push, the LVGL task pops
 * oldest-first, and exactly one async drain call covers a whole burst. It is
 * pure RAM with no LVGL, display, USB or board dependency, so the host lane
 * can test it directly.
 *
 * @module shell
 * @layer shell
 * @domain core
 * @provides bounded HID key-event FIFO (push/pop/count/reset)
 * @status stable
 * @test test/main/test_shell_key_fifo.c
 * @hard-rule no LVGL, display, USB or board BSP in this file
 */

#ifndef P4MINISHELL_SHELL_KEY_FIFO_H
#define P4MINISHELL_SHELL_KEY_FIFO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Number of key events the FIFO can hold. A burst is at most a few dozen
 *  events (one per report) before the LVGL task drains it, so this is
 *  comfortably above any real typing rate. */
#define SHELL_KEY_FIFO_CAPACITY 64u

/** One pending key event, matching the HID boot-keyboard encoding. */
typedef struct {
    uint8_t key_code;   /**< HID usage ID (0x04..0xE7); 0 means "no key". */
    uint8_t modifiers;  /**< HID modifier bitmap (Ctrl/Shift/Alt/GUI). */
} shell_key_event_t;

/** FIFO state. Zero-initialise the struct; no runtime init call is needed. */
typedef struct {
    shell_key_event_t items[SHELL_KEY_FIFO_CAPACITY];
    uint16_t head;   /**< Index of the oldest event. */
    uint16_t count;  /**< Number of queued events. */
} shell_key_fifo_t;

/** Clear every queued event. */
void shell_key_fifo_reset(shell_key_fifo_t *fifo);

/** Append one event. Returns false when the FIFO is full (the event is
 *  dropped rather than overwriting older keys, so a flood cannot reorder a
 *  password). */
bool shell_key_fifo_push(shell_key_fifo_t *fifo, uint8_t key_code, uint8_t modifiers);

/** Remove the oldest event. Returns false when the FIFO is empty. */
bool shell_key_fifo_pop(shell_key_fifo_t *fifo, shell_key_event_t *out);

/** Number of queued events. */
uint16_t shell_key_fifo_count(const shell_key_fifo_t *fifo);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_SHELL_KEY_FIFO_H */
