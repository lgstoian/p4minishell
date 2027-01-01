#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""make_release.py - assemble the artifacts a public release ships.

This is the host-side counterpart to `release.md`: it drives the existing
pushers (never a second copy of their file lists), merges the firmware image,
archives the source tree, and writes a SHA256 manifest. It performs no
flashing itself; `push` delegates to the per-content pushers, which own the SD
layout.

Subcommands:
    bins     Merge bootloader + partition table + app into one flashable image
             via esptool, from an existing `idf.py` build directory.
    c6       Stage the per-board ESP32-C6 slave app images (esp32c6_hosted_slave-<board>.bin)
             from the coprocessor build dirs.
    burner   Validate and stage the single-file burner.m5stack.com package for the
             M5Stack Tab5 (merged .bin flashed at 0x0 + M5BURNER.json). The upload
             itself is a post-release step (burner.md, tools/burner_upload.py).
    srczip   `git archive` the committed tree into a clean source zip, leaving
             out the 430 MB refetchable managed_components/ (RESTORE.md says
             how to get them back from dependencies.lock).
    p4sync   Publish the self-contained Windows x64 P4Sync GUI and bundle it
             with the Python CLI/bridge + the harness modules it imports into
             p4sync-windows-x64-<version>.zip. No .NET runtime is required on
             the target PC; Python 3 + pyserial are.
    push     Run the SD pushers in order against a board (system apps, apps,
             assets, templates, dictionaries, fonts, the C6 image, packages).
    manifest Write release/SHA256SUMS over the artifacts in the output dir.
    all      bins + c6 + srczip + p4sync + manifest.

Usage:
    python tools/make_release.py bins   [--board jc1060p470c] [--build-dir build] [--out release] [--test-bin PATH]
    python tools/make_release.py c6     [--out release]
    python tools/make_release.py burner [--src release/p4minishell-m5stack_tab5.bin]
                                        [--version VERSION] [--check] [--self-test]
    python tools/make_release.py srczip [--out release]
    python tools/make_release.py p4sync [--out release] [--skip-publish]
    python tools/make_release.py push   COM6 [--sign NAME.priv.pem]
    python tools/make_release.py manifest [--out release]
    python tools/make_release.py all    [--board jc1060p470c] [--out release]
                                         [--allow-skip-p4sync --skip-reason TEXT]

Run with the ESP-IDF environment active (the merge calls esptool). The build
directory must already exist (`idf.py -B <dir> -DP4_BOARD=<board> build`).
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

from p4sync.capabilities import COMMAND_REQUIREMENTS  # noqa: E402

# Included at the archive root because the source zip leaves managed_components/
# out: the component manager refetches the pinned set, and the post-fetch
# patches are part of the source tree, not of the vendored drop.
RESTORE_MD = """# Restoring the ESP-IDF managed components

This source archive is the committed tree **without `managed_components/`**.
That directory is 430 MB of the ~480 MB checkout (about 10,700 files) and is
reproducible from `dependencies.lock`, so shipping it in every source zip only
makes the download more than five times larger (178 MB to about 29 MB).

`dependencies.lock` (kept at the repository root) pins every component name,
version and registry source. With an ESP-IDF 5.5.x environment active
(`export.ps1` on Windows, `. export.sh` elsewhere), run this from the directory
that contains this file:

    idf.py reconfigure

(or just `idf.py build`). The component manager downloads the pinned revisions
into `managed_components/`. Network access to components.espressif.com is
required for this step; later builds use the fetched copy.

A lock cut on a developer machine can contain `type: local` entries with an
absolute `path` (the archive keeps the lock byte-for-byte). If reconfigure
reports one of those paths as missing, remove that component's `source:` block
from `dependencies.lock` and rerun, or run `idf.py update-dependencies`;
`main/idf_component.yml` pins the same versions, so the manager fetches the
same releases from the registry.

The repository also carries small hand-authored patches on top of some fetched
components (LVGL async/PSRAM hardening, the button-matrix getter used by the
TUI touch verbs, the board BSP and esp_hosted fixes). Re-apply them after the
fetch:

    patch -p1 < tools/managed_patches.patch

(or `git apply tools/managed_patches.patch` in a checkout). On Windows,
`powershell -File tools/reapply_managed_patches.ps1` does the same and also
restores the extended `lv_font_unscii_16.c`; that font is a tracked file under
`managed_components/` in the full repository, so it is not in this archive.
Without it the fetched stock LVGL font is used, which still builds and runs but
draws a box in LVGL chrome for symbols outside its ranges. Copy it from the
source repository at the same tag if you need the extended glyph set.

Everything else - the board BSPs under `boards/`, the C6 co-processor project,
the Unity tests, `assets/fonts/`, every host tool, and the P4Sync host CLI/bridge
plus Windows WPF GUI source under `tools/p4sync/` and `apps/p4sync_gui/` - is a
committed file and is present in this archive. MSBuild `bin/`, `obj/` and
`build/` outputs are never included.
"""

