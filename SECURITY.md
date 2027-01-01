# Security Policy

How P4MiniShell protects secrets, what the device lock actually enforces,
and what is still missing. Read this before exposing a device to an
untrusted network.

- **Version:** v1.8.1 · **License:** MIT (see [`licence.md`](licence.md))
- Related docs: [`command.md`](command.md) (`security`, `crypt`, `httpd`,
  `pkg`), [`ABI.md`](ABI.md) (package signing), [`readme.md`](readme.md),
  [`release.md`](release.md) (release gate and provisioning).

## Threat model

P4MiniShell is a single-user hobby firmware. It assumes:

- the **owner holds the hardware** (USB serial = full control by design);
- the **SD card is portable storage**, readable on any host — there is no
  full-disk encryption;
- the **LAN may be hostile** once Wi-Fi is connected (`httpd`, `tcpterm`,
  `net` MQTT without `net tls on`);
- an **emoji pack is untrusted data**: `EMOJI/EMOJI.INI` on SD/USB is parsed
  with the shared INI reader into a bounded table (128 entries, 6 hex digits,
  `cells` clamped to 1-2), and entry values may not contain `/`, `\` or a
  path separator, so a pack can only reference files inside `EMOJI/`. Images
  go through the same size-capped `imgdec`/`gfx` path as every other picture;
  a malformed pack is ignored, never fatal.

It defends against casual snooping (shoulder surfing, shared photos of the
screen, a borrowed device) and against remote LAN access to the file server.
It does **not** defend against a lab attacker with the SD card in hand.

## Reporting a vulnerability

Open a GitHub issue on this repository with `[security]` in the title,
including the firmware version (`version` command), steps to reproduce, and
the impact you see. Do not include real credentials or private data in the
report. There is no bug-bounty program.

## Device lock (`security` / `owner`)

- No lock exists until you set one: there is **no default passcode** and
  the dispatcher is open on first boot.
- `security setpass` stores only a **PBKDF2-SHA256 salted hash (hex)** in
  `sd:/CONFIG.SYS` (`SECURITY_*` lines) — never cleartext
  (`components/command/security_commands.c`).
- `SECURITY_BOOTLOCK=on` locks the dispatcher at boot and on auto-lock.
  While locked, only `security`, `unlock`, `help`, `cls`, `clear`,
  `version`/`ver`, `about` run; everything else is refused with
  `Device locked - run 'security unlock' first`.
- `security conceal` controls private-record visibility; `db /reveal`,
  `gfind`, `export`, `edit db`, and `pim get db` refuse secret payloads
  while locked
  (`security_can_reveal_private()` in `security_commands.h`). Once unlocked,
  `pim get` includes secrets like `export` does; `pim put` preserves each
  record's existing secret flag and never clears it.
- **Recovery is physical by design:** delete the `SECURITY_*` lines from
  `CONFIG.SYS` on any host, or run `config factory` (interactive `YES`
  confirmation). Anyone holding the SD card can do this — that is the
  documented recovery path, not a bypass bug.

## Secret handling

- Wi-Fi passwords are **never echoed**: masked in the transcript, excluded
  from command history (`shell_command_should_store_history()`), and never
  written to the debug log.
- `ask /p`, `set /p /P`, and `app_read_password()` read without echo.
- `crypt lock|unlock` is AES-256-GCM under a PBKDF2-SHA256 key, streamed in
  512-byte chunks (hardware esp-aes over cache-aligned DMA buffers, with a
  self-contained software fallback in `components/swgcm/` in the identical
  format — bugs.md F23, fixed in v1.2.1); key and password buffers are
  **zeroed after every run**, and `/p:` passwords are masked like Wi-Fi
  credentials (`components/command/crypt_commands.c`).
- Per-file encryption only: `crypt` protects chosen files, not the card.
- `vault` keeps AES-256-GCM records under a random DEK wrapped by a
  PBKDF2-SHA256 KEK. The master password and DEK never leave the device and are
  zeroed on close/auto-lock. The header MAC covers the index hash and each
  record hash, so a swapped or rolled-back header, index or record is rejected
  before a secret is released. `vault export` writes the encrypted `P4VEXP1`
  container. `vault export-csv` is the ONLY plaintext path: it writes every
  password to the SD card after a YES confirmation, and that file must be
  deleted as soon as it has been imported elsewhere.
- The MQTT broker password (`net password`) is read hidden, never echoed,
  and its buffer is **zeroed after every run**; like the Wi-Fi known list it
  is stored on the SD card (`sd:/NET.INI`), readable on any host — the
  documented recovery trade, not a bypass. The default transport is plaintext
  MQTT (trusted LAN only); `net tls on` switches to MQTT over TLS using the
  `httpget` CA policy (user CA store when loaded, Mozilla bundle otherwise).
  CardDAV passwords (`pim net ... /p:`) are history-masked and zeroed after
  the run the same way.

## Package signing (`pkg` / `pkg key`)

- Installed bundles are integrity-checked by CRC-32 and may be
  authenticity-checked by an ECDSA P-256 `SIGN=` line (`ABI.md` §4).
- The **private key never touches the device**: sign on the host with
  `tools/pkg_sign.py`; the device trusts only a raw public key installed via
  `pkg key install` (stored in the `p4sign` NVS namespace). `pkg key install`
  rejects an off-curve point; `pkg key clear` confirms first.
- A **bad signature always refuses** the install, even when every CRC matches
  (CRCs are attacker-recomputable). Unsigned bundles keep the CRC-only
  contract unless `P4_CONFIG_PKG_REQUIRE_SIGN=1` or `pkg install /signed`
  enforces signing.
- There is no revocation list and no online trust: rotating the key means
  re-signing bundles and running `pkg key install` again. Anyone with USB
  serial control (which equals full control by design) can replace the trusted
  key.
- **Delivery does not change the trust model.** A bundle may arrive as a
  `PKGS/<APP>/` directory or a `PKGS/<APP>.PKG` ZIP archive; the archive is
  unpacked through the ONE ZIP reader and then goes through the same
  verify-then-install flow, so the CRC/signature checks are unchanged. The
  `store` verb downloads an index entry over HTTP (or HTTPS) and writes it to
  `PKGS/<id>.PKG`; a plaintext HTTP download is therefore only as trustworthy as
  its CRC manifest and optional signature — enable `P4_CONFIG_PKG_REQUIRE_SIGN`
  (or `pkg install /signed`) if the index server is not trusted.

## Native payload trust (opt-in `.P4X`)

- **Signed `.P4X` only, one trusted key.** The reserved
  `NATIVE/<APP>.P4X` envelope is the sole payload path. Its canonical-bytes
  digest is checked against an ECDSA P-256 signature using the same single raw
  public key as package signing (`p4sign` NVS, installed with `pkg key
  install`); CRC-32 is integrity only, never authenticity. A missing verifier
  or trusted key is an explicit non-success verdict, never an implicit pass.
  There is no revocation list or online trust ([`ABI.md`](ABI.md) §4.1).
- **Canonical bytes are the signed bytes.** v1.6 corrected the digest path:
  SHA-256 is computed over the exact ABI §4.1 canonical byte ranges and the
  signature is verified against that pre-computed digest (raw `r||s`, raw
  `X||Y`, P-256), never against a reassembled buffer. CRC-32 is integrity only
  and is attacker-recomputable; it never replaces the signature. The loader
  verifies exactly once, after which it checks the export table and the
  required API mask before mapping anything.
- **No unsigned execution.** Unsigned `.P4X`/`.bin` files and any blob failing
  the CRC, SHA-256, arch/ABI-tag, export-table, required-API, size or signature
  gates stay inert data. The verifier (`components/nativepay`) parses a memory
  buffer; it never reads a file, maps memory or transfers control. v1.6 adds
  the **one** loader (`components/nativeexec`) and the `natrun` launch app; it
  is still a single path, not a second runtime (`docs/native_packaging.md` §2.1).
  A missing verifier, key, API provider or map hook is an explicit non-success
  verdict — never an implicit pass.
- **Single key, no revocation.** The firmware trusts exactly one raw P-256
  public key in the `p4sign` NVS namespace, installed with `pkg key install`,
  shared with package manifest verification. There is no second key store, no
  embedded key and no revocation list: rotating the key means re-signing and
  reinstalling it. Anyone with USB serial control can replace the key (that is
  full control by design).
- **No MMU isolation.** There is no `dlopen`, relocator, per-app address space
  or memory isolation: a verified payload runs in the shell's single address
  space with the firmware's privileges. The map hook requests executable heap
  and fences the instruction cache; it is a capability request, **not** an MMU
  mapping. Treat signed payload code as trusted code, not as a sandbox boundary.
- **`.bat` shim is the only front door.** `native info|status|verify <APP>` is
  read-only diagnostics; `natrun <APP> [args]` is the only launch app and is
  reached from an ordinary `.bat` shim (pure native, or a hybrid of batch setup
  + native payload + webapp page). There is no direct launch from a card path,
  no new executable format for ordinary apps, and no bypass of the install-time
  manifest CRC/`SIGN` checks. The app name is restricted to `[A-Za-z0-9_.-]+`.
- **Board-free proof status.** The verifier and loader have on-target unit cases
  (`test/main/test_native_payload.c`, `test/main/test_native_exec.c`) and a
  host checker red canary over test-only keys in `tools/host/fixtures/native/`;
  no on-device launch or hardware run is claimed for this v1.7.0 release
  candidate. Test keys are never installed on a board.

## HTTP file server (`httpd`)

- `httpd` serves SD files over the LAN and **auto-starts when the station
  gets an IP** (`P4_CONFIG_HTTPD_AUTOSTART=1`).
- Basic auth is **on by default** with the compile-time credential
  `admin` / `p4mini` (`P4_CONFIG_HTTPD_AUTH_USERNAME` /
  `P4_CONFIG_HTTPD_AUTH_PASSWORD` in `p4minishell_config.h`). There is no
  runtime command to change it: edit the header (empty username disables
  auth) and rebuild before putting a device on an untrusted network.
- `httpd status` reports whether auth is on.

## Captive portal provisioning API

- The first-run portal serves an HTML form **and** a JSON API
  (`GET /api/wifi/scan`, `POST /api/wifi/connect`, `GET /api/wifi/status`).
- The portal is LAN-scoped by construction: it only runs while the device is
  in SoftAP mode with no configured network, and it stops as soon as
  credentials are submitted. It is not reachable once the device is a station.
- The scan endpoint returns SSIDs/RSSI/auth only; the connect endpoint stores
  the submitted credentials in `sd:/WIFI.KNOWN` (the same store `wifi connect`
  uses) and never echoes the password.

## Bluetooth GATT server

- `bluetooth gatt on` registers a read-only GATT server: a standard Device
  Information service (manufacturer / model / firmware revision) and a
  P4MiniShell status characteristic (firmware version + Wi-Fi state). It
  exposes **no secrets and no writable characteristics**.
- Enabling it switches advertising to connectable, so any BLE central in range
  can read those characteristics. It is off by default and session-scoped.

## RSS feed credentials

- Feed tokens (Basic passwords, Bearer tokens) are stored in `sd:/RSS/SUBS.INI` so a
  feed can be fetched later without re-entering them. They are never printed to the
  transcript, history or debug log, and `rss list` shows only the auth type.
- `rss export` writes them into the OPML file in plain text and says so. Treat an
  exported `.opml` as a secret, the same way `sd:/WIFI.KNOWN` is.
- The read/unread store keeps a 64-bit hash of each item guid, never the guid itself.

## Download trust

- `download <url> <path>` writes whatever the server sends to SD. A plaintext
  HTTP download is only as trustworthy as its bytes; use HTTPS, or verify the
  result with `crc32`/`asset` when the source provides a checksum.

## Destructive actions are gated

`format`, `disk clean`/`delete`, recursive `del`/`rd /s`, `trash empty`,
`config factory`, and `c6ota` require the exact confirmation word
(`P4_CONFIG_DESTRUCTIVE_CONFIRM_WORD`, default `YES`) collected through the
key queue, and **refuse when no interactive input source is attached**, so a
batch file can never trigger them unattended. `chkdsk` is read-only by
design — the firmware never rewrites FAT structures.

Taps never execute anything directly: transcript hyperlinks (`link`) only
arm a preview naming the exact target, and the second tap on the same target
runs it. `anchor` regions (batch-authored, immediate-run) predate this rule
and keep their contract; prefer `link` for anything destructive.

## Transport notes

- HTTPS client (`httpget https://…`) uses mbedTLS against the user CA store
  (`sd:/CERTS/`, managed by `certs`) plus the compiled-in Mozilla bundle.
  Custom CAs go in via `certs add` (PEM, or DER validated + converted).
