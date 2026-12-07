/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_shell_history.c
 * @brief Unit tests for the shell command history.
 *
 * Tests shell_store_command_history() and shell_recall_history()
 * from components/shell/shell.c.
 */

#include "unity.h"
#include "shell.h"
#include <string.h>

/* ========================================================================
 * SHELL HISTORY STORE TESTS
 * ======================================================================== */

void test_shell_history_store(void)
{
    shell_history_clear();
    shell_store_command_history("help");
    TEST_ASSERT_EQUAL(1, shell_history_get_count());
    TEST_ASSERT_EQUAL_STRING("help", shell_history_get(0));
}

void test_shell_history_recall(void)
{
    shell_history_clear();
    shell_store_command_history("alpha");
    shell_store_command_history("beta");
    shell_recall_history(-1);
    shell_recall_history(1);
    TEST_ASSERT_EQUAL(2, shell_history_get_count());
    TEST_ASSERT_EQUAL_STRING("alpha", shell_history_get(0));
    TEST_ASSERT_EQUAL_STRING("beta", shell_history_get(1));
}

/* ========================================================================
 * SHELL HISTORY PASSWORD MASK TESTS
 * ======================================================================== */

void test_shell_history_password_mask(void)
{
    /* Order-independent: clear the history the previous cases left behind. */
    shell_history_clear();
    /* Store a wifi connect command with password */
    shell_store_command_history("wifi connect MyWiFi secret123");

    /* Store a wifi connect without password */
    shell_store_command_history("wifi connect MyWiFi");

    /* Store a regular command */
    shell_store_command_history("help");

    TEST_ASSERT_EQUAL(3, shell_history_get_count());
    /* The history store masks sensitive commands (shell_core.c:789), so the
     * recall buffer holds the masked form - see shell.h and command.md. */
    TEST_ASSERT_EQUAL_STRING("wifi connect MyWiFi ********", shell_history_get(0));
    TEST_ASSERT_EQUAL_STRING("wifi connect MyWiFi", shell_history_get(1));
    TEST_ASSERT_EQUAL_STRING("help", shell_history_get(2));
}

/* ========================================================================
 * TRANSCRIPT COMMAND FORMATTING TESTS
 * ======================================================================== */

void test_shell_format_command_masks_password(void)
{
    char output[128];

    shell_format_command_for_transcript("wifi connect MyWiFi secret123", output, sizeof(output));
    TEST_ASSERT_EQUAL_STRING("wifi connect MyWiFi ********", output);
    TEST_ASSERT_NULL(strstr(output, "secret123"));
}

void test_shell_format_command_passthrough(void)
{
    char output[128];

    /* Commands without a password argument are passed through unchanged. */
    shell_format_command_for_transcript("dir sd:/logs", output, sizeof(output));
    TEST_ASSERT_EQUAL_STRING("dir sd:/logs", output);

    shell_format_command_for_transcript("wifi connect MyWiFi", output, sizeof(output));
    TEST_ASSERT_EQUAL_STRING("wifi connect MyWiFi", output);
}

void test_shell_format_command_handles_null(void)
{
    char output[32];

    shell_format_command_for_transcript(NULL, output, sizeof(output));
    TEST_ASSERT_EQUAL_STRING("", output);
}
