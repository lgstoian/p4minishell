/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file applib_gamepad.h
 * @brief Thin gamepad facade: stable slots over the ONE HID decoder.
 *
 * The decoder itself lives in `components/usb/usb_hid_layout.c` and is shared
 * by the USB and Bluetooth transports. This app-layer component only owns the
 * four stable state slots and the read API native apps use; it never parses a
 * HID report and it knows nothing about USB or BLE stacks. A slot is claimed
 * by a transport on attach and keeps its index until detach, so index N always
 * names the same physical controller for the lifetime of that connection.
 *
 * @module applib
 * @layer app
 * @domain app
 * @provides bounded gamepad state slots and app_gamepad_state()
 * @status experimental
 * @test tools/host_gamepad_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 */
#ifndef P4MINISHELL_APPLIB_GAMEPAD_H
#define P4MINISHELL_APPLIB_GAMEPAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __has_include
#  if __has_include("esp_err.h")
#    include "esp_err.h"
#  else
typedef int esp_err_t;
#  endif
#else
#  include "esp_err.h"
#endif
#ifdef __cplusplus
extern "C" {
#endif

/** Number of controller slots shared across USB and BLE. */
#define APP_GAMEPAD_MAX 4u

/**
 * Decoded controller state. `axis[0..3]` are X, Y, Rx, Ry (signed, normalised
 * to int16_t); `buttons` is the Button-page bitfield (bit N = button N+1, with
 * the hat switch mapped to bits 0..3 as Up/Right/Down/Left). `connected` is
 * true only when a valid report has actually been decoded from a real device.
 */
typedef struct {
    int16_t axis[4];
    uint16_t buttons;
    bool connected;
} app_gamepad_t;

/**
 * Read slot @p index. Out-of-range/zeroed input yields ESP_ERR_INVALID_ARG;
 * an unoccupied slot is a successful read with `connected == false`, so a
 * caller can distinguish "no controller here" from "bad argument" without
 * special-casing.
 */
esp_err_t app_gamepad_state(unsigned index, app_gamepad_t *out);

/* ---- Transport-facing (called by usb.c / bluetooth.c after decoding) ---- */

/** Claim the lowest free slot; returns APP_GAMEPAD_MAX when all are busy. */
unsigned app_gamepad_attach(void);

/** Release a claimed slot (no-op when out of range). */
void app_gamepad_detach(unsigned index);

/**
 * Publish a decoded report into a claimed slot. A report that did not come
 * from the one genuine decoder must never call this: absence of a successful
 * decode is represented by not calling it, not by a fabricated connect.
 */
void app_gamepad_update(unsigned index, const app_gamepad_t *report);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_APPLIB_GAMEPAD_H */