# P4Sync integration: the GUI source is part of the committed tree, so git
# archive ships it. These pathspecs plus verify_srczip() keep MSBuild outputs
# out even if someone stages bin/obj by mistake.
SRC_ZIP_PREFIX = "p4minishell/"
SRC_ZIP_EXCLUDES = (
    ":(glob,exclude)apps/p4sync_gui/**/bin",
    ":(glob,exclude)apps/p4sync_gui/**/bin/**",
    ":(glob,exclude)apps/p4sync_gui/**/obj",
    ":(glob,exclude)apps/p4sync_gui/**/obj/**",
    ":(glob,exclude)apps/p4sync_gui/**/build",
    ":(glob,exclude)apps/p4sync_gui/**/build/**",
    ":(exclude)tools/p4sync/__pycache__",
)
SRC_ZIP_REQUIRED = (
    "apps/p4sync_gui/README.md",
    "apps/p4sync_gui/P4SyncGui.sln",
    "apps/p4sync_gui/src/P4SyncGui/P4SyncGui.csproj",
    "apps/p4sync_gui/src/P4SyncBridge/P4SyncBridge.csproj",
    "apps/p4sync_gui/tests/P4SyncBridge.Tests/P4SyncBridge.Tests.csproj",
    "tools/p4sync/README.md",
)

# Standalone Windows P4Sync bundle. The GUI is published self-contained (no
# .NET install needed on the PC); the Python side needs the bridge plus the
# harness modules it imports lazily. Credentials are NEVER copied.
P4SYNC_GUI_PROJECT = "apps/p4sync_gui/src/P4SyncGui/P4SyncGui.csproj"
P4SYNC_PY_FILES = (
    "tools/p4sync/__init__.py",
    "tools/p4sync/__main__.py",
    "tools/p4sync/protocol.py",
    "tools/p4sync/client.py",
    "tools/p4sync/common.py",
    "tools/p4sync/session.py",
    "tools/p4sync/handlers.py",
    "tools/p4sync/bridge.py",
    "tools/p4sync/README.md",
    "tools/p4test/__init__.py",
    "tools/p4test/device.py",
    "tools/p4test/session.py",
    "tools/p4test/sdbridge.py",
    "tools/p4test/screenshot.py",
    "tools/p4test/local_config.py",
    "tools/p4test/panic_symbols.py",
    "tools/p4test/asserts.py",
    "tools/p4test/perf.py",
    "tools/p4test/runner.py",
    "tools/p4test/theme_guard.py",
    "tools/p4test/visual.py",
    "tools/p4test/visual_sweep.py",
    "tools/p4test/agent.py",
    "tools/p4test/sdbridge_selftest.py",
    "tools/pim_sync.py",
    "tools/board_ports.py",
    "tools/shell_session.py",
)
P4SYNC_BUNDLE_DOCS = (
    ("p4sync.md", "P4SYNC-GUIDE.md"),
    ("licence.md", "LICENCE.md"),
)
P4SYNC_REQUIRED_ENTRIES = (
    "P4SyncGui/P4SyncGui.exe",
    "tools/p4sync/bridge.py",
    "tools/p4sync/common.py",
    "tools/p4sync/session.py",
    "tools/p4sync/handlers.py",
    "tools/p4sync/__main__.py",
    "tools/p4test/session.py",
    "tools/pim_sync.py",
    "tools/shell_session.py",
    "tools/board_ports.py",
    "P4SYNC-GUIDE.md",
    "README-FIRST.md",
    "run-p4sync.cmd",
    "P4SYNC-BUILD.json",
)
P4SYNC_FORBIDDEN = ("wifi_local.json", ".priv.pem", "__pycache__", "/bin/", "/obj/", "\\bin\\", "\\obj\\")

P4SYNC_README = """P4Sync - Windows x64 standalone bundle
======================================

This bundle contains the self-contained P4Sync desktop GUI (no .NET install
needed) plus the Python CLI/bridge and the host-harness modules the bridge
imports. It talks to an attached P4MiniShell board over USB serial; it does not
flash or modify firmware.

Run the GUI
-----------
    run-p4sync.cmd

The launcher sets PYTHONPATH to the bundled tools/ directory and starts
P4SyncGui\\P4SyncGui.exe. No COM port is hardcoded: use the Devices page to
discover boards. For an offline demonstration, start the GUI with --mock:

    P4SyncGui\\P4SyncGui.exe --mock

Prerequisites
-------------
  * Windows 11 x64
  * Python 3.10+ with pyserial:  python -m pip install pyserial
  * A P4MiniShell board running the matching release firmware

Agent CLI (same bridge, machine-readable --json output)
-------------------------------------------------------
    python tools/p4sync --mock devices --json
    python tools/p4sync devices --json
    python tools/p4sync status --json --port COM3
    python tools/p4sync shell --json --port COM3 --command "ver"
    python tools/p4sync push --json --port COM3 --local FILE --remote sd:/APPS/FILE
    python tools/p4sync pull --json --port COM3 --remote sd:/APPS/FILE --local FILE
    python tools/p4sync screenshot --json --port COM3 --out shot.png

Full usage and screenshots: P4SYNC-GUIDE.md. Bridge contract and tests are in
tools/p4sync/README.md. Licences: LICENCE.md.

A --mock pass is a board-free demonstration, never hardware sign-off.
"""

P4SYNC_LAUNCHER = """@echo off
rem P4Sync standalone launcher (no .NET install required).
setlocal
set "P4SYNC_ROOT=%~dp0"
set "PYTHONPATH=%P4SYNC_ROOT%tools;%PYTHONPATH%"
start "" "%P4SYNC_ROOT%P4SyncGui\\P4SyncGui.exe" %*
endlocal
"""

