/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file p4crypto.c
 * @brief Reusable crypto primitives (PBKDF2-SHA256, AES-256-GCM, random, wipe).
 */

#include "p4crypto.h"

#include <string.h>

#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "sw_gcm.h"

/* Feed the task watchdog and let the idle task run between PBKDF2 rounds.
 * A 100 000-iteration derivation otherwise runs on the shell task for longer
 * than CONFIG_ESP_TASK_WDT_TIMEOUT_S (5 s), so IDLE1 never resets its watchdog
 * and the board panics mid-password. Yielding every ~0.1 s keeps the panel
 * responsive and the watchdog quiet without changing the derived key. */
#define P4CRYPTO_PBKDF2_YIELD_ITERS 1000

static void p4crypto_pbkdf2_yield(void)
{
    /* Yielding lets the idle task (which is subscribed to the task watchdog)
     * run and reset it. Calling esp_task_wdt_reset() from this task is not
     * enough and only logs "task not found" when the caller is not subscribed. */
    vTaskDelay(1);
}

int p4crypto_pbkdf2_sha256(const char *pass, size_t pass_len,
                            const uint8_t *salt, size_t salt_len,
                            uint32_t iterations,
                            uint8_t out_key[P4CRYPTO_AES256_KEY_BYTES])
{
    const mbedtls_md_info_t *md;
    size_t hlen;
    uint8_t u[P4CRYPTO_SHA256_BYTES];
    uint8_t v[P4CRYPTO_SHA256_BYTES];
    uint8_t t[P4CRYPTO_SHA256_BYTES];
    uint8_t block[4];
    size_t produced = 0;
    uint32_t block_index = 1;

    if (pass == NULL || out_key == NULL || (salt == NULL && salt_len != 0) ||
        pass_len == 0 || iterations == 0) {
        return 1;
    }
    md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (md == NULL) {
        return 1;
    }
    hlen = mbedtls_md_get_size(md);
    if (hlen == 0 || hlen > sizeof(u)) {
        return 1;
    }

    /* PBKDF2-HMAC-SHA256: DK = T(1) || T(2) || ... with dkLen = 32 and
     * hLen = 32, so a single block is enough, but keep the general loop. */
    while (produced < P4CRYPTO_AES256_KEY_BYTES) {
        size_t use;
        uint32_t j;
        mbedtls_md_context_t ctx;

        block[0] = (uint8_t)(block_index >> 24);
        block[1] = (uint8_t)(block_index >> 16);
        block[2] = (uint8_t)(block_index >> 8);
        block[3] = (uint8_t)block_index;

        /* U1 = PRF(P, S || INT(i)) */
        mbedtls_md_init(&ctx);
        if (mbedtls_md_setup(&ctx, md, 1) != 0 ||
            mbedtls_md_hmac_starts(&ctx, (const unsigned char *)pass, pass_len) != 0 ||
            mbedtls_md_hmac_update(&ctx, salt, salt_len) != 0 ||
            mbedtls_md_hmac_update(&ctx, block, sizeof(block)) != 0 ||
            mbedtls_md_hmac_finish(&ctx, u) != 0) {
            mbedtls_md_free(&ctx);
            p4crypto_secure_zero(u, sizeof(u));
            return 1;
        }
        mbedtls_md_free(&ctx);
        memcpy(t, u, hlen);

        /* T(i) = U1 xor U2 xor ... xor Uc */
        for (j = 1; j < iterations; j++) {
            if (mbedtls_md_hmac(md, (const unsigned char *)pass, pass_len,
                                u, hlen, v) != 0) {
                p4crypto_secure_zero(u, sizeof(u));
                p4crypto_secure_zero(v, sizeof(v));
                p4crypto_secure_zero(t, sizeof(t));
                return 1;
            }
            memcpy(u, v, hlen);
            for (size_t k = 0; k < hlen; k++) {
                t[k] ^= u[k];
            }
            if ((j % P4CRYPTO_PBKDF2_YIELD_ITERS) == 0) {
                p4crypto_pbkdf2_yield();
            }
        }

        use = P4CRYPTO_AES256_KEY_BYTES - produced;
        if (use > hlen) {
            use = hlen;
        }
        memcpy(out_key + produced, t, use);
        produced += use;
        block_index++;
    }

    p4crypto_secure_zero(u, sizeof(u));
    p4crypto_secure_zero(v, sizeof(v));
    p4crypto_secure_zero(t, sizeof(t));
    return 0;
}

