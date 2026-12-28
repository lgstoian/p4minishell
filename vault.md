# P4MiniShell — Password Manager (`vault`)

This guide turns P4MiniShell into a self-contained password manager. Secrets
live on the SD card, encrypted with a key the device derives from your master
password. The host (PC, phone, browser) never sees the master password or the
data-encryption key. This is the v1.8.0 vault.

- Implementation: [`components/vault/`](components/vault/) (leaf) +
  [`components/p4crypto/`](components/p4crypto/) + `components/command/vault_commands.c`
- Command reference: [`command.md`](command.md) §`vault`
- Security notes: [`SECURITY.md`](SECURITY.md) §Secret handling
- Host backup/restore: [`tools/p4sync/README.md`](tools/p4sync/README.md)

---

## 1. What it is, and what it is not

**What it protects**

- Every stored field (name, username, password, URL, notes, TOTP secret) is
  encrypted with AES-256-GCM under a random 32-byte data-encryption key (DEK).
- The DEK is wrapped by a key-encryption key (KEK) derived from your master
  password with PBKDF2-HMAC-SHA256 (100 000 iterations, 16-byte random salt).
- The header is authenticated with HMAC-SHA256. The header covers the index
  hash, and every index entry stores the hash of the encrypted record. Opening
  the vault verifies the index hash; reading a record verifies its hash and the
  stored name. A swapped or rolled-back header, index or record is rejected
  before a secret is released.
- The master password and DEK are never written to the SD card, the debug log
  or the serial transcript. They live in RAM only while the vault is open and
  are wiped on `close`, auto-lock or `security lock`.

**What it does not do**

- There is **no master-password recovery**. If you forget it, the vault cannot
  be opened. (This is the trade for device-rooted encryption.)
- There is no automatic cloud sync. Use the encrypted `p4sync vault` backup or
  the encrypted `vault export` file if you want a copy.
- `vault export-csv` is the one **plaintext** path. It is deliberately loud:
  it requires a `YES` confirmation and prints a warning. Delete the file after
  importing it elsewhere.
- USB HID *device* typing (the P4 acting as a keyboard to a PC) is **not
  available** on these boards: the USB-C port is the USB-Serial-JTAG console
  and the USB-A port is a USB host, so neither can enumerate as a HID device.
  Use `vault copy` + `paste` on the device instead.

---

## 2. Quick start (first run)

```text
PS /sdcard> vault create
New master password:
Confirm password:
vault: created and opened
```

Rules for the master password:

- At least **12 characters** (up to 127).
- It is typed without echo; it is not stored anywhere.
- There is no hint, reset or recovery. Write it down somewhere safe.

Add your first login:

```text
PS /sdcard> vault add github
Username: octocat
Password (leave empty to generate):
Password:            (type it, or leave empty to generate one)
URL: https://github.com
Notes: work account
TOTP secret (optional): JBSWY3DPEHPK3PXP
vault: saved github (id 1)
```

Read it back:

```text
PS /sdcard> vault list
    1  github
1 record(s)

PS /sdcard> vault get github
Name:     github
Username: octocat
Password: ********  (use /show to reveal)
URL:      https://github.com
Notes:    work account

PS /sdcard> vault get github /show
Name:     github
Username: octocat
Password: s3cret!
...
```

`vault add` asks for the password with no echo. Leave it empty to have the
device generate one; use `vault get <name> /show` to read it.

---

## 3. Daily use

### Open and close

```text
PS /sdcard> vault open
Master password:
vault: opened (1 record(s))

PS /sdcard> vault close        (alias: vault lock)
vault: locked
```

The DEK stays in RAM only while the vault is open. These also close it:

- `security lock`
- a reboot
- auto-lock after `vault autolock` seconds of inactivity (default 300 s)
- `vault use <name>` (switching vaults locks the previous one)

### Find, copy, TOTP

```text
PS /sdcard> vault find git
    1  github
1 match(es)

PS /sdcard> vault copy github password
vault: copied password to clipboard (cleared on reboot)

PS /sdcard> vault totp github
416882  (23 s left)
```

`vault copy` puts the chosen field on the RAM clipboard used by `clip` and
`paste`; it is cleared on reboot. It accepts `password` (default), `username`
or `url`.

### Type a password into a paired host (BLE HID)

The board can advertise itself as a Bluetooth keyboard, so `vault type` sends
the password to a paired phone/PC:

