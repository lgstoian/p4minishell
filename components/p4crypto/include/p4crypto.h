/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file p4crypto.h
 * @module p4crypto
 * @layer leaf
 * @domain crypto
 * @provides PBKDF2-SHA256, AES-256-GCM oneshot, random fill, secure wipe
 * @status stable
 * @test test/main/test_p4crypto.c, test/main/test_crypt.c
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Small reusable crypto primitives shared by crypt, security and vault.
 *
 * This component owns no storage and no UI. It wraps mbedTLS + esp_random and
 * selects the existing software GCM fallback when hardware GCM is unavailable.
 */

#define P4CRYPTO_AES256_KEY_BYTES 32
#define P4CRYPTO_GCM_NONCE_BYTES  12
#define P4CRYPTO_GCM_TAG_BYTES    16
#define P4CRYPTO_SHA256_BYTES     32

/** Derive a 32-byte key with PBKDF2-HMAC-SHA256. Returns 0 on success. */
int p4crypto_pbkdf2_sha256(const char *pass, size_t pass_len,
                            const uint8_t *salt, size_t salt_len,
                            uint32_t iterations,
                            uint8_t out_key[P4CRYPTO_AES256_KEY_BYTES]);

/** Fill @p out with cryptographically random bytes. */
void p4crypto_random_bytes(uint8_t *out, size_t len);

/** Constant-time compare. Returns true when equal. */
bool p4crypto_ct_equal(const uint8_t *a, const uint8_t *b, size_t len);

/** Best-effort volatile wipe (compiler must not optimize it away). */
void p4crypto_secure_zero(void *ptr, size_t len);

/**
 * AES-256-GCM oneshot. @p encrypt true encrypts, false decrypts.
 * On decrypt, tag mismatch returns non-zero (and output is zeroed).
 */
int p4crypto_gcm_oneshot(bool encrypt,
                         const uint8_t key[P4CRYPTO_AES256_KEY_BYTES],
                         const uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                         const uint8_t *in, size_t len,
                         uint8_t *out,
                         uint8_t tag[P4CRYPTO_GCM_TAG_BYTES]);

/**
 * Envelope helpers compatible with the existing `crypt` file format:
 * magic(8) + salt(salt_len) + nonce(12) + ciphertext + tag(16).
 * They are generic enough for vault use too (caller supplies salt_len).
 */
size_t p4crypto_envelope_overhead(size_t salt_len);

int p4crypto_encrypt_envelope(const uint8_t *in, size_t len,
                              const char *pass,
                              const uint8_t magic[8], size_t salt_len,
                              uint32_t pbkdf2_iters,
                              uint8_t *out, size_t out_size, size_t *out_len);

int p4crypto_decrypt_envelope(const uint8_t *in, size_t len,
                              const char *pass,
                              const uint8_t magic[8], size_t salt_len,
                              uint32_t pbkdf2_iters,
                              uint8_t *out, size_t out_size, size_t *out_len);

/** Wrap (encrypt) a key/blob with a KEK using AES-256-GCM. */
int p4crypto_wrap_key(const uint8_t kek[P4CRYPTO_AES256_KEY_BYTES],
                      const uint8_t *plain, size_t plain_len,
                      uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                      uint8_t *wrapped, uint8_t tag[P4CRYPTO_GCM_TAG_BYTES]);

/** Unwrap (decrypt) a key/blob with a KEK. Returns 0 on success. */
int p4crypto_unwrap_key(const uint8_t kek[P4CRYPTO_AES256_KEY_BYTES],
                        const uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES],
                        const uint8_t *wrapped, size_t wrapped_len,
                        const uint8_t tag[P4CRYPTO_GCM_TAG_BYTES],
                        uint8_t *plain_out);

#ifdef __cplusplus
}
#endif
