/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file native_commands.c
 * @module command
 * @layer command
 * @domain shell
 * @provides native diagnostics verb, the single .bat launch app, and all boot seams
 * @status experimental
 * @brief Front doors and boot wiring for the one signed native payload loader.
 *
 * This file is the ONLY place that binds firmware facilities to
 * `components/nativeexec`. It installs:
 *   - SHA-256/ECDSA hooks into `nativepay` implemented with the same mbedTLS
 *     primitives as the manifest trust core;
 *   - the single `p4sign` public key loaded through `pkg_sign_pubkey_load()`
 *     (there is no second key store and no embedded key);
 *   - an executable-memory map hook pair (begin + bounded chunk copy, a
 *     capability request, not an MMU claim);
 *   - one versioned (v2) API table: the frozen six pointers plus appended
 *     gfx/input/audio/time/fs/mem wrappers over the existing owners.
 *
 * Two thin front doors share ONE core (`native_run_app` -> `native_exec_launch`):
 *   - the diagnostics verb `native info|verify <APP>|status`;
 *   - the `.bat`-facing app `natrun <APP> [args]` registered via `app_register`.
 * No verb launches an unsigned, malformed, unverified or unsupported payload.
 */

#include "p4minishell_config.h"
#include "shell.h"
#include "batch.h"
#include "command.h"
#include "storage.h"
#include "ansi_palette.h"
#include "p4heap.h"

#include "native_payload.h"
#include "nativeexec.h"
#include "applib.h"
#include "applib_gamepad.h"
#include "audio_engine.h"

/* Owner symbols come from command.h -> gfx.h with their REAL types. Each
 * wrapper below calls the ONE owner function; no second implementation.
 * gfx_present is declared in command.h; the rest in gfx.h. */

#include "esp_heap_caps.h"
#include "hal/cache_ll.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#if !defined(MBEDTLS_ECDSA_C) || !defined(MBEDTLS_ECP_C) || !defined(MBEDTLS_SHA256_C)
#error "native payload verification needs MBEDTLS_ECDSA_C + MBEDTLS_ECP_C + MBEDTLS_SHA256_C"
#endif

#define NATIVE_STATE_FILE "NATIVE.STATE.INI"
#define NATIVE_LAUNCH_APP "natrun"
#define NATIVE_LAUNCH_DESC "natrun <APP> [args] - launch one signed NATIVE/<APP>.P4X payload (one loader)"

/* ========================================================================
 * Crypto seams: the same P-256 / SHA-256 primitives as the pkg trust core.
 * ======================================================================== */

static int native_sha256_spans(const native_pay_span_t *spans, size_t span_count,
                               uint8_t digest_out[NATIVE_PAY_SHA256_BYTES])
{
    mbedtls_sha256_context ctx;
    size_t i;
    int rc = 1;

    if (spans == NULL || digest_out == NULL || span_count == 0u ||
        span_count > NATIVE_PAY_SPANS_MAX) {
        return 1;
    }
    mbedtls_sha256_init(&ctx);
    do {
        if (mbedtls_sha256_starts(&ctx, 0) != 0) {
            break;
        }
        for (i = 0; i < span_count; i++) {
            if (spans[i].data == NULL || spans[i].len == 0u) {
                continue;
            }
            if (mbedtls_sha256_update(&ctx, spans[i].data, spans[i].len) != 0) {
                break;
            }
        }
        if (i != span_count) {
            break;
        }
        if (mbedtls_sha256_finish(&ctx, digest_out) != 0) {
            break;
        }
        rc = 0;
    } while (0);
    mbedtls_sha256_free(&ctx);
    return rc;
}

/** Verify a pre-computed digest with raw r||s and raw X||Y. Mirrors
 *  pkg_sign_verify() but takes the digest the envelope already hashed, so the
 *  signed byte stream stays exactly the ABI.md §4.1 canonical bytes. */
