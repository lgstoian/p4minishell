/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * Host harness for tools/host_storage_gate.py. It links the REAL firmware
 * sources (storage_chunk.c, applib_state.c) against the honest shims and
 * prints one storage.check line per assertion plus a summary. No fake
 * filesystem: all bytes are real host files under the temp SD root.
 */
#include "storage.h"
#include "storage_host_test.h"
#include "applib_state.h"
#include "storage_host_paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static int g_fails;

static void check(const char *name, bool ok)
{
    printf("storage.check %s %s\n", name, ok ? "ok" : "FAIL");
    g_checks++;
    if (!ok) {
        g_fails++;
    }
}

static void fixture_path(char *out, size_t cap, const char *name)
{
    int written = snprintf(out, cap, "%s/%s", STORAGE_HOST_SD_ROOT, name);
    if (written < 0 || (size_t)written >= cap) {
        printf("harness: fixture path too long\n");
        exit(2);
    }
}

static void write_fixture(const char *name, const uint8_t *data, size_t n)
{
    char path[600];
    FILE *file;

    fixture_path(path, sizeof(path), name);
    file = fopen(path, "wb");
    if (file == NULL || fwrite(data, 1, n, file) != n || fclose(file) != 0) {
        printf("harness: cannot create %s\n", path);
        exit(2);
    }
}

static bool read_fixture(const char *name, uint8_t *data, size_t cap, size_t *out_n)
{
    char path[600];
    FILE *file;
    size_t got;

    fixture_path(path, sizeof(path), name);
    file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    got = fread(data, 1, cap, file);
    fclose(file);
    *out_n = got;
    return true;
}

static bool tmp_exists(const char *slot_file)
{
    char path[600];
    struct stat st;
    int written = snprintf(path, sizeof(path), "%s.tmp", slot_file);

    if (written < 0 || (size_t)written >= sizeof(path)) {
        return true;
    }
    return stat(path, &st) == 0;
}

int main(void)
{
    uint8_t pattern[256];
    printf("storage.gate.begin\n");
    uint8_t buf[512];
    uint8_t payload[96];
    uint8_t got[96];
    uint8_t bytes[16];
    storage_chunk_t chunk;
    storage_chunk_t chunk2;
    size_t out_n;
    uint32_t version;
    size_t stored_n;
    esp_err_t error;
    unsigned i;

    for (i = 0; i < sizeof(pattern); i++) {
        pattern[i] = (uint8_t)i;
    }
    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (uint8_t)(0xA0u + (i & 0x3Fu));
    }
    for (i = 0; i < sizeof(bytes); i++) {
        bytes[i] = (uint8_t)(i + 1);
    }

    /* The one CRC core must be the real IEEE CRC-32. */
    check("crc_core_delegate",
          (~storage_crc32_update(0xFFFFFFFFu, (const uint8_t *)"123456789", 9)) == 0xCBF43926u);

    /* ---- chunk API ---------------------------------------------------- */
    write_fixture("chunk.bin", pattern, sizeof(pattern));
    storage_host_set_mounted(true);
    storage_host_reset_counters();

    error = storage_chunk_open("sd:/chunk.bin", &chunk);
    check("chunk_open", error == ESP_OK && chunk.size == sizeof(pattern));
    if (error != ESP_OK) {
        goto slots;
    }

    memset(buf, 0, sizeof(buf));
    error = storage_chunk_read_at(&chunk, 10, buf, 16);
    {
        bool same = (error == ESP_OK);
        for (i = 0; i < 16 && same; i++) {
            same = (buf[i] == (uint8_t)(10 + i));
        }
        check("chunk_read_roundtrip", same);
    }

    error = storage_chunk_write_at(&chunk, 5, "HELLO", 5);
    memset(buf, 0, sizeof(buf));
    (void)storage_chunk_read_at(&chunk, 5, buf, 5);
    check("chunk_write_roundtrip", error == ESP_OK && memcmp(buf, "HELLO", 5) == 0);

    check("chunk_read_bounds",
          storage_chunk_read_at(&chunk, 250, buf, 16) == ESP_ERR_INVALID_ARG);
    check("chunk_write_bounds",
          storage_chunk_write_at(&chunk, 250, bytes, 16) == ESP_ERR_INVALID_ARG);
    check("chunk_overcap",
          storage_chunk_write_at(&chunk, 4090, bytes, 16) == ESP_ERR_INVALID_SIZE);

    {
        int sessions = storage_host_sessions();
        int frees = storage_host_free_checks();
        /* one session each for: open, read, write, read-back. */
        check("chunk_single_sd_session", sessions == 4);
        check("chunk_free_space_guard", frees > 0);
    }

    storage_chunk_close(&chunk);
    check("chunk_closed_handle",
          storage_chunk_read_at(&chunk, 0, buf, 4) == ESP_ERR_INVALID_STATE &&
          storage_chunk_write_at(&chunk, 0, bytes, 4) == ESP_ERR_INVALID_STATE);

    storage_host_set_mounted(false);
    check("chunk_unmounted_open",
          storage_chunk_open("sd:/chunk.bin", &chunk2) == ESP_ERR_INVALID_STATE);
    storage_host_set_mounted(true);
    (void)storage_chunk_open("sd:/chunk.bin", &chunk2);
    storage_host_set_mounted(false);
    check("chunk_unmounted_io",
          storage_chunk_read_at(&chunk2, 0, buf, 4) == ESP_ERR_INVALID_STATE &&
          storage_chunk_write_at(&chunk2, 0, bytes, 4) == ESP_ERR_INVALID_STATE);
    storage_host_set_mounted(true);
    storage_chunk_close(&chunk2);

