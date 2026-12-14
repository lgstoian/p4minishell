# P4MiniShell — v1.7.2

**The complete bug-fix release.** Every entry in `bugs.md` is now in a closed
state — nothing is left open.

## Fixed

- **Empty PIM store answered with text, not a frame (V4).** `pim get db` /
  `pim get alarms` returned before the transfer when the store was empty, so a
  host pull never received a PIMX frame and `full-image` reported a sync
  failure. The empty store now streams an empty PIMX frame (header + CRC), the
  host accepts size 0, and a `full-image` board baseline runs CLEAN.
- **P4Sync status parsing of prompt-glued lines.** `sync.proto` is legally
  printed on the prompt's line (`PS /sdcard> sync.proto: ...`); the parser now
  strips glued prompt prefixes like every other console parser, so the
  handshake no longer reports `device=None`.
- **P4Sync parity canary** bumps the live patch digit instead of a fixed
  literal, so it cannot silently stop tampering at the next version bump.

## Closed after verification (no code change)

V1 screenshot determinism (rebaseline + two passes) · V2 MOOD timing (three
clean full sweeps) · V3 app transcript baselines (20/20 on board) · V4 gallery,
live Wikipedia and `full-image` baseline · V5 USB MSC attach (confirmed with a
physical 28.9 GiB stick; `usb msc` drops its experimental label) · V6
stale-surface quirk (not reproducible in a targeted run) · V7 live TLS
(environment-limited, not a firmware defect) · V8 editor chunked rebuild
(hardware-verified, zero `task_wdt`) · V9 QuickJS heap corruption · V14 CALC
drive · V24 plug-in boot (resolved via V33) · V33 cold power-on (fixed in
v1.7.1).

## Board notes

COM3 now runs portrait (`ROTATE=90`) and COM6 landscape (`ROTATE=90`), set per
board in CONFIG.SYS.

**Verification:** firmware + test images build with zero project warnings on
both boards; on-board Unity 863 tests / 0 failures / 2 ignored on COM3 and
COM6; fast suite tier green on both boards (no board differential).

Flash `p4minishell-<board>.bin` at `0x0`. The Windows companion is
`p4sync-windows-x64-v1.7.2.zip`; the SD payload is
`p4minishell-sd-v1.7.2.zip`.
