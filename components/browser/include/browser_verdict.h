/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_verdict.h
 * @brief Pure, allocation-free formatter for ONE `browser <url>` open.
 *
 * This header lives with the browser engine (components/browser) so the engine
 * and the command front door share the exact same 12-line contract; the old
 * command path forwards here. It has no HTTP, DOM, shell, batch or FreeRTOS
 * dependency: the firmware verb and a host gate feed it the same plain C struct
 * through the same sink and get byte-identical lines back.
 *
 * The 12 lines are a transport verdict, not a renderer log: they exist so a
 * host gate can prove an arbitrary http(s) URL was fetched, decoded and laid
 * out, and can prove an explicit failure instead of a blank success.
 */
#ifndef P4MINISHELL_BROWSER_VERDICT_H
#define P4MINISHELL_BROWSER_VERDICT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "html.h"   /* html_utf8_encode(): the ONE UTF-8 encoder (html_read.c) */

/* Cap bits, in the exact order the `caps=` line prints them. */
#define BROWSER_CAP_BODY         (1u << 0)
#define BROWSER_CAP_ROW          (1u << 1)
#define BROWSER_CAP_TABLE        (1u << 2)
#define BROWSER_CAP_NODE         (1u << 3)
#define BROWSER_CAP_ATTR         (1u << 4)
#define BROWSER_CAP_CSS_RULE     (1u << 5)
#define BROWSER_CAP_JS_BUDGET    (1u << 6)
#define BROWSER_CAP_IMAGE_COUNT  (1u << 7)

/** Stable failure reason for a malformed XML / XHTML document. Kept as a named
 *  token so a batch script and a host gate can match it exactly; the 12-line
 *  verdict contract is unchanged. */
#define BROWSER_REASON_XML_NOT_WELL_FORMED "xml_not_well_formed"

/** Sink for one complete line (no trailing newline). Both the firmware verb
 *  and a host gate supply one; the formatter never calls printf itself. */
typedef void (*browser_verdict_sink_t)(void *ctx, const char *line);

/** Plain-C outcome of one open. Every string is borrowed from the caller. */
typedef struct {
    const char *request_url;   /**< Original URL (also what history stores). */
    const char *effective_url; /**< Post-redirect URL used as the page base. */
    int status;                /**< HTTP status (0 for an SD file / no fetch). */
    const char *mime;          /**< Accepted MIME, or "-" when undecided. */
    const char *charset;       /**< Normalised charset, or "-" when undecided. */
    size_t bytes;              /**< Body bytes actually received. */
    size_t cap;                /**< Body cap for this open. */
    int redirects;             /**< Location headers observed on the wire. */
    int renderable;            /**< Cells written by the ONE renderer. */
    uint8_t caps;              /**< BROWSER_CAP_* bits hit during this open. */
    int images;                /**< Total image outcomes reported. */
    int images_ok;
    int images_resized;
    int images_missing;
    int images_fallback;
    uint32_t ms;               /**< Wall time of the whole open. */
    bool ok;                   /**< True only when a non-blank page rendered. */
    const char *reason;        /**< Non-NULL when !ok: short failure reason. */
} browser_open_report_t;

/** Bounded MIME/charset decision. No heap, no shell, no codepage guessing. */
typedef struct {
    char mime[32];      /**< "text/html" or "application/xhtml+xml" on accept. */
    char charset[32];   /**< "utf-8" / "iso-8859-1" / "windows-1252". */
    char reason[96];    /**< Specific reason on reject ("" on accept). */
    bool ok;
} browser_media_t;

/** Copy a bounded, NUL-terminated token from @p p, trimming OWS and quotes. */
static inline size_t browser_token_copy(const char *p, const char *end,
                                        char *out, size_t cap)
{
    size_t n = 0;

    if (p == NULL || cap == 0) return 0;
    if (end == NULL) end = p + strlen(p);
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    if (p < end && *p == '"') {
        p++;
        while (p < end && *p != '"') {
            if (n + 1 < cap) out[n++] = *p;
            p++;
        }
    } else {
        while (p < end && *p != ' ' && *p != '\t' && *p != ';') {
            if (n + 1 < cap) out[n++] = *p;
            p++;
        }
    }
    out[n] = '\0';
    return n;
}

