#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""burner_upload.py - credential-safe helper for burner.m5stack.com.

M5Stack's burner is a Web-Serial flasher with a developer upload form at
https://burner.m5stack.com/developer/firmware/upload. Verified against the live
site (2026-12-31):

  * the upload is a single merged .bin written at flash offset 0x0, chip
    auto-detected, plus Name / Version / Description / device / GitHub source
    URL / cover image; a public listing is reviewed, drafts and share codes are
    private;
  * every ``/api/v1/*`` call - even an unauthenticated one - is refused with
    ``403 REQUEST_SIGNATURE_INVALID`` unless it carries the site's anti-bot
    ``X-WB-*`` request signature, which the logged-in web app mints. There is no
    documented, scriptable upload API.

So this helper does **not** script the upload. It validates the staged package,
prints the exact browser checklist, and can probe the site's API to show why a
credential-only HTTP upload is not viable. The upload itself is driven from a
logged-in browser and is a **post-release** step: it must run only after the
matching GitHub release is published (see burner.md).

Credential handling (strict): M5STACK_EMAIL / M5STACK_PASSWORD are read from the
environment (or, for a release only, a file passed with --credential-file that
lives outside the repository). Values are never printed, logged, written to a
file, or placed in a URL/command line; this script refuses --email/--password
arguments so a secret can never land in shell history. The repo's
``tools/secret_guard.py`` rejects a tracked credential.

Usage:
    python tools/burner_upload.py --check          # validate the staged package
    python tools/burner_upload.py --checklist      # the browser upload steps
    python tools/burner_upload.py --probe          # why there is no JSON API
    python tools/burner_upload.py --self-test      # red canary
    python tools/burner_upload.py --require-release v1.8.1 --checklist

No board, no network except --probe. A pass is never hardware sign-off.
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

import make_release as mr  # noqa: E402

API_PROBE_URL = "https://burner.m5stack.com/api/v1/firmwares?pageNum=1&pageSize=1"
UPLOAD_URL = "https://burner.m5stack.com/developer/firmware/upload"
CREDENTIAL_KEYS = ("M5STACK_EMAIL", "M5STACK_PASSWORD")


def load_credentials(credential_file=None):
    """Return {key: value} for the burner credentials, or None when unset.

    The values are only ever held in memory. Reading a release-only staging file
    is allowed so the credential never has to be typed into a shell.
    """
    creds = {key: os.environ.get(key) for key in CREDENTIAL_KEYS}
    if credential_file:
        try:
            with open(credential_file, "r", encoding="utf-8") as fh:
                for line in fh:
                    line = line.strip()
                    if not line or line.startswith("#") or "=" not in line:
                        continue
                    key, _, value = line.partition("=")
                    key = key.strip()
                    if key in CREDENTIAL_KEYS and key not in creds_or_empty(creds):
                        creds[key] = value.strip().strip("\"'")
        except OSError:
            return None
    if not all(creds.get(key) for key in CREDENTIAL_KEYS):
        return None
    return creds


def creds_or_empty(creds):
    return {key: value for key, value in (creds or {}).items() if value}


def describe_credentials(creds):
    """Booleans only - never a value, never a length."""
    return {key: bool(creds and creds.get(key)) for key in CREDENTIAL_KEYS}


def staged_paths(out_dir):
    version = None
    manifest = os.path.join(ROOT, out_dir, mr.BURNER_MANIFEST)
    bin_name = None
    if os.path.isfile(manifest):
        with open(manifest, "r", encoding="utf-8") as fh:
            version = json.load(fh).get("version")
    if version:
        bin_name = mr.BURNER_BIN_NAME % version
    return manifest, (os.path.join(ROOT, out_dir, bin_name) if bin_name else None)


def check_staging(out_dir=mr.BURNER_OUT_DIR):
    """Validate the staged M5BURNER.json and its .bin against the burner shape."""
    manifest, staged_bin = staged_paths(out_dir)
    if not os.path.isfile(manifest):
        print("[burner-upload] no staged package at %s; run: "
              "python tools/make_release.py burner" % os.path.join(ROOT, out_dir))
        return 1
    try:
        with open(manifest, "r", encoding="utf-8") as fh:
            data = json.load(fh)
    except (OSError, ValueError) as exc:
        print("[burner-upload] %s is unreadable: %s" % (manifest, exc))
        return 1
    required = ("firmwareName", "versionName", "description", "sourceUrl",
                "device", "coverImage", "binFile", "binSha256")
    missing = [key for key in required if not data.get(key)]
    if missing:
        print("[burner-upload] %s is missing: %s" % (manifest, ", ".join(missing)))
        return 1
    if data.get("device") != mr.BURNER_DEVICE:
        print("[burner-upload] device is %r, expected %r"
              % (data.get("device"), mr.BURNER_DEVICE))
        return 1
    if not staged_bin or not os.path.isfile(staged_bin):
        print("[burner-upload] the staged .bin named in %s is missing" % manifest)
        return 1
    try:
        info = mr.inspect_merged_image(staged_bin)
    except ValueError as exc:
        print("[burner-upload] %s failed burner validation: %s" % (staged_bin, exc))
        return 1
    if info["sha256"] != data.get("binSha256"):
        print("[burner-upload] sha256 in %s does not match %s" % (manifest, staged_bin))
        return 1
    if not os.path.isfile(os.path.join(ROOT, data["coverImage"])):
        print("[burner-upload] cover image %s is missing" % data["coverImage"])
        return 1
    print("[burner-upload] staged package OK: %s (%s, %d bytes, sha256=%s)"
          % (data["versionName"], data["device"], info["size"], info["sha256"][:16]))
    return 0


def require_release(tag):
    """Refuse to prepare an upload until the matching GitHub release exists."""
    try:
        subprocess.run(["gh", "release", "view", tag], cwd=ROOT, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        print("[burner-upload] BLOCKED: no published GitHub release %r - the "
              "burner upload runs only after the release is published" % tag)
        return 1
    print("[burner-upload] GitHub release %s is published" % tag)
    return 0


def print_checklist(out_dir=mr.BURNER_OUT_DIR):
    manifest, _ = staged_paths(out_dir)
    version = "(staged version)"
    if os.path.isfile(manifest):
        with open(manifest, "r", encoding="utf-8") as fh:
            version = json.load(fh).get("version", version)
    print("M5Stack burner upload checklist (browser flow, %s)" % version)
    print("  1. Chrome or Edge with USB access; sign in at "
          "https://burner.m5stack.com (account).")
    print("  2. Open %s" % UPLOAD_URL)
    print("  3. Name: P4MiniShell")
    print("  4. Version: %s" % version)
    print("  5. Description: DOS-style shell with a batch language, TUI apps, a "
          "password vault and a browser for the M5Stack Tab5 (ESP32-P4).")
    print("  6. Device: M5Stack Tab5. Source URL: %s" % mr.BURNER_REPO_URL)
    print("  7. Cover image: %s" % mr.BURNER_COVER_IMAGE)
    print("  8. Firmware file: %s (single merged .bin, written at 0x0)"
          % os.path.join(out_dir, mr.BURNER_BIN_NAME % version))
    print("  9. WARNING: the flash is fully erased - the SPIFFS data partition "
          "(user files, vault, apps) is wiped. Back up first.")
    print(" 10. After flashing, flash the ESP32-C6 co-processor separately: push "
          "esp32c6_hosted_slave-m5stack_tab5.bin to the SD root as "
          "esp32c6_hosted_slave.bin and run `c6ota default`.")
    print(" 11. Submit; the public listing stays private/draft until M5Stack's "
          "review passes. A share code works before review.")
    return 0


def probe():
    """Show why there is no credential-only JSON upload: the signed-request wall."""
    request = urllib.request.Request(API_PROBE_URL, headers={"User-Agent": "p4minishell"})
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            print("[burner-upload] %s -> HTTP %d" % (API_PROBE_URL, response.status))
            return 0
    except urllib.error.HTTPError as exc:
        body = exc.read().decode("utf-8", "replace")
        code = ""
        try:
            code = (json.loads(body).get("data") or {}).get("errorCode", "")
        except ValueError:
            code = body[:80]
        print("[burner-upload] %s -> HTTP %d %s" % (API_PROBE_URL, exc.code, code))
        print("[burner-upload] the burner API is signed (X-WB-*), so a "
              "credential-only upload is not viable; drive the browser instead")
        return 0
    except (urllib.error.URLError, OSError) as exc:
        print("[burner-upload] probe failed (offline?): %s" % exc)
        return 0


def burner_upload_self_test():
    """Red canary: credentials never leak and a bad image is rejected."""
    failures = []
    canary = "hunter2-burner"
    # 1. A credential value must never appear in the description or the checklist.
    os.environ["M5STACK_EMAIL"] = "user@example.com"
    os.environ["M5STACK_PASSWORD"] = canary
    try:
        creds = load_credentials()
        if not creds:
            failures.append("credentials were not read from the environment")
        described = json.dumps(describe_credentials(creds))
        if canary in described or "user@example.com" in described:
            failures.append("describe_credentials leaked a value")
        if not describe_credentials(creds)["M5STACK_PASSWORD"]:
            failures.append("describe_credentials did not report presence")
    finally:
        os.environ.pop("M5STACK_EMAIL", None)
        os.environ.pop("M5STACK_PASSWORD", None)

    # 2. A credential file outside the repo is read without being printed.
    stage = tempfile.mkdtemp(prefix="burner-upload-selftest-")
    try:
        env_file = os.path.join(stage, "cred.env")
        with open(env_file, "w", encoding="utf-8") as fh:
            fh.write("M5STACK_EMAIL=user@example.com\nM5STACK_PASSWORD=%s\n" % canary)
        creds = load_credentials(credential_file=env_file)
        if not creds:
            failures.append("credentials were not read from the staging file")
        # 3. A malformed image must be rejected by the shared validator.
        bad = os.path.join(stage, "bad.bin")
        with open(bad, "wb") as fh:
            fh.write(b"\xff" * (mr.BURNER_APP_OFFSET + 0x100))
        try:
            mr.inspect_merged_image(bad)
            failures.append("a malformed image was accepted")
        except ValueError:
            pass
    finally:
        for name in os.listdir(stage):
            os.remove(os.path.join(stage, name))
        os.rmdir(stage)
    if failures:
        for failure in failures:
            print("[burner-upload] SELF-TEST FAIL: " + failure)
        return 1
    print("[burner-upload] self-test: credential handling leaks nothing, "
          "bad image rejected")
    return 0


def main():
    parser = argparse.ArgumentParser(
        description="Credential-safe helper for burner.m5stack.com.")
    parser.add_argument("--check", action="store_true",
                        help="validate the staged package")
    parser.add_argument("--checklist", action="store_true",
                        help="print the browser upload checklist")
    parser.add_argument("--probe", action="store_true",
                        help="show why there is no credential-only JSON upload")
    parser.add_argument("--require-release", default=None, metavar="TAG",
                        help="refuse unless the GitHub release TAG is published")
    parser.add_argument("--credential-file", default=None, metavar="PATH",
                        help="release-only env file outside the repo (never written)")
    parser.add_argument("--self-test", action="store_true",
                        help="run the red canary and exit")
    args = parser.parse_args()

    if args.self_test:
        return burner_upload_self_test()
    if not (args.check or args.checklist or args.probe):
        parser.print_help()
        return 2
    if args.require_release:
        rc = require_release(args.require_release)
        if rc != 0:
            return rc
    if args.checklist:
        return print_checklist()
    if args.check:
        return check_staging()
    return probe()


if __name__ == "__main__":
    sys.exit(main())
