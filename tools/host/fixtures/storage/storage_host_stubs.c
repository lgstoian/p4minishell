/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * Standalone host shims for tools/host_storage_gate.py (never in firmware).
 *
 * They provide ONLY the storage services the real firmware sources call:
 * guarded SD sessions, path resolution, free-space guardrails, the atomic
 * temp+rename commit and the one CRC primitive. All file bytes are real host
 * files under a per-run temp SD root; an unmounted flag and call counters give
 * the harness honest, observable behaviour. No FATFS/VFS emulation exists.
 */
#include "storage.h"
#include "storage_host_test.h"
#include "strutil.h"
#include "storage_host_paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define HOST_MKDIR(path) _mkdir(path)
#else
#define HOST_MKDIR(path) mkdir((path), 0777)
#endif

static bool s_mounted = true;
static int s_sessions;
static int s_replaces;
static int s_free_checks;

void storage_host_set_mounted(bool mounted) { s_mounted = mounted; }
bool storage_host_is_mounted(void) { return s_mounted; }
void storage_host_reset_counters(void) { s_sessions = 0; s_replaces = 0; s_free_checks = 0; }
int storage_host_sessions(void) { return s_sessions; }
int storage_host_replaces(void) { return s_replaces; }
int storage_host_free_checks(void) { return s_free_checks; }

esp_err_t shell_sd_begin(shell_sd_session_t *session)
{
    if (session == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return ESP_ERR_INVALID_STATE;
    }
    session->active = 1;
    s_sessions++;
    return ESP_OK;
}

void shell_sd_end(shell_sd_session_t *session, const char *operation)
{
    (void)operation;
    if (session != NULL) {
        session->active = 0;
    }
}

esp_err_t shell_fs_resolve_path(const char *input, char *output, size_t size)
{
    int written;

    if (input == NULL || output == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strncmp(input, "sd:/", 4) == 0) {
        written = snprintf(output, size, "%s/%s", STORAGE_HOST_SD_ROOT, input + 4);
    } else if (input[0] == '/') {
        written = snprintf(output, size, "%s", input);
    } else {
        written = snprintf(output, size, "%s/%s", STORAGE_HOST_SD_ROOT, input);
    }
    if (written < 0 || (size_t)written >= size) {
        output[0] = '\0';
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

uint64_t storage_get_file_size(const char *resolved_path)
{
    struct stat st;

    if (resolved_path == NULL || stat(resolved_path, &st) != 0) {
        return 0;
    }
    return (uint64_t)st.st_size;
}

bool storage_check_free_space(uint64_t needed_bytes, uint64_t reclaim_bytes,
                              const char *operation)
{
    (void)needed_bytes;
    (void)reclaim_bytes;
    (void)operation;
    s_free_checks++;
    return s_mounted;
}

esp_err_t storage_replace_file(const char *tmp, const char *dest)
{
    if (tmp == NULL || dest == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_replaces++;
    if (rename(tmp, dest) != 0) {
        remove(dest);
        if (rename(tmp, dest) != 0) {
            remove(tmp);
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

esp_err_t storage_mkdir_p(const char *vfs_dir)
{
    char path[1024];
    char *cursor;

    if (vfs_dir == NULL || vfs_dir[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    snprintf(path, sizeof(path), "%s", vfs_dir);
    for (cursor = path + 1; *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\') {
            char saved = *cursor;
            struct stat st;
            size_t len = (size_t)(cursor - path);

            *cursor = '\0';
            /* A Windows drive prefix ("C:") is a root, not a directory. */
            if (len > 2 && path[len - 1] != ':') {
                if (stat(path, &st) != 0 && HOST_MKDIR(path) != 0 &&
                    stat(path, &st) != 0) {
                    *cursor = saved;
                    return ESP_FAIL;
                }
            }
            *cursor = saved;
        }
    }
    {
        struct stat st;
        if (stat(path, &st) != 0 && HOST_MKDIR(path) != 0 && stat(path, &st) != 0) {
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

uint32_t strutil_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    if (data == NULL) {
        return crc;
    }
    while (len-- > 0) {
        int bit;
        crc ^= *data++;
        for (bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}