- C6 OTA requires the explicit `YES` confirmation, refuses while background
  jobs run, and restores Wi-Fi afterwards.
- SoftAP is station-only except the captive portal (`wifi setup on`, open AP
  `P4MiniShell-Setup` by config, TX-capped) and **board-to-board chat** (`chat host on`, open AP `P4MiniShell-Chat` by config, TX-capped); there is no open AP by default.
- Secure boot / flash encryption: no provisioned profile ships in v1.7.0.
  Enable them via your own ESP-IDF signing flow if your deployment needs them.

## Chat transport notes

- `chat host on` starts an **open SoftAP** (`P4MiniShell-Chat`, TX-capped to
  13 dBm / 52 qdBm). Any nearby device can join and send HTTP `POST /chat`
  messages. **No authentication or encryption** — the link is plain HTTP over
  the local AP link. Do not use on untrusted physical premises.
- `chat peer <host-ip>` joins the host AP via `wifi connect`; the peer is
  also on an open network.
- **Read-only scope:** the protocol has no remote command execution. Only
  text messages (`chat send` / `chat poll` / `chat log`) and the optional
  `/onmsg` hook (runs a local batch line with `CHAT_FROM`, `CHAT_TEXT`,
  `CHAT_LEN` env vars) are supported. No reverse shell, no `exec`.
