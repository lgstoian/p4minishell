# M5Stack burner publishing (burner.m5stack.com)

The M5Stack Tab5 firmware is also published through M5Stack's own burner,
[`burner.m5stack.com`](https://burner.m5stack.com): a Web-Serial flasher with a
firmware discovery/sharing/review platform. This page is the release runbook for
that path. It is a **post-release** step: the burner upload runs only after the
matching GitHub release is published (see [`release.md`](release.md) §4).

Everything here is host-side release tooling. It never flashes a board and is
never hardware sign-off ([`harness.md`](harness.md) §0/§2.2).

## 1. What the burner accepts

Verified against the live site (2026-12-31):

- The developer upload form is
  <https://burner.m5stack.com/developer/firmware/upload>. It requires **Name**,
  **Version**, **Description**, the **device(s)**, a **GitHub source URL**, a
  **cover image**, and a firmware package.
- The package must be a **single `.bin` written at flash offset `0x0`**. The
  chip is auto-detected; no signing. The ESP32-P4 / Tab5 is supported.
- A public listing goes through **M5Stack review**; an uploaded version stays
  **private/draft** (or share-code only) until that review passes.
- Every `/api/v1/*` call — even an unauthenticated one — is refused with
  `403 REQUEST_SIGNATURE_INVALID` unless it carries the site's anti-bot `X-WB-*`
  request signature, which the logged-in web app mints. There is **no documented,
  scriptable upload API**; the upload is driven from the browser.

Our merged Tab5 image is already the right shape (see
[`release.md`](release.md) §4): bootloader at `0x2000`, partition table at
`0x8000`, factory app at `0x10000`, 16 MB flash (`dio`/`80m`), one factory app
and one spiffs partition, no OTA slots. `make_release.py burner` validates that
shape before staging it.

## 2. Stage and validate the package

```powershell
# Validate + stage release/m5burner/ (version from p4minishell_config.h)
python tools/make_release.py burner

# Validate only (never stages)
python tools/make_release.py burner --check

# Red canary: a good image passes, a wrong shape goes red
python tools/make_release.py burner --self-test

# Pre-release / override the staged name
python tools/make_release.py burner --version v1.8.1-rc1
```

Outputs under `release/m5burner/` (git-ignored):

| File | Contents |
|------|----------|
| `p4minishell-m5stack_tab5-<version>.bin` | the validated merged image, byte-for-byte `release/p4minishell-m5stack_tab5.bin` |
| `M5BURNER.json` | the developer-upload manifest: name, version, description, repository URL, device (`M5Stack Tab5`), cover image path, `binSha256`, and the upload notes |

`--check` validates the shape (first non-`0xFF` byte at `0x2000`; image magic
`0xE9` at `0x2000` and `0x10000`; partition-table magic `0xAA50` at `0x8000`;
16 MB flash declared in the bootloader header; image within 16 MB) and, when a
staged package exists, that the staged `.bin` and `M5BURNER.json` match the
source and the configured version. CI runs both the staging step (Tab5 job) and
`--check` (package job); the `m5burner-tab5` artifact is attached to the GitHub
release.

`python tools/burner_upload.py --check` re-validates the staged package and its
`binSha256` without touching the network.

## 3. Upload (after the GitHub release is published)

**Gate:** the upload runs only after the matching GitHub release exists. Confirm
with `python tools/burner_upload.py --require-release vX.Y.Z --checklist`, then:

1. Sign in at <https://burner.m5stack.com> with the M5Stack account.
2. Open <https://burner.m5stack.com/developer/firmware/upload>.
3. Fill the form:

   | Field | Value |
   |-------|-------|
   | Name | `P4MiniShell` |
   | Version | the release tag (e.g. `v1.8.1`) |
   | Description | `P4MiniShell <version>` — a DOS-style shell with a batch language, TUI apps, a password vault and a browser for the M5Stack Tab5 (ESP32-P4) |
   | Device | `M5Stack Tab5` |
   | Source URL | <https://github.com/lgstoian/p4minishell> |
   | Cover image | `docs/assets/shell-idle.png` |
   | Firmware file | `release/m5burner/p4minishell-m5stack_tab5-<version>.bin` |

4. Submit. The listing stays private/draft until review; a share code works
   before review.

`python tools/burner_upload.py --checklist` prints these steps with the staged
version filled in. The burner itself flashes from the browser over Web-Serial
(Chrome/Edge + USB + the account login).

### Full-erase warning

Burner erases the whole 16 MB flash before writing. The **spiffs data
partition is wiped too**: user files, the vault, and installed apps are lost.
Back up the data (SD card and any vault export) before flashing.

### The ESP32-C6 co-processor is separate

The C6 co-processor firmware is **not** in the Tab5 image — it is a separate SD
image (`esp32c6_hosted_slave-m5stack_tab5.bin` from `make_release.py c6`).
Burner cannot flash it. After flashing the Tab5 image, push the matching C6
image to the SD root as `esp32c6_hosted_slave.bin` and run `c6ota default`
(`apps/push_c6.py` does this; see
[`coprocessor/esp32c6_slave/README.md`](coprocessor/esp32c6_slave/README.md)).

## 4. Credentials

The burner login is an M5Stack account. Handle it like any release secret:

- Provide `M5STACK_EMAIL` / `M5STACK_PASSWORD` **from the environment** or a
  release-only secret store / temporary env file **outside the repository**.
- Never commit them, never put them in a URL, a command line, a log, or a tool
  output. `tools/burner_upload.py` reads them without printing them and refuses
  `--email`/`--password` arguments so they can never land in shell history.
- `python tools/secret_guard.py --check` scans the tracked tree for a likely
  credential (PEM key, known token shapes, a literal secret assigned to a
  credential-looking key, an e-mail + password pair, or a tracked `.env`/`.pem`/
  `*credential*`/`wifi_local.json` file); `--self-test` is the red canary. Run it
  before committing.

Because the burner API is signature-protected (see §1), the upload is a
**browser** flow, not a scripted POST: sign in in the browser, use the form, and
submit. `python tools/burner_upload.py --probe` shows the wall live
(`403 REQUEST_SIGNATURE_INVALID`).

## 5. Review and follow-up

- A public listing is reviewed by M5Stack. Until it passes, the version is a
  private draft (share codes still work). Re-submit only a new **version** to
  update; do not re-create the firmware.
- If the release is corrected, stage a new version (`--version`) and upload that;
  the M5BURNER.json `binSha256` is the integrity anchor.

## 6. Legacy desktop path (optional, not used)

The old desktop `M5Stack-Firmware` path uses an `m5burner.json` plus a
`firmware/<name>_<offset>.bin` split set and a pull request to
[`m5stack/M5Stack-Firmware`](https://github.com/m5stack/M5Stack-Firmware). It is
not required for the burner.m5stack.com developer upload and is intentionally
**not** produced here; the single merged `.bin` is the artifact the web burner
accepts.
