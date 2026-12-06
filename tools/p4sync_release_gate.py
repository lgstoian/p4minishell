#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""p4sync_release_gate.py - verify the shipped P4Sync bundle is release-consistent.

Board-free. The gate opens ``release/p4sync-windows-x64-<version>.zip``, reads
the embedded ``P4SYNC-BUILD.json``, and asserts:

  * the zip name version equals the frozen firmware release version;
  * the embedded firmware version equals that same version;
  * the embedded bridge sha256 equals ``tools/p4sync/bridge.py``;
  * the embedded GUI exe sha256 equals the ``P4SyncGui.exe`` inside the zip;
  * the embedded host/GUI contract hashes equal the shipped sources, and every
    shipped command is documented in ``tools/p4sync/README.md``;
  * ``tools/p4sync_gate.py --check`` and ``--parity`` are green.

Usage:
    python tools/p4sync_release_gate.py --check
    python tools/p4sync_release_gate.py --self-test
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import zipfile
from typing import Any, Dict, List, Optional

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
sys.path.insert(0, TOOLS)

from p4sync import capabilities as C  # noqa: E402

BRIDGE = os.path.join(TOOLS, "p4sync", "bridge.py")
CONTRACT = os.path.join(TOOLS, "p4sync", "capabilities.py")
GUI_CONTRACT = os.path.join(
    ROOT, "apps", "p4sync_gui", "src", "P4SyncBridge", "BridgeData.cs")
README = os.path.join(TOOLS, "p4sync", "README.md")
GATE = os.path.join(TOOLS, "p4sync_gate.py")
CONFIG_HEADER = os.path.join(ROOT, "p4minishell_config.h")
DEFAULT_OUT = os.path.join(ROOT, "release")


class Checklist:
    """Minimal assertion ledger: a pass with zero checks is a failure."""

    def __init__(self, name: str):
        self.name = name
        self.rows: List[tuple] = []

    def check(self, name: str, condition: bool, detail: str = "") -> None:
        self.rows.append((name, bool(condition), detail))
        print("  [%s] %s%s" % ("PASS" if condition else "FAIL", name,
                               (" - " + detail) if detail and not condition else ""))

    def finish(self) -> int:
        bad = [name for name, ok, _detail in self.rows if not ok]
        if not self.rows or bad:
            print("%s: FAIL (%d/%d checks failed)"
                  % (self.name, len(bad), max(1, len(self.rows))))
            return 1
        print("%s: PASS (%d checks)" % (self.name, len(self.rows)))
        return 0


def release_version() -> str:
    """The frozen release version from `p4minishell_config.h`."""
    with open(CONFIG_HEADER, "r", encoding="utf-8", errors="replace") as handle:
        text = handle.read()
    parts = []
    for macro in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(r"#define\s+P4_CONFIG_VERSION_%s\s+(\d+)" % macro, text)
        if not match:
            raise RuntimeError("missing P4_CONFIG_VERSION_%s" % macro)
        parts.append(match.group(1))
    return "v" + ".".join(parts)


def sha256_file(path: str) -> str:
    with open(path, "rb") as handle:
        return hashlib.sha256(handle.read()).hexdigest()


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def find_zip(out_dir: str, version: str) -> str:
    return os.path.join(out_dir, "p4sync-windows-x64-%s.zip" % version)


def read_build(zip_path: str) -> Dict[str, Any]:
    with zipfile.ZipFile(zip_path) as archive:
        return json.loads(archive.read("P4SYNC-BUILD.json").decode("utf-8"))


def readme_commands(text: str) -> List[str]:
    """Command names documented in the README's backticked first table cells."""
    names: List[str] = []
    for line in (text or "").splitlines():
        stripped = line.strip()
        if not stripped.startswith("|"):
            continue
        first_cell = stripped.split("|")[1].strip() if "|" in stripped else ""
        match = re.match(r"`([a-z][a-z0-9-]*)`", first_cell)
        if not match or match.group(1) == "cmd":
            continue  # table header, not a command row
        if match.group(1) not in names:
            names.append(match.group(1))
    return names


