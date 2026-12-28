/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file hid_type.h
 * @brief Shared HID typing: ASCII -> boot-keyboard report mapping and a small
 *        sink registry (BLE HID device, USB HID device, ...).
 *
 * The mapping is pure and host-tested. The registry lets the vault (and the
 * `hid` command) type text without knowing which transport is attached.
 */

#ifndef P4MINISHELL_HID_TYPE_H
#define P4MINISHELL_HID_TYPE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** One boot-keyboard key: HID keycode + modifier bitmask (0x02 = Left Shift). */
typedef struct {
    uint8_t keycode;
    uint8_t modifiers;
} hid_type_key_t;

/**
 * Map one ASCII character to a US-layout boot-keyboard key.
 * Returns false for characters the boot keyboard cannot represent.
 */
bool hid_ascii_to_key(char c, hid_type_key_t *out);

/** A typing sink: type @p text as a sequence of key presses. */
typedef esp_err_t (*hid_type_fn_t)(const char *text);

/** Register a named sink. The first registered sink becomes active. */
void hid_type_register(const char *name, hid_type_fn_t fn);

/** Select a registered sink by name. Returns ESP_ERR_NOT_FOUND when unknown. */
esp_err_t hid_type_select(const char *name);

/** The active sink name ("none" when nothing is registered). */
const char *hid_type_active(void);

/** Type @p text through the active sink. */
esp_err_t hid_type_text(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_HID_TYPE_H */