# SD pushers, in the order content must land (system apps, then apps, then the
# asset manifests that describe them, then docs/fonts, then install bundles).
# Each owns its own layout; this list only sequences them.
PUSHERS = [
    ("apps/companion/push_sd.py", []),      # Companion + system BATs
    ("apps/push_apps.py", []),              # reference apps (root BAT + APPS/.APPINFO)
    ("apps/push_assets.py", []),            # generated assets + .ASSETS manifests
    ("apps/push_templates.py", []),         # sd:/TEMPLATES
    ("apps/push_dicts.py", []),             # sd:/DICTS
    ("push_fonts.py", []),                  # sd:/FONTS
    ("apps/push_c6.py", []),                # sd:/esp32c6_hosted_slave.bin (c6ota default)
    ("apps/push_pkgs.py", ["--sign"]),      # PKGS/<APP> bundles (sign optional)
]

BOARD_FLASH = {
    # board -> esptool --chip value for merge_bin (flash geometry comes from
    # the build's flash_args file)
    "jc1060p470c": "esp32p4",
    "m5stack_tab5": "esp32p4",
}

# board -> the IDF build directory this repo uses for it. `p4sync flash`
# defaults to this so a normal `idf.py -B build-tab5 -DP4_BOARD=m5stack_tab5
# build` is enough before flashing; an explicit build dir still wins.
BOARD_BUILD_DIR = {
    "jc1060p470c": "build",
    "m5stack_tab5": "build-tab5",
}

# --- M5Stack burner (burner.m5stack.com) --------------------------------
# burner.m5stack.com flashes a single merged .bin at offset 0x0 and auto-detects
# the chip; the Tab5 image already has that shape (bootloader 0x2000, partition
# table 0x8000, factory app 0x10000, 16 MB flash, no OTA slots). `burner`
# validates that shape, stages the upload file and writes the developer-upload
# manifest. It never logs in, uploads or touches a board: the upload itself is a
# post-release step (burner.md, tools/burner_upload.py).
BURNER_BOARD = "m5stack_tab5"
BURNER_DEVICE = "M5Stack Tab5"
BURNER_CHIP = "esp32p4"
BURNER_FLASH_BYTES = 16 * 1024 * 1024
BURNER_BOOT_OFFSET = 0x2000
BURNER_PART_OFFSET = 0x8000
BURNER_APP_OFFSET = 0x10000
BURNER_IMAGE_MAGIC = 0xE9
# Partition-table header magic (bytes AA 50 at the partition-table offset).
BURNER_PART_MAGIC = b"\xaa\x50"
# Bootloader/app image header byte 3: high nibble = flash size, low nibble =
# flash frequency (ESP-IDF esp_image_header_t). 4 == 16 MB, 0xF == 80 MHz.
BURNER_FLASH_SIZE_MB = {0: 1, 1: 2, 2: 4, 3: 8, 4: 16}
BURNER_FLASH_FREQ_MHZ = {0: 40, 1: 26, 2: 20, 0xF: 80}
BURNER_COVER_IMAGE = "docs/assets/shell-idle.png"
BURNER_REPO_URL = "https://github.com/lgstoian/p4minishell"
BURNER_OUT_DIR = "release/m5burner"
BURNER_BIN_NAME = "p4minishell-m5stack_tab5-%s.bin"
BURNER_MANIFEST = "M5BURNER.json"
BURNER_UPLOAD_URL = "https://burner.m5stack.com/developer/firmware/upload"

BURNER_UPLOAD_NOTES = (
    "Single merged .bin written at flash offset 0x0; the burner auto-detects the "
    "ESP32-P4 and the 16 MB flash.",
    "Full erase: burner wipes the whole 16 MB flash, so the SPIFFS data partition "
    "(user files, the vault, installed apps) is erased too. Back up first.",
    "The ESP32-C6 co-processor is NOT in this image. After flashing, push "
    "esp32c6_hosted_slave-m5stack_tab5.bin to the SD root as "
    "esp32c6_hosted_slave.bin and run `c6ota default` (apps/push_c6.py does this).",
    "A public listing is reviewed by M5Stack; an uploaded version stays "
    "private/draft (or share-code only) until the review passes.",
    "Credentials: M5STACK_EMAIL / M5STACK_PASSWORD come from the environment or a "
    "release-only secret store, never from the repository. The burner API needs a "
    "logged-in browser session plus a signed request, so the upload is driven from "
    "the browser (burner.md).",
)


def log(msg):
    print("[release] " + msg)


def run(cmd, dry_run, cwd=ROOT):
    printable = " ".join(cmd)
    if dry_run:
        log("DRY-RUN: " + printable)
        return 0
    log(printable)
    return subprocess.call(cmd, cwd=cwd)


def cmd_bins(args):
    board = args.board
    if board not in BOARD_FLASH:
        log("unknown board %r (expected one of %s)" % (board, ", ".join(BOARD_FLASH)))
        return 2
    chip = BOARD_FLASH[board]
    build = os.path.join(ROOT, args.build_dir)
    flash_args = os.path.join(build, "flash_args")
    if not args.dry_run and not os.path.isfile(flash_args):
        log("no %s - build the project first: idf.py -B %s -DP4_BOARD=%s build"
            % (flash_args, args.build_dir, board))
        return 1

    out_dir = os.path.join(ROOT, args.out)
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, "p4minishell-%s.bin" % board)

    # build/flash_args already carries --flash_mode/--flash_freq/--flash_size
    # and build-relative file paths, so run esptool from the build directory
    # and pass only the chip plus the args file.
    rc = run([
        sys.executable, "-m", "esptool", "--chip", chip, "merge_bin",
        "-o", out, "@flash_args",
    ], args.dry_run, cwd=build)
    if rc != 0:
        log("merge_bin failed (is the ESP-IDF environment active?)")
        return rc
    log("wrote " + out)

    if args.test_bin and os.path.isfile(args.test_bin):
        dst = os.path.join(out_dir, "p4minishell-tests-%s.bin" % board)
        if args.dry_run:
            log("DRY-RUN: copy %s -> %s" % (args.test_bin, dst))
        else:
            shutil.copyfile(args.test_bin, dst)
            log("wrote " + dst)
    return 0


