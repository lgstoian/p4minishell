/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_native_exec.c
 * @brief Host-safe unit tests for the one fixed-ABI native payload loader.
 *
 * Only the pure half is exercised: envelope header verdict, export-table
 * layout, the "no ELF / no relocation" rule, required-API bits, and the trust
 * verdict with mock crypto hooks. No payload code is mapped or executed and
 * no hardware behaviour is claimed.
 */

#include "unity.h"
#include "native_payload.h"
#include "p4minishell_config.h"
#include "nativeexec.h"
#include "strutil.h"

#include <string.h>

#define EX_PAYLOAD_BYTES 24u
#define EX_EXPORT_COUNT  2u
#define EX_ENTRY_0       16u
#define EX_ENTRY_1       20u

static uint8_t s_blob[P4_CONFIG_NATPAY_HEADER_BYTES + 64u];

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/** One well-formed envelope whose payload starts with the fixed P4EX table. */
static size_t build_ex_blob(void)
{
    uint32_t crc;
    uint8_t *payload = s_blob + NATIVE_PAY_HEADER_LEN;

    memset(s_blob, 0, sizeof(s_blob));
    memcpy(s_blob + NATIVE_PAY_OFF_MAGIC, NATIVE_PAY_MAGIC, 8u);
    put_le32(s_blob + NATIVE_PAY_OFF_VERSION, NATIVE_PAY_FORMAT_VERSION);
    memcpy(s_blob + NATIVE_PAY_OFF_ARCH, NATIVE_PAY_ARCH, 8u);
    memcpy(s_blob + NATIVE_PAY_OFF_ABI, P4_CONFIG_NATIVE_ABI,
           strlen(P4_CONFIG_NATIVE_ABI));
    put_le32(s_blob + NATIVE_PAY_OFF_SIZE, EX_PAYLOAD_BYTES);
    put_le16(s_blob + NATIVE_PAY_OFF_ENTRY, 1u);
    put_le32(s_blob + NATIVE_PAY_OFF_API_SET,
             NATIVE_PAY_API_CONSOLE | NATIVE_PAY_API_ENV);

    memcpy(payload, NATIVE_EXEC_EXPORT_MAGIC, 4u);
    put_le16(payload + 4, NATIVE_EXEC_EXPORT_VERSION);
    put_le16(payload + 6, EX_EXPORT_COUNT);
    put_le32(payload + 8, EX_ENTRY_0);
    put_le32(payload + 12, EX_ENTRY_1);
    memset(payload + 16, 0x90u, EX_PAYLOAD_BYTES - 16u);

    crc = strutil_crc32_update(0xFFFFFFFFu, payload, EX_PAYLOAD_BYTES) ^
          0xFFFFFFFFu;
    put_le32(s_blob + NATIVE_PAY_OFF_CRC32, crc);
    memset(s_blob + NATIVE_PAY_OFF_SHA256, 0x5Au, 32u);
    memset(s_blob + NATIVE_PAY_OFF_SIGNATURE, 0x11u, 64u);
    return (size_t)P4_CONFIG_NATPAY_HEADER_BYTES + EX_PAYLOAD_BYTES;
}

static int mock_sha256_spans(const native_pay_span_t *spans, size_t span_count,
                             uint8_t digest_out[NATIVE_PAY_SHA256_BYTES])
{
    if (spans == NULL || digest_out == NULL || span_count == 0u ||
        span_count > NATIVE_PAY_SPANS_MAX) {
        return 1;
    }
    memset(digest_out, 0x5A, NATIVE_PAY_SHA256_BYTES);
    return 0;
}

static int mock_ecdsa_verify(const uint8_t digest[NATIVE_PAY_SHA256_BYTES],
                             const uint8_t signature[NATIVE_PAY_SIG_BYTES],
                             const uint8_t pubkey[NATIVE_PAY_PUBKEY_BYTES])
{
    if (digest == NULL || signature == NULL || pubkey == NULL) {
        return 1;
    }
    return (digest[0] == 0x5Au && signature[0] == 0x11u) ? 0 : 1;
}

static void install_mock_crypto(void)
{
    static const native_pay_crypto_ops_t ops = {
        mock_sha256_spans, mock_ecdsa_verify
    };
    static const uint8_t key[NATIVE_PAY_PUBKEY_BYTES] = { 0x42u };

    native_pay_set_crypto_ops(&ops);
    native_pay_set_trusted_key(key);
}

static void clear_crypto(void)
{
    native_pay_set_crypto_ops(NULL);
    native_pay_set_trusted_key(NULL);
}