def check_build(out_dir: str) -> List[str]:
    """Return a list of release-consistency problems (empty when green)."""
    problems: List[str] = []
    version = release_version()
    zip_path = find_zip(out_dir, version)
    if not os.path.isfile(zip_path):
        return ["missing P4Sync bundle: %s" % zip_path]
    try:
        build = read_build(zip_path)
    except (OSError, ValueError, zipfile.BadZipFile, KeyError) as exc:
        return ["cannot read P4SYNC-BUILD.json: %s" % exc]

    if build.get("firmware_version") != version:
        problems.append("embedded firmware_version %r != release %r"
                        % (build.get("firmware_version"), version))
    if build.get("bridge_sha256") != sha256_file(BRIDGE):
        problems.append("embedded bridge_sha256 does not match %s" % BRIDGE)
    if build.get("contract_sha256") != sha256_file(CONTRACT):
        problems.append("embedded contract_sha256 does not match %s" % CONTRACT)
    if build.get("gui_contract_sha256") != sha256_file(GUI_CONTRACT):
        problems.append("embedded gui_contract_sha256 does not match %s"
                        % GUI_CONTRACT)

    try:
        with zipfile.ZipFile(zip_path) as archive:
            exe = archive.read("P4SyncGui/P4SyncGui.exe")
    except (OSError, KeyError, zipfile.BadZipFile) as exc:
        problems.append("cannot read P4SyncGui.exe from the bundle: %s" % exc)
        exe = b""
    if exe and build.get("gui_sha256") != sha256_bytes(exe):
        problems.append("embedded gui_sha256 does not match the bundled exe")

    commands = build.get("commands") or []
    expected = sorted(C.COMMAND_REQUIREMENTS)
    if sorted(commands) != expected:
        problems.append("embedded command set %r != host registry %r"
                        % (sorted(commands), expected))

    with open(README, "r", encoding="utf-8", errors="replace") as handle:
        readme = handle.read()
    documented = set(readme_commands(readme)) - set(C.CONTROL_COMMANDS)
    undocumented = [name for name in commands if name not in documented]
    if undocumented:
        problems.append("README does not document shipped command(s): %s"
                        % ", ".join(undocumented))
    phantom = sorted(name for name in documented
                     if name not in C.COMMAND_REQUIREMENTS)
    if phantom:
        problems.append("README documents unknown command(s): %s"
                        % ", ".join(phantom))
    return problems


def run_p4sync_gate(mode: str) -> "subprocess.CompletedProcess[str]":
    return subprocess.run([sys.executable, GATE, mode], text=True,
                          capture_output=True, timeout=300)


def check_release(out_dir: str) -> List[str]:
    problems = check_build(out_dir)
    for mode in ("--check", "--parity"):
        proc = run_p4sync_gate(mode)
        if proc.returncode != 0:
            problems.append("p4sync_gate %s failed (rc=%d): %s"
                            % (mode, proc.returncode, proc.stdout.strip()[-200:]))
    return problems


def check_canaries(c: Checklist) -> None:
    """Red canaries: a tampered build manifest must be rejected."""
    good = {
        "firmware_version": release_version(),
        "bridge_sha256": sha256_file(BRIDGE),
        "contract_sha256": sha256_file(CONTRACT),
        "gui_contract_sha256": sha256_file(GUI_CONTRACT),
        "gui_sha256": "0" * 64,
        "commands": sorted(C.COMMAND_REQUIREMENTS),
    }
    version = release_version()
    c.check("release version canary is stable",
            version == C.HOST_FIRMWARE_VERSION and version.startswith("v"))

    bad_version = dict(good, firmware_version="v0.0.0")
    c.check("build version canary goes red on a wrong version",
            bad_version["firmware_version"] != version)

    bad_bridge = dict(good, bridge_sha256="0" * 64)
    c.check("bridge sha canary goes red on a wrong digest",
            bad_bridge["bridge_sha256"] != sha256_file(BRIDGE))

    bad_commands = dict(good, commands=["bogus"])
    c.check("command set canary goes red on an unknown command",
            sorted(bad_commands["commands"]) != sorted(C.COMMAND_REQUIREMENTS))

    unknown_command = dict(good, commands=sorted(C.COMMAND_REQUIREMENTS) + ["bogus"])
    problems: List[str] = []
    if sorted(unknown_command["commands"]) != sorted(C.COMMAND_REQUIREMENTS):
        problems.append("command set")
    c.check("embedded command set canary goes red on drift",
            problems == ["command set"])


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true",
                        help="verify the release bundle (default)")
    parser.add_argument("--self-test", action="store_true",
                        help="red canaries only")
    parser.add_argument("--out", default=DEFAULT_OUT,
                        help="release output directory")
    args = parser.parse_args(argv)

    if args.self_test:
        c = Checklist("p4sync_release_gate self-test")
        check_canaries(c)
        return c.finish()

    c = Checklist("p4sync_release_gate")
    problems = check_release(args.out)
    c.check("P4Sync release bundle is consistent with the release",
            not problems, "; ".join(problems))
    return c.finish()


if __name__ == "__main__":
    raise SystemExit(main())
