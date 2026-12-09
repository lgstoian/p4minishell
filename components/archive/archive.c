/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file archive.c
 * @brief USTAR (.p4a) backup archives: store-only tar + CRC manifest.
 *
 * Create streams sources (files, or directory trees via the heap-scratch
 * walker from the `dir /s` / `xcopy` family) into `<archive>.tmp`, appends
 * the `P4CRC.MANIFEST` trailer, and renames over the target. Extract and
 * verify stream back the same way; every member lands through temp+rename
 * and unsafe paths (`/..` escapes, absolute names) are refused.
 */

#include "archive.h"
#include "archive_format_internal.h"
#include "zip.h"
#include "zip_writer.h"
#include "storage.h"
#include "shell.h"
#include "strutil.h"
#include "p4minishell_config.h"
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "esp_log.h"
#include "ff.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <dirent.h>
#include <zlib.h>
#include <sys/stat.h>
#include <sys/time.h>

#define ARCHIVE_TAG "archive"

/* Forward declarations: the ZIP format adapters are defined near the end of
 * this file, after the dispatchers that call them. */
static archive_format_t archive_detect_format(const char *archive_path);
esp_err_t archive_create_zip(const char *archive_path, const char *const *sources,
                             int source_count, archive_stats_t *stats);
esp_err_t archive_extract_zip(const char *archive_path, const char *dest_dir,
                              archive_stats_t *stats);
esp_err_t archive_list_zip(const char *archive_path, archive_list_cb_t cb, void *ctx);
esp_err_t archive_verify_zip(const char *archive_path, archive_stats_t *stats);

#ifndef P4_CONFIG_ARCHIVE_MAX_ENTRIES
#define P4_CONFIG_ARCHIVE_MAX_ENTRIES 512
#endif

#ifndef P4_CONFIG_ARCHIVE_CHUNK_BYTES
#define P4_CONFIG_ARCHIVE_CHUNK_BYTES 4096
#endif

#ifndef P4_CONFIG_SD_PATH_BYTES
#define P4_CONFIG_SD_PATH_BYTES 320
#endif

#ifndef P4_CONFIG_DIR_RECURSE_DEPTH_MAX
#define P4_CONFIG_DIR_RECURSE_DEPTH_MAX 8
#endif

/* The pure USTAR format core (header fields, path rules, CRC wrapper and the
 * in-memory scanner) lives in archive_format.c; archive.c owns only streaming
 * I/O and the guarded SD sessions. */

/* ========================================================================
 * Small helpers (sessions, paths, time)
 * ======================================================================== */

/** Heap helper: PSRAM via p4heap. Freed with heap_caps_free. */
static void *archive_alloc(size_t size){
    void *p = p4heap_alloc_psram(size);
    return p;
}

/* archive_copy_path() is defined once in archive_format.c. */

/** FAT date/time pair to unix seconds (device-local, like the alarm store). */
static int64_t archive_fat_to_unix(uint16_t fdate, uint16_t ftime)
{
    struct tm tmv;

    memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = (((fdate >> 9) & 127) + 1980) - 1900;
    tmv.tm_mon = (int)(((fdate >> 5) & 15)) - 1;
    tmv.tm_mday = (int)(fdate & 31);
    tmv.tm_hour = (int)((ftime >> 11) & 31);
    tmv.tm_min = (int)((ftime >> 5) & 63);
    tmv.tm_sec = (int)(ftime & 31) * 2;
    tmv.tm_isdst = -1;
    if (tmv.tm_mon < 0 || tmv.tm_mon > 11 || tmv.tm_mday < 1 || tmv.tm_mday > 31) {
        return 0;
    }
    {
        time_t t = mktime(&tmv);
        return (t == (time_t)-1) ? 0 : (int64_t)t;
    }
}

/** mkdir -p over a resolved VFS directory. Missing parents are created. */
/** Parent directory of @p vfs_path (no trailing slash). */
static void archive_parent_dir(const char *vfs_path, char *out, size_t out_size)
{
    char *slash;

    if (out_size == 0) {
        return;
    }
    snprintf(out, out_size, "%s", vfs_path);
    slash = strrchr(out, '/');
    if (slash != NULL && slash != out) {
        *slash = '\0';
    }
}

/* ========================================================================
 * Create: size pre-walk + streaming writer
 * ======================================================================== */

typedef struct {
    uint64_t bytes;
    int members;
    bool abort;
} archive_size_ctx_t;

typedef struct {
    char vfs[P4_CONFIG_SD_PATH_BYTES];
    char fatfs[P4_CONFIG_SD_PATH_BYTES];
    char child_vfs[P4_CONFIG_SD_PATH_BYTES];
    FF_DIR dir;
    FILINFO info;
} archive_walk_scratch_t;

static void archive_size_walk(const char *vfs, int depth, archive_size_ctx_t *ctx)
{
    archive_walk_scratch_t *s;
    FRESULT result;

    if (depth > P4_CONFIG_DIR_RECURSE_DEPTH_MAX || ctx->abort) {
        return;
    }
    s = archive_alloc(sizeof(*s));
    if (s == NULL) {
        ctx->abort = true;
        return;
    }
    if (shell_sd_vfs_to_fatfs_path(vfs, s->fatfs, sizeof(s->fatfs)) != ESP_OK) {
        heap_caps_free(s);
        return;
    }
    if (f_opendir(&s->dir, s->fatfs) != FR_OK) {
        heap_caps_free(s);
        return;
    }
    for (;;) {
        result = f_readdir(&s->dir, &s->info);
        if (result != FR_OK || s->info.fname[0] == '\0') {
            break;
        }
        if (strcmp(s->info.fname, ".") == 0 || strcmp(s->info.fname, "..") == 0) {
            continue;
        }
        if (ctx->members >= P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
            break;
        }
        ctx->members++;
        if ((s->info.fattrib & AM_DIR) != 0) {
            ctx->bytes += ARCHIVE_BLOCK;
            if (snprintf(s->child_vfs, sizeof(s->child_vfs), "%s/%s",
                         vfs, s->info.fname) < (int)sizeof(s->child_vfs)) {
                archive_size_walk(s->child_vfs, depth + 1, ctx);
            }
        } else {
            ctx->bytes += ARCHIVE_BLOCK +
                          ((uint64_t)s->info.fsize + ARCHIVE_BLOCK - 1) /
                          ARCHIVE_BLOCK * ARCHIVE_BLOCK;
        }
    }
    f_closedir(&s->dir);
    heap_caps_free(s);
}

typedef struct {
    FILE *out;
    FILE *manifest;
    archive_stats_t *stats;
    uint8_t *chunk;
    char entry[P4_CONFIG_SD_PATH_BYTES];
    bool failed;
} archive_write_ctx_t;

/** One subdirectory deferred until its parent FF_DIR is closed, so the
 *  recursive create-walker holds only one directory handle per level. */
