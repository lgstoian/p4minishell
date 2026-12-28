# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""P4Sync capability registry (single source of truth).

This module is the ONE place that names what the firmware advertises and what
each host bridge command needs. The firmware prints ``sync.version`` and
``sync.features`` (``components/command/sync_commands.h``); ``protocol.py``
parses the wire text; ``bridge.py`` and the CLI expose the commands; the GUI
mirrors the command set; and ``tools/p4sync_gate.py --parity`` asserts all of
them still agree.

Nothing here talks to hardware and nothing here is a second parser: it only
declares names, types and requirements. Add a capability or a command here
first, then wire the implementation.
"""
from __future__ import annotations

import os
import re
from typing import Dict, Iterable, List, NamedTuple, Optional, Tuple

# ---------------------------------------------------------------------------
# Wire keys
# ---------------------------------------------------------------------------

# Canonical capability keys the host relies on. Required keys are the ones the
# shipped firmware actually prints; optional keys are reported but never
# assumed.
CAP_KEYS = (
    "proto",             # p4sync-N
    "board",             # board profile slug
    "sd",                # mounted / absent
    "lock",              # unlocked / locked
    "magic.sdfx",        # receive/send framing magic
    "magic.pimx",        # PIMX framing magic
    "magic.bmpx",        # BMPX framing magic
    "limit.transfer",    # max bytes per receive
    "limit.rx",          # max bytes the receive pump accepts
    "limit.pim_rx",      # max bytes per PIMX receive
    "limit.inventory",   # max inventory entries
)
# `version`/`features` are printed by the current firmware but a legacy board
# may not have them, so they stay optional for the base handshake and are
# required only by the commands that consume them.
CAP_OPTIONAL = ("version", "features", "limit.screenshot", "limit.chunk",
                "free_bytes", "total_bytes")

# Firmware spellings -> canonical names. Keys are lower-cased, with a leading
# `sync.` removed by normalize_key. Unknown keys stay untouched (verbatim), so
# a future firmware revision can be reported as drift without a second parser.
CAP_ALIASES = {
    "send_magic": "magic.sdfx",
    "pim_magic": "magic.pimx",
    "shot_magic": "magic.bmpx",
    # Optional in firmware; the --mock fixture advertises it so the GUI's
    # strict capability check can go green without a board.
    "shot_max": "limit.screenshot",
    "send_max": "limit.transfer",
    "rx_max": "limit.rx",
    "pim_rx_max": "limit.pim_rx",
    "inventory_max": "limit.inventory",
    # Advertised for diagnostics but not a transfer limit the host enforces;
    # mapped so it is a known key rather than silent drift.
    "xfer_chunk": "limit.chunk",
}

# Printed `sync.*` keys the host deliberately ignores. The firmware's
# `sync: ready (p4sync-1)` success sentence parses to the bare key `sync`.
CAP_IGNORE = ("sync",)

KNOWN_CAP_KEYS = frozenset(CAP_KEYS) | frozenset(CAP_OPTIONAL) | \
    frozenset(CAP_ALIASES) | frozenset(CAP_IGNORE)


class Capability(NamedTuple):
    """One advertised capability: value type and whether it is required."""
    type: str      # "str" | "int"
    required: bool


# name -> (type, required). This is the generated capability manifest: the
# parity gate compares it with the firmware's printed `sync.*` keys.
FIRMWARE_CAPS: Dict[str, Capability] = {
    "proto": Capability("str", True),
    "version": Capability("str", True),
    "features": Capability("str", True),
    "board": Capability("str", True),
    "sd": Capability("str", True),
    "lock": Capability("str", True),
    "magic.sdfx": Capability("str", True),
    "magic.pimx": Capability("str", True),
    "magic.bmpx": Capability("str", True),
    "limit.transfer": Capability("int", True),
    "limit.rx": Capability("int", True),
    "limit.pim_rx": Capability("int", True),
    "limit.inventory": Capability("int", True),
    "limit.screenshot": Capability("int", False),
    "limit.chunk": Capability("int", False),
    "free_bytes": Capability("int", False),
    "total_bytes": Capability("int", False),
}

# ---------------------------------------------------------------------------
# Firmware features
# ---------------------------------------------------------------------------

# The exact comma-separated list the firmware advertises as `sync.features`.
# `components/command/sync_commands.h` carries the same literal; the parity
# gate asserts the two are identical.
FIRMWARE_FEATURES: Tuple[str, ...] = (
    "shell", "file-transfer", "screenshot", "pim", "packages",
    "provision", "plan", "sysinfo", "logs", "config", "wifi",
    "batch", "gallery", "tasks", "store", "browser", "harness",
    "vga", "native-payload",
)

# feature -> bridge command(s) that consume it. A feature absent from this map
# MUST appear in FEATURE_IGNORE.
FEATURE_HANDLERS: Dict[str, Tuple[str, ...]] = {
    "shell": ("shell",),
    "file-transfer": ("push", "pull"),
    "screenshot": ("screenshot",),
    "pim": ("pim", "full-image"),
    "packages": ("pkg",),
    "provision": ("provision",),
    "plan": ("plan",),
    "sysinfo": ("sysinfo",),
    "logs": ("logs",),
    "config": ("config",),
    "wifi": ("wifi",),
    "batch": ("batch",),
    "gallery": ("gallery",),
    "tasks": ("tasks",),
    "store": ("store",),
    "browser": ("browser",),
    "harness": ("harness",),
}

# Firmware capabilities that intentionally have no host command yet. The
# parity gate fails if an advertised feature is neither handled nor ignored.
FEATURE_IGNORE: Tuple[str, ...] = ("vga", "native-payload")

# ---------------------------------------------------------------------------
# Per-command requirements
# ---------------------------------------------------------------------------

class Requirement(NamedTuple):
    """What a bridge command needs before it may run."""
    caps: Tuple[str, ...]
    min_fw: str          # minimum firmware version; "" means no version gate

    def to_dict(self) -> Dict[str, object]:
        return {"caps": list(self.caps), "min_fw": self.min_fw}


# Legacy commands existed before `sync.version` existed, so a missing version
# line still satisfies their floor. New commands require v1.7.0 (the release
# that added version/features and their handlers).
LEGACY_FLOOR = "v1.6.0"
_V17_FLOOR = "v1.7.0"

COMMAND_REQUIREMENTS: Dict[str, Requirement] = {
    "devices": Requirement((), ""),
    # Host-tooling diagnostics workbench (p4diag probes/profiles): like
    # `devices`, it has no per-command firmware capability gate.
    "diag": Requirement((), ""),
    # Host-side flashing: esptool writes the image into the ROM download
    # stub, so there is no running-firmware handshake or capability to gate.
    "flash": Requirement((), ""),
    # Encrypted vault backup/restore over the shared SDFX transfer path.
    "vault": Requirement(("proto", "magic.sdfx"), "v1.8.0"),
    "status": Requirement(("proto", "board", "sd", "lock"), ""),
    "shell": Requirement(("proto", "magic.sdfx"), LEGACY_FLOOR),
    "push": Requirement(("proto", "magic.sdfx", "limit.transfer"), LEGACY_FLOOR),
    "pull": Requirement(("proto", "magic.sdfx", "limit.transfer"), LEGACY_FLOOR),
    "screenshot": Requirement(("proto", "magic.bmpx"), LEGACY_FLOOR),
    "verify": Requirement(("proto", "magic.sdfx"), LEGACY_FLOOR),
    "plan": Requirement(("proto", "magic.sdfx", "limit.inventory"), LEGACY_FLOOR),
    "full-image": Requirement(
        ("proto", "magic.sdfx", "magic.pimx", "magic.bmpx"), LEGACY_FLOOR),
    "pkg": Requirement(("proto",), LEGACY_FLOOR),
    "provision": Requirement(
        ("proto", "magic.sdfx", "limit.transfer"), _V17_FLOOR),
    "pim": Requirement(("proto", "magic.pimx", "limit.pim_rx"), _V17_FLOOR),
    "sysinfo": Requirement(("proto",), _V17_FLOOR),
    "logs": Requirement(("proto",), _V17_FLOOR),
    "config": Requirement(("proto",), _V17_FLOOR),
    "wifi": Requirement(("proto",), _V17_FLOOR),
    "batch": Requirement(("proto",), _V17_FLOOR),
    "gallery": Requirement(("proto", "magic.sdfx"), _V17_FLOOR),
    "tasks": Requirement(("proto",), _V17_FLOOR),
    "store": Requirement(("proto",), _V17_FLOOR),
    "browser": Requirement(("proto",), _V17_FLOOR),
    "harness": Requirement(("proto",), _V17_FLOOR),
}

# Control frames that are part of the bridge contract but are not device
# commands (they carry no capability requirement and are not in COMMANDS).
CONTROL_COMMANDS: Tuple[str, ...] = ("cancel",)

# Host-side expected firmware release. `tools/p4sync_gate.py --parity` asserts
# this matches `p4minishell_config.h`; a drift is a release-blocking defect.
HOST_FIRMWARE_VERSION = "v1.8.0"

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_CONFIG_HEADER = os.path.join(_REPO_ROOT, "p4minishell_config.h")


def version_tuple(text: str) -> Optional[Tuple[int, int, int]]:
    """Parse `v1.7.0` / `1.7.0` into a comparable tuple; None when malformed."""
    match = re.search(r"(\d+)\.(\d+)\.(\d+)", str(text or ""))
    if not match:
        return None
    return (int(match.group(1)), int(match.group(2)), int(match.group(3)))


def firmware_version() -> str:
    """Read the frozen version from `p4minishell_config.h` (single source)."""
    with open(_CONFIG_HEADER, "r", encoding="utf-8", errors="replace") as handle:
        text = handle.read()
    parts = []
    for macro in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(r"#define\s+P4_CONFIG_VERSION_%s\s+(\d+)" % macro, text)
        if not match:
            raise RuntimeError("missing P4_CONFIG_VERSION_%s" % macro)
        parts.append(match.group(1))
    return "v" + ".".join(parts)


def parse_features(text: str) -> List[str]:
    """Split a comma-separated `sync.features` value, de-duplicated in order."""
    seen: List[str] = []
    for raw in str(text or "").split(","):
        name = raw.strip()
        if name and name not in seen:
            seen.append(name)
    return seen


def normalize_cap_name(key: str) -> str:
    """Canonical, lower-case capability name (shared with protocol.py)."""
    key = (key or "").strip().lower()
    if key.startswith("sync."):
        key = key[5:]
    return CAP_ALIASES.get(key, key)


def command_requirement(command: str) -> Optional[Requirement]:
    """The requirement for one bridge command, or None when unknown."""
    return COMMAND_REQUIREMENTS.get(command)


def command_support(caps: Dict[str, str], command: str) -> Tuple[bool, str]:
    """Whether `command` may run against `caps`; returns (ok, reason)."""
    requirement = COMMAND_REQUIREMENTS.get(command)
    if requirement is None:
        return False, "unknown command: %s" % command
    missing = [name for name in requirement.caps if not str(caps.get(name, "")).strip()]
    if missing:
        return False, "missing capabilities: " + ", ".join(missing)
    if requirement.min_fw:
        advertised = version_tuple(caps.get("version", ""))
        floor = version_tuple(requirement.min_fw)
        legacy = version_tuple(LEGACY_FLOOR)
        if floor is not None:
            # A firmware that predates `sync.version` cannot prove a v1.7+
            # feature; legacy floors are satisfied by its absence.
            if advertised is None:
                if floor > legacy:
                    return False, ("missing capabilities: version "
                                   "(required by %s, min %s)" % (command, requirement.min_fw))
            elif advertised < floor:
                return False, ("firmware %s is older than %s required by %s"
                               % (caps.get("version", "?"), requirement.min_fw, command))
    return True, ""


def capability_manifest() -> Dict[str, object]:
    """The generated capability manifest (JSON-shaped, no I/O).

    The parity gate compares this with the firmware source and with the bridge
    command table, so drift in any direction is a hard failure.
    """
    return {
        "proto": None,  # filled by protocol.PROTO_TAG at call sites
        "host_firmware_version": HOST_FIRMWARE_VERSION,
        "firmware_version": firmware_version(),
        "features": list(FIRMWARE_FEATURES),
        "caps": {name: {"type": cap.type, "required": cap.required}
                 for name, cap in FIRMWARE_CAPS.items()},
        "commands": {name: req.to_dict() for name, req in COMMAND_REQUIREMENTS.items()},
        "feature_handlers": {name: list(cmds) for name, cmds in FEATURE_HANDLERS.items()},
        "feature_ignore": list(FEATURE_IGNORE),
    }


def known_keys() -> frozenset:
    """Every canonical key the host understands (including ignored keys)."""
    return KNOWN_CAP_KEYS


def check_feature_coverage() -> List[str]:
    """Return a list of coverage problems (empty when every feature is wired)."""
    problems: List[str] = []
    handled = set(FEATURE_HANDLERS) | set(FEATURE_IGNORE)
    for feature in FIRMWARE_FEATURES:
        if feature not in handled:
            problems.append("feature %r has no handler and is not in FEATURE_IGNORE"
                            % feature)
    for feature in sorted(handled - set(FIRMWARE_FEATURES)):
        problems.append("feature %r is handled/ignored but not advertised" % feature)
    for feature, commands in FEATURE_HANDLERS.items():
        for command in commands:
            if command not in COMMAND_REQUIREMENTS:
                problems.append("feature %r maps to unknown command %r"
                                % (feature, command))
    return problems


def check_command_requirements() -> List[str]:
    """Return a list of requirement problems (empty when all are satisfiable)."""
    problems: List[str] = []
    for command, requirement in COMMAND_REQUIREMENTS.items():
        for name in requirement.caps:
            if name not in FIRMWARE_CAPS:
                problems.append("command %r requires unknown capability %r"
                                % (command, name))
    return problems


def iter_command_names() -> Iterable[str]:
    """Bridge command names in registry order."""
    return COMMAND_REQUIREMENTS.keys()


# ---------------------------------------------------------------------------
# Host harness tools the bridge may wrap (never reimplement)
# ---------------------------------------------------------------------------

# tool name -> repo-relative script. `bridge.py harness <tool> ...` shells out to
# exactly these entry points; the gate asserts the bridge wraps only this list.
HARNESS_TOOLS: Dict[str, str] = {
    "push-apps": "apps/push_apps.py",
    "push-assets": "apps/push_assets.py",
    "push-templates": "apps/push_templates.py",
    "push-dicts": "apps/push_dicts.py",
    "push-pkgs": "apps/push_pkgs.py",
    "push-c6": "apps/push_c6.py",
    "pim-sync": "tools/pim_sync.py",
    "pkg-sign": "tools/pkg_sign.py",
    "make-pkg": "tools/make_pkg.py",
    "make-native-payload": "tools/make_native_payload.py",
    "make-sd-archive": "tools/make_sd_archive.py",
    "wifi-bench": "tools/wifi_bench.py",
    "display-glitch-watch": "tools/display_glitch_watch.py",
    "led-watch": "tools/led_watch.py",
}
