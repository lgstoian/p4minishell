/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file applib_state.h
 * @brief Persistent-state group of the applib (INI files + temp files).
 *
 * DOS-like apps kept state in environment variables, temporary files, and
 * simple `KEY=VALUE` INI files. This group gives native apps that surface:
 * `app_ini_*` reads and updates INI-style config files, and `app_temp_*`
 * creates and cleans SD-backed temporary files. All storage lives on the SD
 * card (paths resolve relative to the shell current directory; temp files go
 * under `sd:/tmp`). The mechanics are implemented once in
 * components/storage (storage_ini.c) and shared with the batch `ini` / `temp`
 * commands, so nothing is duplicated.
 */

#ifndef P4MINISHELL_APPLIB_STATE_H
#define P4MINISHELL_APPLIB_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================
 * BINARY SAVE SLOTS (for external games; no game-specific paths or names)
 * ========================================================================
 * A fixed number of bounded, versioned binary slots. Each slot is one file
 * under `sd:/P4SAVE/` with a small binary header (magic, version, length,
 * CRC-32 of the payload) and is committed atomically through the existing
 * storage temp-file + rename core. CRC-32 comes from the firmware's ONE CRC
 * core via storage_crc32_update(). No new save component and no duplicate
 * filesystem layer.
 */

/** Bounded slot count. Slot indexes are 0 .. APP_SAVE_SLOT_COUNT-1. */
#define APP_SAVE_SLOT_COUNT 8u

/** Largest payload one slot may hold. */
#define APP_SAVE_SLOT_MAX_BYTES (64u * 1024u)

/**
 * Write a binary save slot atomically.
 *
 * @param slot     0 .. APP_SAVE_SLOT_COUNT-1.
 * @param data     Payload (may be NULL only when @p n is 0).
 * @param n        Payload byte count, at most APP_SAVE_SLOT_MAX_BYTES.
 * @param version  Caller version; must be non-zero (0 is reserved as a
 *                 corruption marker for the format).
 * @return ESP_OK, ESP_ERR_INVALID_ARG (bad slot / NULL data / zero version),
 *         ESP_ERR_INVALID_SIZE (payload too large), ESP_ERR_NO_MEM (free-space
 *         guardrail), or the mount / write error.
 */
esp_err_t app_save_slot_put(unsigned slot, const void *data, size_t n, uint32_t version);

/**
 * Read a binary save slot, reporting its payload size and version.
 *
 * @param slot     0 .. APP_SAVE_SLOT_COUNT-1.
 * @param dst      Destination buffer (may be NULL only when @p cap is 0).
 * @param cap      Capacity of @p dst in bytes.
 * @param out_n    Optional receiver for the payload byte count.
 * @param version  Optional receiver for the stored caller version.
 * @return ESP_OK, ESP_ERR_NOT_FOUND for an empty slot, ESP_ERR_INVALID_SIZE
 *         when @p cap is too small, ESP_ERR_INVALID_CRC for any corruption
 *         (bad magic, impossible length, truncated data, CRC mismatch or a
 *         zero version), or ESP_ERR_INVALID_ARG for a bad slot / buffer.
 */
esp_err_t app_save_slot_get(unsigned slot, void *dst, size_t cap,
                            size_t *out_n, uint32_t *version);

/**
 * Read the value of @p key from an INI file on the SD card.
 *
 * @param path       File path (relative to the shell cwd or an `sd:` path).
 * @param key        Case-insensitive key name.
 * @param value      Receives the trimmed value (NUL-terminated).
 * @param value_size Capacity of @p value.
 * @return true when the key was found, false on a missing file / key or an
 *         I/O error.
 */
bool app_ini_get(const char *path, const char *key, char *value, size_t value_size);

/**
 * Create or update @p key in an INI file on the SD card (atomic write; a
 * missing file is created). Comments and unrelated lines are preserved.
 *
 * @return true on success, false on an I/O error.
 */
bool app_ini_set(const char *path, const char *key, const char *value);

/**
 * Remove @p key from an INI file on the SD card (atomic write).
 *
 * @return true when the key was removed, false when it was absent or an I/O
 *         error occurred.
 */
bool app_ini_delete(const char *path, const char *key);

/**
 * Create a unique temporary file under the SD temp directory and write its
 * resolved path into @p buf (the file is created so the path is reserved).
 *
 * @param ext  Optional extension (without the dot, e.g. "csv"); "tmp" by
 *             default.
 * @return true on success, false on an I/O error.
 */
bool app_temp_path(char *buf, size_t size, const char *ext);

/** Delete every file under the SD temp directory. @return true on success. */
bool app_temp_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_APPLIB_STATE_H */
