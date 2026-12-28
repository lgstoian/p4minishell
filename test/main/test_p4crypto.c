/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#include "unity.h"
#include "p4crypto.h"

#include <string.h>

void test_p4crypto_random_and_zero(void)
{
    uint8_t a[32] = {0};
    uint8_t b[32] = {0};
    p4crypto_random_bytes(a, sizeof(a));
    p4crypto_random_bytes(b, sizeof(b));
    TEST_ASSERT_TRUE(memcmp(a, b, sizeof(a)) != 0);
    p4crypto_secure_zero(a, sizeof(a));
    for (size_t i = 0; i < sizeof(a); i++) TEST_ASSERT_EQUAL_UINT8(0, a[i]);
}

void test_p4crypto_ct_equal(void)
{
    uint8_t a[4] = {1,2,3,4};
    uint8_t b[4] = {1,2,3,4};
    uint8_t c[4] = {1,2,3,5};
    TEST_ASSERT_TRUE(p4crypto_ct_equal(a,b,4));
    TEST_ASSERT_FALSE(p4crypto_ct_equal(a,c,4));
}

void test_p4crypto_gcm_wrap_roundtrip(void)
{
    uint8_t kek[P4CRYPTO_AES256_KEY_BYTES];
    uint8_t dek[P4CRYPTO_AES256_KEY_BYTES];
    uint8_t out[P4CRYPTO_AES256_KEY_BYTES];
    uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES];
    uint8_t tag[P4CRYPTO_GCM_TAG_BYTES];
    memset(kek, 0x11, sizeof(kek));
    memset(dek, 0x22, sizeof(dek));
    TEST_ASSERT_EQUAL_INT(0, p4crypto_wrap_key(kek, dek, sizeof(dek), nonce, out, tag));
    TEST_ASSERT_TRUE(memcmp(dek, out, sizeof(dek)) != 0);
    TEST_ASSERT_EQUAL_INT(0, p4crypto_unwrap_key(kek, nonce, out, sizeof(out), tag, dek));
    for (size_t i=0;i<sizeof(dek);i++) TEST_ASSERT_EQUAL_UINT8(0x22, dek[i]);
    tag[0] ^= 1;
    TEST_ASSERT_NOT_EQUAL(0, p4crypto_unwrap_key(kek, nonce, out, sizeof(out), tag, dek));
}