def cmd_c6(args):
    """Copy the per-board ESP32-C6 slave app images into the output dir.

    The images are produced by the coprocessor project (one build dir per
    board); this only stages them as release artifacts with distinct names.
    `push` also deploys the matching image to the SD card as
    `esp32c6_hosted_slave.bin` for `c6ota default`.
    """
    src_dir = os.path.join(ROOT, "coprocessor", "esp32c6_slave")
    out_dir = os.path.join(ROOT, args.out)
    os.makedirs(out_dir, exist_ok=True)
    rc = 0
    for board in BOARD_FLASH:
        src = os.path.join(src_dir, "build-%s" % board, "esp32c6_hosted_slave.bin")
        dst = os.path.join(out_dir, "esp32c6_hosted_slave-%s.bin" % board)
        if not os.path.isfile(src):
            log("missing %s - build it first: "
                "cd coprocessor/esp32c6_slave && idf.py -B build-%s -DC6_BOARD=%s build"
                % (src, board, board))
            rc = 1
            continue
        if args.dry_run:
            log("DRY-RUN: copy %s -> %s" % (src, dst))
        else:
            shutil.copyfile(src, dst)
            log("wrote " + dst)
    return rc


def inspect_merged_image(path):
    """Read the merged image's flash layout, or raise ValueError on a mismatch.

    This is the burner's shape check (offsets, magics, flash geometry) - the
    same fields `esptool image-info` reports, read straight from the merged
    file because a merged image starts with 0xFF and esptool cannot parse it.
    It is not a second esptool: nothing here is used to flash.
    """
    size = os.path.getsize(path)
    if size > BURNER_FLASH_BYTES:
        raise ValueError("image is %d bytes, larger than the %d-byte flash"
                         % (size, BURNER_FLASH_BYTES))
    if size <= BURNER_APP_OFFSET:
        raise ValueError("image is only %d bytes; the app must start at 0x%X"
                         % (size, BURNER_APP_OFFSET))
    with open(path, "rb") as fh:
        blob = fh.read()
    first = next((i for i, byte in enumerate(blob) if byte != 0xFF), None)
    if first != BURNER_BOOT_OFFSET:
        shown = "none" if first is None else "0x%X" % first
        raise ValueError("first non-0xFF byte is %s, expected the bootloader at 0x%X"
                         % (shown, BURNER_BOOT_OFFSET))
    if blob[BURNER_BOOT_OFFSET] != BURNER_IMAGE_MAGIC:
        raise ValueError("no ESP image magic 0x%02X at 0x%X"
                         % (BURNER_IMAGE_MAGIC, BURNER_BOOT_OFFSET))
    if blob[BURNER_APP_OFFSET] != BURNER_IMAGE_MAGIC:
        raise ValueError("no ESP image magic 0x%02X at 0x%X (factory app)"
                         % (BURNER_IMAGE_MAGIC, BURNER_APP_OFFSET))
    if blob[BURNER_PART_OFFSET:BURNER_PART_OFFSET + 2] != BURNER_PART_MAGIC:
        raise ValueError("partition-table magic %s not found at 0x%X"
                         % (BURNER_PART_MAGIC.hex(), BURNER_PART_OFFSET))
    header = blob[BURNER_BOOT_OFFSET + 3]
    flash_nibble = (header >> 4) & 0x0F
    flash_mb = BURNER_FLASH_SIZE_MB.get(flash_nibble)
    if flash_mb != 16:
        raise ValueError("bootloader header declares flash size %s MB (nibble %d), "
                         "expected 16 MB" % (flash_mb if flash_mb else "?", flash_nibble))
    with open(path, "rb") as fh:
        digest = hashlib.sha256(fh.read()).hexdigest()
    return {
        "size": size,
        "sha256": digest,
        "flash_mb": flash_mb,
        "flash_mhz": BURNER_FLASH_FREQ_MHZ.get(header & 0x0F),
    }


def _burner_write_image(path, **overrides):
    """Build a minimal merged-image shape for the burner self-test canaries."""
    values = {
        "boot_offset": BURNER_BOOT_OFFSET,
        "boot_magic": BURNER_IMAGE_MAGIC,
        "part_offset": BURNER_PART_OFFSET,
        "part_magic": BURNER_PART_MAGIC,
        "app_offset": BURNER_APP_OFFSET,
        "app_magic": BURNER_IMAGE_MAGIC,
        "flash_nibble": 4,
        "size": BURNER_APP_OFFSET + 0x1000,
    }
    values.update(overrides)
    blob = bytearray(b"\xff" * values["size"])
    if values["boot_offset"] < len(blob):
        blob[values["boot_offset"]] = values["boot_magic"]
        blob[values["boot_offset"] + 3] = (values["flash_nibble"] << 4) | 0x0F
    if values["part_offset"] + 2 <= len(blob):
        blob[values["part_offset"]:values["part_offset"] + 2] = values["part_magic"]
    if values["app_offset"] < len(blob):
        blob[values["app_offset"]] = values["app_magic"]
        blob[values["app_offset"] + 3] = (values["flash_nibble"] << 4) | 0x0F
    with open(path, "wb") as fh:
        fh.write(blob)


