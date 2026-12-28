/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_shell_key_fifo.c
 * @brief Unit tests for the HID key-event FIFO (shell_key_fifo.c).
 *
 * The FIFO is the ordering point between the USB/BLE key task and the LVGL
 * task. A burst must come out oldest-first (a password must not be scrambled),
 * wrap around the ring, drop rather than overwrite when full, and report its
 * count. Pure RAM: no LVGL, display or radio needed.
 */

#include "unity.h"
#include "shell_key_fifo.h"

#include <string.h>

void test_shell_key_fifo_empty(void)
{
    shell_key_fifo_t fifo;
    shell_key_event_t ev;

    memset(&fifo, 0, sizeof(fifo));
    TEST_ASSERT_EQUAL_UINT16(0, shell_key_fifo_count(&fifo));
    TEST_ASSERT_FALSE(shell_key_fifo_pop(&fifo, &ev));
    TEST_ASSERT_FALSE(shell_key_fifo_pop(NULL, &ev));
    TEST_ASSERT_EQUAL_UINT16(0, shell_key_fifo_count(NULL));
}

void test_shell_key_fifo_order(void)
{
    /* The regression this FIFO exists for: a fast burst must drain in the
     * order it arrived, never reversed. */
    shell_key_fifo_t fifo;
    shell_key_event_t ev;
    const char *word = "abcdefghij";
    size_t i;

    memset(&fifo, 0, sizeof(fifo));
    for (i = 0; word[i] != '\0'; i++) {
        TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, (uint8_t)word[i], 0));
    }
    TEST_ASSERT_EQUAL_UINT16(10, shell_key_fifo_count(&fifo));

    for (i = 0; word[i] != '\0'; i++) {
        TEST_ASSERT_TRUE(shell_key_fifo_pop(&fifo, &ev));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)word[i], ev.key_code);
        TEST_ASSERT_EQUAL_UINT8(0, ev.modifiers);
    }
    TEST_ASSERT_EQUAL_UINT16(0, shell_key_fifo_count(&fifo));
    TEST_ASSERT_FALSE(shell_key_fifo_pop(&fifo, &ev));
}

void test_shell_key_fifo_modifiers(void)
{
    shell_key_fifo_t fifo;
    shell_key_event_t ev;

    memset(&fifo, 0, sizeof(fifo));
    TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, 0x1E, 0x02)); /* Shift+1 = '!' */
    TEST_ASSERT_TRUE(shell_key_fifo_pop(&fifo, &ev));
    TEST_ASSERT_EQUAL_UINT8(0x1E, ev.key_code);
    TEST_ASSERT_EQUAL_UINT8(0x02, ev.modifiers);
}

void test_shell_key_fifo_wrap(void)
{
    shell_key_fifo_t fifo;
    shell_key_event_t ev;
    int i;

    memset(&fifo, 0, sizeof(fifo));
    for (i = 0; i < 5; i++) {
        TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, (uint8_t)(0x10 + i), 0));
    }
    for (i = 0; i < 3; i++) {
        TEST_ASSERT_TRUE(shell_key_fifo_pop(&fifo, &ev));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)(0x10 + i), ev.key_code);
    }
    /* head is now 3; push enough to wrap past CAPACITY */
    for (i = 0; i < (int)SHELL_KEY_FIFO_CAPACITY - 2; i++) {
        TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, (uint8_t)(0x30 + i), 0));
    }
    TEST_ASSERT_EQUAL_UINT16(SHELL_KEY_FIFO_CAPACITY, shell_key_fifo_count(&fifo));

    TEST_ASSERT_TRUE(shell_key_fifo_pop(&fifo, &ev));
    TEST_ASSERT_EQUAL_UINT8(0x13, ev.key_code); /* 4th of the first run */
    TEST_ASSERT_TRUE(shell_key_fifo_pop(&fifo, &ev));
    TEST_ASSERT_EQUAL_UINT8(0x14, ev.key_code); /* 5th of the first run */
}

void test_shell_key_fifo_full(void)
{
    shell_key_fifo_t fifo;
    shell_key_event_t ev;
    int i;

    memset(&fifo, 0, sizeof(fifo));
    for (i = 0; i < (int)SHELL_KEY_FIFO_CAPACITY; i++) {
        TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, (uint8_t)i, 0));
    }
    /* Full: the new event is dropped, the oldest is kept. */
    TEST_ASSERT_FALSE(shell_key_fifo_push(&fifo, 0xAA, 0));
    TEST_ASSERT_EQUAL_UINT16(SHELL_KEY_FIFO_CAPACITY, shell_key_fifo_count(&fifo));

    TEST_ASSERT_TRUE(shell_key_fifo_pop(&fifo, &ev));
    TEST_ASSERT_EQUAL_UINT8(0, ev.key_code);
    TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, 0xAA, 0));
    TEST_ASSERT_EQUAL_UINT16(SHELL_KEY_FIFO_CAPACITY, shell_key_fifo_count(&fifo));
}

void test_shell_key_fifo_reset(void)
{
    shell_key_fifo_t fifo;
    shell_key_event_t ev;

    memset(&fifo, 0, sizeof(fifo));
    TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, 0x04, 0));
    TEST_ASSERT_TRUE(shell_key_fifo_push(&fifo, 0x05, 0));
    shell_key_fifo_reset(&fifo);
    TEST_ASSERT_EQUAL_UINT16(0, shell_key_fifo_count(&fifo));
    TEST_ASSERT_FALSE(shell_key_fifo_pop(&fifo, &ev));
    shell_key_fifo_reset(NULL);
}

void test_shell_key_fifo_null(void)
{
    TEST_ASSERT_FALSE(shell_key_fifo_push(NULL, 0x04, 0));
    TEST_ASSERT_FALSE(shell_key_fifo_pop(NULL, NULL));
    shell_key_fifo_reset(NULL);
}