static int native_ecdsa_verify_p256(const uint8_t digest[NATIVE_PAY_SHA256_BYTES],
                                    const uint8_t signature[NATIVE_PAY_SIG_BYTES],
                                    const uint8_t pubkey[NATIVE_PAY_PUBKEY_BYTES])
{
    mbedtls_ecp_group grp;
    mbedtls_ecp_point q;
    mbedtls_mpi r;
    mbedtls_mpi s;
    uint8_t point[1 + NATIVE_PAY_PUBKEY_BYTES];
    int rc = 1;

    if (digest == NULL || signature == NULL || pubkey == NULL) {
        return 1;
    }
    mbedtls_ecp_group_init(&grp);
    mbedtls_ecp_point_init(&q);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    do {
        if (mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1) != 0) {
            break;
        }
        point[0] = 0x04;
        memcpy(point + 1, pubkey, NATIVE_PAY_PUBKEY_BYTES);
        if (mbedtls_ecp_point_read_binary(&grp, &q, point, sizeof(point)) != 0 ||
            mbedtls_ecp_check_pubkey(&grp, &q) != 0) {
            break;
        }
        if (mbedtls_mpi_read_binary(&r, signature, 32) != 0 ||
            mbedtls_mpi_read_binary(&s, signature + 32, 32) != 0) {
            break;
        }
        if (mbedtls_ecdsa_verify(&grp, digest, NATIVE_PAY_SHA256_BYTES,
                                 &q, &r, &s) != 0) {
            break;
        }
        rc = 0;
    } while (0);
    memset(point, 0, sizeof(point));
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&q);
    mbedtls_ecp_group_free(&grp);
    return rc;
}

/* ========================================================================
 * Executable-memory + API seams.
 * ======================================================================== */

/** A capability request for executable heap, not an MMU mapping. No per-app
 *  address space, relocation or isolation is claimed; failure is explicit.
 *  The begin hook reserves ONE bounded region; the chunk hook copies at most
 *  P4_CONFIG_NATIVE_MAP_CHUNK_BYTES bytes per call. */
static void *native_map_payload(size_t total_size)
{
    void *code = NULL;

    if (total_size == 0u) {
        return NULL;
    }
#if defined(MALLOC_CAP_EXEC)
    code = heap_caps_malloc(total_size, (uint32_t)MALLOC_CAP_EXEC |
                            (uint32_t)MALLOC_CAP_8BIT);
    if (code == NULL) {
        code = heap_caps_malloc(total_size, (uint32_t)MALLOC_CAP_EXEC);
    }
#endif
    return code;
}

/** ESP32-P4 coherency (board-proven): instruction fetch reads the mapped SRAM
 *  through the I side, which is NOT coherent with the L1/L2 D-cache lines that
 *  memcpy() just dirtied. Each chunk writes back its own range on both harts
 *  and both cache levels, then invalidates both L1 I-caches, before the single
 *  indirect call. Without the write-back the CPU fetches stale bytes and traps
 *  "Illegal instruction" with MEPC inside the mapped region. */
static bool native_map_chunk_payload(void *code, size_t offset,
                                     const uint8_t *src, size_t n)
{
    uintptr_t dst;

    if (code == NULL || src == NULL || n == 0u ||
        n > (size_t)P4_CONFIG_NATIVE_MAP_CHUNK_BYTES) {
        return false;
    }
    dst = (uintptr_t)code + (uintptr_t)offset;
    memcpy((void *)dst, src, n);
    cache_ll_l1_writeback_dcache_addr(CACHE_LL_ID_ALL, (uint32_t)dst, (uint32_t)n);
    cache_ll_l2_writeback_cache_addr(CACHE_LL_ID_ALL, (uint32_t)dst, (uint32_t)n);
    cache_ll_l1_invalidate_icache_all(CACHE_LL_ID_ALL);
    __builtin___clear_cache((char *)dst, (char *)dst + n);
    return true;
}

static void native_unmap_payload(void *code, size_t size)
{
    (void)size;
    if (code != NULL) {
        heap_caps_free(code);
    }
}

static int native_api_print(const char *text)
{
    if (text == NULL) {
        return -1;
    }
    return app_printf("%s", text);
}

static const char *native_api_env_get(const char *key)
{
    return (key != NULL) ? app_env_get(key) : NULL;
}

static int native_api_env_set(const char *key, const char *value)
{
    if (key == NULL || value == NULL) {
        return 1;
    }
    return app_env_set(key, value) ? 0 : 1;
}

static int native_api_state_get(const char *key, char *out, size_t size)
{
    if (key == NULL || out == NULL || size == 0u) {
        return 1;
    }
    return app_ini_get(NATIVE_STATE_FILE, key, out, size) ? 0 : 1;
}

static int native_api_state_set(const char *key, const char *value)
{
    if (key == NULL || value == NULL) {
        return 1;
    }
    return app_ini_set(NATIVE_STATE_FILE, key, value) ? 0 : 1;
}

static uint32_t native_api_time_ms(void)
{
    return (uint32_t)app_now_ms();
}

/* ---- v2 appended capabilities: one thin wrapper per owner ---- */
static uint8_t *native_api_gfx_vram_mut(native_exec_gfx_surface_t *s)
{
    return gfx_vga_vram_mut((gfx_surface_t *)s);
}