void test_native_exec_export_table_parse(void)
{
    uint8_t payload[EX_PAYLOAD_BYTES];
    native_exec_layout_t layout;

    memset(payload, 0, sizeof(payload));
    memcpy(payload, NATIVE_EXEC_EXPORT_MAGIC, 4u);
    put_le16(payload + 4, NATIVE_EXEC_EXPORT_VERSION);
    put_le16(payload + 6, EX_EXPORT_COUNT);
    put_le32(payload + 8, EX_ENTRY_0);
    put_le32(payload + 12, EX_ENTRY_1);

    TEST_ASSERT_EQUAL(NATIVE_EXEC_OK,
                      native_exec_abi_validate(payload, sizeof(payload),
                                               0u, &layout));
    TEST_ASSERT_EQUAL_UINT32(EX_EXPORT_COUNT, layout.export_count);
    TEST_ASSERT_EQUAL_UINT32(EX_ENTRY_0, layout.entry_offset);
    TEST_ASSERT_EQUAL_UINT32((size_t)NATIVE_EXEC_EXPORT_HDR_BYTES +
                             (size_t)EX_EXPORT_COUNT * 4u, layout.header_bytes);

    TEST_ASSERT_EQUAL(NATIVE_EXEC_OK,
                      native_exec_abi_validate(payload, sizeof(payload),
                                               1u, &layout));
    TEST_ASSERT_EQUAL_UINT32(EX_ENTRY_1, layout.entry_offset);
}

void test_native_exec_export_table_rejects(void)
{
    uint8_t payload[EX_PAYLOAD_BYTES];
    native_exec_layout_t layout;

    memset(payload, 0, sizeof(payload));
    memcpy(payload, NATIVE_EXEC_EXPORT_MAGIC, 4u);
    put_le16(payload + 4, NATIVE_EXEC_EXPORT_VERSION);
    put_le16(payload + 6, EX_EXPORT_COUNT);
    put_le32(payload + 8, EX_ENTRY_0);
    put_le32(payload + 12, EX_ENTRY_1);

    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ARG,
                      native_exec_abi_validate(NULL, sizeof(payload), 0u, &layout));
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ARG,
                      native_exec_abi_validate(payload, sizeof(payload), 0u, NULL));
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_COUNT,
                      native_exec_abi_validate(payload, 4u, 0u, &layout));

    payload[0] ^= 0x01u;
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_MAGIC,
                      native_exec_abi_validate(payload, sizeof(payload), 0u, &layout));
    memcpy(payload, NATIVE_EXEC_EXPORT_MAGIC, 4u);

    put_le16(payload + 4, NATIVE_EXEC_EXPORT_VERSION + 1u);
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_VERSION,
                      native_exec_abi_validate(payload, sizeof(payload), 0u, &layout));
    put_le16(payload + 4, NATIVE_EXEC_EXPORT_VERSION);

    put_le16(payload + 6, 0u);
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_COUNT,
                      native_exec_abi_validate(payload, sizeof(payload), 0u, &layout));
    put_le16(payload + 6, EX_EXPORT_COUNT);

    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_ORDINAL,
                      native_exec_abi_validate(payload, sizeof(payload),
                                               EX_EXPORT_COUNT, &layout));

    put_le32(payload + 12, EX_PAYLOAD_BYTES);
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_OFFSET,
                      native_exec_abi_validate(payload, sizeof(payload), 1u, &layout));
    put_le32(payload + 12, 8u); /* points into the export table itself */
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_OFFSET,
                      native_exec_abi_validate(payload, sizeof(payload), 1u, &layout));
    put_le32(payload + 12, EX_ENTRY_1 + 1u); /* unaligned */
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_OFFSET,
                      native_exec_abi_validate(payload, sizeof(payload), 1u, &layout));
}

/* Non-NULL stubs for a complete v2 table. No capability is exercised here:
 * set_api() must validate every required pointer before a payload can run. */
