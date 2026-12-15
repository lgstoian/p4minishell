# P4MiniShell Editor Guide

> **Looking for the full reference?** See
> [tutorial_edit.md](tutorial_edit.md) — the complete tutorial covering every
> `edit` feature, edge case, keyboard/serial cheat sheets, and a line-number
> gutter guide. This file is the quick overview.

> **Current source build (v1.7.6):** verified on both boards (unit 864/0/2;
> editor suite green; V8 chunked rebuild + V26 save-during-pass fixed and
> hardware-verified). The editor was last hardware-verified on COM3/COM6 in
> the v1.7.3 session (ESP-IDF v5.5.6). The editor is one of 13 modal surfaces on the shared runtime (the 12
> ready-made `dialog`, `list`, `ask`, `browse`, `view`, `hexview`, `image`, `form`, `form-ex`,
> `picker`, `progress` and browser `html` surfaces, plus the editor) and shares the 100x30 transcript region;
> the TUI cell buffer (`components/tui/`), the `draw` verbs, and the `gfx`
> RGB565 canvas are sibling surfaces.

The `edit` command opens a modal, touch-first text editor that can create and
modify any text file on the SD card — batch scripts, `.txt`, `.sys`, config
files, or any other extension. It is modelled on the classic DOS EDIT
program: full-screen inline editing, a line-number gutter, a current-line
highlight, text selection, cut/copy/paste, find and replace, and a status bar
that always shows where you are.

Everything works from the on-screen touch keyboard, any physical keyboard (USB
HID, a connected Bluetooth HID keyboard, or the M5Stack Tab5 keyboard - all of
which auto-hide the on-screen keyboard), or the serial console.

---

## Opening the editor

```
edit <path>          Opens the file (creates it if it does not exist)
edit                 Opens an unnamed scratch buffer
```

Paths are resolved against the current directory, exactly like `type` or
`copy`. The editor loads the file into RAM (up to
`P4_CONFIG_EDITOR_MAX_BYTES` / `P4_CONFIG_EDITOR_MAX_LINES`). If the file is
larger than those limits the editor refuses to open it and reports an error
instead of silently truncating it.

While the editor is open the shell is paused: the transcript region becomes
the editor surface (exactly the same size as the normal shell transcript), the
input row becomes a status bar, and every input source (USB, touch, serial)
drives the editor. Quitting returns you to the shell. The on-screen keyboard
stays at the bottom of the screen exactly as it does in the shell, and it opens
directly on the **Nav** page so every editor button is reachable by touch from
the first frame; `abc` returns to the letters page for typing.

## Editing basics

| Action | Touch keyboard | USB keyboard | Serial console |
|--------|----------------|--------------|----------------|
| Type text | letter keys | letter keys | any line of text |
| Move caret | tap the text | arrow keys | — |
| Page up / down | `PgUp` / `PgDn` | `PageUp` / `PageDown` | — |
| Start / end of line | `Home` / `End` | `Home` / `End` | — |
| Start / end of file | — | `Ctrl+Home` / `Ctrl+End` | — |
| Word left / right | — | `Ctrl+Left` / `Ctrl+Right` | — |
| New line | `Enter` | `Enter` | any line of text |
| Backspace | backspace key | `Backspace` | — |
| Delete forward | `Del` | `Delete` | — |
| Tab (to next stop) | `Tab` | `Tab` | — |
| Insert / overwrite | `Ins` | `Insert` | — |
| Delete whole line | — | `Ctrl+Y` | — |
| Delete to end of line | — | `Ctrl+Shift+End` | — |

The status bar shows the file name, an asterisk when the file has unsaved
changes, the cursor position (`Ln n, Col n`) and the current mode
(`INS` insert / `OVR` overwrite). Overwrite mode replaces the character under
the caret; insert mode pushes the rest of the line right.

A **line-number gutter** on the left shows each line's 1-based number
(right-aligned, `P4_CONFIG_EDITOR_LINE_NUMBER_WIDTH_CHARS` digits) and the
cursor's current line is softly highlighted. The text column therefore starts
just past the gutter; `Go to line` (`Ctrl+G` / `\g` / the nav-page `Goto`)
pairs naturally with it for jumping around long files.

