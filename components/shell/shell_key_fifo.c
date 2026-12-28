/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file shell_key_fifo.c
 * @brief Bounded HID key-event FIFO (see shell_key_fifo.h).
 *
 * @module shell
 * @layer shell
 * @domain core
 * @provides bounded HID key-event FIFO (push/pop/count/reset)
 * @status stable
 * @test test/main/test_shell_key_fifo.c
 * @hard-rule no LVGL, display, USB or board BSP in this file
 */

#include "shell_key_fifo.h"

#include <stddef.h>

void shell_key_fifo_reset(shell_key_fifo_t *fifo)
{
    if (fifo == NULL) {
        return;
    }
    fifo->head = 0;
    fifo->count = 0;
}

bool shell_key_fifo_push(shell_key_fifo_t *fifo, uint8_t key_code, uint8_t modifiers)
{
    uint16_t tail;

    if (fifo == NULL || fifo->count >= SHELL_KEY_FIFO_CAPACITY) {
        return false;
    }
    tail = (uint16_t)((fifo->head + fifo->count) % SHELL_KEY_FIFO_CAPACITY);
    fifo->items[tail].key_code = key_code;
    fifo->items[tail].modifiers = modifiers;
    fifo->count++;
    return true;
}

bool shell_key_fifo_pop(shell_key_fifo_t *fifo, shell_key_event_t *out)
{
    if (fifo == NULL || fifo->count == 0) {
        return false;
    }
    if (out != NULL) {
        *out = fifo->items[fifo->head];
    }
    fifo->head = (uint16_t)((fifo->head + 1u) % SHELL_KEY_FIFO_CAPACITY);
    fifo->count--;
    return true;
}

uint16_t shell_key_fifo_count(const shell_key_fifo_t *fifo)
{
    return (fifo == NULL) ? 0 : fifo->count;
}