def burner_self_test():
    """Red canary: a well-formed merged image passes, wrong shapes go red."""
    stage = tempfile.mkdtemp(prefix="burner-selftest-")
    failures = []
    try:
        good = os.path.join(stage, "good.bin")
        _burner_write_image(good)
        try:
            info = inspect_merged_image(good)
            if info["flash_mb"] != 16:
                failures.append("good image did not report 16 MB flash")
        except ValueError as exc:
            failures.append("good image was rejected: %s" % exc)

        cases = [
            ("bad boot offset", {"boot_offset": 0x1000}, "0x%X" % BURNER_BOOT_OFFSET),
            ("bad app magic", {"app_magic": 0x00}, "0x%02X" % BURNER_IMAGE_MAGIC),
            ("bad partition magic", {"part_magic": b"\x00\x00"}, BURNER_PART_MAGIC.hex()),
            ("bad flash size", {"flash_nibble": 3}, "16 MB"),
            ("truncated", {"size": BURNER_APP_OFFSET}, "app must start"),
            ("too large", {"size": BURNER_FLASH_BYTES + 1}, "larger than"),
        ]
        for label, overrides, needle in cases:
            path = os.path.join(stage, "bad.bin")
            try:
                _burner_write_image(path, **overrides)
                try:
                    inspect_merged_image(path)
                    failures.append("%s: a bad image was accepted" % label)
                except ValueError as exc:
                    if needle not in str(exc):
                        failures.append("%s: rejected for the wrong reason (%s)"
                                        % (label, exc))
            finally:
                if os.path.exists(path):
                    os.remove(path)
    finally:
        shutil.rmtree(stage, ignore_errors=True)
    if failures:
        for failure in failures:
            log("SELF-TEST FAIL: " + failure)
        return 1
    log("burner self-test: good image accepted, %d bad shapes rejected" % len(cases))
    return 0


def normalize_version(version):
    """A burner version always carries exactly one leading 'v'."""
    version = (version or "").strip()
    if not version:
        raise RuntimeError("empty version")
    if not version.startswith("v"):
        version = "v" + version
    return version


def burner_description(version):
    return ("P4MiniShell %s - a DOS-style shell with a batch language, TUI apps, "
            "a password vault and a browser for the M5Stack Tab5 (ESP32-P4)."
            % version)


def burner_manifest(version, staged_bin, info):
    """The developer-upload manifest burner.m5stack.com asks for."""
    rel_bin = os.path.relpath(staged_bin, ROOT).replace(os.sep, "/")
    return {
        "name": "P4MiniShell",
        "firmwareName": "P4MiniShell",
        "version": version,
        "versionName": version,
        "description": burner_description(version),
        "firmwareDescription": burner_description(version),
        "versionDescription": "Merged M5Stack Tab5 (ESP32-P4) firmware image, "
                              "flashed at offset 0x0.",
        "repository": BURNER_REPO_URL,
        "sourceUrl": BURNER_REPO_URL,
        "device": BURNER_DEVICE,
        "deviceSlug": "tab5",
        "chip": BURNER_CHIP,
        "flashSize": "16MB",
        "flashOffset": "0x0",
        "binFile": rel_bin,
        "binSha256": info["sha256"],
        "coverImage": BURNER_COVER_IMAGE,
        "uploadUrl": BURNER_UPLOAD_URL,
        "visibility": "PRIVATE",
        "notes": list(BURNER_UPLOAD_NOTES),
    }


