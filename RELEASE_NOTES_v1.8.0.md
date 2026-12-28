# P4MiniShell - v1.8.0

## Highlights
- **Encrypted credential vault** (`vault` command): AES-256-GCM records on
  `sd:/VAULT/` under a random DEK wrapped by a PBKDF2-HMAC-SHA256 KEK. The
  device is the root of trust; the host never sees the master password or DEK.
  `security lock`, boot lock and auto-lock close it.
- **Vault integrity**: the header MAC covers the index hash (verified on open)
  and every record hash is verified on get, so swapped or rolled-back data is
  rejected. `vault verify` re-checks the whole vault.
- **Full vault workflow**: `edit` (keep-with-Enter), RFC 6238 `totp`, clipboard
  `copy`, `find`, `strength`, runtime `autolock`, named vaults (`use`/`vaults`),
  YES-gated `delete`, and a failed-open backoff.
- **Browser-compatible CSV**: `vault export-csv`/`import-csv` speak the
  Chrome/Edge `name,url,username,password,note` order plus Bitwarden and
  Firefox headers. CSV export is explicitly PLAINTEXT and YES-gated; encrypted
  `P4VEXP1` export/import is the default.
- **One shared CSV core** (`components/storage/storage_csv.c`): quoting, field
  writing, stream reading and in-memory record parsing, with quoted newlines,
  used by `csv`, `import`/`export`, the spreadsheet app and the vault.
- **BLE HID device typing**: `bluetooth hid on` advertises a standard boot
  keyboard (HID service `0x1812`, keyboard appearance); `vault type <name>`
  and `hid type <text>` type to the paired phone/PC. A shared `hid_type`
  registry maps ASCII to boot-keyboard reports, and the receiver injects the
  keys through a FIFO so a fast burst keeps its order (LVGL 9 runs async
  callbacks in reverse, which scrambled `vault type`). USB HID *device* mode is
  not wired on these boards (USB-C is the console, USB-A is the OTG host), so
  the USB sink reports `ESP_ERR_NOT_SUPPORTED`.
- **ESP-IDF 5.5.7 + LVGL 9.6.1** on both board profiles.
- **`p4sync flash`**: writes the current IDF build with esptool from the build's
  own `flash_args`, resolves the board from `--board`/the USB-serial binding
  (never the running firmware), and proves the shell came back.
- **Renderer/scroll integrity**: Tab5 ANSI colour restored (384-span window cap,
  64-row window) and scrolling smoothed (16 ms refresh, plain-during-scroll).
  Long prompt lines no longer lose their terminator.

## Fixed
- F46 - PBKDF2 task-watchdog panic (the board wedged in the gdb stub until a
  physical replug).
- F47 - prompt input over 16 characters lost its terminator.
- F48 - vault header/index written to the raw `sd:/VAULT` path.
- F49 - Tab5 transcript rendered entirely uncoloured.
- F50 - Tab5 transcript scrolling jerky.
- `csv_next_record()` did not advance past each field's NUL, so later fields
  overwrote earlier ones; the new multiline test catches it.
- Encrypted import aborted on a duplicate name; it now skips duplicates unless
  `/replace` is given.
- Keyboard/batch input: USB/Tab5 physical keyboards count as a key source and
  `choice /T:key,0` keeps a persistent poll wait.
- F51 - HID typing reordered a burst of keys. Each key had its own
  `lv_async_call()`; LVGL 9 inserts async timers at the head of the list, so a
  queued burst ran backwards (`abcdefghij` -> `abcedfihg`). A bounded FIFO plus
  one drain call now preserves order.
- F52 - `choice /T:key,0` left the key wait active forever when no further key
  arrived, so the next modal (GFXTOOL's menu after the bounce leg) never got a
  key and the board went silent. A 100 ms timer now releases the poll.

## Verification
- Firmware and `test/` build with zero warnings for `jc1060p470c` and
  `m5stack_tab5` (ESP-IDF 5.5.7).
- On-board Unity: **888 tests, 0 failures, 2 ignored on COM3 and COM6**,
  including `test_p4crypto.c`, `test_vault.c`, `test_hid.c`,
  `test_shell_key_fifo.c` and the new shared-CSV cases.
- `s14_apps` **185/185 on COM6** and `s10_input_ui` **95/95 on both boards**
  (the narrow JC input line asserts the intended ghost suppression; the Tab5
  shows the completion).
- Wi-Fi on both boards (`ZTE_T3000_8DE7`, WPA2): associated on channel 1 at
  −35/−27 dBm, IPv4 `192.168.18.7`/`.8`, `sntp` synced, `ping 1.1.1.1` 0% loss,
  HTTPS fetch OK. The saved network survives a reboot and auto-connects, and
  `wifi status` reports `known-list: 1 saved network(s)` plus `preferred:`.
  `s16_netsvc` 15/15, `s18_http` 6/6, `s21_wikipedia` 21/21 (live HTTPS render),
  `s11_connectivity` 23/23 on both boards. `wifi status` keeps `state: started`
  across `wifi diag` and an explicit reconnect (a busy `esp_wifi_connect()` is
  no longer reported as a fatal init failure), and `wifi connect` with no
  arguments reconnects from the preferred SD known-list entry.
- BLE HID device-to-host typing, verified without Windows: COM3
  (`bluetooth hid on`) typed into COM6 (`bluetooth connect`, the BLE HID
  central path). `abcdefghij`, `hello`, `TheQuickBrownFox` and the real
  `vault type` password `S3cret!Pass` all arrived in exact order. Before the
  FIFO fix the same test produced `abcedfihg`.
- HID commands on COM6: `hid status`/`select`/`type`, `bluetooth hid on|off|
  status|type`; BLE HID advertising starts after sync (`hid device:
  advertising`), `vault type` reports `ESP_ERR_INVALID_STATE` with no host and
  the USB sink reports `ESP_ERR_NOT_SUPPORTED`.
- Vault smoke on COM3 and COM6: create, add (long fields), list, get /show,
  rm, gen, close, open, passwd (both ways), verify, edit (keep-with-Enter),
  totp, copy, strength, autolock, encrypted export/import (duplicate skip),
  CSV export/import with the YES confirmation, and named vaults
  (`use`/`vaults`/`delete` with the YES gate).
- P4Sync `vault --action status|backup|restore` on COM6: the encrypted
  `HEADER.BIN`/`INDEX.BIN`/`R*.VLT` round-trip restored a vault that then
  opened with the master password.
- Full tutorial: [`vault.md`](vault.md), linked from `readme.md` and `AGENTS.md`.
- `green_guard.py` 888/0/0; `comment_index.py` 0 errors; `breadcrumbs.py` 0
  errors; `config_yaml_gate.py` PASS; `idf_version_gate.py` PASS;
  `p4sync_gate.py --check` 66/66, `--parity` 80/80, `--self-test` 25/25.
- `p4sync flash` reflashed COM6 (`m5stack_tab5`/`build-tab5`) and COM3
  (`jc1060p470c`/`build`); both booted. A misflash was caught and corrected
  after adding the USB-serial board binding.
- Tab5 transcript colour measured at 21 448 coloured pixels (was 0); colour
  returns after a synthetic fling; no blank bands.

## Not yet in this release
- **USB HID device typing**: the P4's USB-C port is the USB-Serial/JTAG
  console and the USB-A port is the OTG host, so neither can enumerate as a
  HID device. BLE HID device typing is implemented; a board with a usable USB
  OTG device port can replace the `usb` sink in `hid_type.c` with a TinyUSB
  keyboard.
