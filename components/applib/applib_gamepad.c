/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file applib_gamepad.c
 * @brief Four stable gamepad slots; no HID parsing, no transport knowledge.
 *
 * The only decoder is `usb_gamepad_decode_report()` in usb_hid_layout.c, which
 * both USB and BLE call before handing us a finished report. This file just
 * keeps indices stable and publishes each update through the one raw input
 * path in shell.
 */
#include "applib_gamepad.h"
#include "shell.h"

#include <string.h>

static app_gamepad_t s_slots[APP_GAMEPAD_MAX];
static bool s_claimed[APP_GAMEPAD_MAX];

unsigned app_gamepad_attach(void)
{
    for (unsigned i = 0; i < APP_GAMEPAD_MAX; i++) {
        if (!s_claimed[i]) {
            memset(&s_slots[i], 0, sizeof(s_slots[i]));
            s_claimed[i] = true;
            return i;
        }
    }
    return APP_GAMEPAD_MAX;   /* all slots busy: never overwrite a live index */
}

void app_gamepad_detach(unsigned index)
{
    if (index >= APP_GAMEPAD_MAX) {
        return;
    }
    s_claimed[index] = false;
    memset(&s_slots[index], 0, sizeof(s_slots[index]));
}

void app_gamepad_update(unsigned index, const app_gamepad_t *report)
{
    tui_raw_input_event_t raw;

    if (index >= APP_GAMEPAD_MAX || report == NULL || !s_claimed[index]) {
        return;                 /* no fabricated connects from unowned slots */
    }
    s_slots[index] = *report;
    s_slots[index].connected = report->connected;

    memset(&raw, 0, sizeof(raw));
    raw.kind = TUI_RAW_HID;
    raw.source = TUI_RAW_SRC_GAMEPAD;
    raw.code = (uint16_t)index;
    raw.modifiers = (uint8_t)(report->buttons & 0xFFu);
    raw.pressed = report->connected;
    raw.dx = report->axis[0];
    raw.dy = report->axis[1];
    shell_raw_input_publish(&raw);
}

esp_err_t app_gamepad_state(unsigned index, app_gamepad_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (index >= APP_GAMEPAD_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_claimed[index] && s_slots[index].connected) {
        *out = s_slots[index];
    }
    /* Unoccupied / never-decoded slots stay connected=false by construction. */
    return ESP_OK;
}