```text
PS /sdcard> bluetooth hid on
bluetooth: waiting for BLE host sync before advertising the HID keyboard
bluetooth: HID keyboard advertising (pair from the host)

PS /sdcard> hid status
hid: sink=ble
```

On the phone/PC: open Bluetooth settings, pair with **P4MiniShell BLE** (it
appears as a keyboard), then on the device:

```text
PS /sdcard> vault open
Master password:
PS /sdcard> vault type github
vault: typed github
PS /sdcard> bluetooth hid off
```

`bluetooth hid status` shows `on`/`off` and whether a host is connected.
`hid select usb` switches to the USB sink; on these boards that sink reports
`ESP_ERR_NOT_SUPPORTED` because the USB-C port is the USB-Serial/JTAG console
and the USB-A port is a host (see §1).

`vault type` returns `ESP_ERR_INVALID_STATE` when the HID device is on but no
host is connected, and `ESP_ERR_NOT_SUPPORTED` when the HID device is off.

If the host already paired with an earlier firmware build and cannot see the
HID service, remove **P4MiniShell BLE** from the host's Bluetooth devices (or
toggle Bluetooth off/on) so it performs a fresh GATT discovery. The board sends
a Service Changed indication when GATT caching is enabled.

`vault totp` reads the base32 secret you stored in the TOTP field and prints
the current RFC 6238 six-digit code with the seconds left in the 30-second
window. The device clock must be roughly correct for TOTP to match the server
(use `date`, `time`, `sntp`/`ntpsync`).

### Edit a record

```text
PS /sdcard> vault edit github
Username [octocat]:             (Enter keeps it)
Password (leave empty to keep):
Password:                       (Enter keeps it)
URL [https://github.com]:       (Enter keeps it)
Notes [work account]: personal
TOTP secret (leave empty to keep):
TOTP:                           (Enter keeps it)
vault: updated github
```

Every prompt shows the current value in `[...]`. Press Enter to keep it. The
password and TOTP prompts are hidden; an empty answer keeps the old value.

### Remove a record

```text
PS /sdcard> vault rm github
vault: removed github
```

---

## 4. Passwords and strength

Generate a password:

```text
PS /sdcard> vault gen 24
GyS=KbVCEZ&gK-Jaj59*ULVu

PS /sdcard> vault gen 16 /upper /digits
RPK8PCWGKRE4P7AF
```

Flags:

| Flag | Meaning |
|------|---------|
| `/upper` | include uppercase letters |
| `/lower` | include lowercase letters |
| `/digits` | include digits |
| `/symbols` | include symbols |
| `/no-ambiguous` | drop `l o I O 0 1` |

With no flags the generator uses every class. The length is clamped to 8..64.

Score a password (0 = very weak, 4 = very strong):

```text
PS /sdcard> vault strength
Password to score:
strength: 4/4 (very strong)
```

You can also pass it on the command line (`vault strength "..."`), but that
puts it in the transcript echo; prefer the hidden prompt.

---

## 5. Auto-lock, state and verification

```text
PS /sdcard> vault state
vault.name:     default
vault.exists:   yes
vault.open:     yes
vault.records:  1
vault.autolock: 300 s
vault.lockout:  0 s

PS /sdcard> vault autolock 120
vault: autolock 120 s (until reboot)

PS /sdcard> vault autolock off
vault: autolock 0 s (until reboot)
```

`autolock` is a runtime setting; it resets to the compiled default (300 s) on
reboot. `0`/`off` disables auto-lock.

Five failed `vault open` attempts trigger a RAM-only backoff: the next open is
refused for 1, 2, 4 ... up to 64 seconds. The backoff resets on a successful
open or a reboot. `vault state` shows the remaining seconds.

Check the whole vault:

```text
PS /sdcard> vault verify
vault: integrity OK
```

`verify` recomputes the index hash and every record hash. Run it after restoring
a backup or before trusting an SD card that has been in another device.

---

## 6. Named vaults

The default vault lives in `sd:/VAULT/`. A named vault lives in
`sd:/VAULT/<name>/` and is completely separate (its own master password, DEK
and records).

```text
PS /sdcard> vault use work
vault: using work

PS /sdcard> vault create
New master password:
...
vault: created and opened

PS /sdcard> vault vaults
    default
  * work
```

