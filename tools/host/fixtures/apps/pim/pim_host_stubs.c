/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * Standalone host storage shims for the PIM gate (never compiled into firmware).
 *
 * db.c builds absolute paths under a per-run temp directory through the stub
 * BSP_SD_MOUNT_POINT. These shims map the guarded SD session and the INI file
 * editor onto POSIX/MinGW file calls: real files, real errors, no invented
 * card, no silent success. The alarm store is supplied by the generated
 * harness as deterministic fixture events.
 */
#include "storage.h"
#include "freertos/FreeRTOS.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>

#ifdef _WIN32
#include <direct.h>
#define PIM_MKDIR(path) _mkdir(path)
#else
#define PIM_MKDIR(path) mkdir((path), 0777)
#endif

#define PIM_INI_LINE_BYTES 512

esp_err_t shell_sd_begin(shell_sd_session_t *session)
{
    if (session == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    session->active = 1;
    return ESP_OK;
}

void shell_sd_end(shell_sd_session_t *session, const char *operation)
{
    (void)operation;
    if (session != NULL) {
        session->active = 0;
    }
}

esp_err_t shell_sd_stat_path(const char *path, struct stat *st)
{
    if (path == NULL || st == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return (stat(path, st) == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

bool storage_check_free_space(uint64_t needed_bytes, uint64_t reclaim_bytes,
                              const char *operation)
{
    (void)needed_bytes;
    (void)reclaim_bytes;
    (void)operation;
    return true;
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
            *cursor = '\0';
            /* A Windows drive prefix ("C:") is a root, never a directory
             * to create; the temp SD root itself already exists. */
            if (strlen(path) > 2 && path[strlen(path) - 1] != ':') {
                if (stat(path, &st) != 0 && PIM_MKDIR(path) != 0 &&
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
        if (stat(path, &st) != 0 && PIM_MKDIR(path) != 0 &&
            stat(path, &st) != 0) {
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

char *strcasestr(const char *haystack, const char *needle)
{
    size_t nlen;

    if (haystack == NULL || needle == NULL) {
        return NULL;
    }
    nlen = strlen(needle);
    if (nlen == 0) {
        return (char *)haystack;
    }
    for (; *haystack != '\0'; haystack++) {
        size_t i;
        for (i = 0; i < nlen; i++) {
            if (haystack[i] == '\0' ||
                tolower((unsigned char)haystack[i]) !=
                tolower((unsigned char)needle[i])) {
                break;
            }
        }
        if (i == nlen) {
            return (char *)haystack;
        }
    }
    return NULL;
}

esp_err_t shell_fs_resolve_path(const char *input, char *output, size_t size)
{
    if (input == NULL || output == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    snprintf(output, size, "%s", input);
    return ESP_OK;
}

int64_t esp_timer_get_time(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000000LL + (int64_t)tv.tv_usec;
}

void vTaskDelay(TickType_t ticks)
{
    (void)ticks;
}

/* ------------------------------------------------------------------------
 * INI file editor over the temp SD fixture (the same KEY=value convention
 * storage_ini_file_* uses in firmware).
 * ------------------------------------------------------------------------ */

/** Read one line without its trailing CR/LF. False at EOF. */
static bool pim_ini_line(FILE *file, char *out, size_t size)
{
    size_t len;

    if (fgets(out, (int)size, file) == NULL) {
        return false;
    }
    len = strlen(out);
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
        out[--len] = '\0';
    }
    return true;
}

esp_err_t storage_ini_file_get(const char *path, const char *key,
                               char *value, size_t value_size)
{
    char line[PIM_INI_LINE_BYTES];
    FILE *file;
    size_t klen;

    if (path == NULL || key == NULL || value == NULL || value_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    value[0] = '\0';
    klen = strlen(key);
    file = fopen(path, "r");
    if (file == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    while (pim_ini_line(file, line, sizeof(line))) {
        if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
            snprintf(value, value_size, "%s", line + klen + 1);
            fclose(file);
            return ESP_OK;
        }
    }
    fclose(file);
    return ESP_ERR_NOT_FOUND;
}

/** Rewrite an INI file with @p key set/deleted. */
static esp_err_t pim_ini_change(const char *path, const char *key,
                                const char *value, bool set)
{
    char line[PIM_INI_LINE_BYTES];
    char tmp[1200];
    FILE *in;
    FILE *out;
    size_t klen = strlen(key);
    bool found = false;

    if (path == NULL || key == NULL || (set && value == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    in = fopen(path, "r");
    if (in == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    out = fopen(tmp, "w");
    if (out == NULL) {
        fclose(in);
        return ESP_FAIL;
    }
    while (pim_ini_line(in, line, sizeof(line))) {
        bool match = (strncmp(line, key, klen) == 0 && line[klen] == '=');
        if (match) {
            found = true;
        }
        if (match && !set) {
            continue;
        }
        if (match && set) {
            fprintf(out, "%s=%s\n", key, value);
        } else {
            fprintf(out, "%s\n", line);
        }
    }
    if (set && !found) {
        fprintf(out, "%s=%s\n", key, value);
    }
    fclose(in);
    if (fclose(out) != 0) {
        remove(tmp);
        return ESP_FAIL;
    }
    remove(path);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t storage_ini_file_set(const char *path, const char *key,
                               const char *value)
{
    return pim_ini_change(path, key, value, true);
}

esp_err_t storage_ini_file_delete(const char *path, const char *key)
{
    return pim_ini_change(path, key, NULL, false);
}

esp_err_t storage_ini_file_foreach(const char *path,
                                   bool (*cb)(const char *key, const char *value,
                                              void *ctx), void *ctx)
{
    char line[PIM_INI_LINE_BYTES];
    char key[PIM_INI_LINE_BYTES];
    FILE *file;

    if (path == NULL || cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    file = fopen(path, "r");
    if (file == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    while (pim_ini_line(file, line, sizeof(line))) {
        char *eq = strchr(line, '=');
        if (eq == NULL) {
            continue;
        }
        snprintf(key, sizeof(key), "%.*s", (int)(eq - line), line);
        if (!cb(key, eq + 1, ctx)) {
            break;
        }
    }
    fclose(file);
    return ESP_OK;
}
