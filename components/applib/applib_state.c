/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file applib_state.c
 * @module applib
 * @layer app
 * @domain state
 * @provides versioned binary save slots for native apps
 * @status stable
 * @test tools/host_storage_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Binary save slots built on the storage component's atomic write and
 *        one CRC core. The text/INI state group stays in applib.c unchanged.
 */
#include "applib_state.h"
#include "storage.h"

#include <stdio.h>
#include <string.h>

/** Slot file header: magic(4) + version(4) + length(4) + CRC-32(4). */
#define SAVE_HEADER_BYTES 16u
#define SAVE_MAGIC        "P4SV"
#define SAVE_TAG          "save"

/* Byte packing is local and endian-explicit so slot files are portable. */
static void save_put_le32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value & 0xFFu);
    p[1] = (uint8_t)((value >> 8) & 0xFFu);
    p[2] = (uint8_t)((value >> 16) & 0xFFu);
    p[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static uint32_t save_get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/** Resolve the slot file and its atomic-write temporary beside it. */
static esp_err_t save_slot_paths(unsigned slot, char *dest, size_t dest_cap,
                                 char *tmp, size_t tmp_cap)
{
    char relative[64];
    esp_err_t error;
    int written;

    written = snprintf(relative, sizeof(relative), "sd:/P4SAVE/SLOT%u.BIN", slot);
    if (written < 0 || (size_t)written >= sizeof(relative)) {
        return ESP_ERR_INVALID_SIZE;
    }
    /* Resolve through the one path resolver, like every other storage user;
     * the raw `sd:/` spelling is not a host/SD VFS path. */
    error = shell_fs_resolve_path(relative, dest, dest_cap);
    if (error != ESP_OK) {
        return error;
    }
    if (tmp != NULL && tmp_cap > 0) {
        written = snprintf(tmp, tmp_cap, "%s.tmp", dest);
        if (written < 0 || (size_t)written >= tmp_cap) {
            return ESP_ERR_INVALID_SIZE;
        }
    }
    return ESP_OK;
}

/** Create the parent directory of an already-resolved slot path. */
static esp_err_t save_slot_ensure_dir(const char *dest)
{
    char dir[P4_CONFIG_SD_PATH_BYTES];
    const char *slash = strrchr(dest, '/');
    size_t len;
    esp_err_t error;

    if (slash == NULL || slash == dest) {
        return ESP_ERR_INVALID_ARG;
    }
    len = (size_t)(slash - dest);
    if (len >= sizeof(dir)) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(dir, dest, len);
    dir[len] = '\0';
    error = storage_mkdir_p(dir);
    return error;
}

esp_err_t app_save_slot_put(unsigned slot, const void *data, size_t n, uint32_t version)
{
    char dest[P4_CONFIG_SD_PATH_BYTES];
    char tmp[P4_CONFIG_SD_PATH_BYTES + 8];
    shell_sd_session_t session;
    uint8_t header[SAVE_HEADER_BYTES];
    FILE *file;
    uint32_t crc;
    esp_err_t error;
    bool ok;

    if (slot >= APP_SAVE_SLOT_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (n > APP_SAVE_SLOT_MAX_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    if ((n > 0 && data == NULL) || version == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    error = save_slot_paths(slot, dest, sizeof(dest), tmp, sizeof(tmp));
    if (error != ESP_OK) {
        return error;
    }
    error = save_slot_ensure_dir(dest);
    if (error != ESP_OK) {
        return error;
    }

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        return error;
    }

    crc = ~storage_crc32_update(0xFFFFFFFFu, (const uint8_t *)data, n);
    memcpy(header, SAVE_MAGIC, 4);
    /* gate-canary: version-write */
    save_put_le32(header + 4, version);
    save_put_le32(header + 8, (uint32_t)n);
    save_put_le32(header + 12, crc);

    if (!storage_check_free_space((uint64_t)n + SAVE_HEADER_BYTES + 512,
                                  storage_get_file_size(dest), SAVE_TAG)) {
        shell_sd_end(&session, SAVE_TAG);
        return ESP_ERR_NO_MEM;
    }

    file = fopen(tmp, "wb");
    if (file == NULL) {
        shell_sd_end(&session, SAVE_TAG);
        return ESP_FAIL;
    }
    ok = (fwrite(header, 1, sizeof(header), file) == sizeof(header));
    if (ok && n > 0) {
        ok = (fwrite(data, 1, n, file) == n);
    }
    if (fflush(file) != 0) {
        ok = false;
    }
    if (fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        remove(tmp);
        shell_sd_end(&session, SAVE_TAG);
        return ESP_FAIL;
    }

    /* gate-canary: atomic-commit */
    error = storage_replace_file(tmp, dest);
    shell_sd_end(&session, SAVE_TAG);
    return error;
}

esp_err_t app_save_slot_get(unsigned slot, void *dst, size_t cap,
                            size_t *out_n, uint32_t *version)
{
    char dest[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    uint8_t header[SAVE_HEADER_BYTES];
    uint32_t stored_version;
    uint32_t stored_len;
    uint32_t stored_crc;
    uint32_t crc;
    size_t total;
    size_t got;
    FILE *file;
    esp_err_t error;

    if (slot >= APP_SAVE_SLOT_COUNT || (cap > 0 && dst == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (out_n != NULL) {
        *out_n = 0;
    }
    if (version != NULL) {
        *version = 0;
    }

    error = save_slot_paths(slot, dest, sizeof(dest), NULL, 0);
    if (error != ESP_OK) {
        return error;
    }

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        return error;
    }
    file = fopen(dest, "rb");
    if (file == NULL) {
        shell_sd_end(&session, SAVE_TAG);
        return ESP_ERR_NOT_FOUND;
    }

    got = fread(header, 1, sizeof(header), file);
    if (got != sizeof(header) || memcmp(header, SAVE_MAGIC, 4) != 0) {
        fclose(file);
        shell_sd_end(&session, SAVE_TAG);
        return ESP_ERR_INVALID_CRC;     /* explicit corruption verdict */
    }
    stored_version = save_get_le32(header + 4);
    stored_len = save_get_le32(header + 8);
    stored_crc = save_get_le32(header + 12);

    if (stored_version == 0 || stored_len > APP_SAVE_SLOT_MAX_BYTES) {
        fclose(file);
        shell_sd_end(&session, SAVE_TAG);
        return ESP_ERR_INVALID_CRC;
    }
    if (stored_len > cap) {
        fclose(file);
        shell_sd_end(&session, SAVE_TAG);
        return ESP_ERR_INVALID_SIZE;    /* caller buffer too small */
    }

    crc = 0xFFFFFFFFu;
    total = 0;
    while (total < (size_t)stored_len) {
        size_t want = (size_t)stored_len - total;
        size_t step = (want > 256u) ? 256u : want;

        got = fread((uint8_t *)dst + total, 1, step, file);
        if (got == 0) {
            break;
        }
        /* gate-canary: crc-verify */
        crc = storage_crc32_update(crc, (const uint8_t *)dst + total, got);
        total += got;
    }
    fclose(file);
    shell_sd_end(&session, SAVE_TAG);

    if (total != (size_t)stored_len) {
        return ESP_ERR_INVALID_CRC;     /* truncated payload */
    }
    /* gate-canary: crc-compare */
    if ((~crc) != stored_crc) {
        return ESP_ERR_INVALID_CRC;     /* explicit corruption verdict */
    }
    if (out_n != NULL) {
        *out_n = total;
    }
    if (version != NULL) {
        *version = stored_version;
    }
    return ESP_OK;
}