`vault use default` returns to the root vault. Switching locks the previous
vault. Names follow the record-name rules: 1..31 characters, no `/`, `\` or `:`.

Delete a vault (destructive, `YES`-gated):

```text
PS /sdcard> vault use work
PS /sdcard> vault delete
This permanently deletes the encrypted vault.
Type YES to continue: YES
vault: deleted
```

`vault delete` removes `HEADER.BIN`, `INDEX.BIN` and every `R*.VLT` in the
active vault directory. Named subdirectories under the root are left alone, so
deleting the default vault does not delete named ones.

---

## 7. Move to or from a browser (CSV)

Browsers and most password managers export CSV. The vault imports and exports
the same shape.

### Export (PLAINTEXT — read this first)

```text
PS /sdcard> vault export-csv sd:/PASSWORDS.CSV
PLAINTEXT CSV: this file contains every password.
Every password will be written in PLAINTEXT to:
  sd:/PASSWORDS.CSV
Delete it as soon as it has been imported elsewhere.
Type YES to continue: YES
vault: exported 2 record(s) to sd:/PASSWORDS.CSV (PLAINTEXT - delete when done)
```

The file uses the Chrome/Edge column order:

```csv
name,url,username,password,note
github,https://github.com,octocat,s3cret!,work account
```

Copy it to the PC, import it in the browser, then **delete it**:

```text
PS /sdcard> del sd:/PASSWORDS.CSV
```

### Import

```text
PS /sdcard> vault import-csv sd:/PASSWORDS.CSV /replace
vault: imported into default (3 record(s) total)
```

The importer detects the header and accepts:

| Source | Columns it understands |
|--------|------------------------|
| Chrome / Edge | `name,url,username,password,note` |
| Bitwarden | `login_uri`, `login_username`, `login_password`, `login_totp`, `name`, `notes` |
| Firefox | `url,username,password,...` (no title; the URL becomes the name) |

Fields may be quoted, may contain commas, and may contain newlines (the shared
CSV parser handles quoted newlines). Unknown columns are ignored. Duplicate
names are skipped unless `/replace` is given, in which case the existing record
is updated. A UTF-8 BOM is accepted.

---

## 8. Encrypted backup and transfer

The CSV path is plaintext by definition. For a safe copy, use the encrypted
`P4VEXP1` container.

```text
PS /sdcard> vault export sd:/VAULT.BAK
Export passphrase (min 8 chars):
Confirm passphrase:
vault: exported 3 record(s) to sd:/VAULT.BAK

PS /sdcard> vault import sd:/VAULT.BAK
Import passphrase:
vault: imported into default (3 record(s) total)
```

The container is streamed (it never needs a large contiguous buffer) and uses
PBKDF2-HMAC-SHA256 + AES-256-GCM per record. The passphrase is independent of
the master password. Duplicates are skipped unless `import ... /replace` is
given.

### Host-side backup with P4Sync

P4Sync can copy the encrypted vault files without ever seeing plaintext:

```powershell
python tools/p4sync --port COM6 vault --action status
python tools/p4sync --port COM6 vault --action backup --dir C:\vault-backup
python tools/p4sync --port COM6 vault --action restore --dir C:\vault-backup --replace
```

The mirror contains only `HEADER.BIN`, `INDEX.BIN` and `R*.VLT`. Restore is
refused while the vault is open, and when a vault already exists unless
`--replace` is given. After restoring, `vault verify` and `vault open` prove the
copy is intact.

---

## 9. Tutorials

### Tutorial A — a new login in under a minute

```text
vault open
vault add example.com
vault get example.com
vault copy example.com password
vault close
```

Then paste with `paste` where the device needs it, or read the password with
`vault get example.com /show`.

### Tutorial B — migrate from Chrome

1. In Chrome: `chrome://password-manager/passwords` → three-dot menu →
   **Export passwords** → save `Chrome Passwords.csv`.
2. Copy the CSV to the SD card (for example `sd:/CHROME.CSV`).
3. On the device:
   ```text
   vault open
   vault import-csv sd:/CHROME.CSV
   vault verify
   ```
4. Delete the plaintext CSV from the card:
   ```text
   del sd:/CHROME.CSV
   ```
5. Check a few entries with `vault list` and `vault get <name> /show`.

### Tutorial C — two vaults (personal and work)

```text
vault use personal
vault create
vault add github
vault use work
vault create
vault add vpn
vault vaults
vault use personal
vault open
```

Each vault has its own master password and records. `vault vaults` lists them
with `*` on the active one.