/** Case-insensitive compare of a bounded token against a literal. */
static inline bool browser_token_is(const char *a, const char *literal)
{
    size_t i;

    if (a == NULL || literal == NULL) return false;
    for (i = 0; a[i] != '\0' && literal[i] != '\0'; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)literal[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return a[i] == '\0' && literal[i] == '\0';
}

/** Lowercase in place (bounded, NUL-terminated). */
static inline void browser_lower(char *s)
{
    for (size_t i = 0; s != NULL && s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') s[i] = (char)(c - 'A' + 'a');
    }
}

/** Decide one Content-Type. Only HTML flavours and three legacy charsets are
 *  accepted; everything else is an explicit reject, never a blank success. */
static inline browser_media_t browser_media_decide(const char *content_type)
{
    browser_media_t out;
    const char *semi;
    char mime[32];
    char param[96];

    memset(&out, 0, sizeof(out));
    out.mime[0] = '-';
    out.charset[0] = '-';
    if (content_type == NULL || content_type[0] == '\0') {
        snprintf(out.reason, sizeof(out.reason), "missing content type");
        return out;
    }
    semi = strchr(content_type, ';');
    (void)browser_token_copy(content_type, semi, mime, sizeof(mime));
    browser_lower(mime);
    if (!browser_token_is(mime, "text/html") &&
        !browser_token_is(mime, "application/xhtml+xml") &&
        !browser_token_is(mime, "application/xml") &&
        !browser_token_is(mime, "text/xml")) {
        snprintf(out.reason, sizeof(out.reason), "unsupported media type %s", mime);
        return out;
    }
    snprintf(out.mime, sizeof(out.mime), "%s", mime);

    /* No charset parameter: HTML's default is UTF-8 (modern pages). */
    snprintf(out.charset, sizeof(out.charset), "utf-8");
    if (semi != NULL) {
        const char *p = semi + 1;

        while (*p != '\0') {
            const char *eq = strchr(p, '=');
            const char *end = strchr(p, ';');

            if (end == NULL) end = p + strlen(p);
            if (eq == NULL || eq >= end) {
                p = end != NULL && *end == ';' ? end + 1 : end;
                continue;
            }
            (void)browser_token_copy(p, eq, param, sizeof(param));
            browser_lower(param);
            if (browser_token_is(param, "charset")) {
                char value[48];

                (void)browser_token_copy(eq + 1, end, value, sizeof(value));
                browser_lower(value);
                if (browser_token_is(value, "utf-8") ||
                    browser_token_is(value, "utf8")) {
                    snprintf(out.charset, sizeof(out.charset), "utf-8");
                } else if (browser_token_is(value, "iso-8859-1") ||
                           browser_token_is(value, "iso8859-1") ||
                           browser_token_is(value, "latin1")) {
                    snprintf(out.charset, sizeof(out.charset), "iso-8859-1");
                } else if (browser_token_is(value, "windows-1252") ||
                           browser_token_is(value, "cp1252")) {
                    snprintf(out.charset, sizeof(out.charset), "windows-1252");
                } else {
                    snprintf(out.reason, sizeof(out.reason),
                             "unsupported charset %s", value);
                    out.ok = false;
                    return out;
                }
                break;
            }
            p = *end == ';' ? end + 1 : end;
        }
    }
    out.ok = true;
    return out;
}

/* The one C1 / Windows-1252 remap table lives in html_read.c and is exported
 * as html_c1_remap_cp(); this formatter deliberately has no second copy. */

/** Convert a bounded body to UTF-8. UTF-8 passes through unchanged; ISO-8859-1
 *  and Windows-1252 are decoded byte-by-byte through html_utf8_encode(). Like
 *  the html_read writer, out == NULL is measure-only and a return >= cap means
 *  the destination was too small (the caller must fail, never truncate). */
static inline size_t browser_charset_to_utf8(const char *charset,
                                             const uint8_t *src, size_t len,
                                             char *out, size_t cap)
{
    size_t used = 0;

    if (src == NULL || len == 0) return 0;
    if (browser_token_is(charset, "utf-8")) {
        if (out != NULL && len + 1 <= cap) {
            memcpy(out, src, len);
            out[len] = '\0';
        }
        return len + 1;
    }
    if (!browser_token_is(charset, "iso-8859-1") &&
        !browser_token_is(charset, "windows-1252")) {
        return 0;   /* unsupported: the media decision should have caught it */
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char b = src[i];
        unsigned long cp = b;

        if (b >= 0x80 && b <= 0x9F) {
            cp = html_c1_remap_cp(b);       /* the ONE C1 table (html_read.c) */
        }
        if (cp == 0xA0) cp = ' ';           /* one collapsible cell */
        if (cp < 0x20 || cp == 0x7F) cp = 0xFFFD;
        {
            char enc[5];
            size_t n = html_utf8_encode(cp, enc);

            used += n;
            if (out != NULL && used + 1 <= cap) {
                memcpy(out + used - n, enc, n);
                out[used] = '\0';
            }
        }
    }
    return used + 1;
}

/** Print the caps bitmask in the exact documented comma order. */
static inline size_t browser_format_caps(uint8_t caps, char *out, size_t cap)
{
    static const char *const names[8] = {
        "body_cap", "row_cap", "table_cap", "node_cap",
        "attr_cap", "css_rule_cap", "js_budget", "image_count_cap"
    };
    size_t used = 0;

    if (cap == 0) return 0;
    out[0] = '\0';
    for (int i = 0; i < 8; i++) {
        if ((caps & (uint8_t)(1u << i)) == 0) continue;
        used += (size_t)snprintf(out + used, cap - used, "%s%s",
                                 used > 0 ? "," : "", names[i]);
        if (used >= cap) return used;
    }
    if (used == 0) {
        (void)snprintf(out, cap, "none");
        return 4;
    }
    return used;
}

/** Emit the 12 verdict lines through @p sink, one call per line, no newline. */
static inline void browser_verdict_emit(const browser_open_report_t *report,
                                        browser_verdict_sink_t sink, void *ctx)
{
    char line[768];
    char caps[128];

    if (report == NULL || sink == NULL) return;
    (void)browser_format_caps(report->caps, caps, sizeof(caps));

    (void)snprintf(line, sizeof(line), "browser.open.request=%s",
                   report->request_url != NULL ? report->request_url : "-");
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.effective=%s",
                   report->effective_url != NULL ? report->effective_url : "-");
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.status=%d", report->status);
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.mime=%s",
                   report->mime != NULL ? report->mime : "-");
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.charset=%s",
                   report->charset != NULL ? report->charset : "-");
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.bytes=%u/%u",
                   (unsigned)report->bytes, (unsigned)report->cap);
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.redirects=%d",
                   report->redirects);
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.renderable=%d",
                   report->renderable);
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.caps=%s", caps);
    sink(ctx, line);
    (void)snprintf(line, sizeof(line),
                   "browser.open.images=%d:ok=%d,resized=%d,missing=%d,fallback=%d",
                   report->images, report->images_ok, report->images_resized,
                   report->images_missing, report->images_fallback);
    sink(ctx, line);
    (void)snprintf(line, sizeof(line), "browser.open.ms=%u",
                   (unsigned)report->ms);
    sink(ctx, line);
    if (report->ok) {
        (void)snprintf(line, sizeof(line), "browser.open.verdict=ok");
    } else {
        (void)snprintf(line, sizeof(line), "browser.open.verdict=fail:%s",
                       report->reason != NULL ? report->reason : "unknown");
    }
    sink(ctx, line);
}

#endif /* P4MINISHELL_BROWSER_VERDICT_H */