typedef struct archive_pending_dir {
    struct archive_pending_dir *next;
    char vfs[P4_CONFIG_SD_PATH_BYTES];
    char entry[P4_CONFIG_SD_PATH_BYTES];
} archive_pending_dir_t;

/** Write @p size zero bytes (padding / zero blocks). False on I/O error. */
static bool archive_write_zeros(FILE *out, uint64_t size, uint8_t *chunk, size_t chunk_size)
{
    memset(chunk, 0, chunk_size);
    while (size > 0) {
        size_t n = (size > chunk_size) ? chunk_size : (size_t)size;
        if (fwrite(chunk, 1, n, out) != n) {
            return false;
        }
        size -= n;
    }
    return true;
}

/** Stream one regular file as @p entry (header + data + pad + manifest line). */
static void archive_write_file(archive_write_ctx_t *ctx, const char *vfs_path,
                               const archive_entry_t *e)
{
    FILE *in;
    uint64_t left;
    uint32_t crc = 0xFFFFFFFFu;
    uint8_t header[ARCHIVE_BLOCK];

    in = fopen(vfs_path, "rb");
    if (in == NULL) {
        ctx->stats->skipped++;
        return;
    }
    archive_format_header(e, header);
    if (fwrite(header, 1, ARCHIVE_BLOCK, ctx->out) != ARCHIVE_BLOCK) {
        fclose(in);
        ctx->failed = true;
        return;
    }
    left = e->size;
    while (left > 0 && !ctx->failed) {
        size_t want = (left > P4_CONFIG_ARCHIVE_CHUNK_BYTES)
                          ? P4_CONFIG_ARCHIVE_CHUNK_BYTES : (size_t)left;
        size_t got = fread(ctx->chunk, 1, want, in);
        if (got == 0) {
            ctx->failed = true;
            break;
        }
        crc = archive_crc32_update(crc, ctx->chunk, got);
        if (fwrite(ctx->chunk, 1, got, ctx->out) != got) {
            ctx->failed = true;
            break;
        }
        left -= got;
    }
    fclose(in);
    if (ctx->failed) {
        return;
    }
    {
        uint64_t pad = (ARCHIVE_BLOCK - (e->size % ARCHIVE_BLOCK)) % ARCHIVE_BLOCK;
        if (!archive_write_zeros(ctx->out, pad, ctx->chunk, P4_CONFIG_ARCHIVE_CHUNK_BYTES)) {
            ctx->failed = true;
            return;
        }
    }
    crc ^= 0xFFFFFFFFu;
    fprintf(ctx->manifest, "%08X %llu %s\n",
            (unsigned)crc, (unsigned long long)e->size, e->path);
    ctx->stats->files++;
    ctx->stats->bytes += e->size;
}

/* archive_entry_fits() lives in archive_format.c with the header writer. */

static void archive_create_walk(archive_write_ctx_t *ctx, const char *vfs,
                                const char *entry, int depth)
{
    archive_walk_scratch_t *s;
    archive_pending_dir_t *pending = NULL;
    FRESULT result;

    if (depth > P4_CONFIG_DIR_RECURSE_DEPTH_MAX || ctx->failed) {
        return;
    }
    if (ctx->stats->files + ctx->stats->dirs + ctx->stats->skipped >=
        P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
        return;
    }
    s = archive_alloc(sizeof(*s));
    if (s == NULL) {
        ctx->failed = true;
        return;
    }
    if (shell_sd_vfs_to_fatfs_path(vfs, s->fatfs, sizeof(s->fatfs)) != ESP_OK) {
        heap_caps_free(s);
        ctx->stats->skipped++;
        return;
    }
    if (f_opendir(&s->dir, s->fatfs) != FR_OK) {
        heap_caps_free(s);
        ctx->stats->skipped++;
        return;
    }
    for (;;) {
        archive_entry_t e;
        char child_entry[P4_CONFIG_SD_PATH_BYTES];

        if (ctx->failed || ctx->stats->files + ctx->stats->dirs + ctx->stats->skipped >=
            P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
            break;
        }
        result = f_readdir(&s->dir, &s->info);
        if (result != FR_OK || s->info.fname[0] == '\0') {
            break;
        }
        if (strcmp(s->info.fname, ".") == 0 || strcmp(s->info.fname, "..") == 0) {
            continue;
        }
        if (snprintf(s->child_vfs, sizeof(s->child_vfs), "%s/%s",
                     vfs, s->info.fname) >= (int)sizeof(s->child_vfs) ||
            snprintf(child_entry, sizeof(child_entry), "%s/%s",
                     entry, s->info.fname) >= (int)sizeof(child_entry)) {
            ctx->stats->skipped++;
            continue;
        }
        if (!archive_entry_fits(child_entry)) {
            ctx->stats->skipped++;
            continue;
        }
        memset(&e, 0, sizeof(e));
        archive_copy_path(e.path, sizeof(e.path), child_entry);
        e.mtime = archive_fat_to_unix(s->info.fdate, s->info.ftime);
        if ((s->info.fattrib & AM_DIR) != 0) {
            size_t elen = strlen(e.path);
            uint8_t header[ARCHIVE_BLOCK];
            archive_pending_dir_t *node;
            if (elen + 1 < sizeof(e.path)) {
                e.path[elen] = '/';
                e.path[elen + 1] = '\0';
            }
            e.is_dir = true;
            archive_format_header(&e, header);
            if (fwrite(header, 1, ARCHIVE_BLOCK, ctx->out) != ARCHIVE_BLOCK) {
                ctx->failed = true;
                break;
            }
            ctx->stats->dirs++;
            /* Defer the descent until this directory is closed. */
            node = archive_alloc(sizeof(*node));
            if (node == NULL) {
                ctx->failed = true;
                break;
            }
            snprintf(node->vfs, sizeof(node->vfs), "%s", s->child_vfs);
            snprintf(node->entry, sizeof(node->entry), "%s", child_entry);
            node->next = pending;
            pending = node;
        } else {
            e.size = s->info.fsize;
            archive_write_file(ctx, s->child_vfs, &e);
        }
    }
    f_closedir(&s->dir);
    heap_caps_free(s);

    /* Descend only after the parent handle is released. */
    while (pending != NULL) {
        archive_pending_dir_t *node = pending;
        pending = node->next;
        if (!ctx->failed) {
            archive_create_walk(ctx, node->vfs, node->entry, depth + 1);
        }
        heap_caps_free(node);
    }
}

