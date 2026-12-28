/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file hid_type.c
 * @brief ASCII -> boot-keyboard mapping and the HID typing sink registry.
 */

#include "hid_type.h"

#include <stdio.h>
#include <string.h>

#define HID_SINK_MAX 4
#define HID_SINK_NAME_BYTES 12

typedef struct {
    char name[HID_SINK_NAME_BYTES];
    hid_type_fn_t fn;
} hid_sink_t;

static hid_sink_t s_sinks[HID_SINK_MAX];
static int s_sink_count;
static int s_active = -1;

bool hid_ascii_to_key(char c, hid_type_key_t *out)
{
    if (out == NULL) {
        return false;
    }
    out->keycode = 0;
    out->modifiers = 0;

    if (c >= 'a' && c <= 'z') {
        out->keycode = (uint8_t)(0x04 + (c - 'a'));
        return true;
    }
    if (c >= 'A' && c <= 'Z') {
        out->keycode = (uint8_t)(0x04 + (c - 'A'));
        out->modifiers = 0x02; /* Left Shift */
        return true;
    }
    if (c >= '1' && c <= '9') {
        out->keycode = (uint8_t)(0x1E + (c - '1'));
        return true;
    }
    if (c == '0') {
        out->keycode = 0x27;
        return true;
    }

    switch (c) {
        case '\n':
        case '\r': out->keycode = 0x28; return true; /* Enter */
        case 0x1B: out->keycode = 0x29; return true; /* Escape */
        case '\b': out->keycode = 0x2A; return true; /* Backspace */
        case '\t': out->keycode = 0x2B; return true; /* Tab */
        case ' ':  out->keycode = 0x2C; return true;
        case '-':  out->keycode = 0x2D; return true;
        case '=':  out->keycode = 0x2E; return true;
        case '[':  out->keycode = 0x2F; return true;
        case ']':  out->keycode = 0x30; return true;
        case '\\': out->keycode = 0x31; return true;
        case ';':  out->keycode = 0x33; return true;
        case '\'': out->keycode = 0x34; return true;
        case '`':  out->keycode = 0x35; return true;
        case ',':  out->keycode = 0x36; return true;
        case '.':  out->keycode = 0x37; return true;
        case '/':  out->keycode = 0x38; return true;
        case '!':  out->keycode = 0x1E; out->modifiers = 0x02; return true;
        case '@':  out->keycode = 0x1F; out->modifiers = 0x02; return true;
        case '#':  out->keycode = 0x20; out->modifiers = 0x02; return true;
        case '$':  out->keycode = 0x21; out->modifiers = 0x02; return true;
        case '%':  out->keycode = 0x22; out->modifiers = 0x02; return true;
        case '^':  out->keycode = 0x23; out->modifiers = 0x02; return true;
        case '&':  out->keycode = 0x24; out->modifiers = 0x02; return true;
        case '*':  out->keycode = 0x25; out->modifiers = 0x02; return true;
        case '(':  out->keycode = 0x26; out->modifiers = 0x02; return true;
        case ')':  out->keycode = 0x27; out->modifiers = 0x02; return true;
        case '_':  out->keycode = 0x2D; out->modifiers = 0x02; return true;
        case '+':  out->keycode = 0x2E; out->modifiers = 0x02; return true;
        case '{':  out->keycode = 0x2F; out->modifiers = 0x02; return true;
        case '}':  out->keycode = 0x30; out->modifiers = 0x02; return true;
        case '|':  out->keycode = 0x31; out->modifiers = 0x02; return true;
        case ':':  out->keycode = 0x33; out->modifiers = 0x02; return true;
        case '"':  out->keycode = 0x34; out->modifiers = 0x02; return true;
        case '~':  out->keycode = 0x35; out->modifiers = 0x02; return true;
        case '<':  out->keycode = 0x36; out->modifiers = 0x02; return true;
        case '>':  out->keycode = 0x37; out->modifiers = 0x02; return true;
        case '?':  out->keycode = 0x38; out->modifiers = 0x02; return true;
        default: return false;
    }
}

void hid_type_register(const char *name, hid_type_fn_t fn)
{
    if (name == NULL || name[0] == '\0' || fn == NULL || s_sink_count >= HID_SINK_MAX) {
        return;
    }
    for (int i = 0; i < s_sink_count; i++) {
        if (strcmp(s_sinks[i].name, name) == 0) {
            s_sinks[i].fn = fn;
            return;
        }
    }
    snprintf(s_sinks[s_sink_count].name, sizeof(s_sinks[s_sink_count].name), "%s", name);
    s_sinks[s_sink_count].fn = fn;
    if (s_active < 0) {
        s_active = s_sink_count;
    }
    s_sink_count++;
}

esp_err_t hid_type_select(const char *name)
{
    if (name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    for (int i = 0; i < s_sink_count; i++) {
        if (strcmp(s_sinks[i].name, name) == 0) {
            s_active = i;
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

const char *hid_type_active(void)
{
    if (s_active < 0 || s_active >= s_sink_count) {
        return "none";
    }
    return s_sinks[s_active].name;
}

esp_err_t hid_type_text(const char *text)
{
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_active < 0 || s_active >= s_sink_count) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return s_sinks[s_active].fn(text);
}