static int api_print(const char *t) { (void)t; return 0; }
static const char *api_env_get(const char *k) { (void)k; return ""; }
static int api_env_set(const char *k, const char *v) { (void)k; (void)v; return 0; }
static int api_state_get(const char *k, char *o, size_t n) { (void)k; (void)o; (void)n; return 0; }
static int api_state_set(const char *k, const char *v) { (void)k; (void)v; return 0; }
static uint32_t api_time_ms(void) { return 1u; }
static uint8_t *api_vram(native_exec_gfx_surface_t *s) { (void)s; return NULL; }
static void api_dirty(native_exec_gfx_surface_t *s, int x, int y, int w, int h)
{ (void)s; (void)x; (void)y; (void)w; (void)h; }
static void api_column(native_exec_gfx_surface_t *s, int x, int y, int h,
                       const uint8_t *c, const uint8_t *p, int st)
{ (void)s; (void)x; (void)y; (void)h; (void)c; (void)p; (void)st; }
static void api_palette(native_exec_gfx_surface_t *s, unsigned i, uint32_t rgb)
{ (void)s; (void)i; (void)rgb; }
static bool api_present(bool f) { (void)f; return true; }
static void api_stats(native_exec_frame_stats_t *s, uint64_t t) { (void)s; (void)t; }
static bool api_key(char *out) { if (out) *out = 0; return false; }
static bool api_event(native_exec_event_t *out) { if (out) memset(out, 0, sizeof(*out)); return false; }
static int api_pcm(native_exec_audio_mix_t *m, const int16_t *p, size_t f, unsigned r)
{ (void)m; (void)p; (void)f; (void)r; return 0; }
static uint64_t api_now(void) { return 1u; }
static void api_delay(uint32_t ms) { (void)ms; }
static int api_chunk_open(const char *p, native_exec_storage_chunk_t *c) { (void)p; (void)c; return 0; }
static int api_chunk_read(native_exec_storage_chunk_t *c, uint32_t o, void *d, size_t n)
{ (void)c; (void)o; (void)d; (void)n; return 0; }
static int api_chunk_write(native_exec_storage_chunk_t *c, uint32_t o, const void *d, size_t n)
{ (void)c; (void)o; (void)d; (void)n; return 0; }
static void api_chunk_close(native_exec_storage_chunk_t *c) { (void)c; }
static int api_save_put(unsigned s, const void *d, size_t n, uint32_t v)
{ (void)s; (void)d; (void)n; (void)v; return 0; }
static int api_save_get(unsigned s, void *d, size_t c, size_t *n, uint32_t *v)
{ (void)s; (void)d; (void)c; if (n) *n = 0; if (v) *v = 0; return 0; }
static void *api_alloc(size_t n) { return NULL; (void)n; }
static void api_free(void *p) { (void)p; }
static void api_log(const char *t) { (void)t; }

static native_exec_api_t make_test_api(uint32_t version, bool full)
{
    native_exec_api_t a;
    memset(&a, 0, sizeof(a));
    a.version = version;
    a.console_print = api_print;
    a.env_get = api_env_get;
    a.env_set = api_env_set;
    a.state_get = api_state_get;
    a.state_set = api_state_set;
    a.time_ms = api_time_ms;
    a.log = api_log;
    if (full) {
        a.gfx_vram_mut = api_vram;
        a.gfx_dirty = api_dirty;
        a.gfx_column = api_column;
        a.gfx_palette_set = api_palette;
        a.gfx_present = api_present;
        a.frame_stats_sample = api_stats;
        a.key_poll = api_key;
        a.event_poll = api_event;
        a.pcm_stream = api_pcm;
        a.now_us = api_now;
        a.delay_ms = api_delay;
        a.chunk_open = api_chunk_open;
        a.chunk_read_at = api_chunk_read;
        a.chunk_write_at = api_chunk_write;
        a.chunk_close = api_chunk_close;
        a.save_put = api_save_put;
        a.save_get = api_save_get;
        a.alloc_psram = api_alloc;
        a.free = api_free;
    }
    return a;
}