static void native_api_gfx_dirty(native_exec_gfx_surface_t *s, int x, int y,
                                 int w, int h)
{
    gfx_vga_dirty((gfx_surface_t *)s, x, y, w, h);
}

static void native_api_gfx_column(native_exec_gfx_surface_t *s, int x, int y,
                                  int h, const uint8_t *colormap,
                                  const uint8_t *src, int src_step)
{
    gfx_vga_column((gfx_surface_t *)s, x, y, h, colormap, src, src_step);
}

static void native_api_gfx_palette_set(native_exec_gfx_surface_t *s,
                                       unsigned idx, uint32_t rgb)
{
    gfx_vga_palette_set((gfx_surface_t *)s, idx, rgb);
}

static bool native_api_gfx_present(bool force_full)
{
    return gfx_present(force_full);
}

static void native_api_frame_stats_sample(native_exec_frame_stats_t *stats,
                                          uint64_t now_us)
{
    gfx_frame_stats_sample((gfx_frame_stats_t *)stats, now_us);
}

static bool native_api_key_poll(char *key_out)
{
    return app_wait_key(0u, key_out);
}

static bool native_api_event_poll(native_exec_event_t *out)
{
    app_gamepad_t gp;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (app_gamepad_state(0u, &gp) != ESP_OK) {
        return false;
    }
    out->buttons = gp.buttons;
    out->x = gp.axis[0];
    out->y = gp.axis[1];
    out->connected = gp.connected;
    return true;
}

static int native_api_pcm_stream(native_exec_audio_mix_t *mix,
                                 const int16_t *pcm, size_t frames,
                                 unsigned rate_hz)
{
    return (int)audio_mix_stream_pcm((audio_mix_t *)mix, pcm, frames, rate_hz);
}

static uint64_t native_api_now_us(void)
{
    return app_now_us();
}

static void native_api_delay_ms(uint32_t ms)
{
    app_delay_ms(ms);
}

static int native_api_chunk_open(const char *path,
                                 native_exec_storage_chunk_t *out)
{
    return (int)storage_chunk_open(path, (storage_chunk_t *)out);
}

static int native_api_chunk_read_at(native_exec_storage_chunk_t *c, uint32_t off,
                                    void *dst, size_t n)
{
    return (int)storage_chunk_read_at((storage_chunk_t *)c, off, dst, n);
}

static int native_api_chunk_write_at(native_exec_storage_chunk_t *c, uint32_t off,
                                     const void *src, size_t n)
{
    return (int)storage_chunk_write_at((storage_chunk_t *)c, off, src, n);
}

static void native_api_chunk_close(native_exec_storage_chunk_t *c)
{
    storage_chunk_close((storage_chunk_t *)c);
}

static int native_api_save_put(unsigned slot, const void *data, size_t n,
                               uint32_t version)
{
    return (int)app_save_slot_put(slot, data, n, version);
}

static int native_api_save_get(unsigned slot, void *dst, size_t cap,
                               size_t *out_n, uint32_t *version)
{
    return (int)app_save_slot_get(slot, dst, cap, out_n, version);
}

static void *native_api_alloc_psram(size_t size)
{
    return p4heap_alloc_psram(size);
}

static void native_api_free(void *ptr)
{
    p4heap_free(ptr);
}

static void native_api_log(const char *text)
{
    if (text != NULL) {
        shell_transcript_appendf_ansi("%s", text);
    }
}

/* Exactly 26 fields in the frozen order. A v1 provider with six pointers is
 * still accepted by the loader; this is the firmware's v2 table. */
static const native_exec_api_t s_native_api = {
    NATIVE_EXEC_API_VERSION,
    /* v1 prefix (frozen) */
    native_api_print,
    native_api_env_get,
    native_api_env_set,
    native_api_state_get,
    native_api_state_set,
    native_api_time_ms,
    /* v2 appended capabilities */
    native_api_gfx_vram_mut,
    native_api_gfx_dirty,
    native_api_gfx_column,
    native_api_gfx_palette_set,
    native_api_gfx_present,
    native_api_frame_stats_sample,
    native_api_key_poll,
    native_api_event_poll,
    native_api_pcm_stream,
    native_api_now_us,
    native_api_delay_ms,
    native_api_chunk_open,
    native_api_chunk_read_at,
    native_api_chunk_write_at,
    native_api_chunk_close,
    native_api_save_put,
    native_api_save_get,
    native_api_alloc_psram,
    native_api_free,
    native_api_log
};

