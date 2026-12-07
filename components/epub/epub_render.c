/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file epub_render.c
 * @brief EPUB chapter rendering using HTML renderer.
 */

#include "epub.h"
#include "epub_internal.h"
#include "html.h"
#include "zip.h"
#include "storage.h"
#include "vga_adapter.h"
#include "p4minishell_config.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ------------------------------------------------------------------------- */
/* Chapter rendering                                                         */
/* ------------------------------------------------------------------------- */

esp_err_t epub_render_chapter(const epub_handle_t *handle,
                              char *out_buf,
                              size_t buf_size,
                              size_t *out_len)
{
    if (!handle || handle->current_spine_index < 0) return ESP_ERR_INVALID_STATE;

    const epub_chapter_t *ch = &handle->spine[handle->current_spine_index];
    if (!ch || !ch->href[0]) return ESP_ERR_INVALID_STATE;

    /* Build full path to chapter HTML */
    char chapter_path[EPUB_PATH_MAX];
    if (!epub_resolve_href(handle->opf_dir, ch->href, chapter_path, sizeof(chapter_path))) {
        return ESP_FAIL;
    }

    /* Extract chapter HTML to temp file */
    zip_entry_t entry;
    if (zip_find_entry(((epub_t *)handle)->zip_handle, chapter_path, &entry) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    char tmp_path[256];
    snprintf(tmp_path, sizeof(tmp_path), "%s/chapter.html", ((epub_t *)handle)->temp_dir);
    if (zip_extract_entry(((epub_t *)handle)->zip_handle, &entry, tmp_path) != ESP_OK) {
        return ESP_FAIL;
    }

    /* Read HTML file */
    FILE *f = fopen(tmp_path, "r");
    if (!f) return ESP_FAIL;

    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > P4_CONFIG_HTML_RENDER_MAX_BYTES) { fclose(f); return ESP_FAIL; }

    char *html = malloc(len + 1);
    if (!html) { fclose(f); return ESP_ERR_NO_MEM; }
    size_t read = fread(html, 1, len, f);
    fclose(f);
    html[read] = '\0';

    /* Render HTML to ANSI */
    size_t len_out = html_render_ansi(html, out_buf, buf_size);
    free(html);

    if (out_len) *out_len = len_out;
    return (len_out < buf_size || out_buf == NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

/* Resource extraction */
esp_err_t epub_extract_resource(const epub_handle_t *handle,
                                const char *href,
                                const char *dest_path)
{
    if (!handle || !href || !dest_path) return ESP_ERR_INVALID_ARG;

    char resource_path[EPUB_PATH_MAX];
    if (!epub_resolve_href(handle->opf_dir, href, resource_path, sizeof(resource_path))) {
        return ESP_ERR_NOT_FOUND;
    }

    void *zip = ((epub_t *)handle)->zip_handle;
    zip_entry_t entry;
    if (zip_find_entry(((epub_t *)handle)->zip_handle, resource_path, &entry) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    return zip_extract_entry(zip, &entry, dest_path);
}

/* ------------------------------------------------------------------------- */
/* Opt-in chapter-art panel                                                  */
/* ------------------------------------------------------------------------- */

esp_err_t epub_render_chapter_art(const epub_handle_t *handle,
                                  const char *href, gfx_surface_t *out)
{
    char tmp_path[EPUB_PATH_MAX] = {0};
    FILE *f;
    long len;
    uint8_t *bytes;
    size_t got;
    bool ok;

    if (handle == NULL || href == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    out->px = NULL;
    out->w = 0;
    out->h = 0;

    /* Reuse the one resource extractor; no second ZIP reader. */
    if (epub_extract_resource(handle, href, tmp_path) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    f = fopen(tmp_path, "rb");
    if (f == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 4 ||
        (uint64_t)len > P4_CONFIG_VGA_PREVIEW_MAX_BYTES ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return ESP_FAIL;
    }
    bytes = malloc((size_t)len);
    if (bytes == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }
    got = fread(bytes, 1, (size_t)len, f);
    fclose(f);
    if (got != (size_t)len) {
        free(bytes);
        return ESP_FAIL;
    }
    ok = vga_adapter_decode(bytes, got, P4_CONFIG_VGA_W, P4_CONFIG_VGA_H, out);
    free(bytes);
    return ok ? ESP_OK : ESP_FAIL;
}

bool epub_resolve_href(const char *opf_dir, const char *href,
                       char *out_path, size_t out_size)
{
    if (!opf_dir || !href || !out_path) return false;

    if (href[0] == '/') {
        return false;
    }

    char base[EPUB_PATH_MAX];
    if (opf_dir && opf_dir[0]) {
        snprintf(base, sizeof(base), "%s/", opf_dir);
    } else {
        base[0] = '\0';
    }

    /* Resolve the WHOLE path (base + href) at once. Normalising href alone and
     * prepending the base afterwards leaves a leading ".." with nothing to pop,
     * so "OEBPS/Text/../images/cover.jpg" kept the ".." instead of collapsing
     * it to "OEBPS/images/cover.jpg". */
    char resolved[EPUB_PATH_MAX];
    const char *p = base;
    size_t used = 0;
    int written;

    while (*p != '\0') {
        if (used + 1 >= sizeof(resolved)) {
            return false;
        }
        resolved[used++] = *p++;
    }
    p = href;
    while (*p != '\0') {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) {
            /* Pop the last component, keeping the separator that follows it:
             * "OEBPS/Text/" + "../" -> "OEBPS/". */
            while (used > 0 && resolved[used - 1] == '/') {
                used--;
            }
            while (used > 0 && resolved[used - 1] != '/') {
                used--;
            }
            p += (p[2] == '/') ? 3 : 2;
        } else if (p[0] == '.' && (p[1] == '/' || p[1] == '\0')) {
            p += (p[1] == '/') ? 2 : 1;
        } else {
            if (used + 1 >= sizeof(resolved)) {
                return false;   /* path longer than the archive path cap */
            }
            resolved[used++] = *p++;
        }
    }
    resolved[used] = '\0';
    written = snprintf(out_path, out_size, "%s", resolved);
    return written >= 0 && (size_t)written < out_size;
}