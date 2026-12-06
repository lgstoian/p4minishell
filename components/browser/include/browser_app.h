/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_app.h
 * @module browser
 * @layer ui
 * @domain ui
 * @provides the browser modal app surface (editor design language)
 * @status experimental
 * @test tools/host_browser_app_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief The browser as a first-class modal app.
 *
 * Modeled on the editor surface (components/editor/editor.c): one
 * modal_surface_t on the shared runtime, `abort_cancels = false` and an exit
 * confirmation, with the address bar on row 1, the page on rows 2..24 and the
 * status row on row 25. Input goes through the ONE modal/TUI path (USB/serial
 * hooks, tui_raw_input_subscribe, tui_tap_add / tui_widgets_route_tap,
 * modal_chord_push); no private input loop is created. All page work is the
 * browser engine's (browser_engine.h) — this file adds chrome and routing only.
 */

#ifndef P4MINISHELL_BROWSER_APP_H
#define P4MINISHELL_BROWSER_APP_H

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Bound for the app tab table (the engine owns the real tab table). */
#ifndef P4_CONFIG_BROWSER_TAB_MAX
#define P4_CONFIG_BROWSER_TAB_MAX 8
#endif
#define BROWSER_APP_TAB_MAX P4_CONFIG_BROWSER_TAB_MAX

/** Run the browser modal app on the shared runtime.
 *  @param url initial URL/path (may be NULL for a blank start)
 *  @param errorlevel receives the command errorlevel (0 on clean exit)
 *  @return ESP_OK when the session ran, or an error code. */
esp_err_t browser_app_run(const char *url, int *errorlevel);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_BROWSER_APP_H */
