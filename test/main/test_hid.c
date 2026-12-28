/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_hid.c
 * @brief Unit tests for the shared HID typing map and sink registry.
 */

#include "unity.h"
#include "hid_type.h"

#include <string.h>

static char s_last[32];

static esp_err_t test_sink(const char *text)
{
    snprintf(s_last, sizeof(s_last), "%s", text);
    return ESP_OK;
}

void test_hid_ascii_letters(void)
{
    hid_type_key_t key;

    TEST_ASSERT_TRUE(hid_ascii_to_key('a', &key));
    TEST_ASSERT_EQUAL_UINT8(0x04, key.keycode);
    TEST_ASSERT_EQUAL_UINT8(0x00, key.modifiers);

    TEST_ASSERT_TRUE(hid_ascii_to_key('z', &key));
    TEST_ASSERT_EQUAL_UINT8(0x1D, key.keycode);

    TEST_ASSERT_TRUE(hid_ascii_to_key('A', &key));
    TEST_ASSERT_EQUAL_UINT8(0x04, key.keycode);
    TEST_ASSERT_EQUAL_UINT8(0x02, key.modifiers);
}

void test_hid_ascii_digits(void)
{
    hid_type_key_t key;

    TEST_ASSERT_TRUE(hid_ascii_to_key('1', &key));
    TEST_ASSERT_EQUAL_UINT8(0x1E, key.keycode);
    TEST_ASSERT_TRUE(hid_ascii_to_key('9', &key));
    TEST_ASSERT_EQUAL_UINT8(0x26, key.keycode);
    TEST_ASSERT_TRUE(hid_ascii_to_key('0', &key));
    TEST_ASSERT_EQUAL_UINT8(0x27, key.keycode);
}

void test_hid_ascii_shifted_symbols(void)
{
    hid_type_key_t key;

    TEST_ASSERT_TRUE(hid_ascii_to_key('!', &key));
    TEST_ASSERT_EQUAL_UINT8(0x1E, key.keycode);
    TEST_ASSERT_EQUAL_UINT8(0x02, key.modifiers);
    TEST_ASSERT_TRUE(hid_ascii_to_key('@', &key));
    TEST_ASSERT_EQUAL_UINT8(0x1F, key.keycode);
    TEST_ASSERT_TRUE(hid_ascii_to_key('?', &key));
    TEST_ASSERT_EQUAL_UINT8(0x38, key.keycode);
    TEST_ASSERT_EQUAL_UINT8(0x02, key.modifiers);
}

void test_hid_ascii_unsupported(void)
{
    hid_type_key_t key;

    TEST_ASSERT_FALSE(hid_ascii_to_key(0x01, &key));
    TEST_ASSERT_FALSE(hid_ascii_to_key(0x7F, &key));
}

void test_hid_registry(void)
{
    hid_type_register("test", test_sink);
    TEST_ASSERT_EQUAL(ESP_OK, hid_type_select("test"));
    TEST_ASSERT_EQUAL_STRING("test", hid_type_active());
    TEST_ASSERT_EQUAL(ESP_OK, hid_type_text("hello"));
    TEST_ASSERT_EQUAL_STRING("hello", s_last);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, hid_type_select("nope"));
}
