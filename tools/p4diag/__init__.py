# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""p4diag - reusable board diagnostics ("the eyes") for P4MiniShell.

Public API (stable for the P4Sync bridge and the hardware suites):

* :func:`list_probes` - probe names, in profile order.
* :func:`run_probe` - run one probe and return the standard result dict.
* :func:`run_profile` - run a named profile and write ``report.json`` +
  ``report.md`` under ``out_dir``.

Every probe uses only the sanctioned harness (``p4test.device.Device``,
``p4test.screenshot``, ``p4test.sdbridge``, and console-local ``ui`` reads);
no probe opens a raw serial port. A probe never hangs and never silently
passes: a missing verb/capture produces a failed check with the detail.
"""
from __future__ import annotations

import json
import os
import time
from typing import Dict, List, Optional

from .common import check, jsonable, make_result

PROBE_NAMES = ["panel", "display", "tui", "gfx", "layout", "soak", "apps"]
PROFILES = {
    "quick": ["panel", "display", "layout"],
    "full": list(PROBE_NAMES),
}

_PROBE_CACHE = None


def _load_probes():
    global _PROBE_CACHE
    if _PROBE_CACHE is None:
        from . import (probe_apps, probe_display, probe_gfx, probe_layout,
                       probe_panel, probe_soak, probe_tui)
        _PROBE_CACHE = {
            "panel": probe_panel.probe,
            "display": probe_display.probe,
            "tui": probe_tui.probe,
            "gfx": probe_gfx.probe,
            "layout": probe_layout.probe,
            "soak": probe_soak.probe,
            "apps": probe_apps.probe,
        }
    return _PROBE_CACHE


def list_probes() -> List[str]:
    """Return the probe names in profile order."""
    return list(PROBE_NAMES)


def _diag_root() -> str:
    root = os.path.dirname(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__))))
    return os.path.join(root, "screenshots", "diag")


def _safe_component(text: str) -> str:
    safe = "".join(ch if ch.isalnum() or ch in "._-" else "_"
                   for ch in str(text))
    return safe or "device"


def _default_dir(port: Optional[str], label: Optional[str] = None) -> str:
    stamp = time.strftime("%Y%m%d-%H%M%S")
    name = "%s-%s" % (_safe_component(port or "device"), stamp)
    if label:
        name += "-" + _safe_component(label)
    return os.path.join(_diag_root(), name)


def run_probe(port: Optional[str] = None, name: Optional[str] = None,
              out_dir: Optional[str] = None, device=None,
              **opts) -> Dict[str, object]:
    """Run one diagnostic probe; return the standard result dict.

    ``device`` may be an existing ``p4test.device.Device`` (used by the
    hardware suites to avoid a second port open); when omitted a DTR-safe
    ``Device(port, boot=True)`` is opened and closed here.
    """
    probes = _load_probes()
    if name not in probes:
        return make_result(
            str(name or "?"),
            [check("probe: known probe", False,
                   "unknown probe %r; known: %s" % (name, ", ".join(PROBE_NAMES)))],
            data={"known": list(PROBE_NAMES)},
            summary="unknown probe %r (known: %s)" % (
                name, ", ".join(PROBE_NAMES)))

    owns = device is None
    port_name = port
    if device is not None:
        port_name = getattr(getattr(device, "session", None), "port", None) or port
    if out_dir is None:
        out_dir = _default_dir(port_name, name)
    out_dir = os.path.abspath(out_dir)
    os.makedirs(out_dir, exist_ok=True)

    from p4test.session import PanicError

    dev = device
    try:
        if owns:
            from p4test.device import Device
            dev = Device(port, boot=True)
            if hasattr(dev, "reboot"):
                dev.reboot()
        return probes[name](dev, out_dir, opts)
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001 - honest failed result
        return make_result(
            str(name),
            [check("probe: %s completed" % name, False,
                   "%s: %s" % (type(exc).__name__, exc))],
            data={"error": "%s: %s" % (type(exc).__name__, exc)},
            summary="%s: FAIL (%s: %s)" % (name, type(exc).__name__, exc))
    finally:
        if owns and dev is not None:
            try:
                dev.close()
            except Exception:  # noqa: BLE001
                pass


def _write_report(out_dir: str, report: Dict[str, object]) -> None:
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "report.json"), "w", encoding="utf-8") as fh:
        json.dump(jsonable(report), fh, indent=2, sort_keys=False)
        fh.write("\n")
    lines = [
        "# P4MiniShell diagnostic report",
        "",
        "- port: `%s`" % report.get("port", ""),
        "- board: `%s`" % report.get("board", ""),
        "- profile: `%s`" % report.get("profile", ""),
        "- started: %s" % report.get("started", ""),
        "- duration: %s ms" % report.get("duration_ms", 0),
        "- verdict: **%s**" % ("PASS" if report.get("ok") else "FAIL"),
        "- artifacts: `%s`" % report.get("artifacts_dir", ""),
        "",
        "## Probes",
        "",
        "| Probe | Result | Checks | Summary |",
        "|-------|--------|--------|---------|",
    ]
    for result in report.get("results", []):
        checks = result.get("checks", [])
        passed = sum(1 for c in checks if c.get("ok"))
        lines.append("| %s | %s | %d/%d | %s |" % (
            result.get("name", "?"),
            "PASS" if result.get("ok") else "FAIL",
            passed, len(checks),
            str(result.get("summary", "")).replace("|", "/")))
    for result in report.get("results", []):
        lines.append("")
        lines.append("### %s" % result.get("name", "?"))
        lines.append("")
        for c in result.get("checks", []):
            lines.append("- [%s] %s%s" % (
                "PASS" if c.get("ok") else "FAIL", c.get("name", ""),
                (" — " + str(c.get("detail", ""))) if c.get("detail") else ""))
        artifacts = result.get("artifacts", [])
        if artifacts:
            lines.append("")
            lines.append("Artifacts:")
            for path in artifacts:
                lines.append("- `%s`" % path)
    with open(os.path.join(out_dir, "report.md"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")


def run_profile(port: Optional[str] = None, profile: str = "full",
                out_dir: Optional[str] = None, device=None) -> Dict[str, object]:
    """Run a named profile, write report.json/MD, and return the summary dict."""
    if profile not in PROFILES:
        raise ValueError("unknown profile %r (known: %s)" % (
            profile, ", ".join(sorted(PROFILES))))
    if out_dir is None:
        out_dir = _default_dir(port, None)
    out_dir = os.path.abspath(out_dir)
    os.makedirs(out_dir, exist_ok=True)
    started = time.strftime("%Y-%m-%dT%H:%M:%S")
    t0 = time.time()
    owns = device is None
    dev = device
    port_name = (getattr(getattr(device, "session", None), "port", None)
                 or port or "")
    board = ""
    results: List[Dict[str, object]] = []
    try:
        if owns:
            from p4test.device import Device
            dev = Device(port, boot=True)
            if hasattr(dev, "reboot"):
                dev.reboot()
        port_name = (getattr(getattr(dev, "session", None), "port", None)
                     or port_name)
        try:
            board = dev.board_id()
        except Exception:  # noqa: BLE001 - board id is informational
            board = ""
        for probe_name in PROFILES[profile]:
            result = run_probe(port=None, name=probe_name, out_dir=out_dir,
                               device=dev)
            results.append(result)
    except Exception as exc:  # noqa: BLE001 - report an honest failed profile
        results.append(make_result(
            "profile",
            [check("profile: %s completed" % profile, False,
                   "%s: %s" % (type(exc).__name__, exc))],
            summary="profile %s failed: %s: %s" % (
                profile, type(exc).__name__, exc)))
    finally:
        if owns and dev is not None:
            try:
                dev.close()
            except Exception:  # noqa: BLE001
                pass
    duration_ms = int((time.time() - t0) * 1000)
    ok = bool(results) and all(bool(r.get("ok")) for r in results)
    report: Dict[str, object] = {
        "port": port_name,
        "board": board,
        "profile": profile,
        "started": started,
        "duration_ms": duration_ms,
        "ok": ok,
        "results": results,
        "artifacts_dir": out_dir,
    }
    _write_report(out_dir, report)
    return report


__all__ = ["list_probes", "run_probe", "run_profile", "list_profiles",
           "PROBES_OR_PROFILES", "PROFILES", "PROBE_NAMES"]


def list_profiles() -> List[str]:
    """Return the profile names."""
    return sorted(PROFILES)


PROBES_OR_PROFILES = list(PROBE_NAMES)