/** Re-read the ONE `p4sign` trust key immediately before any native front
 *  door is used. Boot installs it once, but `pkg key install|clear` can change
 *  the NVS value while the shell is running; without this sync a freshly
 *  installed key was reported as "not ready" until the next reboot (and a
 *  cleared key stayed trusted for the rest of the session). Both outcomes are
 *  wrong, and the second is a security defect, so every entry point refreshes
 *  trust from the single store instead of caching it forever. */
static void native_trust_sync(void)
{
    uint8_t pub[NATIVE_PAY_PUBKEY_BYTES];

    if (pkg_sign_pubkey_load(pub) == 0) {
        native_pay_set_trusted_key(pub);
    } else {
        native_pay_set_trusted_key(NULL);
    }
    memset(pub, 0, sizeof(pub));
}

int native_commands_init(void)
{
    static const native_pay_crypto_ops_t ops = {
        native_sha256_spans,
        native_ecdsa_verify_p256
    };

    /* Hooks are installed even when no key exists: the verifier then remains
     * explicitly "not ready", never an implicit pass. */
    native_pay_set_crypto_ops(&ops);
    native_trust_sync();

    native_exec_set_map_ops(native_map_payload, native_map_chunk_payload,
                            native_unmap_payload);
    native_exec_set_api(&s_native_api);
    return native_pay_verifier_ready() ? 0 : 1;
}

/* ========================================================================
 * One file reader + one run core shared by both front doors.
 * ======================================================================== */

static bool native_app_name_valid(const char *name)
{
    const unsigned char *p = (const unsigned char *)name;

    if (name == NULL || name[0] == '\0') {
        return false;
    }
    for (; *p != '\0'; p++) {
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
              (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' ||
              *p == '.')) {
            return false;
        }
    }
    if (name[0] == '.' && name[1] == '\0') {
        return false;
    }
    return true;
}

/** Read one reserved envelope into a heap buffer. Returns 0 on success,
 *  1 on a bad name/path/SD error, 2 on a short or unreadable file. */
static int native_read_envelope(const char *app, uint8_t **buf_out, size_t *len_out)
{
    char rel[P4_CONFIG_SD_PATH_BYTES];
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    size_t cap = (size_t)P4_CONFIG_NATPAY_HEADER_BYTES +
                 (size_t)P4_CONFIG_NATPAY_MAX_PAYLOAD_BYTES;
    uint8_t *buf;
    FILE *file;
    size_t got;

    if (buf_out == NULL || len_out == NULL) {
        return 1;
    }
    *buf_out = NULL;
    *len_out = 0u;
    if (!native_app_name_valid(app)) {
        return 1;
    }
    snprintf(rel, sizeof(rel), "NATIVE/%s.P4X", app);
    if (shell_fs_resolve_path(rel, resolved, sizeof(resolved)) != ESP_OK ||
        shell_sd_begin(&session) != ESP_OK) {
        return 1;
    }
    file = fopen(resolved, "rb");
    if (file == NULL) {
        shell_sd_end(&session, "native");
        return 1;
    }
    buf = (uint8_t *)p4heap_alloc_psram(cap);
    if (buf == NULL) {
        fclose(file);
        shell_sd_end(&session, "native");
        return 2;
    }
    got = fread(buf, 1u, cap, file);
    fclose(file);
    shell_sd_end(&session, "native");
    if (got < (size_t)P4_CONFIG_NATPAY_HEADER_BYTES) {
        p4heap_free(buf);
        return 2;
    }
    *buf_out = buf;
    *len_out = got;
    return 0;
}

/** The single run core. `verify_only` stops after inspection; otherwise the
 *  one loader path maps and calls the signed entry. */
static int native_run_app(const char *app, bool verify_only,
                          int argc, char **argv)
{
    uint8_t *buf = NULL;
    size_t len = 0u;
    native_exec_plan_t plan;
    int rc;
    int entry_rc;

    native_trust_sync(); /* honour pkg key install/clear without a reboot */
    rc = native_read_envelope(app, &buf, &len);

    if (rc != 0) {
        shell_transcript_appendf_ansi(
            SH_ERR "native: %s: %s\n" SH_RST, app,
            (rc == 1) ? "payload missing or unreadable" : "out of memory");
        return 1;
    }

    if (verify_only) {
        /* Diagnostics only: inspect once and never map or call anything. */
        entry_rc = native_exec_inspect(buf, len, &plan);
        if (entry_rc != NATIVE_EXEC_OK) {
            shell_transcript_appendf_ansi(
                SH_ERR "native: %s: %s (verdict: %s)\n" SH_RST, app,
                native_exec_status_name(entry_rc),
                native_pay_status_name((native_pay_status_t)plan.verify_status));
            p4heap_free(buf);
            return 1;
        }
        shell_transcript_appendf_ansi(
            SH_OK "native: %s: verified; api=0x%02lX; entry=%lu (not executed)\n" SH_RST,
            app, (unsigned long)plan.required_api_set,
            (unsigned long)plan.entry_ordinal);
        p4heap_free(buf);
        return 0;
    }

    /* Launch: the one loader verifies exactly once, then maps and calls. */
    entry_rc = native_exec_launch(buf, len, argc, argv);
    if (entry_rc < 0) {
        shell_transcript_appendf_ansi(
            SH_ERR "native: %s: %s\n" SH_RST, app,
            native_exec_status_name(entry_rc));
    }
    p4heap_free(buf);
    return (entry_rc < 0) ? 1 : entry_rc;
}

