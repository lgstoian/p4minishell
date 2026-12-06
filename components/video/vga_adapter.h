/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file vga_adapter.h
 * @module video
 * @layer leaf
 * @domain media
 * @provides one opt-in image -> 320x200 indexed canvas seam for app surfaces
 * @status experimental
 * @test tools/host_video_gate.py
 * @hard-rule ai-context.md#hard-rules
 * @brief Shared, opt-in bridge from the ONE image decoder to the ONE VGA quantiser.
 *
 * Every app surface that offers a 256-colour preview calls this seam. It owns
 * no decoder, no palette and no surface type: bytes go through
 * imagefile_decode_fit() (the ONE decoder), pixels go through
 * gfx_vga_blit_rgb565() (the ONE quantiser) into a bounded indexed
 * gfx_surface_t supplied by components/gfx. Nothing here runs unless a caller
 * explicitly opts in, so every default RGB565 / TUI / ANSI path stays
 * byte-identical.
 *
 * The returned surface is still an ordinary gfx_surface_t: gfx_vga_init()
 * attaches the indexed VRAM and palette to the same px buffer, so there is one
 * raster and one present path (`gfx show`), never a second renderer.
 */
#ifndef P4MINISHELL_VGA_ADAPTER_H
#define P4MINISHELL_VGA_ADAPTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"
#include "p4minishell_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Max bytes handed to the ONE decoder for an opt-in preview. */
#ifndef P4_CONFIG_VGA_PREVIEW_MAX_BYTES
#define P4_CONFIG_VGA_PREVIEW_MAX_BYTES P4_CONFIG_IMAGE_MAX_BYTES
#endif

/**
 * Decode @p bytes through the ONE imagefile decoder, fit to @p max_w x
 * @p max_h, then quantise into a freshly allocated indexed canvas.
 * @p out receives a gfx_surface_t with vga_mode set; the caller must release
 * it with vga_adapter_free(). Returns false (leaving @p out cleared) on an
 * unsupported image, an allocation failure or a missing VGA core.
 */
bool vga_adapter_decode(const uint8_t *bytes, size_t len,
                        int max_w, int max_h, gfx_surface_t *out);

/** True only for a live indexed canvas (the red-canary guard for gates). */
bool vga_adapter_is_indexed(const gfx_surface_t *s);

/** Expand the whole indexed VRAM to px after a palette edit. */
void vga_adapter_refresh(gfx_surface_t *s);

/** Release the indexed canvas and its RGB565 shadow (NULL-safe). */
void vga_adapter_free(gfx_surface_t *s);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_VGA_ADAPTER_H */