Tabs are expanded to the next tab stop (`P4_CONFIG_EDITOR_TAB_WIDTH`, default
4) so the caret lands on a visual tab stop exactly as it does in DOS EDIT.
Files keep every byte: tabs, 8-bit characters, and the original CRLF vs LF
line-ending style are preserved on save.

## Selection, cut / copy / paste

| Action | Touch keyboard | USB keyboard |
|--------|----------------|--------------|
| Select | long-press then drag over the text | `Shift` + arrow keys |
| Select all | — | `Ctrl+A` |
| Copy | — | `Ctrl+C` |
| Cut | — | `Ctrl+X` |
| Paste | — | `Ctrl+V` |

Selected text is highlighted with a background overlay. Copy and cut use the
same RAM clipboard as the shell's `clip` / `paste` commands, so text you copy
in the editor can be pasted at the shell prompt and vice-versa. Pasting a
multi-line block inserts every line; the EOL style of the pasted text is
converted to the file's own style automatically.

## Find and Replace

The editor has DOS-EDIT style search built into the status bar:

| Action | Touch keyboard | USB keyboard | Serial console |
|--------|----------------|--------------|----------------|
| Find | `Find` | `Ctrl+F` | `\f` |
| Repeat find (next) | `Next` | `F3` | — |
| Replace | `Rep` | `Ctrl+H` | — |
| Go to line | `Goto` | `Ctrl+G` | — |

**Find**: press `Ctrl+F`, type the search text (it appears in the status bar
with a trailing cursor), then press `Enter`. The caret jumps to the next
match, wrapping around the document. Press `F3` (or `Enter` while the search
is still active) to jump to the next match. `Esc` cancels the search.
Search is case-insensitive by default
(`P4_CONFIG_EDITOR_FIND_CASE_SENSITIVE`, default off).

**Replace**: press `Ctrl+H`, type the text to find, `Enter`, then the
replacement text, `Enter`. The first match is replaced and the status bar
reports it. Press `Enter` again to replace the next match; `Esc` stops.
Each replacement is a separate undo step, so you can undo them one at a time.

**Go to line**: press `Ctrl+G`, type the line number, `Enter`. The caret jumps
to that line. Invalid numbers clamp to the file's first/last line.

## Saving and quitting

| Action | Touch keyboard | USB keyboard | Serial console |
|--------|----------------|--------------|----------------|
| Save | `Save` | `Ctrl+S` or `F2` | `\s` |
| Save As | `SaveAs` | `Ctrl+O` | `\o` |
| Open | `Open` | `F4` | `\open` |
| Quit | `Quit` | `Esc` | `\q` |

- **Save** writes the file back to its original path. An unnamed buffer opens
  the Save-As prompt instead.
- **Save As** prompts for a path (pre-filled with the current one). After a
  successful Save-As the editor's title switches to the new path.
- **Open** switches to another file. It prompts for a path (pre-filled with the
  current one, exactly like Save As); if the buffer has unsaved changes it first
  asks `Open without saving? (Y/N)`. A missing path opens a new empty buffer, so
  `Open` also creates files. A stale Save-As target never follows into the new
  file. When the cursor sits on a link — a markdown `[text](url)` URL
  (highlighted bright cyan + underline, the `SH_LINK` style) or a bare URL/path
  token — the prompt is pre-filled with the link target instead
  (`editor_link_under_cursor()`), so `F4` on a link offers to follow it.
- **Quit** discards the session. If you have unsaved changes the editor asks
  `Quit without saving? (Y/N)` first — press `Y` to discard or `N` to keep
  editing. This guards against losing work by accident.
- A failed save reports `save failed` and your edits stay in memory so you
  can try again. Saves are atomic (temp file + rename): the original is left
  untouched, so there is never a partial destination to remove. A backup of
  the previous version is kept as `<file>.bak`.
- **Autosave** spills a dirty buffer to `sd:/tmp/edit/` every
  `P4_CONFIG_EDITOR_AUTOSAVE_SECS` seconds (default 30, `0` disables). After a
  crash or a discarded quit, `recover` lists the crash files,
  `recover restore <path>` writes one back, and `recover discard <path>` /
  `recover clear` drops them; a successful save deletes its crash file.

## Undo / Redo

| Action | Touch keyboard | USB keyboard | Serial console |
|--------|----------------|--------------|----------------|
| Undo | — | `Ctrl+Z` | `\u` |
| Redo | — | `Ctrl+Shift+Z` | `\r` |

