/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * Host-only stub for the one CGA palette provider used by gfx.c. */
#ifndef P4_HOST_STUB_ANSI_H
#define P4_HOST_STUB_ANSI_H

#include <stdint.h>

uint32_t ansi_cga_color(uint8_t index);

#endif
