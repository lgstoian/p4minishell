/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file applib_time.c
 * @module applib
 * @layer app
 * @domain app
 * @provides monotonic milliseconds and microseconds from the ONE esp_timer
 * @status stable
 * @test tools/host_audio_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Time helpers backed by the existing esp_timer owner (no second core).
 *
 * app_now_ms() used to live in applib.c; it moved here unchanged so the
 * microsecond accessor and the millisecond accessor share one clock source and
 * can be compiled together by the hardware-free clock gate.
 */

#include "applib_time.h"

#include "esp_timer.h"

int64_t app_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

uint64_t app_now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}