The editor keeps `P4_CONFIG_EDITOR_UNDO_DEPTH` full-document snapshots per
session, so undo works across line splits, pastes, replacements, and even
cross-line edits. Note that DOS EDIT had no undo; this is a bonus.

## Touch keyboard layout

The on-screen keyboard has **six pages** — every editor feature is reachable
from the touch keyboard alone. The editor **opens on the Nav page**:

1. **Letters** (default) — lowercase.
2. **Uppercase** — `ABC`.
3. **Numbers** — digits `0`–`9`.
4. **Symbols** — every printable ASCII character including the shell-critical
   `|`, `^`, `~`, and `` ` ``; its `Nav` button switches to the Nav page.
   When P4_CONFIG_GFX_FONT_EXTENDED=1 (default), the full CP437 range
   0x80-0xFF is also available: box-drawing (┌┐└┘├┤┬┴┼), accented letters
   (ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒ), and symbols (±×÷≈°∙√ⁿ²■).
5. **Nav** — the editor's control page, a uniform 4×6 grid: `Tab`, arrows,
   `Home`/`End`, `PgUp`/`PgDn`, `Del`, `Ins`, `Undo`, `Redo`, `Find`, `Next`
   (repeat find), `Replace`, `ReplAll`, `Case`, `Goto`, `Save`, `SaveAs`,
   `Open`, `Edit` (→ the Edit page), and `abc` (→ letters).
6. **Edit** — enter it with `Edit` on the Nav page, a 3×6 grid: `Copy`, `Cut`,
   `Paste`, `SelAll`, `WordL`/`WordR` (word left/right), `DocTop`/`DocBot`
   (document home/end), `DelLine` (delete line), `DelEOL` (delete to end of
   line), `Reload`, `Quit`, `Preview`, `Comment`, `Match`, `Wrap`, `Focus`,
   `Spell`, `Nav` (→ the Nav page), and `abc`.

Writerdeck additions: `Focus` toggles focus/typewriter mode (hides the header
and keyboard, centres the caret) and `Spell` toggles spellcheck underlines from
`sd:/DICTS/<name>.words`. The status bar shows the live word count (`W n`) and
the `FOCUS` / `SPELL` flags.

When a prompt asks for text (Find, Replace, Go to line, Save As, Open) the
keyboard switches to the letters page automatically; committing or cancelling
the prompt returns it to the Nav page.

In the shell (editor closed) the same pages work for typing commands; the
`Nav`/`Edit` pages are only available while the editor is open. The shell input
row also has a `Tab` button, which performs the same completion as the USB
`Tab` key.

## Serial console

While the editor is open, serial lines feed the editor. A backslash-prefixed
verb controls the editor; any other line is typed as text followed by Enter:

| Verb | Action |
|------|--------|
| `\q` or `\quit` | Quit (confirms when there are unsaved changes) |
| `\s` or `\save` | Save |
| `\o` or `\saveas` | Save As (type the path, then Enter) |
| `\open` | Open another file (type the path, then Enter; F4) |
| `\f` or `\find` | Find (type text, then Enter) |
| `\g` or `\goto` | Go to line (type the number, then Enter) |
| `\u` or `\undo` | Undo |
| `\r` or `\redo` | Redo |
| `\all` or `\replaceall` | Replace all |
| `\c` or `\case` | Toggle case |
| `\b` or `\match` | Jump to matching bracket |
| `\co` or `\comment` | Toggle line comment |
| `\w` or `\wrap` | Toggle word wrap |
| `\l` or `\reload` | Reload from disk |
| `\p` or `\preview` | Toggle preview |
| `\a` or `\selectall` | Select all |
| `\focus` | Toggle focus / typewriter mode (writerdeck) |
| `\spell` | Toggle spellcheck underlines (writerdeck) |
| `\spell-add [word]` | Learn a word into the user dictionary (bare: word under cursor) |
| `\spell-forget <word>` | Remove a learned word (base words stay) |
| `\spell-ignore [word]` | Skip a word for this session only |
| `\spell-list` | Show the user dictionary count |

## Syntax highlighting

Batch files (`.bat` / `.cmd`) are syntax-highlighted with the built-in batch
lexer: green commands, yellow labels, yellow quoted strings, cyan `%VAR%`
expansions and operators, and grey `rem` / `::` comments. Any other extension
is plain white text. Toggle this with
`P4_CONFIG_EDITOR_SYNTAX_BATCH`.

## Editor limits

| Value | Default |
|-------|---------|
| Maximum file size | `P4_CONFIG_EDITOR_MAX_BYTES` (1 MB) |
| Maximum lines | `P4_CONFIG_EDITOR_MAX_LINES` (65536) |
| Undo depth | `P4_CONFIG_EDITOR_UNDO_DEPTH` (64) |
| Undo snapshot byte budget | `P4_CONFIG_EDITOR_UNDO_MAX_BYTES` (4 MB) |
| Undo disabled above | `P4_CONFIG_EDITOR_UNDO_MAX_SNAPSHOT_BYTES` (256 KB) |
| Rendered rows at once | `P4_CONFIG_EDITOR_RENDER_ROWS` (256) |
| Tab width | `P4_CONFIG_EDITOR_TAB_WIDTH` (4) |
| Find / Replace string length | `P4_CONFIG_EDITOR_FIND_BYTES` (128) |

Files beyond the byte/line limits are refused with an error message rather
than truncated, so a save can never silently corrupt them. The document and
its caches are **PSRAM-backed** (the internal DMA heap is only used for a
small SD bounce buffer), and only `P4_CONFIG_EDITOR_RENDER_ROWS` rows are
materialized as LVGL spans at once — larger files scroll through a moving
window, so opening a big file stays responsive. Above the snapshot threshold
undo is unavailable for the session (editing a large file would otherwise copy
the whole document per keystroke); the byte budget bounds undo memory.

Since v1.4.1 the SD bounce buffer falls back from 4 KB to 512/256/128/32-byte
internal DMA blocks when the pool is fragmented; if even 32 bytes do not fit
the load fails gracefully (no LVGL/timer corruption). The blink timer is
persistent (created once, paused on close), and every worker/serial
`lv_async_call` is issued under the recursive LVGL port lock, so editor
sessions can be opened/closed repeatedly after graphics-heavy work.

## Troubleshooting

- **The shell looks empty after a session** — quitting always restores the
  transcript and jumps it back to the newest output. If you had scrolled up,
  re-scroll with `Up`/`Dn` or press any command.
- **`edit` reports "cannot load"** — the file is larger than the editor
  limits, is not a regular file, or the SD card failed to read. Check the file
  size with `dir` and the card with `sd info`.
- **A save reports `save failed`** — the destination was read-only, the card
  is full, or the write was interrupted. The partial file is removed and your
  in-memory edits survive so you can save to a different path with Save As.
- **Esc quits instead of asking** — Esc only asks for confirmation when the
  document has unsaved changes; an unmodified document quits immediately.

## Implementation notes

The editor lives in `components/editor/`:

- `editor.c` — the byte-preserving document model (lines, cursor, selection,
  undo/redo, find/replace, SD load/save) and the worker-task session.
- `editor_view.c` — the LVGL surface: a dedicated span group with syntax
  colours, a block cursor with blink timer, a selection background overlay,
  and the inline status-bar prompt system used by Find/Replace/Go-to/Save-As
  and the quit confirmation.
- `editor_view.h` — the view's public key/OSK/serial entry points.

The editor reuses the transcript container as its surface
(`windows_enter_editor_mode`), hides the shell's span group while it is open,
and restores it on close. Since v0.33.0 the editor is a surface on the shared
modal runtime in `components/modal/`; input routes through the generic
`shell_command_ops_t.modal_*` hooks (`modal_is_active`,
`modal_handle_usb_key`, `modal_handle_serial_line`), the same ops-table
pattern used by `dialog`, `list`, and `ask`.

> **Note:** `edit` is one of the surfaces on the shared modal runtime, alongside
> the 12 ready-made ones (`dialog`, `list`, `ask`, `browse`/`filebrowser`,
> `view`, `hexview`, `image`, `form`, `form-ex`, `picker`, `progress`, `html`).
> The TUI cell buffer (`components/tui/`) and the `gfx` RGB565 canvas are
> separate surfaces reached through the `draw`/`gfx` batch verbs; all render
> into the live transcript region (100x30) via
> `windows_enter_tui_mode`/`windows_refresh_tui_surface`, and `draw fullscreen`/
> `tui fullscreen` hide the header via `windows_set_fullscreen`.