- **Opt-in exception:** `chat host on` temporarily lifts the STA-only Wi-Fi
  rule. `chat host off` restores STA-only mode immediately.
- `chat onmsg <line>` runs a local batch line on message receive; the line
  should be audited like any batch code. `chat onmsg off` disables it.

## EPUB transport notes

- `epub open <file.epub>` opens a **ZIP-based EPUB archive** with an internal
  SoftAP-free reader. No network exposure.
- **Read-only scope:** the protocol has no remote command execution. Only
  local rendering (`epub read`), navigation (`next`/`prev`/`goto`/`toc`),
  and resource extraction (`epub extract`) are supported.
- **No network exposure:** EPUB files are local ZIP archives; no network
  interfaces are opened or exposed.
- **Opt-in extraction:** `epub extract <n> <file>` writes resources (images,
  CSS, fonts) to SD card; the source archive is never modified.

## Browser JavaScript and MCP

- **In-page JavaScript is a trust boundary.** `<script>`, `onload`, and
  `onclick` run in the existing QuickJS sandbox (5 s timeout, PSRAM heap cap)
  with a per-page `P4_CONFIG_BROWSER_JS_MAX_BYTES` limit. A page read from
  `sd:/` is user-authored (the same trust as a `.bat`); an `http(s)` page is
  remote content and must be treated as untrusted. `P4_CONFIG_BROWSER_JS=0`
  disables execution entirely.