void p4crypto_random_bytes(uint8_t *out, size_t len)
{
    size_t i = 0;

    if (out == NULL || len == 0) {
        return;
    }
    while (i < len) {
        uint32_t word = esp_random();
        size_t n = len - i;
        if (n > sizeof(word)) {
            n = sizeof(word);
        }
        memcpy(out + i, &word, n);
        i += n;
    }
}

bool p4crypto_ct_equal(const uint8_t *a, const uint8_t *b, size_t len)
{
    uint8_t diff = 0;
    size_t i;

    if (a == NULL || b == NULL) {
        return false;
    }
    for (i = 0; i < len; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

void p4crypto_secure_zero(void *ptr, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;

    if (p == NULL) {
        return;
    }
    while (len-- > 0) {
        *p++ = 0;
    }
}

typedef struct {
    bool hw;
    mbedtls_gcm_context hw_ctx;
    sw_gcm_ctx_t sw_ctx;
} p4crypto_gcm_t;

static void gcm_init(p4crypto_gcm_t *c)
{
    c->hw = true;
    mbedtls_gcm_init(&c->hw_ctx);
}

static int gcm_setkey(p4crypto_gcm_t *c, const uint8_t key[P4CRYPTO_AES256_KEY_BYTES])
{
    return mbedtls_gcm_setkey(&c->hw_ctx, MBEDTLS_CIPHER_ID_AES, key,
                              P4CRYPTO_AES256_KEY_BYTES * 8);
}

static int gcm_update_all(mbedtls_gcm_context *ctx, const uint8_t *in, size_t len,
                          uint8_t *out, size_t *olen_out)
{
    size_t olen = 0;

    if (olen_out != NULL) {
        *olen_out = 0;
    }
    if (len == 0) {
        return 0;
    }
    if (mbedtls_gcm_update(ctx, in, len, out, len, &olen) != 0 || olen > len) {
        return 1;
    }
    if (olen_out != NULL) {
        *olen_out = olen;
    }
    return 0;
}

static int gcm_finish_all(mbedtls_gcm_context *ctx,
                          uint8_t *tail_out, size_t *tail_len_out,
                          uint8_t *tag)
{
    size_t tail_len = 0;

    if (tail_out == NULL || tail_len_out == NULL || tag == NULL) {
        return 1;
    }
    *tail_len_out = 0;
    if (mbedtls_gcm_finish(ctx, tail_out, 16, &tail_len, tag, P4CRYPTO_GCM_TAG_BYTES) != 0 ||
        tail_len > 16) {
        return 1;
    }
    *tail_len_out = tail_len;
    return 0;
}

static int gcm_oneshot_hw(bool encrypt,
                          const uint8_t key[P4CRYPTO_AES256_KEY_BYTES],
                          const uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                          const uint8_t *in, size_t len,
                          uint8_t *out,
                          uint8_t tag[P4CRYPTO_GCM_TAG_BYTES])
{
    mbedtls_gcm_context ctx;
    uint8_t tail[16];
    size_t olen = 0;
    size_t tail_len = 0;
    int rc = 1;

    mbedtls_gcm_init(&ctx);
    if (mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, P4CRYPTO_AES256_KEY_BYTES * 8) != 0) {
        goto done;
    }
    if (mbedtls_gcm_starts(&ctx, encrypt ? MBEDTLS_GCM_ENCRYPT : MBEDTLS_GCM_DECRYPT,
                           nonce, P4CRYPTO_GCM_NONCE_BYTES) != 0) {
        goto done;
    }
    if (gcm_update_all(&ctx, in, len, out, &olen) != 0) {
        goto done;
    }
    if (gcm_finish_all(&ctx, tail, &tail_len, tag) != 0) {
        goto done;
    }
    if (olen + tail_len != len) {
        goto done;
    }
    memcpy(out + olen, tail, tail_len);
    rc = 0;
done:
    mbedtls_gcm_free(&ctx);
    p4crypto_secure_zero(tail, sizeof(tail));
    return rc;
}

static int gcm_oneshot_sw(bool encrypt,
                          const uint8_t key[P4CRYPTO_AES256_KEY_BYTES],
                          const uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                          const uint8_t *in, size_t len,
                          uint8_t *out,
                          uint8_t tag[P4CRYPTO_GCM_TAG_BYTES])
{
    sw_gcm_ctx_t ctx;
    uint8_t tail[16];
    size_t olen = 0;
    size_t tail_len = 0;
    int rc = 1;

    sw_gcm_init(&ctx);
    if (sw_gcm_setkey(&ctx, key) != 0) {
        goto done;
    }
    if (sw_gcm_starts(&ctx, encrypt, nonce) != 0) {
        goto done;
    }
    if (len > 0 && sw_gcm_update(&ctx, in, len, out, &olen) != 0) {
        goto done;
    }
    if (sw_gcm_finish(&ctx, tail, &tail_len, tag) != 0) {
        goto done;
    }
    if (olen + tail_len != len) {
        goto done;
    }
    memcpy(out + olen, tail, tail_len);
    rc = 0;
done:
    sw_gcm_free(&ctx);
    p4crypto_secure_zero(tail, sizeof(tail));
    return rc;
}

int p4crypto_gcm_oneshot(bool encrypt,
                         const uint8_t key[P4CRYPTO_AES256_KEY_BYTES],
                         const uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                         const uint8_t *in, size_t len,
                         uint8_t *out,
                         uint8_t tag[P4CRYPTO_GCM_TAG_BYTES])
{
    if (key == NULL || nonce == NULL || tag == NULL || (len > 0 && (in == NULL || out == NULL))) {
        return 1;
    }
    /* Hardware first; software fallback for DMA/heap fragmentation cases. */
    if (gcm_oneshot_hw(encrypt, key, nonce, in, len, out, tag) == 0) {
        return 0;
    }
    return gcm_oneshot_sw(encrypt, key, nonce, in, len, out, tag);
}

size_t p4crypto_envelope_overhead(size_t salt_len)
{
    return 8 + salt_len + P4CRYPTO_GCM_NONCE_BYTES + P4CRYPTO_GCM_TAG_BYTES;
}

int p4crypto_encrypt_envelope(const uint8_t *in, size_t len,
                              const char *pass,
                              const uint8_t magic[8], size_t salt_len,
                              uint32_t pbkdf2_iters,
                              uint8_t *out, size_t out_size, size_t *out_len)
{
    uint8_t salt[32];
    uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES];
    uint8_t key[P4CRYPTO_AES256_KEY_BYTES];
    size_t need;

    if (pass == NULL || magic == NULL || out == NULL || out_len == NULL || salt_len > sizeof(salt)) {
        return 1;
    }
    need = p4crypto_envelope_overhead(salt_len) + len;
    if (out_size < need) {
        return 1;
    }
    p4crypto_random_bytes(salt, salt_len);
    p4crypto_random_bytes(nonce, sizeof(nonce));
    if (p4crypto_pbkdf2_sha256(pass, strlen(pass), salt, salt_len, pbkdf2_iters, key) != 0) {
        p4crypto_secure_zero(key, sizeof(key));
        return 1;
    }
    memcpy(out, magic, 8);
    memcpy(out + 8, salt, salt_len);
    memcpy(out + 8 + salt_len, nonce, sizeof(nonce));
    if (p4crypto_gcm_oneshot(true, key, nonce, in, len,
                             out + 8 + salt_len + sizeof(nonce),
                             out + 8 + salt_len + sizeof(nonce) + len) != 0) {
        p4crypto_secure_zero(key, sizeof(key));
        return 1;
    }
    p4crypto_secure_zero(key, sizeof(key));
    *out_len = need;
    return 0;
}

