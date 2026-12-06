/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/** @file host_js_bridge.h
 *  @brief Honest host-only seams for the real JS engine (never a firmware image).
 */
#ifndef P4_HOST_JS_BRIDGE_H
#define P4_HOST_JS_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct JSContext;

/** Install the fixture-backed `fetch` global on the one host QuickJS context.
 *  Bodies are read from <fixture_root>/bodies/<name>.txt; a missing body
 *  rejects the Promise instead of faking a successful response. */
void host_js_install_fetch(struct JSContext *ctx, const char *fixture_root);

/** Console output from console.log/warn/error is captured here (real text,
 *  never a "success" stub). */
const char *host_js_console_text(void);
void host_js_console_clear(void);

/** FNV-1a over the RGBA bytes of a canvas snapshot, lowercase hex. */
void host_js_digest_hex(const uint8_t *rgba, int bytes, char *out, size_t out_size);

#endif