### Tutorial D — safe off-device backup

```text
vault export sd:/VAULT.BAK
vault verify
```

Copy `VAULT.BAK` to the PC with `p4sync pull` (or `send`) and keep it somewhere
safe. It is encrypted; the passphrase is separate from the master password.
Restore with `vault import sd:/VAULT.BAK /replace` and `vault verify`.

### Tutorial E — batch automation (no secrets in scripts)

The vault is interactive (master password, hidden fields, TOTP), so do not put
passwords in a `.bat`. Use batch for the non-secret steps, for example:

```bat
@echo off
vault state
vault autolock 120
```

`vault state` is safe in a script (it prints no secrets). Everything that reads
a secret stays interactive.

---

## 10. On-disk layout

```text
sd:/VAULT/
  HEADER.BIN        magic, version, PBKDF2 parameters, salt, wrapped DEK,
                    header MAC, index hash, record count
  INDEX.BIN         AES-256-GCM encrypted array of index entries
  R00000001.VLT     one AES-256-GCM encrypted record per entry
  R00000002.VLT
  ...
sd:/VAULT/<name>/   a named vault (same layout)
```

Record limits (compile-time, `p4minishell_config.h`):

| Field | Bytes incl. NUL |
|-------|-----------------|
| name | 32 |
| username | 64 |
| password | 128 |
| URL | 128 |
| notes | 256 |
| TOTP secret | 64 |

Maximum records per vault: **128**.

---

## 11. Command reference

```text
vault status
vault state
vault create
vault open
vault close | lock
vault list
vault find <query>
vault add <name>
vault edit <name>
vault get <name> [/show]
vault totp <name>
vault copy <name> [password|username|url]
vault rm <name>
vault passwd
vault gen [len] [/upper] [/lower] [/digits] [/symbols] [/no-ambiguous]
vault strength [<text>]
vault autolock [secs|on|off]
vault verify
vault use <name>
vault vaults
vault delete
vault export <file>
vault import <file> [/replace]
vault export-csv <file>
vault import-csv <file> [/replace]
```

Exit codes: `0` ok, `1` state/crypto/IO failure, `2` usage.

`vault status` is a short exists/open summary; `vault state` is the full
diagnostic (name, existence, open, record count, auto-lock, lockout).

---

## 12. Troubleshooting

| Symptom | What to do |
|---------|------------|
| `vault: no vault (use vault create)` | You are in a vault directory that has no `HEADER.BIN`. Run `vault vaults` to see the names, or `vault create`. |
| `vault: too many attempts, wait N s` | Wait N seconds; five failures trigger the backoff. It resets on success or reboot. |
| `vault: integrity check failed` | The header, index or a record was changed or rolled back. Restore a known-good backup, then `vault verify`. |
| `vault: not found` | The record name does not exist in the active vault. `vault list` / `vault find`. |
| `vault: ESP_ERR_INVALID_MAC` on import | Wrong export passphrase, or the container was modified. |
| `vault: locked (use vault open)` | The vault is closed; `vault open` first. |
| TOTP code rejected by the server | The device clock is off. Set it with `date`/`time` or sync with `sntp`. |
| `vault: refused, cannot be confirmed from a batch file` | `vault delete` and `vault export-csv` are interactive-only. Run them at the prompt. |
| Host cannot see the HID service | Windows' WinRT GATT browser enumerates at most 5 services and can omit `0x1812`; pair through Windows Settings (the OS keyboard driver uses the HID UUID directly) instead of a generic GATT browser. |
| CSV import added nothing | Check the header: the first row must contain `name`/`title` and `password` (or a Firefox `url,username,password` row). `vault import-csv` skips rows with an empty name. |

---

## 13. Verifying a build

The vault is covered by the on-board Unity suite and the v1.8.0 smoke:

```powershell
python tools/unit_run.py COM3          # includes test_p4crypto.c, test_vault.c, CSV cases
python tools/p4sync --port COM6 vault --action status
```

Manual smoke (COM6/COM3):

```text
vault create
vault add demo
vault list
vault get demo /show
vault totp demo
vault verify
vault close
vault open
vault export sd:/VAULT.BAK
vault import sd:/VAULT.BAK /replace
vault export-csv sd:/DEMO.CSV   (YES)
vault import-csv sd:/DEMO.CSV /replace
del sd:/DEMO.CSV
del sd:/VAULT.BAK
vault close
```
