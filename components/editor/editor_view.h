/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file editor_view.h
 * @brief LVGL surface for the P4MiniShell editor.
 *
 * Renders an editor_doc_t as syntax-coloured rows inside a scrollable
 * container, draws a block cursor and a selection overlay, and routes touch
 * (tap to move the caret, drag to select) and OSK/USB keys into the document.
 * The view is modal: while open it owns the transcript region and the input
 * row becomes a status bar.
 *
 * This header deliberately includes no LVGL header: the document model and the
 * pure OSK label table (editor_doc.c) are compiled for the host unit-test lane,
 * and the tests include this file for editor_osk_key_from_label().
 */

#ifndef P4MINISHELL_EDITOR_VIEW_H
#define P4MINISHELL_EDITOR_VIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "editor.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Open the modal editor view for @p doc. Must run on the LVGL task.
 * @return true on success.
 */
bool editor_view_open(editor_doc_t *doc, editor_control_t *control);

/** Close the modal editor view and release its widgets. LVGL task. */
void editor_view_close(void);

/**
 * Opt-in 256-colour preview strip: decode @p bytes through the ONE imagefile
 * decoder, quantise through gfx_vga_blit_rgb565(), and pin the resulting
 * indexed canvas to the bottom of the editor surface. No-op (false) when the
 * view is closed or the image cannot be decoded. Text editing, spans and
 * modal geometry are unchanged; the strip is removed on close.
 */
bool editor_view_set_vga_preview(const uint8_t *bytes, size_t len);

/** Remove and release the opt-in preview strip (idempotent). */
void editor_view_clear_vga_preview(void);

/** Whether the editor view is currently open. */
bool editor_view_is_open(void);

/** Snapshot of the open editor's document state (for `ui state` and tests). */
typedef struct {
    bool open;
    bool modified;
    bool preview;
    bool wrap;
    bool focus;
    bool spell;
    bool readonly;
    size_t cursor_row;
    size_t cursor_col;
    size_t line_count;
    char path[P4_CONFIG_SD_PATH_BYTES];
} editor_view_state_t;

/** Fill @p out with the current editor state (zeroed when closed). */
void editor_view_get_state(editor_view_state_t *out);

/** Whether the rendered Markdown preview is showing (read-only). */
bool editor_view_is_preview(void);

/** Whether focus / typewriter mode is active. */
bool editor_view_is_focus(void);

/** Live-update the cursor blink period of an open editor (0 = steady).
 * No-op unless open. Takes the port lock. */
void editor_view_set_blink_ms(uint32_t blink_ms);

/** Rebuild open editor spans with current fonts after a font switch.
 * No-op unless open (spans re-resolve per rebuild). */
void editor_view_refresh_fonts(void);

/** Re-flow the open editor after a rotation/resolution change (re-measures
 *  wrapped rows against the new surface width, keeps the cursor visible).
 *  No-op unless open; takes the port lock. */
void editor_view_reflow(void);

/**
 * Handle a USB key press routed to the editor. Runs on the LVGL task.
 * @return true when the key was consumed by the editor.
 */
bool editor_view_handle_usb_key(uint8_t key_code, uint8_t modifiers, char ascii);

/* Coalesce the per-key rebuild for a run of inserted characters (a serial line
 * types a whole line). Rebuilding per character in the LVGL task starved IDLE
 * and tripped the task watchdog on a large document (bugs.md V8). */
void editor_view_batch_begin(void);
void editor_view_batch_end(void);

/**
 * Handle an on-screen keyboard button label routed to the editor.
 * Runs on the LVGL task. @p label is the button text (e.g. "a", "1#",
 * LV_SYMBOL_BACKSPACE, ...).
 * @return true when the key was consumed by the editor.
 */
bool editor_view_handle_osk(const char *label);

/**
 * Map an editor OSK command label ("Save", "WdL", "Open", ...) to its
 * editor_key_t. Pure string matching (no LVGL side effects), so unit tests
 * and the surface share one table. Symbols, mode buttons, and single
 * characters are handled elsewhere and return false here.
 * @return true with @p out set when @p label names an editor command.
 */
bool editor_osk_key_from_label(const char *label, editor_key_t *out);

/** Notify the editor that the document was saved (update the status bar). */
void editor_view_notify_saved(bool ok);

/** lv_async_call trampoline for editor_view_notify_saved(). */
void editor_view_notify_saved_cb(void *user_data);

/** Notify the editor that the document was reloaded (rebuild + status). */
void editor_view_notify_reloaded(bool ok);

/** lv_async_call trampoline for editor_view_notify_reloaded(). */
void editor_view_notify_reloaded_cb(void *user_data);

/** Notify the editor that another file was opened (rebuild + status). */
void editor_view_notify_opened(bool ok);

/** lv_async_call trampoline for editor_view_notify_opened(). */
void editor_view_notify_opened_cb(void *user_data);

/** Notify the editor that a spell learn/forget finished (rebuild + status). */
void editor_view_notify_spell(bool ok);

/** lv_async_call trampoline for editor_view_notify_spell(). */
void editor_view_notify_spell_cb(void *user_data);

/** Learn a word into the user dictionary via the worker (SD-safe).
 *  @p word NULL learns the word under the cursor. Safe from any task. */
void editor_view_spell_learn(const char *word);

/** Forget a word from the user dictionary via the worker. */
void editor_view_spell_forget(const char *word);

/** Ignore a word for this session (memory-only, immediate). @p word NULL
 *  ignores the word under the cursor. */
void editor_view_spell_ignore(const char *word);

/** Show user/base dictionary counts on the status bar. */
void editor_view_spell_list(void);

/** Scroll the editor surface vertically by @p pixels (mouse wheel). */
void editor_view_scroll_by(int32_t pixels);

/** Request a quit even while the view is still opening (LVGL task). */
void editor_view_set_quit_requested(void);

/** Request a save even while the view is still opening (LVGL task). */
void editor_view_set_save_requested(void);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_EDITOR_VIEW_H */