slots:
    storage_host_set_mounted(true);
    storage_host_reset_counters();

    /* ---- save slots --------------------------------------------------- */
    check("slot_roundtrip",
          app_save_slot_put(0, payload, 40, 7) == ESP_OK &&
          app_save_slot_get(0, got, sizeof(got), &out_n, &version) == ESP_OK &&
          out_n == 40 && memcmp(got, payload, 40) == 0);
    check("slot_version_roundtrip", version == 7);
    check("slot_cap",
          app_save_slot_put(APP_SAVE_SLOT_COUNT, payload, 8, 1) == ESP_ERR_INVALID_ARG &&
          app_save_slot_get(APP_SAVE_SLOT_COUNT, got, sizeof(got), &out_n, &version) == ESP_ERR_INVALID_ARG);
    check("slot_max_bytes",
          app_save_slot_put(0, payload, APP_SAVE_SLOT_MAX_BYTES + 1u, 1) == ESP_ERR_INVALID_SIZE);
    check("slot_zero_version",
          app_save_slot_put(4, payload, 8, 0) == ESP_ERR_INVALID_ARG);

    storage_host_reset_counters();
    {
        char slot_file[600];
        int written = snprintf(slot_file, sizeof(slot_file), "%s/P4SAVE/SLOT1.BIN",
                               STORAGE_HOST_SD_ROOT);
        (void)written;
        error = app_save_slot_put(1, payload, 24, 3);
        check("slot_atomic_commit",
              error == ESP_OK && storage_host_replaces() == 1 &&
              !tmp_exists(slot_file));
    }

    check("slot_missing",
          app_save_slot_get(2, got, sizeof(got), &out_n, &version) == ESP_ERR_NOT_FOUND);

    /* Flip one payload byte: CRC must reject the slot explicitly. */
    {
        char path[600];
        FILE *file;
        uint8_t bad;
        fixture_path(path, sizeof(path), "P4SAVE/SLOT0.BIN");
        file = fopen(path, "r+b");
        if (file != NULL) {
            (void)fseek(file, 16 + 5, SEEK_SET);
            bad = (uint8_t)0;
            (void)fread(&bad, 1, 1, file);
            bad = (uint8_t)(bad ^ 0xFFu);
            (void)fseek(file, 16 + 5, SEEK_SET);
            (void)fwrite(&bad, 1, 1, file);
            fclose(file);
        }
    }
    check("slot_crc_corruption",
          app_save_slot_get(0, got, sizeof(got), &out_n, &version) == ESP_ERR_INVALID_CRC);

    /* Bad magic is corruption too, not an empty slot. */
    write_fixture("P4SAVE/SLOT1.BIN", (const uint8_t *)"XXXXxxxxxxxxxxxxxxxx", 20);
    check("slot_bad_magic",
          app_save_slot_get(1, got, sizeof(got), &out_n, &version) == ESP_ERR_INVALID_CRC);

    /* Overwriting a slot must carry the new version and payload. */
    check("slot_overwrite_version",
          app_save_slot_put(3, payload, 8, 11) == ESP_OK &&
          app_save_slot_put(3, payload + 16, 8, 12) == ESP_OK &&
          app_save_slot_get(3, got, sizeof(got), &out_n, &version) == ESP_OK &&
          version == 12 && out_n == 8 && memcmp(got, payload + 16, 8) == 0);

    /* File size must survive a round-trip for an empty payload too. */
    check("slot_empty_payload",
          app_save_slot_put(5, NULL, 0, 1) == ESP_OK &&
          app_save_slot_get(5, got, sizeof(got), &out_n, &version) == ESP_OK &&
          out_n == 0 && version == 1);

    /* A too-small caller buffer is an explicit size error, never a silent
     * short read. SLOT1 was corrupted above; use a fresh slot. */
    (void)read_fixture("chunk.bin", buf, sizeof(buf), &stored_n);
    (void)app_save_slot_put(6, payload, 40, 2);
    check("slot_small_buffer",
          app_save_slot_get(6, got, 8, &out_n, &version) == ESP_ERR_INVALID_SIZE);

    printf("storage.gate.end\n");
    printf("storage.gate.summary checks=%d fail=%d\n", g_checks, g_fails);
    return (g_fails != 0) ? 1 : 0;
}