int p4crypto_decrypt_envelope(const uint8_t *in, size_t len,
                              const char *pass,
                              const uint8_t magic[8], size_t salt_len,
                              uint32_t pbkdf2_iters,
                              uint8_t *out, size_t out_size, size_t *out_len)
{
    const uint8_t *salt;
    const uint8_t *nonce;
    const uint8_t *cipher;
    const uint8_t *tag;
    size_t overhead;
    size_t cipher_len;
    uint8_t key[P4CRYPTO_AES256_KEY_BYTES];
    uint8_t check[P4CRYPTO_GCM_TAG_BYTES];

    if (in == NULL || pass == NULL || magic == NULL || out == NULL || out_len == NULL) {
        return 1;
    }
    overhead = p4crypto_envelope_overhead(salt_len);
    if (len < overhead || memcmp(in, magic, 8) != 0) {
        return 1;
    }
    salt = in + 8;
    nonce = salt + salt_len;
    cipher = nonce + P4CRYPTO_GCM_NONCE_BYTES;
    cipher_len = len - overhead;
    tag = cipher + cipher_len;
    if (out_size < cipher_len) {
        return 1;
    }
    if (p4crypto_pbkdf2_sha256(pass, strlen(pass), salt, salt_len, pbkdf2_iters, key) != 0) {
        p4crypto_secure_zero(key, sizeof(key));
        return 1;
    }
    if (p4crypto_gcm_oneshot(false, key, nonce, cipher, cipher_len, out, check) != 0) {
        p4crypto_secure_zero(key, sizeof(key));
        p4crypto_secure_zero(out, cipher_len);
        return 1;
    }
    p4crypto_secure_zero(key, sizeof(key));
    if (!p4crypto_ct_equal(check, tag, P4CRYPTO_GCM_TAG_BYTES)) {
        p4crypto_secure_zero(check, sizeof(check));
        p4crypto_secure_zero(out, cipher_len);
        return 1;
    }
    p4crypto_secure_zero(check, sizeof(check));
    *out_len = cipher_len;
    return 0;
}