/* ========================================================================
 * Front door 1: the diagnostics verb (parent wires it into command.c/help).
 * ======================================================================== */

static const char *native_yes_no(bool value)
{
    return value ? "yes" : "no";
}

static void native_print_info(void)
{
    native_trust_sync(); /* the info surface must agree with the live NVS key */
    shell_transcript_appendf_ansi(
        SH_HEAD "native: signed payload loader\n" SH_RST);
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "abi", P4_CONFIG_NATIVE_ABI);
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "envelope",
        "P4NATPAY v1 / " NATIVE_PAY_ARCH " / " NATIVE_EXEC_EXPORT_MAGIC " v1");
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "crypto hooks", native_yes_no(native_pay_crypto_installed()));
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "trusted key", native_yes_no(native_pay_key_installed()));
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "verifier ready", native_yes_no(native_pay_verifier_ready()));
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "api provider", native_yes_no(native_exec_api_ready()));
    shell_transcript_appendf_ansi(
        SH_KV_FMT, "map hook", native_yes_no(native_exec_map_ready()));
    shell_transcript_appendf_ansi(
        "  api version: %u (%u pointers)\n",
        (unsigned int)NATIVE_EXEC_API_VERSION,
        (unsigned int)NATIVE_EXEC_API_V2_POINTERS);
    shell_transcript_appendf_ansi(
        "  supported api: 0x%04lX (console, env, state, input, time, gfx, audio, fs, mem, time_us)\n",
        (unsigned long)P4_CONFIG_NATIVE_API_SUPPORTED_MASK);
    shell_transcript_appendf_ansi(
        "  map chunk: %lu bytes\n",
        (unsigned long)P4_CONFIG_NATIVE_MAP_CHUNK_BYTES);
    shell_transcript_appendf_ansi(
        "  max payload: %lu bytes; exports: %u\n",
        (unsigned long)P4_CONFIG_NATPAY_MAX_PAYLOAD_BYTES,
        (unsigned int)P4_CONFIG_NATIVE_MAX_EXPORTS);
}

void shell_command_native(int argc, char **argv)
{
    const char *sub;

    if (argc < 2) {
        shell_print_usage(
            "Usage: native info | status | verify <APP>  "
            "(launch a signed payload from .BAT with " NATIVE_LAUNCH_APP " <APP>)");
        batch_set_errorlevel(2);
        return;
    }
    sub = argv[1];
    if (strcasecmp(sub, "info") == 0 || strcasecmp(sub, "status") == 0) {
        native_print_info();
        batch_set_errorlevel(0);
        return;
    }
    if (strcasecmp(sub, "verify") == 0) {
        if (argc != 3) {
            shell_print_usage("Usage: native verify <APP>");
            batch_set_errorlevel(2);
            return;
        }
        if (!native_app_name_valid(argv[2])) {
            shell_transcript_appendf_ansi(SH_ERR "native: bad app name\n" SH_RST);
            batch_set_errorlevel(2);
            return;
        }
        batch_set_errorlevel(native_run_app(argv[2], true, 0, NULL));
        return;
    }
    shell_print_usage(
        "Usage: native info | status | verify <APP>");
    batch_set_errorlevel(2);
}

/* ========================================================================
 * Front door 2: the .bat-facing app (registered through app_register).
 * ======================================================================== */

static int native_launch_main(int argc, char **argv)
{
    if (argc < 2) {
        shell_print_usage("Usage: " NATIVE_LAUNCH_APP " <APP> [args]");
        return 2;
    }
    return native_run_app(argv[1], false, argc - 1, argv + 1);
}

bool native_launcher_register(void)
{
    return app_register(NATIVE_LAUNCH_APP, NATIVE_LAUNCH_DESC, native_launch_main);
}