def cmd_burner(args):
    if args.self_test:
        return burner_self_test()
    if args.board != BURNER_BOARD:
        log("burner packaging is Tab5-specific: --board %s (got %r)"
            % (BURNER_BOARD, args.board))
        return 2
    version = normalize_version(args.version or release_version())
    out_dir = os.path.join(ROOT, args.out)
    staged_bin = os.path.join(out_dir, BURNER_BIN_NAME % version)
    manifest = os.path.join(out_dir, BURNER_MANIFEST)
    src_rel = args.src or ("release/p4minishell-%s.bin" % BURNER_BOARD)
    src = src_rel if os.path.isabs(src_rel) else os.path.join(ROOT, src_rel)
    if not os.path.isfile(src):
        log("no merged image at %s - run: make_release.py bins --board %s --build-dir %s"
            % (src, BURNER_BOARD, BOARD_BUILD_DIR.get(BURNER_BOARD, "build")))
        return 1
    try:
        info = inspect_merged_image(src)
    except ValueError as exc:
        log("burner validation failed for %s: %s" % (src, exc))
        return 1
    log("validated %s: %d bytes, bootloader 0x%X, partition table 0x%X, "
        "app 0x%X, %d MB / %s MHz flash (sha256=%s)"
        % (src, info["size"], BURNER_BOOT_OFFSET, BURNER_PART_OFFSET,
           BURNER_APP_OFFSET, info["flash_mb"],
           info["flash_mhz"] if info["flash_mhz"] else "?",
           info["sha256"][:16]))

    if args.check:
        if os.path.isfile(staged_bin):
            try:
                staged = inspect_merged_image(staged_bin)
            except ValueError as exc:
                log("staged burner image %s is invalid: %s" % (staged_bin, exc))
                return 1
            if staged["sha256"] != info["sha256"]:
                log("staged burner image differs from %s; re-stage it" % src)
                return 1
            log("staged %s matches the source (sha256=%s)"
                % (staged_bin, staged["sha256"][:16]))
        else:
            log("no staged burner image yet (%s)" % staged_bin)
        if os.path.isfile(manifest):
            try:
                with open(manifest, "r", encoding="utf-8") as fh:
                    data = json.load(fh)
            except (OSError, ValueError) as exc:
                log("staged %s is unreadable: %s" % (manifest, exc))
                return 1
            if data.get("version") != version:
                log("staged %s names version %r, expected %r"
                    % (manifest, data.get("version"), version))
                return 1
            log("staged %s names version %s" % (manifest, version))
        return 0

    if args.dry_run:
        log("DRY-RUN: copy %s -> %s" % (src, staged_bin))
        log("DRY-RUN: write %s" % manifest)
        return 0
    os.makedirs(out_dir, exist_ok=True)
    shutil.copyfile(src, staged_bin)
    with open(manifest, "w", newline="\n", encoding="utf-8") as fh:
        json.dump(burner_manifest(version, staged_bin, info), fh, indent=2)
        fh.write("\n")
    log("wrote %s (%d bytes)" % (staged_bin, info["size"]))
    log("wrote %s" % manifest)
    return 0


def verify_srczip(out):
    """Fail loudly if P4Sync GUI source is missing or MSBuild outputs shipped."""
    try:
        with zipfile.ZipFile(out) as archive:
            names = set(archive.namelist())
    except (OSError, zipfile.BadZipFile) as exc:
        log("could not inspect %s: %s" % (out, exc))
        return 1
    missing = [p for p in SRC_ZIP_REQUIRED if SRC_ZIP_PREFIX + p not in names]
    gui_prefix = SRC_ZIP_PREFIX + "apps/p4sync_gui/"
    bad = [name for name in names
           if name.startswith(gui_prefix)
           and any("/%s/" % part in name for part in ("bin", "obj", "build"))]
    if missing:
        log("source zip is missing committed P4Sync source: %s" % ", ".join(missing))
        return 1
    if bad:
        log("source zip ships MSBuild outputs: %s" % ", ".join(sorted(bad)[:10]))
        return 1
    log("source zip verified: P4Sync GUI source present, no bin/obj/build outputs")
    return 0