int p4crypto_wrap_key(const uint8_t kek[P4CRYPTO_AES256_KEY_BYTES],
                      const uint8_t *plain, size_t plain_len,
                      uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                      uint8_t *wrapped, uint8_t tag[P4CRYPTO_GCM_TAG_BYTES])
{
    if (kek == NULL || plain == NULL || wrapped == NULL || nonce == NULL || tag == NULL) {
        return 1;
    }
    p4crypto_random_bytes(nonce, P4CRYPTO_GCM_NONCE_BYTES);
    return p4crypto_gcm_oneshot(true, kek, nonce, plain, plain_len, wrapped, tag);
}

int p4crypto_unwrap_key(const uint8_t kek[P4CRYPTO_AES256_KEY_BYTES],
                        const uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                        const uint8_t *wrapped, size_t wrapped_len,
                        const uint8_t tag[P4CRYPTO_GCM_TAG_BYTES],
                        uint8_t *plain_out)
{
    uint8_t check[P4CRYPTO_GCM_TAG_BYTES];

    if (kek == NULL || nonce == NULL || wrapped == NULL || tag == NULL || plain_out == NULL) {
        return 1;
    }
    if (p4crypto_gcm_oneshot(false, kek, nonce, wrapped, wrapped_len, plain_out, check) != 0) {
        p4crypto_secure_zero(plain_out, wrapped_len);
        p4crypto_secure_zero(check, sizeof(check));
        return 1;
    }
    if (!p4crypto_ct_equal(check, tag, P4CRYPTO_GCM_TAG_BYTES)) {
        p4crypto_secure_zero(plain_out, wrapped_len);
        p4crypto_secure_zero(check, sizeof(check));
        return 1;
    }
    p4crypto_secure_zero(check, sizeof(check));
    return 0;
}
