/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * Host-only stub: compile-time constants read by components/gfx/gfx.c and
 * components/ansi/ansi.c. The ANSI theme values mirror the shipped config so
 * ansi.c compiles unchanged; the classic 16-colour CGA table is a static
 * literal in ansi.c and is NOT taken from this file. */
#ifndef P4_HOST_STUB_CONFIG_H
#define P4_HOST_STUB_CONFIG_H

#define P4_CONFIG_GFX_FONT_EXTENDED 1

/* VGA core constants (appended to the shipped config by the core track). */
#ifndef P4_CONFIG_VGA_W
#define P4_CONFIG_VGA_W 320
#endif
#ifndef P4_CONFIG_VGA_H
#define P4_CONFIG_VGA_H 200
#endif
#ifndef P4_CONFIG_VGA_PALETTE_ENTRIES
#define P4_CONFIG_VGA_PALETTE_ENTRIES 256
#endif
#ifndef P4_CONFIG_VGA_MAX_SCALE
#define P4_CONFIG_VGA_MAX_SCALE 3
#endif

/* Only needed so the real ansi.c translation unit links; ansi_init() is never
 * called by the indexed-canvas harness. */
#define P4_CONFIG_ANSI_DEFAULT_FG            0xCCCCCC
#define P4_CONFIG_ANSI_DEFAULT_BG            0x012456
#define P4_CONFIG_ANSI_BLACK                 0x0C0C0C
#define P4_CONFIG_ANSI_RED                   0xC50F1F
#define P4_CONFIG_ANSI_GREEN                 0x13A10E
#define P4_CONFIG_ANSI_YELLOW                0xC19C00
#define P4_CONFIG_ANSI_BLUE                  0x0037DA
#define P4_CONFIG_ANSI_MAGENTA               0x881798
#define P4_CONFIG_ANSI_CYAN                  0x3A96DD
#define P4_CONFIG_ANSI_WHITE                 0xCCCCCC
#define P4_CONFIG_ANSI_BRIGHT_BLACK          0x767676
#define P4_CONFIG_ANSI_BRIGHT_RED            0xE74856
#define P4_CONFIG_ANSI_BRIGHT_GREEN          0x16C60C
#define P4_CONFIG_ANSI_BRIGHT_YELLOW         0xF9F1A5
#define P4_CONFIG_ANSI_BRIGHT_BLUE           0x3B78FF
#define P4_CONFIG_ANSI_BRIGHT_MAGENTA        0xB4009E
#define P4_CONFIG_ANSI_BRIGHT_CYAN           0x61D6D6
#define P4_CONFIG_ANSI_BRIGHT_WHITE          0xF2F2F2

#define P4_CONFIG_PS_COLOR_PREFIX            97
#define P4_CONFIG_PS_COLOR_PATH              93
#define P4_CONFIG_PS_COLOR_SUFFIX            97
#define P4_CONFIG_PS_COLOR_ERROR             91
#define P4_CONFIG_PS_COLOR_WARNING           93
#define P4_CONFIG_PS_COLOR_SUCCESS           92
#define P4_CONFIG_PS_COLOR_INFO              96
#define P4_CONFIG_PS_COLOR_STRING            33
#define P4_CONFIG_PS_COLOR_NUMBER            95
#define P4_CONFIG_PS_COLOR_PATH_VALUE        36
#define P4_CONFIG_PS_COLOR_PROMPT            97

#endif
