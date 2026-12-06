/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file storage_chunk.c
 * @module storage
 * @layer storage
 * @domain fs
 * @provides bounded heap-free chunk handles over the one storage core
 * @status stable
 * @test tools/host_storage_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Random-access windows over binary files for external consumers.
 *
 * This is NOT a second filesystem layer. Every operation resolves its path
 * with shell_fs_resolve_path(), opens a guarded SD session, and uses the same
 * stdio file access the rest of the storage component uses. The handle holds
 * only a magic, a cached size and a resolved path - no FILE*, no heap block,
 * no private FATFS/VFS state.
 */
#include "storage.h"
#include "strutil.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/** Stamped into an open handle; zeroed by storage_chunk_close(). */
#define STORAGE_CHUNK_MAGIC 0x5043434Bu  /* 'PCCK' */

static bool storage_chunk_is_open(const storage_chunk_t *chunk)
{
    return chunk != NULL && chunk->magic == STORAGE_CHUNK_MAGIC;
}

uint32_t storage_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    return strutil_crc32_update(crc, data, len);
}

esp_err_t storage_chunk_open(const char *path, storage_chunk_t *out)
{
    shell_sd_session_t session;
    struct stat st;
    esp_err_t error;

    if (path == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    error = shell_fs_resolve_path(path, out->path, sizeof(out->path));
    if (error != ESP_OK) {
        return error;
    }

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        return error;
    }
    if (stat(out->path, &st) != 0 || !S_ISREG(st.st_mode)) {
        shell_sd_end(&session, "chunk");
        memset(out, 0, sizeof(*out));
        return ESP_ERR_NOT_FOUND;
    }
    out->size = (uint32_t)st.st_size;
    shell_sd_end(&session, "chunk");

    out->magic = STORAGE_CHUNK_MAGIC;
    return ESP_OK;
}

esp_err_t storage_chunk_read_at(storage_chunk_t *chunk, uint32_t off, void *dst, size_t n)
{
    shell_sd_session_t session;
    FILE *file;
    size_t got;
    esp_err_t error;

    if (!storage_chunk_is_open(chunk)) {
        return ESP_ERR_INVALID_STATE;   /* closed handle */
    }
    if (dst == NULL && n > 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* gate-canary: read-bounds */
    if ((uint64_t)off + (uint64_t)n > (uint64_t)chunk->size) {
        return ESP_ERR_INVALID_ARG;     /* out-of-range offset */
    }
    if (n == 0) {
        return ESP_OK;
    }

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        return error;                   /* SD unmounted: explicit refusal */
    }
    file = fopen(chunk->path, "rb");
    if (file == NULL) {
        shell_sd_end(&session, "chunk");
        return ESP_ERR_NOT_FOUND;
    }
    if (fseek(file, (long)off, SEEK_SET) != 0) {
        fclose(file);
        shell_sd_end(&session, "chunk");
        return ESP_FAIL;
    }
    got = fread(dst, 1, n, file);
    fclose(file);
    shell_sd_end(&session, "chunk");
    return (got == n) ? ESP_OK : ESP_FAIL;
}

esp_err_t storage_chunk_write_at(storage_chunk_t *chunk, uint32_t off, const void *src, size_t n)
{
    shell_sd_session_t session;
    FILE *file;
    size_t written;
    bool ok;
    esp_err_t error;

    if (!storage_chunk_is_open(chunk)) {
        return ESP_ERR_INVALID_STATE;   /* closed handle */
    }
    if (src == NULL && n > 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* gate-canary: write-overcap */
    if ((uint64_t)off + (uint64_t)n > (uint64_t)STORAGE_CHUNK_MAX_BYTES) {
        return ESP_ERR_INVALID_SIZE;    /* over-cap */
    }
    /* gate-canary: write-bounds */
    if ((uint64_t)off + (uint64_t)n > (uint64_t)chunk->size) {
        return ESP_ERR_INVALID_ARG;     /* out-of-range offset */
    }
    if (n == 0) {
        return ESP_OK;
    }

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        return error;                   /* SD unmounted: explicit refusal */
    }
    if (!storage_check_free_space((uint64_t)n + 512,
                                  storage_get_file_size(chunk->path), "chunk-write")) {
        shell_sd_end(&session, "chunk");
        return ESP_ERR_NO_MEM;
    }

    file = fopen(chunk->path, "r+b");
    if (file == NULL) {
        shell_sd_end(&session, "chunk");
        return ESP_ERR_NOT_FOUND;
    }
    if (fseek(file, (long)off, SEEK_SET) != 0) {
        fclose(file);
        shell_sd_end(&session, "chunk");
        return ESP_FAIL;
    }
    written = fwrite(src, 1, n, file);
    if (fflush(file) != 0) {
        written = 0;
    }
    if (fclose(file) != 0) {
        written = 0;
    }
    shell_sd_end(&session, "chunk");
    ok = (written == n);
    return ok ? ESP_OK : ESP_FAIL;
}

void storage_chunk_close(storage_chunk_t *chunk)
{
    if (chunk != NULL) {
        memset(chunk, 0, sizeof(*chunk));
    }
}