- **The `webapp` facade adds no second trust boundary.** `webapp open`, `dump`,
  `css`, `js`, `event` and `tick` delegate to the existing `html` / `tui dump` /
  `browser css` / `js eval` surfaces and the page engine's one DOM event
  dispatcher and JS timer queue, so page JavaScript — including handlers fired
  by `webapp event` and timers advanced by `webapp tick` — runs in that same
  QuickJS sandbox with the same limits. `apps/showcase/SHOWCASE.BAT` opens the
  local `%APPDRIVE%/WEB/RICH.HTML`; a page reached through `webapp open <url>` is
  remote content and untrusted. `tools/host_webapp_gate.py` is a host render
  pre-check, not a security boundary or a hardware proof.
- **MCP is a remote client.** `mcp connect` uses the networking HTTP/TLS
  policy; responses are displayed, never auto-run. When a `token` is configured,
  `components/mcp/mcp.c` sends exactly one `Authorization: Bearer <token>`
  header per request through the existing networking caller-header seam, and
  `mcp status` never prints the secret. Treat a remote MCP server as untrusted.
- **Images** are fetched/read only when `P4_CONFIG_BROWSER_IMAGES=1`, capped at
  `P4_CONFIG_BROWSER_IMAGE_MAX_BYTES` (1 MiB base; the cap only rises toward
  `P4_CONFIG_IMAGE_MAX_BYTES` after a real PSRAM headroom probe) and decoded by
  the existing gfx/imgdec BMP/PNG/JPEG validators (no shell, no code execution).

## Known gaps (not bugs)

- Physical SD access defeats the device lock (recovery path above).
- Default `httpd` credential until you rebuild with your own.
- No audit log of unlock attempts; no wipe-after-N-failures.
- `spi` transactions are available on both boards through the `spi` toolkit
  (SPI3 with caller-supplied pins; `ai-context.md` §Tab5 On-Board Hardware
  Rules). Touch-wake is per board/revision: wired on Tab5 ST7123/ST7121 units
  (GPIO23) and armed by `sleep`, and honestly unavailable on GT911 Tab5 units
  and the JC1060P470 reference (no interrupt wired) — see `roadmap.md` open gaps.
