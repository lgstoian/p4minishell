# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Shared P4Sync bridge primitives: errors, host paths and pure helpers.

No device I/O and no serial import lives here. ``bridge.py`` re-exports these
names so existing callers (the gate, the CLI and the GUI contract) keep the
same module surface after the bridge was split into session/handlers/server.
"""
from __future__ import annotations

import os
import re
from typing import Any, Dict

from p4sync import protocol as P

TOOLS_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT_DIR = os.path.dirname(TOOLS_DIR)

PART_SUFFIX = ".part"
MAX_TIMEOUT = 1800.0
DEFAULT_TIMEOUTS = {
    "devices": 20.0, "status": 25.0, "shell": 30.0, "push": 90.0,
    "pull": 120.0, "screenshot": 30.0, "full-image": 600.0,
    "verify": 120.0, "plan": 180.0, "pkg": 60.0,
    # Capability-parity commands: provisioning/harness wrap the existing
    # pushers and host tools, which can run for minutes.
    "provision": 900.0, "harness": 900.0, "pim": 180.0,
    "sysinfo": 30.0, "logs": 60.0, "config": 30.0, "wifi": 120.0,
    "batch": 120.0, "gallery": 60.0, "tasks": 60.0, "store": 60.0,
    "browser": 120.0, "diag": 900.0,
    # esptool write_flash of a multi-megabyte image over USB-Serial-JTAG.
    "flash": 300.0,
}
PKG_VERBS = {
    "list": "pkg list /b",
    "install": "pkg install",
    "verify": "pkg verify",
    "uninstall": "pkg remove",
    "update": "pkg outdated",
    "info": "pkg info",
    "check": "pkg check",
    "purge": "pkg purge",
    "outdated": "pkg outdated",
    "unpack": "pkg unpack",
}
PKG_NEEDS_PACKAGE = {"install", "verify", "uninstall", "info", "purge", "unpack"}
FAILURE_WORDS = ("fail", "error", "not found", "cannot", "denied", "invalid")


class BridgeError(Exception):
    """A request failure with a stable P4Sync error code."""

    def __init__(self, code: str, message: str):
        super().__init__("%s: %s" % (code, message))
        self.code = code
        self.message = message


def _quoted(path: str) -> str:
    return '"%s"' % path if " " in path else path


def _basename(path: str) -> str:
    return P.normalize_path(path).rstrip("/").split("/")[-1]


def _parse_crc(value: Any) -> int:
    """Accept decimal, 0x-prefixed or bare 8-hex CRC strings."""
    if isinstance(value, int):
        return int(value) & 0xFFFFFFFF
    text = str(value).strip()
    try:
        return int(text, 0) & 0xFFFFFFFF
    except ValueError:
        return int(text, 16) & 0xFFFFFFFF


def artifacts_dir() -> str:
    """Deterministic, documented host directory for screenshot PNG proofs.

    ``P4SYNC_ARTIFACTS`` overrides the default ``<repo>/.agent/p4sync-artifacts``
    (git-ignored). A stable directory keeps repeated --mock captures identical
    and gives the WPF GUI a readable absolute path for preview/save-as.
    """
    configured = (os.environ.get("P4SYNC_ARTIFACTS") or "").strip()
    if configured:
        base = os.path.abspath(os.path.expanduser(configured))
    else:
        base = os.path.abspath(os.path.join(
            TOOLS_DIR, os.pardir, ".agent", "p4sync-artifacts"))
    os.makedirs(base, exist_ok=True)
    return base


def default_shot_path(port: str) -> str:
    """Stable PNG filename for one port (no wall-clock component)."""
    safe = re.sub(r"[^A-Za-z0-9_.-]", "_", str(port)).lower()
    return os.path.join(artifacts_dir(), "p4sync-shot-%s.png" % safe)


def manifest_proof_error(manifest: Dict[str, Any]) -> str:
    """Check the current mirror for a manifest's PNG proof.

    A manifest that names a missing or non-PNG shot is stale, even when its
    fields are structurally valid. Kept out of protocol.py so that module
    stays free of filesystem I/O.
    """
    shot = manifest.get("shot")
    if isinstance(shot, str) and shot:
        if not os.path.isfile(shot):
            return "manifest.shot file is missing: %s" % shot
        with open(shot, "rb") as handle:
            if not handle.read(8).startswith(P.PNG_MAGIC):
                return "manifest.shot is not a PNG: %s" % shot
    return ""
