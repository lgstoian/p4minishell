/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#include "unity.h"
#include "vault.h"
#include "p4minishell_config.h"

#include <string.h>

void test_vault_generate_password_shape(void)
{
    char buf[P4_CONFIG_VAULT_GEN_MAX_LEN + 1];
    size_t len = 24;

    memset(buf, 0, sizeof(buf));
    TEST_ASSERT_EQUAL(ESP_OK, vault_generate_password(buf, sizeof(buf), len));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)len, (uint32_t)strlen(buf));
    for (size_t i = 0; i < len; i++) {
        TEST_ASSERT_TRUE(buf[i] >= 33 && buf[i] <= 126);
    }
}

void test_vault_generate_password_clamps(void)
{
    char buf[P4_CONFIG_VAULT_GEN_MAX_LEN + 1];

    memset(buf, 0, sizeof(buf));
    TEST_ASSERT_EQUAL(ESP_OK, vault_generate_password(buf, sizeof(buf), 999999));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)P4_CONFIG_VAULT_GEN_MAX_LEN, (uint32_t)strlen(buf));
}

void test_vault_locked_guards(void)
{
    vault_record_t rec;
    vault_entry_info_t info[1];
    size_t count = 0;
    uint32_t id = 0;

    vault_close();
    TEST_ASSERT_FALSE(vault_is_open());

    memset(&rec, 0, sizeof(rec));
    strcpy(rec.name, "example");
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, vault_add(&rec, &id));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, vault_get("example", &rec));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, vault_list(info, 1, &count));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, vault_rm("example"));
}

void test_vault_argument_validation(void)
{
    vault_record_t rec;
    uint32_t id = 0;

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, vault_add(NULL, &id));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, vault_get(NULL, &rec));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, vault_rm(NULL));
}