esp_err_t archive_create(const char *archive_path, const char *const *sources,
                         int source_count, archive_stats_t *stats,
                         archive_format_t format)
{
    if (format == ARCHIVE_FORMAT_AUTO) {
        format = archive_detect_format(archive_path);
    }
    if (format == ARCHIVE_FORMAT_ZIP) {
        return archive_create_zip(archive_path, sources, source_count, stats);
    }
    /* USTAR format (original implementation) */
    char tmp[P4_CONFIG_SD_PATH_BYTES + 16];
    char manifest_tmp[P4_CONFIG_SD_PATH_BYTES + 16];
    shell_sd_session_t session;
    FILE *out = NULL;
    FILE *manifest = NULL;
    archive_write_ctx_t ctx;
    archive_size_ctx_t size = {0, 0, false};
    uint8_t *chunk = NULL;
    uint64_t estimate;
    uint64_t reclaim = 0;
    int i;

    if (archive_path == NULL || sources == NULL || source_count <= 0 || stats == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", archive_path);
    snprintf(manifest_tmp, sizeof(manifest_tmp), "%s.mfst", archive_path);

    /* Size pre-walk for the free-space guard (headers + padded data). */
    for (i = 0; i < source_count && !size.abort; i++) {
        FILINFO info;
        char fatfs[P4_CONFIG_SD_PATH_BYTES];
        if (shell_sd_vfs_to_fatfs_path(sources[i], fatfs, sizeof(fatfs)) != ESP_OK) {
            stats->skipped++;
            continue;
        }
        if (f_stat(fatfs, &info) != FR_OK) {
            stats->skipped++;
            continue;
        }
        if ((info.fattrib & AM_DIR) != 0) {
            size.members++;
            size.bytes += ARCHIVE_BLOCK;
            archive_size_walk(sources[i], 0, &size);
        } else {
            size.members++;
            size.bytes += ARCHIVE_BLOCK +
                          ((uint64_t)info.fsize + ARCHIVE_BLOCK - 1) /
                          ARCHIVE_BLOCK * ARCHIVE_BLOCK;
        }
        if (size.members >= P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
            break;
        }
    }
    estimate = size.bytes + ARCHIVE_BLOCK * 4; /* manifest + end blocks + slack */
    {
        struct stat st;
        if (stat(archive_path, &st) == 0 && st.st_size > 0) {
            reclaim = (uint64_t)st.st_size;
        }
    }
    if (!storage_check_free_space(estimate, reclaim, "archive")) {
        shell_sd_end(&session, "archive");
        return ESP_ERR_NO_MEM;
    }

    chunk = archive_alloc(P4_CONFIG_ARCHIVE_CHUNK_BYTES);
    if (chunk == NULL) {
        shell_sd_end(&session, "archive");
        return ESP_ERR_NO_MEM;
    }
    out = fopen(tmp, "wb");
    manifest = fopen(manifest_tmp, "w");
    if (out == NULL || manifest == NULL) {
        if (out != NULL) {
            fclose(out);
        }
        if (manifest != NULL) {
            fclose(manifest);
        }
        remove(tmp);
        remove(manifest_tmp);
        heap_caps_free(chunk);
        shell_sd_end(&session, "archive");
        return ESP_FAIL;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.out = out;
    ctx.manifest = manifest;
    ctx.stats = stats;
    ctx.chunk = chunk;

    for (i = 0; i < source_count && !ctx.failed; i++) {
        FILINFO info;
        char fatfs[P4_CONFIG_SD_PATH_BYTES];
        const char *base;
        archive_entry_t e;

        if (shell_sd_vfs_to_fatfs_path(sources[i], fatfs, sizeof(fatfs)) != ESP_OK) {
            stats->skipped++;
            continue;
        }
        if (f_stat(fatfs, &info) != FR_OK) {
            stats->skipped++;
            continue;
        }
        base = strrchr(sources[i], '/');
        base = (base != NULL) ? base + 1 : sources[i];
        if (base[0] == '\0' || !archive_entry_fits(base)) {
            stats->skipped++;
            continue;
        }
        if (stats->files + stats->dirs + stats->skipped >= P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
            break;
        }
        memset(&e, 0, sizeof(e));
        archive_copy_path(e.path, sizeof(e.path), base);
        e.mtime = archive_fat_to_unix(info.fdate, info.ftime);
        if ((info.fattrib & AM_DIR) != 0) {
            size_t elen = strlen(e.path);
            uint8_t header[ARCHIVE_BLOCK];
            if (elen + 1 < sizeof(e.path)) {
                e.path[elen] = '/';
                e.path[elen + 1] = '\0';
            }
            e.is_dir = true;
            archive_format_header(&e, header);
            if (fwrite(header, 1, ARCHIVE_BLOCK, out) != ARCHIVE_BLOCK) {
                ctx.failed = true;
                break;
            }
            stats->dirs++;
            archive_create_walk(&ctx, sources[i], base, 0);
        } else {
            e.size = info.fsize;
            archive_write_file(&ctx, sources[i], &e);
        }
    }

    fclose(manifest);
    manifest = NULL;
    if (!ctx.failed) {
        /* Append the manifest as the final member, then close the archive. */
        struct stat mst;
        if (stat(manifest_tmp, &mst) == 0) {
            archive_entry_t me;
            FILE *min = fopen(manifest_tmp, "rb");
            uint8_t header[ARCHIVE_BLOCK];
            uint64_t left;
            memset(&me, 0, sizeof(me));
            snprintf(me.path, sizeof(me.path), "%s", ARCHIVE_MANIFEST_NAME);
            me.size = (uint64_t)mst.st_size;
            me.mtime = (int64_t)time(NULL);
            archive_format_header(&me, header);
            if (min == NULL ||
                fwrite(header, 1, ARCHIVE_BLOCK, out) != ARCHIVE_BLOCK) {
                if (min != NULL) {
                    fclose(min);
                }
                ctx.failed = true;
            } else {
                left = me.size;
                while (left > 0 && !ctx.failed) {
                    size_t want = (left > P4_CONFIG_ARCHIVE_CHUNK_BYTES)
                                      ? P4_CONFIG_ARCHIVE_CHUNK_BYTES : (size_t)left;
                    size_t got = fread(chunk, 1, want, min);
                    if (got == 0) {
                        ctx.failed = true;
                        break;
                    }
                    if (fwrite(chunk, 1, got, out) != got) {
                        ctx.failed = true;
                        break;
                    }
                    left -= got;
                }
                fclose(min);
                if (!ctx.failed) {
                    uint64_t pad = (ARCHIVE_BLOCK - (me.size % ARCHIVE_BLOCK)) % ARCHIVE_BLOCK;
                    if (!archive_write_zeros(out, pad, chunk, P4_CONFIG_ARCHIVE_CHUNK_BYTES)) {
                        ctx.failed = true;
                    }
                }
            }
        } else {
            ctx.failed = true;
        }
    }
    if (!ctx.failed) {
        uint8_t zeros[ARCHIVE_BLOCK];
        memset(zeros, 0, sizeof(zeros));
        if (fwrite(zeros, 1, ARCHIVE_BLOCK, out) != ARCHIVE_BLOCK ||
            fwrite(zeros, 1, ARCHIVE_BLOCK, out) != ARCHIVE_BLOCK ||
            fflush(out) != 0 || fclose(out) != 0) {
            out = NULL;
            ctx.failed = true;
        } else {
            out = NULL;
        }
    }
    if (out != NULL) {
        fclose(out);
    }
    heap_caps_free(chunk);
    remove(manifest_tmp);
    if (ctx.failed || (stats->files == 0 && stats->dirs == 0)) {
        remove(tmp);
        shell_sd_end(&session, "archive");
        return (stats->files == 0 && stats->dirs == 0 && !ctx.failed)
                   ? ESP_ERR_NOT_FOUND
                   : ESP_FAIL;
    }
    /* FATFS rename refuses to overwrite: remove-then-rename like the store. */
    remove(archive_path);
    if (rename(tmp, archive_path) != 0) {
        remove(tmp);
        shell_sd_end(&session, "archive");
        return ESP_FAIL;
    }
    shell_sd_end(&session, "archive");
    return ESP_OK;
}

/* ========================================================================
 * Reader core (list / extract / verify share the stream)
 * ======================================================================== */

typedef struct {
    FILE *f;
    uint8_t block[ARCHIVE_BLOCK];
    char longname[256];
    bool have_longname;
    bool ended;
} archive_reader_t;

/** Skip @p size payload bytes (rounded up to blocks). False on I/O error.
 *  Only correct for member DATA sizes (the rounding consumes the pad). */
static bool archive_reader_skip(archive_reader_t *r, uint64_t size)
{
    uint64_t blocks = (size + ARCHIVE_BLOCK - 1) / ARCHIVE_BLOCK;
    uint64_t skip = blocks * ARCHIVE_BLOCK;
    if (skip == 0) {
        return true;
    }
    if (skip <= (uint64_t)LONG_MAX && fseek(r->f, (long)skip, SEEK_CUR) == 0) {
        return true;
    }
    {
        uint8_t drain[512];
        while (skip > 0) {
            size_t want = (skip > sizeof(drain)) ? sizeof(drain) : (size_t)skip;
            if (fread(drain, 1, want, r->f) != want) {
                return false;
            }
            skip -= want;
        }
    }
    return true;
}

/** Skip exactly @p size bytes (for padding). False on I/O error. */
static bool archive_reader_skip_exact(archive_reader_t *r, uint64_t size)
{
    if (size == 0) {
        return true;
    }
    if (size <= (uint64_t)LONG_MAX && fseek(r->f, (long)size, SEEK_CUR) == 0) {
        return true;
    }
    {
        uint8_t drain[512];
        while (size > 0) {
            size_t want = (size > sizeof(drain)) ? sizeof(drain) : (size_t)size;
            if (fread(drain, 1, want, r->f) != want) {
                return false;
            }
            size -= want;
        }
    }
    return true;
}

/**
 * Next member: 1 with @p e filled, 0 at end-of-archive, -1 on corruption.
 * GNU 'L' longnames override the following header; 'x'/'g' pax headers and
 * unknown typeflags are skipped with their data.
 */
static int archive_reader_next(archive_reader_t *r, archive_entry_t *e)
{
    for (;;) {
        int rc;
        size_t got = fread(r->block, 1, ARCHIVE_BLOCK, r->f);
        if (got == 0) {
            return 0; /* EOF ends the archive too */
        }
        if (got != ARCHIVE_BLOCK) {
            return -1;
        }
        rc = archive_parse_header(r->block, e);
        if (rc == 0) {
            return 0;
        }
        if (rc < 0) {
            return -1;
        }
        {
            char type = (char)r->block[USTAR_TYPE];
            if (type == 'L' || type == 'K') {
                /* GNU longname: data blocks carry the real name. */
                uint64_t total = ((e->size + ARCHIVE_BLOCK - 1) / ARCHIVE_BLOCK) *
                                 ARCHIVE_BLOCK;
                size_t want = (e->size < sizeof(r->longname) - 1)
                                  ? (size_t)e->size : sizeof(r->longname) - 1;
                if (want > 0 && fread(r->longname, 1, want, r->f) != want) {
                    return -1;
                }
                r->longname[want] = '\0';
                r->have_longname = (want > 0);
                if (!archive_reader_skip_exact(r, total - want)) {
                    return -1;
                }
                continue;
            }
            if (type == 'x' || type == 'g') {
                if (!archive_reader_skip(r, e->size)) {
                    return -1;
                }
                continue;
            }
            if (type != '0' && type != '\0' && type != '5') {
                if (!archive_reader_skip(r, e->size)) {
                    return -1;
                }
                continue;
            }
            if (r->have_longname) {
                snprintf(e->path, sizeof(e->path), "%s", r->longname);
                r->have_longname = false;
            }
            return 1;
        }
    }
}

esp_err_t archive_list(const char *archive_path, archive_list_cb_t cb, void *ctx)
{
    archive_format_t format = archive_detect_format(archive_path);
    if (format == ARCHIVE_FORMAT_ZIP) {
        return archive_list_zip(archive_path, cb, ctx);
    }
    /* USTAR format (original implementation) */
    shell_sd_session_t session;
    archive_reader_t r;
    esp_err_t error = ESP_OK;

    if (archive_path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(&r, 0, sizeof(r));
    r.f = fopen(archive_path, "rb");
    if (r.f == NULL) {
        shell_sd_end(&session, "archive");
        return ESP_ERR_NOT_FOUND;
    }
    for (;;) {
        archive_entry_t e;
        int rc = archive_reader_next(&r, &e);
        if (rc == 0) {
            break;
        }
        if (rc < 0) {
            error = ESP_FAIL;
            break;
        }
        if (!archive_reader_skip(&r, e.size)) {
            error = ESP_FAIL;
            break;
        }
        if (strcmp(e.path, ARCHIVE_MANIFEST_NAME) == 0) {
            continue;
        }
        if (cb != NULL && !cb(&e, ctx)) {
            break;
        }
    }
    fclose(r.f);
    shell_sd_end(&session, "archive");
    return error;
}

/** Stream one member's data to @p out while running the CRC. False on error. */
static bool archive_stream_to(FILE *in, FILE *out, uint64_t size, uint8_t *chunk,
                              size_t chunk_size, uint32_t *crc_io)
{
    uint64_t left = size;
    uint32_t crc = (crc_io != NULL) ? *crc_io : 0xFFFFFFFFu;

    while (left > 0) {
        size_t want = (left > chunk_size) ? chunk_size : (size_t)left;
        size_t got = fread(chunk, 1, want, in);
        if (got == 0) {
            return false;
        }
        crc = archive_crc32_update(crc, chunk, got);
        if (out != NULL && fwrite(chunk, 1, got, out) != got) {
            return false;
        }
        left -= got;
    }
    if (crc_io != NULL) {
        *crc_io = crc;
    }
    return true;
}

esp_err_t archive_extract(const char *archive_path, const char *dest_dir,
                          archive_stats_t *stats)
{
    archive_format_t format = archive_detect_format(archive_path);
    if (format == ARCHIVE_FORMAT_ZIP) {
        return archive_extract_zip(archive_path, dest_dir, stats);
    }
    /* USTAR format (original implementation) */
    shell_sd_session_t session;
    archive_reader_t r;
    uint8_t *chunk = NULL;
    esp_err_t error = ESP_OK;

    if (archive_path == NULL || dest_dir == NULL || stats == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    if (storage_mkdir_p(dest_dir) != ESP_OK) {
        shell_sd_end(&session, "archive");
        return ESP_FAIL;
    }
    chunk = archive_alloc(P4_CONFIG_ARCHIVE_CHUNK_BYTES);
    if (chunk == NULL) {
        shell_sd_end(&session, "archive");
        return ESP_ERR_NO_MEM;
    }
    memset(&r, 0, sizeof(r));
    r.f = fopen(archive_path, "rb");
    if (r.f == NULL) {
        heap_caps_free(chunk);
        shell_sd_end(&session, "archive");
        return ESP_ERR_NOT_FOUND;
    }
    for (;;) {
        archive_entry_t e;
        int rc = archive_reader_next(&r, &e);
        if (rc == 0) {
            break;
        }
        if (rc < 0) {
            error = ESP_FAIL;
            break;
        }
        if (strcmp(e.path, ARCHIVE_MANIFEST_NAME) == 0) {
            if (!archive_reader_skip(&r, e.size)) {
                error = ESP_FAIL;
                break;
            }
            continue;
        }
        if (!archive_path_safe(e.path) ||
            stats->files + stats->dirs + stats->skipped >= P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
            if (!archive_reader_skip(&r, e.size)) {
                error = ESP_FAIL;
                break;
            }
            stats->skipped++;
            continue;
        }
        {
            char dest[P4_CONFIG_SD_PATH_BYTES];
            if (snprintf(dest, sizeof(dest), "%s/%s", dest_dir, e.path) >=
                (int)sizeof(dest)) {
                if (!archive_reader_skip(&r, e.size)) {
                    error = ESP_FAIL;
                    break;
                }
                stats->skipped++;
                continue;
            }
            if (e.is_dir) {
                if (!archive_reader_skip(&r, e.size)) {
                    error = ESP_FAIL;
                    break;
                }
                if (storage_mkdir_p(dest) != ESP_OK) {
                    stats->skipped++;
                } else {
                    stats->dirs++;
                }
                continue;
            }
            {
                char parent[P4_CONFIG_SD_PATH_BYTES];
                char tmp[P4_CONFIG_SD_PATH_BYTES + 16];
                FILE *out = NULL;
                bool ok = false;

                archive_parent_dir(dest, parent, sizeof(parent));
                if (storage_mkdir_p(parent) != ESP_OK) {
                    if (!archive_reader_skip(&r, e.size)) {
                        error = ESP_FAIL;
                        break;
                    }
                    stats->skipped++;
                    continue;
                }
                /* Free-space guard per member (reclaim an existing file). */
                {
                    struct stat st;
                    uint64_t reclaim = 0;
                    if (stat(dest, &st) == 0 && st.st_size > 0) {
                        reclaim = (uint64_t)st.st_size;
                    }
                    if (!storage_check_free_space(e.size + 512, reclaim, "archive")) {
                        if (!archive_reader_skip(&r, e.size)) {
                            error = ESP_FAIL;
                            break;
                        }
                        stats->skipped++;
                        continue;
                    }
                }
                snprintf(tmp, sizeof(tmp), "%s.rx", dest);
                out = fopen(tmp, "wb");
                if (out == NULL) {
                    if (!archive_reader_skip(&r, e.size)) {
                        error = ESP_FAIL;
                        break;
                    }
                    stats->skipped++;
                    continue;
                }
                ok = archive_stream_to(r.f, out, e.size, chunk,
                                       P4_CONFIG_ARCHIVE_CHUNK_BYTES, NULL);
                if (fflush(out) != 0 || fclose(out) != 0) {
                    ok = false;
                }
                out = NULL;
                {
                    uint64_t pad = (ARCHIVE_BLOCK - (e.size % ARCHIVE_BLOCK)) % ARCHIVE_BLOCK;
                    if (!archive_reader_skip_exact(&r, pad)) {
                        ok = false;
                    }
                }
                if (!ok) {
                    remove(tmp);
                    error = ESP_FAIL;
                    break;
                }
                remove(dest);
                if (rename(tmp, dest) != 0) {
                    remove(tmp);
                    stats->skipped++;
                    continue;
                }
                stats->files++;
                stats->bytes += e.size;
            }
        }
    }
    fclose(r.f);
    heap_caps_free(chunk);
    shell_sd_end(&session, "archive");
    return error;
}

/* ========================================================================
 * Verify (manifest-driven, two tables in one pass)
 * ======================================================================== */

typedef struct {
    char path[ARCHIVE_PATH_MAX + 1];
    uint64_t size;
    uint32_t crc;
} archive_manifest_row_t;

/**
 * Parse one manifest line ("crc32hex size path"; the path may hold spaces).
 * False on malformed input.
 */
static bool archive_manifest_parse(const char *line, uint32_t *crc_out,
                                   uint64_t *size_out, char *path_out, size_t path_size)
{
    const char *p;
    uint32_t crc = 0;
    uint64_t size = 0;
    size_t line_len;
    size_t path_len;

    if (line == NULL || crc_out == NULL || size_out == NULL ||
        path_out == NULL || path_size == 0) {
        return false;
    }
    /* The CRC field is exactly 8 hex digits; reject a short line instead of
     * walking past its terminator. */
    line_len = strlen(line);
    if (line_len < 8) {
        return false;
    }
    if (!strutil_parse_hex32(line, 8, &crc)) {
        return false;
    }
    p = line + 8;
    if (*p++ != ' ') {
        return false;
    }
    if (*p < '0' || *p > '9') {
        return false;
    }
    while (*p >= '0' && *p <= '9') {
        size = size * 10 + (uint64_t)(*p - '0');
        p++;
    }
    if (*p++ != ' ' || *p == '\0') {
        return false;
    }
    /* A path that does not fit is a corrupt manifest, not a name to truncate:
     * silently shortening it would verify the wrong file. */
    path_len = strlen(p);
    if (path_len > path_size - 1) {
        return false;
    }
    memcpy(path_out, p, path_len);
    path_out[path_len] = '\0';
    *crc_out = crc;
    *size_out = size;
    return true;
}

esp_err_t archive_verify(const char *archive_path, archive_stats_t *stats)
{
    archive_format_t format = archive_detect_format(archive_path);
    if (format == ARCHIVE_FORMAT_ZIP) {
        return archive_verify_zip(archive_path, stats);
    }
    /* USTAR format (original implementation) */
    shell_sd_session_t session;
    archive_reader_t r;
    uint8_t *chunk = NULL;
    archive_manifest_row_t *computed = NULL;
    int computed_count = 0;
    int manifest_count = 0;
    int matched = 0;
    bool saw_manifest = false;
    esp_err_t error = ESP_OK;

    if (archive_path == NULL || stats == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    chunk = archive_alloc(P4_CONFIG_ARCHIVE_CHUNK_BYTES);
    computed = archive_alloc(sizeof(*computed) * P4_CONFIG_ARCHIVE_MAX_ENTRIES);
    if (chunk == NULL || computed == NULL) {
        if (chunk != NULL) {
            heap_caps_free(chunk);
        }
        if (computed != NULL) {
            heap_caps_free(computed);
        }
        shell_sd_end(&session, "archive");
        return ESP_ERR_NO_MEM;
    }
    memset(&r, 0, sizeof(r));
    r.f = fopen(archive_path, "rb");
    if (r.f == NULL) {
        heap_caps_free(chunk);
        heap_caps_free(computed);
        shell_sd_end(&session, "archive");
        return ESP_ERR_NOT_FOUND;
    }
    for (;;) {
        archive_entry_t e;
        int rc = archive_reader_next(&r, &e);
        if (rc == 0) {
            break;
        }
        if (rc < 0) {
            error = ESP_FAIL;
            break;
        }
        if (e.is_dir) {
            if (!archive_reader_skip(&r, e.size)) {
                error = ESP_FAIL;
                break;
            }
            stats->dirs++;
            continue;
        }
        if (strcmp(e.path, ARCHIVE_MANIFEST_NAME) == 0) {
            /* Manifest: compare every line against the computed table. */
            uint64_t left = e.size;
            char *line = archive_alloc(512);
            size_t llen = 0;
            saw_manifest = true;
            if (line == NULL) {
                error = ESP_FAIL;
                break;
            }
            while (left > 0) {
                size_t want = (left > P4_CONFIG_ARCHIVE_CHUNK_BYTES)
                                  ? P4_CONFIG_ARCHIVE_CHUNK_BYTES : (size_t)left;
                size_t got = fread(chunk, 1, want, r.f);
                size_t k;
                if (got == 0) {
                    error = ESP_FAIL;
                    break;
                }
                left -= got;
                for (k = 0; k < got; k++) {
                    if (chunk[k] == '\n') {
                        line[llen] = '\0';
                        manifest_count++;
                        {
                            uint32_t crc = 0;
                            uint64_t size = 0;
                            char mpath[ARCHIVE_PATH_MAX + 1];
                            bool found = false;
                            if (archive_manifest_parse(line, &crc, &size, mpath,
                                                       sizeof(mpath))) {
                                for (int t = 0; t < computed_count; t++) {
                                    if (strcmp(computed[t].path, mpath) == 0 &&
                                        computed[t].size == size) {
                                        found = true;
                                        if (computed[t].crc == crc) {
                                            matched++;
                                        } else {
                                            error = ESP_FAIL;
                                        }
                                        break;
                                    }
                                }
                            }
                            if (!found) {
                                error = ESP_FAIL;
                            }
                        }
                        llen = 0;
                    } else if (llen + 1 < 512) {
                        line[llen++] = (char)chunk[k];
                    }
                }
                if (error != ESP_OK) {
                    break;
                }
            }
            heap_caps_free(line);
            if (error != ESP_OK) {
                break;
            }
            {
                uint64_t pad = (ARCHIVE_BLOCK - (e.size % ARCHIVE_BLOCK)) % ARCHIVE_BLOCK;
                if (!archive_reader_skip_exact(&r, pad)) {
                    error = ESP_FAIL;
                    break;
                }
            }
            continue;
        }
        /* Regular file: hash it, remember for the manifest pass. */
        if (!archive_path_safe(e.path)) {
            if (!archive_reader_skip(&r, e.size)) {
                error = ESP_FAIL;
                break;
            }
            stats->skipped++;
            continue;
        }
        {
            uint32_t crc = 0xFFFFFFFFu;
            if (!archive_stream_to(r.f, NULL, e.size, chunk,
                                   P4_CONFIG_ARCHIVE_CHUNK_BYTES, &crc)) {
                error = ESP_FAIL;
                break;
            }
            crc ^= 0xFFFFFFFFu;
            if (computed_count < P4_CONFIG_ARCHIVE_MAX_ENTRIES) {
                snprintf(computed[computed_count].path,
                         sizeof(computed[computed_count].path), "%s", e.path);
                computed[computed_count].size = e.size;
                computed[computed_count].crc = crc;
                computed_count++;
            } else {
                stats->skipped++;
            }
            {
                uint64_t pad = (ARCHIVE_BLOCK - (e.size % ARCHIVE_BLOCK)) % ARCHIVE_BLOCK;
                if (!archive_reader_skip_exact(&r, pad)) {
                    error = ESP_FAIL;
                    break;
                }
            }
            stats->files++;
            stats->bytes += e.size;
        }
    }
    fclose(r.f);
    heap_caps_free(chunk);
    heap_caps_free(computed);
    shell_sd_end(&session, "archive");
    if (error == ESP_OK && !saw_manifest) {
        error = ESP_FAIL; /* foreign tar: nothing to check against */
    }
    if (error == ESP_OK && matched != manifest_count) {
        error = ESP_FAIL; /* manifest lines without a matching member */
    }
    return error;
}

/* ========================================================================
 * Format detection and dispatch
 * ======================================================================== */

static archive_format_t archive_detect_format(const char *archive_path)
{
    const char *ext = strrchr(archive_path, '.');
    if (ext != NULL) {
        if (strcasecmp(ext, ".zip") == 0) return ARCHIVE_FORMAT_ZIP;
        if (strcasecmp(ext, ".p4a") == 0) return ARCHIVE_FORMAT_USTAR;
    }

    FILE *f = fopen(archive_path, "rb");
    if (!f) return ARCHIVE_FORMAT_AUTO;

    /* The ZIP magic is 4 bytes at offset 0, but the USTAR magic lives at
     * offset 257 inside the 512-byte first header block, so the probe buffer
     * must span a whole block (the old 4-byte buffer indexed buf[257..261]
     * out of bounds). */
    uint8_t buf[ARCHIVE_BLOCK];
    size_t got = fread(buf, 1, sizeof(buf), f);
    fclose(f);

    if (got >= 4 && buf[0] == 0x50 && buf[1] == 0x4b && buf[2] == 0x03 && buf[3] == 0x04) {
        return ARCHIVE_FORMAT_ZIP;
    }
    if (got >= ARCHIVE_BLOCK &&
        memcmp(&buf[257], "ustar", 5) == 0) {
        return ARCHIVE_FORMAT_USTAR;
    }
    return ARCHIVE_FORMAT_AUTO;
}

/* ---------------------------------------------------------------------
 * ZIP format adapters
 * ---------------------------------------------------------------------
 * components/zip owns the ONLY ZIP reader in the firmware; the EPUB reader
 * and this component share it. This file used to carry a second, private ZIP
 * reader (including a duplicated zip_extract_entry_internal); it was removed
 * and these adapters now delegate, so exactly one implementation exists.
 */

/** Local bridge state for the archive-level list callback. */
typedef struct {
    archive_list_cb_t cb;
    void *ctx;
    int count;
} archive_list_bridge_t;

/* ARCHIVE_ZIP_CREATE_BEGIN */
/* Bounds for archive-level ZIP creation. The writer itself is components/zip's
 * single stored-entry writer; these caps keep a device SD card from being
 * filled by one create call and make refusal explicit. */
#ifndef ARCHIVE_ZIP_MAX_ENTRY_BYTES
#define ARCHIVE_ZIP_MAX_ENTRY_BYTES (1024u * 1024u)
#endif
#ifndef ARCHIVE_ZIP_MAX_TOTAL_BYTES
#define ARCHIVE_ZIP_MAX_TOTAL_BYTES (8u * 1024u * 1024u)
#endif
#ifndef ARCHIVE_ZIP_MAX_DEPTH
#define ARCHIVE_ZIP_MAX_DEPTH 8
#endif

typedef struct {
    zip_writer_t *writer;
    archive_stats_t *stats;
    uint64_t total_bytes;
    bool failed;
} archive_zip_ctx_t;

/** One more entry fits both the single writer's table and the byte budget. */
static bool archive_zip_can_add(archive_zip_ctx_t *ctx, uint64_t add_bytes)
{
    if (ctx->failed) return false;
    if (ctx->stats->files + ctx->stats->dirs >= ZIP_WRITER_MAX_ENTRIES ||
        ctx->total_bytes + add_bytes > ARCHIVE_ZIP_MAX_TOTAL_BYTES) {
        ctx->failed = true;
        return false;
    }
    return true;
}

static esp_err_t archive_zip_add_dir(archive_zip_ctx_t *ctx, const char *entry)
{
    size_t len = strlen(entry);

    if (!archive_path_safe(entry) || len == 0 || len >= 96 ||
        entry[len - 1] != '/' || !archive_zip_can_add(ctx, 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = zip_writer_add(ctx->writer, entry, NULL, 0);
    if (err != ESP_OK) {
        ctx->failed = true;
        return err;
    }
    ctx->stats->dirs++;
    return ESP_OK;
}

static esp_err_t archive_zip_add_file(archive_zip_ctx_t *ctx, const char *vfs_path,
                                      const char *entry)
{
    struct stat st;
    FILE *in;
    uint8_t *data;
    size_t len;
    esp_err_t err;

    if (!archive_path_safe(entry) || strlen(entry) == 0 || strlen(entry) >= 96) {
        return ESP_ERR_INVALID_ARG;
    }
    if (stat(vfs_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return ESP_ERR_NOT_FOUND;
    }
    if (st.st_size < 0 || (uint64_t)st.st_size > ARCHIVE_ZIP_MAX_ENTRY_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (!archive_zip_can_add(ctx, (uint64_t)st.st_size)) {
        return ESP_ERR_NO_MEM;
    }
    len = (size_t)st.st_size;
    in = fopen(vfs_path, "rb");
    if (in == NULL) return ESP_FAIL;
    data = malloc(len ? len : 1);
    if (data == NULL) {
        fclose(in);
        return ESP_ERR_NO_MEM;
    }
    if (len > 0 && fread(data, 1, len, in) != len) {
        free(data);
        fclose(in);
        return ESP_FAIL;
    }
    fclose(in);

    err = zip_writer_add(ctx->writer, entry, data, len);
    free(data);
    if (err != ESP_OK) {
        ctx->failed = true;
        return err;
    }
    ctx->stats->files++;
    ctx->stats->bytes += len;
    ctx->total_bytes += len;
    return ESP_OK;
}

/** Walk one source directory with a bounded depth; names are kept under the
 *  source's basename, with '/' separators (the archive layout contract). */
static void archive_zip_walk(archive_zip_ctx_t *ctx, const char *vfs,
                             const char *entry, int depth)
{
    DIR *dir;
    struct dirent *de;

    if (depth > ARCHIVE_ZIP_MAX_DEPTH || ctx->failed) return;
    dir = opendir(vfs);
    if (dir == NULL) {
        ctx->stats->skipped++;
        return;
    }
    while ((de = readdir(dir)) != NULL) {
        char child_vfs[P4_CONFIG_SD_PATH_BYTES];
        char child_entry[P4_CONFIG_SD_PATH_BYTES];
        struct stat st;
        size_t entry_len;

        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (ctx->failed) break;
        if (snprintf(child_vfs, sizeof(child_vfs), "%s/%s", vfs, de->d_name) >=
                (int)sizeof(child_vfs) ||
            snprintf(child_entry, sizeof(child_entry), "%s/%s", entry, de->d_name) >=
                (int)sizeof(child_entry)) {
            ctx->stats->skipped++;
            continue;
        }
        entry_len = strlen(child_entry);
        if (!archive_path_safe(child_entry) || entry_len == 0 || entry_len >= 96) {
            ctx->stats->skipped++;
            continue;
        }
        if (stat(child_vfs, &st) != 0) {
            ctx->stats->skipped++;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            char dir_entry[P4_CONFIG_SD_PATH_BYTES + 2];
            if (entry_len + 2 > sizeof(dir_entry)) {
                ctx->stats->skipped++;
                continue;
            }
            snprintf(dir_entry, sizeof(dir_entry), "%s/", child_entry);
            if (archive_zip_add_dir(ctx, dir_entry) != ESP_OK) break;
            archive_zip_walk(ctx, child_vfs, child_entry, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
            esp_err_t err = archive_zip_add_file(ctx, child_vfs, child_entry);
            /* A missing/unreadable member is skipped; a cap or writer error
             * stops the whole create so no partial archive is published. */
            if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) break;
            if (err == ESP_ERR_NOT_FOUND) ctx->stats->skipped++;
        }
    }
    closedir(dir);
}

esp_err_t archive_create_zip(const char *archive_path, const char *const *sources,
                             int source_count, archive_stats_t *stats)
{
    char tmp[P4_CONFIG_SD_PATH_BYTES + 16];
    zip_writer_t *writer = NULL;
    archive_zip_ctx_t ctx;
    esp_err_t err;

    if (!archive_path || !sources || source_count <= 0 || !stats) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    memset(&ctx, 0, sizeof(ctx));

    snprintf(tmp, sizeof(tmp), "%s.tmp", archive_path);
    err = zip_writer_create(tmp, &writer);
    if (err != ESP_OK) return err;

    ctx.writer = writer;
    ctx.stats = stats;

    for (int i = 0; i < source_count && !ctx.failed; i++) {
        const char *end = sources[i];
        const char *base;
        char entry[P4_CONFIG_SD_PATH_BYTES];
        struct stat st;
        size_t base_len;

        if (sources[i] == NULL || sources[i][0] == '\0') {
            stats->skipped++;
            continue;
        }
        end += strlen(end);
        while (end > sources[i] && end[-1] == '/') end--;   /* trailing slashes */
        base = end;
        while (base > sources[i] && base[-1] != '/') base--;
        base_len = (size_t)(end - base);
        if (base_len == 0) {
            stats->skipped++;
            continue;
        }
        snprintf(entry, sizeof(entry), "%.*s", (int)base_len, base);
        if (!archive_path_safe(entry) || strlen(entry) >= 96) {
            stats->skipped++;
            continue;
        }
        if (stat(sources[i], &st) != 0) {
            stats->skipped++;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            char dir_entry[P4_CONFIG_SD_PATH_BYTES + 2];
            snprintf(dir_entry, sizeof(dir_entry), "%s/", entry);
            if (archive_zip_add_dir(&ctx, dir_entry) != ESP_OK) break;
            archive_zip_walk(&ctx, sources[i], entry, 0);
        } else if (S_ISREG(st.st_mode)) {
            if (archive_zip_add_file(&ctx, sources[i], entry) != ESP_OK) break;
        }
    }

    if (ctx.failed) {
        zip_writer_abort(writer);
        return ESP_ERR_NO_MEM;
    }
    err = zip_writer_close(writer);
    if (err != ESP_OK) return err;

    /* Atomic publish: the reader never sees a half-written archive. */
    if (rename(tmp, archive_path) != 0) {
        remove(tmp);
        ESP_LOGW(ARCHIVE_TAG, "ZIP create: rename %s -> %s failed", tmp, archive_path);
        return ESP_FAIL;
    }
    return ESP_OK;
}
/* ARCHIVE_ZIP_CREATE_END */

esp_err_t archive_extract_zip(const char *archive_path, const char *dest_dir,
                              archive_stats_t *stats)
{
    void *handle = NULL;
    zip_stats_t zstats;
    archive_stats_t local;
    esp_err_t err;
    int count;
    int i;

    if (stats == NULL) {
        memset(&local, 0, sizeof(local));
        stats = &local;
    }
    memset(&zstats, 0, sizeof(zstats));

    err = zip_open(archive_path, &handle);
    if (err != ESP_OK) {
        return err;
    }

    /* zip_stats_t reports one combined entry count; archive_stats_t splits
     * files and directories, so classify from the directory entries first
     * (metadata only, nothing is read). */
    count = zip_get_count(handle);
    for (i = 0; i < count; i++) {
        zip_entry_t entry;

        if (zip_get_entry(handle, i, &entry) == ESP_OK) {
            if (entry.is_dir) {
                stats->dirs++;
            } else {
                stats->files++;
            }
        }
    }

    err = zip_extract_all(handle, dest_dir, &zstats);
    zip_close(handle);

    stats->bytes += zstats.bytes;
    stats->skipped += zstats.skipped;
    return err;
}

/** Bridge components/zip's entry shape onto the archive-level one. */
static bool archive_list_zip_bridge(const zip_entry_t *entry, void *ctx)
{
    archive_list_bridge_t *bridge = (archive_list_bridge_t *)ctx;
    archive_entry_t out;

    memset(&out, 0, sizeof(out));
    snprintf(out.path, sizeof(out.path), "%s", entry->path);
    out.size = entry->uncompressed_size;
    out.mtime = 0;
    out.is_dir = entry->is_dir;
    out.crc = entry->crc32;
    out.crc_known = true;
    out.format = ARCHIVE_FORMAT_ZIP;

    bridge->count++;
    /* Returning false stops the walk. */
    return bridge->cb(&out, bridge->ctx);
}

esp_err_t archive_list_zip(const char *archive_path, archive_list_cb_t cb, void *ctx)
{
    void *handle = NULL;
    archive_list_bridge_t bridge;
    esp_err_t err;

    if (cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    bridge.cb = cb;
    bridge.ctx = ctx;
    bridge.count = 0;

    err = zip_open(archive_path, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = zip_list(handle, archive_list_zip_bridge, &bridge);
    zip_close(handle);
    return err;
}

esp_err_t archive_verify_zip(const char *archive_path, archive_stats_t *stats)
{
    void *handle = NULL;
    archive_stats_t local;
    esp_err_t err;
    int count;
    int i;
    bool mismatch = false;

    if (stats == NULL) {
        memset(&local, 0, sizeof(local));
        stats = &local;
    }
    err = zip_open(archive_path, &handle);
    if (err != ESP_OK) {
        return err;
    }

    count = zip_get_count(handle);
    for (i = 0; i < count; i++) {
        zip_entry_t entry;
        char tmp_path[P4_CONFIG_SD_PATH_BYTES];
        FILE *f;
        /* strutil_crc32_update() is the zlib contract: seed 0xFFFFFFFF and
         * invert the result. Seeding 0 made every member mismatch. */
        uint32_t crc = 0xFFFFFFFFu;
        uint8_t *chunk;

        if (zip_get_entry(handle, i, &entry) != ESP_OK) {
            stats->skipped++;
            continue;
        }
        if (!zip_path_safe(entry.path)) {
            stats->skipped++;
            continue;
        }
        if (entry.is_dir) {
            stats->dirs++;
            continue;
        }
        /* The zip reader exposes no raw-member read, so materialize the
         * member once and CRC the bytes actually written. The path must be a
         * resolved VFS path (sd:/ is a storage alias, not a mount). */
        if (storage_temp_path(tmp_path, sizeof(tmp_path), "azv") != ESP_OK) {
            stats->skipped++;
            continue;
        }
        if (zip_extract_entry(handle, &entry, tmp_path) != ESP_OK) {
            stats->skipped++;
            continue;
        }
        f = fopen(tmp_path, "rb");
        if (f == NULL) {
            remove(tmp_path);
            stats->skipped++;
            continue;
        }
        chunk = malloc(P4_CONFIG_ARCHIVE_CHUNK_BYTES);
        if (chunk == NULL) {
            fclose(f);
            remove(tmp_path);
            zip_close(handle);
            return ESP_ERR_NO_MEM;
        }
        for (;;) {
            size_t got = fread(chunk, 1, P4_CONFIG_ARCHIVE_CHUNK_BYTES, f);

            if (got == 0) {
                break;
            }
            crc = strutil_crc32_update(crc, chunk, got);
        }
        free(chunk);
        fclose(f);
        remove(tmp_path);

        if (~crc != entry.crc32) {
            stats->skipped++;
            mismatch = true;
        } else {
            stats->files++;
            stats->bytes += entry.uncompressed_size;
        }
    }
    zip_close(handle);
    return mismatch ? ESP_FAIL : ESP_OK;
}