void test_native_exec_api_bits(void)
{
    native_exec_api_t full = make_test_api(NATIVE_EXEC_API_VERSION, true);
    native_exec_api_t legacy = make_test_api(1u, false);

    TEST_ASSERT_EQUAL_UINT32(2u, NATIVE_EXEC_API_VERSION);
    TEST_ASSERT_EQUAL_UINT32(6u, NATIVE_EXEC_API_V1_POINTERS);
    TEST_ASSERT_EQUAL_UINT32(26u, NATIVE_EXEC_API_V2_POINTERS);
    TEST_ASSERT_EQUAL_UINT32(1u << 3, NATIVE_PAY_API_INPUT);
    TEST_ASSERT_EQUAL_UINT32(1u << 9, NATIVE_PAY_API_GFX);
    TEST_ASSERT_EQUAL_UINT32(1u << 10, NATIVE_PAY_API_AUDIO);
    TEST_ASSERT_EQUAL_UINT32(1u << 11, NATIVE_PAY_API_FS);
    TEST_ASSERT_EQUAL_UINT32(1u << 12, NATIVE_PAY_API_MEM);
    TEST_ASSERT_EQUAL_UINT32(1u << 13, NATIVE_PAY_API_TIME_US);
    TEST_ASSERT_EQUAL_UINT32(0x3FFFu, NATIVE_PAY_API_KNOWN_MASK);

    /* No provider at the start of this suite: pointer checks refuse. */
    native_exec_set_api(NULL);
    TEST_ASSERT_FALSE(native_exec_api_supported(0u));

    native_exec_set_api(&full);
    TEST_ASSERT_TRUE(native_exec_api_ready());
    TEST_ASSERT_TRUE(native_exec_api_supported(NATIVE_PAY_API_CONSOLE |
                                               NATIVE_PAY_API_ENV |
                                               NATIVE_PAY_API_STATE |
                                               NATIVE_PAY_API_TIME));
    TEST_ASSERT_FALSE(native_exec_api_supported(1u << 31));
    TEST_ASSERT_FALSE(native_exec_api_supported(NATIVE_PAY_API_TUI));
#if (P4_CONFIG_NATIVE_API_SUPPORTED_MASK & NATIVE_PAY_API_GFX)
    TEST_ASSERT_TRUE(native_exec_api_supported(NATIVE_PAY_API_GFX |
                                               NATIVE_PAY_API_AUDIO |
                                               NATIVE_PAY_API_FS |
                                               NATIVE_PAY_API_MEM |
                                               NATIVE_PAY_API_TIME_US |
                                               NATIVE_PAY_API_INPUT));
#endif

    /* v1 table: only the six frozen pointers are required; new groups refuse. */
    native_exec_set_api(&legacy);
    TEST_ASSERT_TRUE(native_exec_api_ready());
    TEST_ASSERT_TRUE(native_exec_api_supported(NATIVE_EXEC_API_LEGACY_MASK));
    TEST_ASSERT_FALSE(native_exec_api_supported(NATIVE_PAY_API_GFX));

    /* A v2 table missing an appended pointer is not a valid provider. */
    full.gfx_present = NULL;
    native_exec_set_api(&full);
    TEST_ASSERT_FALSE(native_exec_api_ready());
    native_exec_set_api(NULL);
    TEST_ASSERT_EQUAL_STRING("ok", native_exec_status_name(NATIVE_EXEC_OK));
}

void test_native_exec_plan_header_and_abi_verdicts(void)
{
    size_t len = build_ex_blob();
    native_exec_plan_t plan;
    native_exec_layout_t layout;
    uint8_t *payload = s_blob + NATIVE_PAY_HEADER_LEN;

    clear_crypto();
    TEST_ASSERT_EQUAL(NATIVE_EXEC_OK, native_exec_plan(s_blob, len, &plan));
    TEST_ASSERT_EQUAL(NATIVE_PAY_OK, plan.envelope_status);
    TEST_ASSERT_EQUAL_UINT16(1u, plan.entry_ordinal);
    TEST_ASSERT_EQUAL_UINT32(EX_ENTRY_1, plan.entry_offset);
    TEST_ASSERT_TRUE(plan.api_ok);

    /* Structural refusal: bad envelope magic never reaches the ABI stage. */
    s_blob[NATIVE_PAY_OFF_MAGIC] ^= 0x01u;
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ENVELOPE,
                      native_exec_plan(s_blob, len, &plan));
    TEST_ASSERT_EQUAL(NATIVE_PAY_ERR_MAGIC, plan.envelope_status);
    build_ex_blob();

    /* No verifier is a distinct verdict, never a pass. */
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ENVELOPE,
                      native_exec_inspect(s_blob, len, &plan));
    TEST_ASSERT_EQUAL(NATIVE_PAY_ERR_NO_VERIFIER, plan.verify_status);

    /* Unsupported API bits are refused by the plan, before any mapping. */
    put_le32(s_blob + NATIVE_PAY_OFF_API_SET, NATIVE_PAY_API_WEBAPP);
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_API, native_exec_plan(s_blob, len, &plan));
    TEST_ASSERT_FALSE(plan.api_ok);
    build_ex_blob();

    /* An ELF header is rejected: the loader has no ELF/relocation path. */
    memcpy(payload, "\x7f" "ELF", 4u);
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ABI_MAGIC,
                      native_exec_abi_validate(payload, EX_PAYLOAD_BYTES,
                                               0u, &layout));
    build_ex_blob();
}

void test_native_exec_inspect_full_verify(void)
{
    size_t len = build_ex_blob();
    native_exec_plan_t plan;

    install_mock_crypto();
    TEST_ASSERT_EQUAL(NATIVE_EXEC_OK, native_exec_inspect(s_blob, len, &plan));
    TEST_ASSERT_EQUAL(NATIVE_PAY_OK, plan.verify_status);
    TEST_ASSERT_EQUAL_UINT32(EX_ENTRY_1, plan.entry_offset);

    s_blob[NATIVE_PAY_OFF_SHA256] ^= 0x01u;
    TEST_ASSERT_EQUAL(NATIVE_EXEC_ERR_ENVELOPE,
                      native_exec_inspect(s_blob, len, &plan));
    TEST_ASSERT_EQUAL(NATIVE_PAY_ERR_SHA, plan.verify_status);
    clear_crypto();
}