def cmd_srczip(args):
    out_dir = os.path.join(ROOT, args.out)
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, "p4minishell-src.zip")
    # git archive ships exactly the tracked tree (build/, sdkconfig, generated
    # files are git-ignored, so the zip is already clean). managed_components/
    # is tracked but refetchable from dependencies.lock: it is 430 MB of the
    # 480 MB tree, so the source zip leaves it out instead of tripling the
    # download (the repo still tracks it; only this artifact omits it).
    rc = run(["git", "archive", "--format=zip",
              "--prefix=p4minishell/", "-o", out, "HEAD",
              ":(exclude)managed_components", *SRC_ZIP_EXCLUDES], args.dry_run)
    if rc != 0:
        return rc

    # git archive only writes committed blobs, so RESTORE.md is added to the
    # archive (not to the working tree) as the one file that explains the
    # omission. Appending rewrites the central directory, which zipfile does;
    # the earlier entries stay byte-for-byte as git wrote them.
    dest = "p4minishell/RESTORE.md"
    if args.dry_run:
        log("DRY-RUN: add %s to %s" % (dest, out))
        log("DRY-RUN: verify %d P4Sync source paths present and no "
            "bin/obj/build outputs" % len(SRC_ZIP_REQUIRED))
        return 0
    try:
        with zipfile.ZipFile(out, "a", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr(dest, RESTORE_MD)
    except (OSError, zipfile.BadZipFile) as exc:
        log("could not add %s: %s" % (dest, exc))
        return 1
    log("wrote %s (managed_components/ excluded, %s added)" % (out, dest))
    return verify_srczip(out)


def cmd_push(args):
    port = args.port
    for script, flags in PUSHERS:
        cmd = [sys.executable, script, port]
        if "--sign" in flags and args.sign:
            cmd += ["--sign", args.sign]
        rc = run(cmd, args.dry_run)
        if rc != 0:
            log("%s failed (rc=%d); stopping" % (script, rc))
            return rc
    log("all SD content pushed")
    return 0


def release_version():
    """Read the frozen P4_CONFIG_VERSION_* macros from the committed config."""
    path = os.path.join(ROOT, "p4minishell_config.h")
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        text = fh.read()
    parts = []
    for macro in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(r"#define\s+P4_CONFIG_VERSION_%s\s+(\d+)" % macro, text)
        if not match:
            raise RuntimeError("missing P4_CONFIG_VERSION_%s" % macro)
        parts.append(match.group(1))
    return "v" + ".".join(parts)


def git_sha() -> str:
    """Short commit sha for the build manifest ('unknown' when unavailable)."""
    try:
        out = subprocess.check_output(["git", "rev-parse", "--short", "HEAD"],
                                      cwd=ROOT, text=True,
                                      stderr=subprocess.DEVNULL).strip()
        return out or "unknown"
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def sha256_file(path: str) -> str:
    with open(path, "rb") as handle:
        return hashlib.sha256(handle.read()).hexdigest()


def run_p4sync_gate(dry_run: bool) -> int:
    """The board-free P4Sync gate is a package-time pre-gate (never HW sign-off)."""
    for mode in ("--check", "--parity"):
        if run([sys.executable, os.path.join(TOOLS, "p4sync_gate.py"), mode],
               dry_run) != 0:
            log("p4sync_gate %s failed" % mode)
            return 1
    return 0


def p4sync_build_manifest(version: str, gui_dir: str) -> dict:
    """The embedded build provenance the release gate verifies."""
    return {
        "firmware_version": version,
        "git_sha": git_sha(),
        "bridge_sha256": sha256_file(os.path.join(TOOLS, "p4sync", "bridge.py")),
        "gui_sha256": sha256_file(os.path.join(gui_dir, "P4SyncGui.exe")),
        "contract_sha256": sha256_file(
            os.path.join(TOOLS, "p4sync", "capabilities.py")),
        "gui_contract_sha256": sha256_file(os.path.join(
            ROOT, "apps", "p4sync_gui", "src", "P4SyncBridge", "BridgeData.cs")),
        "commands": sorted(COMMAND_REQUIREMENTS),
    }


def cmd_p4sync(args):
    """Publish a standalone Windows x64 P4Sync bundle for the GitHub release."""
    out_dir = os.path.join(ROOT, args.out)
    if not args.dry_run and not os.path.isdir(out_dir):
        os.makedirs(out_dir)
    version = release_version()
    target = os.path.join(out_dir, "p4sync-windows-x64-%s.zip" % version)
    # Package-time pre-gate: the bridge/CLI/parity contract must be green before
    # a bundle is published. Board-free, never hardware sign-off.
    rc = run_p4sync_gate(args.dry_run)
    if rc != 0:
        return rc

    stage = tempfile.mkdtemp(prefix="p4sync-release-")
    try:
        gui_dir = os.path.join(stage, "P4SyncGui")
        if args.skip_publish:
            gui_dir = os.path.join(
                ROOT, "apps/p4sync_gui/src/P4SyncGui/bin/Release/net10.0-windows/win-x64/publish")
            log("reusing published GUI at %s" % gui_dir)
        else:
            rc = run(["dotnet", "publish", P4SYNC_GUI_PROJECT, "-c", "Release",
                      "-r", "win-x64", "--self-contained", "true", "-o", gui_dir],
                     args.dry_run)
            if rc != 0:
                log("dotnet publish failed (rc=%d); is the .NET 10 SDK installed?" % rc)
                return rc
        if not args.dry_run and not os.path.isfile(os.path.join(gui_dir, "P4SyncGui.exe")):
            log("no P4SyncGui.exe in the publish output")
            return 1

        if args.dry_run:
            log("DRY-RUN: write %s (self-contained GUI + Python bridge/harness)" % target)
            return 0

        with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
            if os.path.isdir(gui_dir):
                for folder, _dirs, files in os.walk(gui_dir):
                    for name in sorted(files):
                        full = os.path.join(folder, name)
                        arc = "P4SyncGui/" + os.path.relpath(full, gui_dir).replace(os.sep, "/")
                        zf.write(full, arc)
            for rel in P4SYNC_PY_FILES:
                src = os.path.join(ROOT, rel)
                if not os.path.isfile(src):
                    log("missing bundled source: %s" % rel)
                    return 1
                zf.write(src, rel)
            for src_rel, arc in P4SYNC_BUNDLE_DOCS:
                zf.write(os.path.join(ROOT, src_rel), arc)
            zf.writestr("README-FIRST.md", P4SYNC_README)
            zf.writestr("run-p4sync.cmd", P4SYNC_LAUNCHER.replace("\n", "\r\n"))
            zf.writestr("P4SYNC-BUILD.json", json.dumps(
                p4sync_build_manifest(version, gui_dir), indent=2,
                sort_keys=True))

        with zipfile.ZipFile(target, "r") as zf:
            names = set(zf.namelist())
            missing = [entry for entry in P4SYNC_REQUIRED_ENTRIES if entry not in names]
            forbidden = [name for name in names
                         if any(bad in name for bad in P4SYNC_FORBIDDEN)]
        if missing or forbidden:
            if missing:
                log("bundle missing required entries: %s" % ", ".join(missing))
            if forbidden:
                log("bundle contains forbidden entries: %s" % ", ".join(forbidden[:5]))
            return 1
        digest = hashlib.sha256(open(target, "rb").read()).hexdigest()
        log("wrote %s (%d entries, sha256=%s)" % (target, len(names), digest[:16]))
        return 0
    finally:
        shutil.rmtree(stage, ignore_errors=True)


def cmd_manifest(args):
    out_dir = os.path.join(ROOT, args.out)
    if not os.path.isdir(out_dir):
        log("no %s directory yet" % args.out)
        return 1
    target = os.path.join(out_dir, "SHA256SUMS")
    lines = []
    for name in sorted(os.listdir(out_dir)):
        path = os.path.join(out_dir, name)
        if not os.path.isfile(path) or name == "SHA256SUMS":
            continue
        digest = hashlib.sha256(open(path, "rb").read()).hexdigest()
        lines.append("%s  %s\n" % (digest, name))
    if args.dry_run:
        log("DRY-RUN: write %d hashes to %s" % (len(lines), target))
        return 0
    with open(target, "w", newline="\n") as f:
        f.writelines(lines)
    log("wrote %s (%d entries)" % (target, len(lines)))
    return 0


def main():
    parser = argparse.ArgumentParser(description="Assemble release artifacts.")
    parser.add_argument("--dry-run", action="store_true",
                        help="print actions without executing")
    sub = parser.add_subparsers(dest="command")

    p_bins = sub.add_parser("bins", help="merge firmware bins")
    p_bins.add_argument("--board", default="jc1060p470c")
    p_bins.add_argument("--build-dir", default="build")
    p_bins.add_argument("--out", default="release")
    p_bins.add_argument("--test-bin", default=None,
                        help="optional test/ app bin to include")
    p_bins.set_defaults(func=cmd_bins)

    p_c6 = sub.add_parser("c6", help="stage the per-board ESP32-C6 slave images")
    p_c6.add_argument("--out", default="release")
    p_c6.set_defaults(func=cmd_c6)

    p_burner = sub.add_parser("burner",
                              help="validate/stage the M5Stack burner package")
    p_burner.add_argument("--board", default=BURNER_BOARD,
                          help="board whose merged image is staged (Tab5 only)")
    p_burner.add_argument("--src", default=None,
                          help="merged image to validate/stage "
                               "(default release/p4minishell-<board>.bin)")
    p_burner.add_argument("--version", default=None,
                          help="override the staged version (e.g. v1.8.1-rc1)")
    p_burner.add_argument("--out", default=BURNER_OUT_DIR)
    p_burner.add_argument("--check", action="store_true",
                          help="validate only; never stage")
    p_burner.add_argument("--self-test", action="store_true",
                          help="run the red canary and exit")
    p_burner.set_defaults(func=cmd_burner)

    p_src = sub.add_parser("srczip", help="archive the source tree")
    p_src.add_argument("--out", default="release")
    p_src.set_defaults(func=cmd_srczip)

    p_p4sync = sub.add_parser("p4sync", help="bundle the Windows P4Sync binary")
    p_p4sync.add_argument("--out", default="release")
    p_p4sync.add_argument("--skip-publish", action="store_true",
                          help="reuse an existing self-contained publish directory")
    p_p4sync.set_defaults(func=cmd_p4sync)

    p_push = sub.add_parser("push", help="push SD content in order")
    p_push.add_argument("port")
    p_push.add_argument("--sign", default=None, help="ECDSA key for pkg bundles")
    p_push.set_defaults(func=cmd_push)

    p_man = sub.add_parser("manifest", help="write SHA256SUMS")
    p_man.add_argument("--out", default="release")
    p_man.set_defaults(func=cmd_manifest)

    p_all = sub.add_parser("all", help="bins + srczip + manifest")
    p_all.add_argument("--board", default="jc1060p470c")
    p_all.add_argument("--build-dir", default="build")
    p_all.add_argument("--out", default="release")
    p_all.add_argument("--test-bin", default=None)
    p_all.add_argument("--allow-skip-p4sync", action="store_true",
                       help="skip the Windows P4Sync publish step (requires a reason)")
    p_all.add_argument("--skip-reason", default=None,
                       help="reason recorded in release/P4SYNC-SKIP.txt when skipping")

    def cmd_all(args):
        # An 'all' run reuses the subcommand parsers' options.
        rc = cmd_bins(argparse.Namespace(
            board=args.board, build_dir=args.build_dir, out=args.out,
            test_bin=args.test_bin, dry_run=args.dry_run))
        if rc != 0:
            return rc
        rc = cmd_c6(argparse.Namespace(out=args.out, dry_run=args.dry_run))
        if rc != 0:
            return rc
        rc = cmd_srczip(argparse.Namespace(out=args.out, dry_run=args.dry_run))
        if rc != 0:
            return rc
        skipped = bool(args.allow_skip_p4sync)
        if skipped:
            reason = (args.skip_reason or "").strip()
            if not reason:
                log("error: --allow-skip-p4sync requires --skip-reason")
                return 2
            skip_file = os.path.join(ROOT, args.out, "P4SYNC-SKIP.txt")
            log("WARNING: skipping the P4Sync publish (reason: %s)" % reason)
            log("recording the skip in %s" % skip_file)
            if not args.dry_run:
                os.makedirs(os.path.join(ROOT, args.out), exist_ok=True)
                with open(skip_file, "w", newline="\n") as handle:
                    handle.write("P4Sync publish skipped: %s\n" % reason)
        else:
            rc = cmd_p4sync(argparse.Namespace(
                out=args.out, dry_run=args.dry_run, skip_publish=False))
            if rc != 0:
                return rc
        rc = cmd_manifest(argparse.Namespace(out=args.out, dry_run=args.dry_run))
        if rc != 0:
            return rc
        if skipped:
            log("WARNING: p4sync_release_gate not run because the bundle was skipped")
            return 0
        # The release gate opens the bundle and re-runs the P4Sync contract
        # gates; a red gate stops the release.
        rc = run([sys.executable,
                  os.path.join(TOOLS, "p4sync_release_gate.py"), "--check"],
                 args.dry_run)
        if rc != 0:
            log("p4sync_release_gate --check failed")
            return rc
        return 0

    p_all.set_defaults(func=cmd_all)

    args = parser.parse_args()
    if not getattr(args, "command", None):
        parser.print_help()
        return 2
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
