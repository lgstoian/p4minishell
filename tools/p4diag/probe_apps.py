# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``apps`` probe - launch, render-check and exit every shipped SD-card app.

The probe is the deep app-level companion to the panel/tui/gfx probes: it
deploys any missing reference-app payload from ``apps/app_manifest.py`` onto
the SD card, checks ``launch /list``, then drives every launchable app through
its own documented ``launch <NAME>`` entry, its own start marker, a streaming
screen capture (works while a modal/key-wait owns the input, unlike ``/panel``
whose command worker is blocked), a live ``tui status`` read for TUI apps, and
its documented quit key(s). Every leg is bounded by per-step timeouts and a
wedged console is recovered with a foreground break first and one hard reset
last, so one broken app cannot cascade into the rest of the sweep.

Checks are emitted with the ``app <name>:`` prefix plus the deploy/idle checks
and the closing ``apps: all launchable apps start, render and exit`` summary.
"""
from __future__ import annotations

import importlib
import os
import re
import sys
import time
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

import numpy as np

from p4test.screenshot import TOL_DIFF, capture as capture_shot, diff_ratio, parse_bmp
from p4test.session import PanicError

from .common import (
    ROOT, check, console_command, make_bmp_bytes, make_result, parse_tui_status,
    parse_ui_state, safe_run, strip_prompt,
)

APPS_DIR = ROOT / "apps"

# ---------------------------------------------------------------------------
# Pure helpers (board-free, exercised by p4diag.selftest)
# ---------------------------------------------------------------------------
# The launchable reference apps, most fragile surfaces first (HTML browser,
# flagship showcase, TUI key-loop apps, modal pickers) so a wedge is found
# before the cheap transcript apps. The companion/PIM modules are part of the
# authoritative launchable set: app_manifest deploys an .APPINFO for each and
# `launch /list` lists them, so they are driven standalone too. Service-only
# scripts (SVC/MEMLOG/MOODSVC) carry no deployable APPINFO in the manifest's
# launch groups and are deliberately absent (they are `start` jobs, not apps).
APP_SPECS: List[Dict[str, object]] = [
    dict(app="BROWSER", kind="html", start="[M-BROWSER]",
         ready="[M-BROWSER-OPEN]", html=True, tui=True,
         confirm="Close browser?", quit=["q", "q"],
         end="[M-BROWSER-DONE]", forbid=["[M-BROWSER-FAIL]"]),
    dict(app="SHOWCASE", kind="tui", start="[M-SHOWCASE]",
         ready="[M-SHOWCASE-READY]", wait_modal="list", tui=True,
         quit=["9"], end="[M-SHOWCASE-DONE]"),
    dict(app="TCMD", kind="tui", start="[M-TCMD-R]", prompt="key?", tui=True,
         quit=["q"], end="[M-TCMD-DONE]"),
    dict(app="DIAG", kind="tui", start="[M-DIAG-MENU]", wait_modal="list",
         tui=True, quit=["9"], end="[M-DIAG-DONE]"),
    dict(app="CALC", kind="tui", start="[M-SHEET-CALC]", wait_modal="any",
         ready_timeout=20.0, tui=True, quit=["q"],
         end="[M-SHEET-CALC-CLOSE]"),
    dict(app="SHEET", kind="tui", start="[M-SHEET]", prompt="Move IJKL",
         prompt_timeout=15.0, tui=True, quit=["q"], end="[M-SHEET-CLOSE]"),
    dict(app="PIM", kind="tui", start="[M-PIM]", wait_modal="list", tui=True,
         quit=["5"], end="[M-PIM-DONE]"),
    dict(app="TASKMGR", kind="tui", start="[M-TMGR]", wait_modal="list",
         tui=True, quit=["9"], end="[M-TMGR-BACK]"),
    dict(app="GFXTOOL", kind="gfx", start="[M-GFXTOOL]", wait_modal="list",
         ready_timeout=20.0, tui=False, quit=["5"],
         end="[M-GFXTOOL-DONE]", forbid=["[M-GFXTOOL-FAIL]"]),
    dict(app="SNAKE", kind="tui", start="[M-SNAKE]", prompt="Move?",
         tui=True, quit=["q"], end="[M-SNAKE-DONE]"),
    dict(app="COMPANION", kind="tui", start="[C-MENU]", wait_modal="list",
         tui=True, quit=["6"], end="[C-EXIT]"),
    dict(app="NOTES", kind="tui", start="[M-NOTE]", wait_modal="list",
         tui=True, quit=["8"], end=None, end_shell=True),
    dict(app="MOOD", kind="tui", start="[M-MOOD]", wait_modal="list",
         tui=True, quit=["6"], end=None, end_shell=True),
    dict(app="CONTACTS", kind="tui", start="[M-CONTACTS]", wait_modal="list",
         tui=True, quit=["6"], end=None, end_shell=True),
    dict(app="TODAY", kind="tui", start="[M-TODAY]", wait_modal="list",
         tui=True, quit=["4"], end=None, end_shell=True),
    dict(app="TASKS", kind="tui", start="[M-TASKS]", wait_modal="list",
         tui=True, quit=["6"], end=None, end_shell=True),
    dict(app="SYS", kind="tui", start="[M-SYS]", wait_modal="list", tui=True,
         quit=["6"], end="[M-SYS-BACK]"),
    dict(app="FILES", kind="tui", start="[M-FILES]", wait_modal="list",
         tui=True, quit=["9"], end="[M-FILES-BACK]"),
    dict(app="NET", kind="tui", start="[M-NET]", wait_modal="list", tui=True,
         quit=["8"], end="[M-NET-BACK]"),
    dict(app="FUN", kind="tui", start="[M-FUN]", wait_modal="list", tui=True,
         quit=["9"], end="[M-FUN-BACK]"),
    dict(app="SET", kind="tui", start="[M-SET]", wait_modal="list", tui=True,
         quit=["13"], end="[M-SET-BACK]"),
    dict(app="ELITE", kind="tui", start="[M-ELITE-DOCKED]", wait_modal="list",
         tui=True, quit=["5"], end="[M-ELITE-DONE]"),
    dict(app="ADVENT", kind="tui", start="[M-ADV]", wait_modal="any",
         tui=True, quit=["quit"], end="[M-ADV-QUIT]"),
    dict(app="CHAT", kind="tui", start="[M-CHAT]", wait_modal="list",
         tui=True, quit=["9"], end="[M-CHAT-DONE]"),
    dict(app="PICS", kind="tui", start="[M-PICS]", wait_modal="list",
         tui=True, quit=["5"], end=None, end_shell=True),
    dict(app="AGENDA", kind="headless", start="[M-AGENDA]",
         done="[M-AGENDA-DONE]", oneshot=True, tui=False, quit=[]),
    dict(app="WRITER", kind="headless", start="[M-WRITER]",
         done="[M-WRITER-DONE]", oneshot=True, tui=False, quit=[],
         forbid=["WRITER: FAIL"]),
    dict(app="PKGTEST", kind="headless", start="[M-PKGTEST]",
         done="[M-PKGTEST-DONE]", oneshot=True, tui=False, quit=[]),
    dict(app="UITEST", kind="headless", start="[M-UITEST]",
         done="[M-UITEST-DONE]", oneshot=True, tui=False, quit=[]),
]

TARGET_DIRS = {
    "root": "",
    "apps": "APPS",
    "web": "WEB",
    "emoji": "EMOJI",
    "docs": "DOCS",
    "templates": "TEMPLATES",
    "dicts": "DICTS",
}


def load_app_manifest():
    """Import apps/app_manifest.py without relying on the caller's sys.path."""
    apps_dir = str(APPS_DIR)
    if apps_dir not in sys.path:
        sys.path.insert(0, apps_dir)
    return importlib.import_module("app_manifest")


def manifest_launchable_names() -> List[str]:
    """Sorted launch app names: every APPINFO in the manifest launch groups."""
    manifest = load_app_manifest()
    names = []
    for _subdir, filename, _target in (manifest.APP_PAYLOADS
                                       + manifest.COMPANION_PAYLOADS):
        if filename.upper().endswith(".APPINFO"):
            names.append(filename[:-len(".APPINFO")].upper())
    return sorted(set(names))


def spec_by_name(name: str) -> Optional[Dict[str, object]]:
    want = str(name).upper()
    for spec in APP_SPECS:
        if str(spec["app"]).upper() == want:
            return spec
    return None


def spec_table_problems(specs: Optional[Sequence[Dict[str, object]]] = None
                        ) -> List[str]:
    """Structural sanity of the app-spec table (pure; used by selftest)."""
    specs = list(APP_SPECS if specs is None else specs)
    problems: List[str] = []
    seen = set()
    for spec in specs:
        app = str(spec.get("app", ""))
        if not app or app != app.upper():
            problems.append("app name must be non-empty uppercase: %r" % app)
        if app in seen:
            problems.append("duplicate app spec: %s" % app)
        seen.add(app)
        start = str(spec.get("start") or "")
        if not start.startswith("[") or not start.endswith("]"):
            problems.append("%s: start marker missing/invalid %r" % (app, start))
        quit_lines = spec.get("quit")
        oneshot = bool(spec.get("oneshot"))
        if oneshot:
            done = str(spec.get("done") or "")
            if not done.startswith("[") or not done.endswith("]"):
                problems.append("%s: one-shot app needs a done marker" % app)
            if quit_lines:
                problems.append("%s: one-shot app must not have quit keys" % app)
        else:
            if not isinstance(quit_lines, (list, tuple)) or not quit_lines:
                problems.append("%s: interactive app needs quit key(s)" % app)
            elif not all(isinstance(line, str) and line for line in quit_lines):
                problems.append("%s: quit keys must be non-empty strings" % app)
        if spec.get("confirm") and (not isinstance(quit_lines, (list, tuple))
                                    or len(quit_lines) < 2):
            problems.append("%s: two-step confirm needs two quit lines" % app)
        if spec.get("html") and not spec.get("ready"):
            problems.append("%s: HTML app needs a page-open ready marker" % app)
    return problems


def parse_launch_list(text: str) -> List[str]:
    """Parse ``launch /list`` lines (``NAME  -  Title``) into names."""
    names = set()
    for raw in str(text).splitlines():
        line = strip_prompt(raw).strip()
        if not line or line.startswith("PS "):
            continue
        match = re.match(r"^([A-Za-z0-9_.\-]+)\s+-\s+", line)
        if not match:
            match = re.match(r"^([A-Za-z0-9_.\-]+)(?:\s+\[hybrid\])?$", line)
        if match:
            names.add(match.group(1).upper())
    return sorted(names)


def parse_dir_listing(text: str) -> List[str]:
    """Parse a ``dir /b`` response into uppercase entry names."""
    names = set()
    for raw in str(text).splitlines():
        line = strip_prompt(raw).strip()
        if not line:
            continue
        for token in re.split(r"\s+", line):
            token = token.strip()
            if token and re.match(r"^[A-Za-z0-9_.~$()\-]+$", token):
                names.add(token.upper())
    return sorted(names)


def parse_browser_open_verdict(text: str) -> Dict[str, object]:
    """Parse the 12 ``browser.open.*`` lines; ok requires verdict=ok + cells."""
    fields: Dict[str, str] = {}
    for raw in str(text).splitlines():
        line = strip_prompt(raw).strip()
        match = re.search(r"(browser\.open\.[a-z_]+)=(.*)$", line)
        if match:
            fields[match.group(1)] = match.group(2).strip()
    verdict = fields.get("browser.open.verdict", "")
    renderable = 0
    try:
        renderable = int(fields.get("browser.open.renderable", "0"))
    except ValueError:
        renderable = 0
    raw_bytes = fields.get("browser.open.bytes", "0")
    try:
        byte_count = int(raw_bytes.split("/")[0])
    except ValueError:
        byte_count = 0
    return {
        "fields": fields,
        "line_count": len(fields),
        "verdict": verdict,
        "renderable": renderable,
        "bytes": byte_count,
        "request": fields.get("browser.open.request", ""),
        "ok": verdict == "ok" and renderable > 0,
    }


def _image_ink_stats(bmp, step: int = 8) -> Tuple[float, int]:
    arr = np.asarray(bmp.array, dtype=np.uint8)
    sample = arr[::step, ::step].reshape(-1, 3).astype(np.uint32)
    if sample.size == 0:
        return 0.0, 0
    packed = ((sample[:, 0] << 16) | (sample[:, 1] << 8) | sample[:, 2])
    _values, counts = np.unique(packed, return_counts=True)
    total = int(counts.sum())
    dominant = int(counts.max()) if len(counts) else 0
    ink = 1.0 - (float(dominant) / float(total)) if total else 0.0
    return ink, int(len(counts))


def classify_screen_change(idle_bmp, shot_bmp, threshold: float = 0.01,
                           tol: int = TOL_DIFF,
                           require_ink: bool = True) -> Dict[str, object]:
    """Classify one app screenshot against the idle shell frame.

    A screenshot passes only when it has the same dimensions, differs from
    the idle frame by more than ``threshold`` and is not a uniform blank
    frame. A shape mismatch is always a failure (wrong rotation/panel).
    """
    out: Dict[str, object] = {
        "ratio": 0.0,
        "changed": False,
        "blank": True,
        "ink": 0.0,
        "colors": 0,
        "ok": False,
        "reason": "",
    }
    if shot_bmp is None:
        out["reason"] = "no app screenshot"
        return out
    ink, colors = _image_ink_stats(shot_bmp)
    blank = ink < 0.005 or colors < 2
    out["ink"] = round(ink, 6)
    out["colors"] = colors
    out["blank"] = blank
    if idle_bmp is None:
        out["reason"] = "idle frame unavailable"
        return out
    if (int(idle_bmp.width) != int(shot_bmp.width) or
            int(idle_bmp.height) != int(shot_bmp.height)):
        out["ratio"] = 1.0
        out["reason"] = "shape mismatch idle=%dx%d shot=%dx%d" % (
            idle_bmp.width, idle_bmp.height, shot_bmp.width, shot_bmp.height)
        return out
    ratio = diff_ratio(idle_bmp, shot_bmp, tol=tol)
    changed = ratio > threshold
    out["ratio"] = round(float(ratio), 6)
    out["changed"] = changed
    if require_ink and blank:
        out["reason"] = ("blank-looking screen (ink=%.4f, colors=%d)"
                         % (ink, colors))
    elif not changed:
        out["reason"] = ("screen did not change enough (ratio=%.6f <= %.4f)"
                         % (ratio, threshold))
    else:
        out["ok"] = True
        out["reason"] = ("ratio=%.6f ink=%.4f colors=%d"
                         % (ratio, ink, colors))
    return out


def recovery_decision(shell_ok: bool, soft_attempts: int,
                      max_soft: int = 3,
                      hard_reset_done: bool = False) -> str:
    """Next recovery step for a wedged console (pure state machine)."""
    if shell_ok:
        return "done"
    if int(soft_attempts) < int(max_soft):
        return "soft_break"
    if not hard_reset_done:
        return "hard_reset"
    return "give_up"


def make_sprite_bmps() -> Dict[str, bytes]:
    """Generate the sample BALL/PHOTO/SHIP BMPs when the SD card lacks them."""
    def ball(x, y):
        dx, dy = x - 7.5, y - 7.5
        d2 = dx * dx + dy * dy
        if d2 <= 3.2 * 3.2:
            return (255, 0, 0)
        if d2 <= 6.5 * 6.5:
            return (255, 255, 255)
        return (0, 0, 0)

    def photo(x, y):
        r = int(20 + (y / 63.0) * 200)
        g = int(60 + (y / 63.0) * 120)
        b = int(160 - (y / 63.0) * 120)
        # Sun.
        if (x - 74) ** 2 + (y - 18) ** 2 <= 10 * 10:
            return (255, 230, 120)
        # Two simple mountain silhouettes.
        if y >= 30 and y >= 64 - (x * 34) // 60:
            return (30, 110, 45)
        if x >= 40 and y >= 36 and y >= 64 - ((x - 40) * 28) // 56:
            return (20, 80, 35)
        return (r, g, b)

    def ship(x, y):
        if 20 <= x <= 42 and 6 <= y <= 42:
            return (170, 170, 170)
        if 18 <= x <= 30 and 12 <= y <= 24:
            return (85, 255, 255)
        if y == 27 and x in (10, 24, 38):
            return (255, 85, 85)
        if 22 <= x <= 26 and 34 <= y <= 38:
            return (85, 85, 85)
        return (0, 0, 170)

    return {
        "BALL.BMP": make_bmp_bytes(16, 16, ball),
        "PHOTO.BMP": make_bmp_bytes(96, 64, photo),
        "SHIP.BMP": make_bmp_bytes(48, 48, ship),
    }


# ---------------------------------------------------------------------------
# Device helpers (all through the sanctioned Device/DeviceSession harness)
# ---------------------------------------------------------------------------
def _shell_echo(device, tag: str = "P4APPSHELL", timeout: float = 12.0) -> bool:
    try:
        out = device.run("echo " + tag, timeout=timeout)
        return tag in out
    except PanicError:
        raise
    except Exception:  # noqa: BLE001 - a wedged app swallows the marker
        return False


def _recover_shell(device, extra_quit: Sequence[str] = (),
                   tag: str = "P4APPSHELL", timeout: float = 12.0,
                   max_soft: int = 3) -> Tuple[bool, str]:
    if _shell_echo(device, tag, timeout=timeout):
        return True, "shell already answered"
    soft = 0
    hard_done = False
    note = ""
    while True:
        action = recovery_decision(False, soft, max_soft, hard_done)
        if action == "soft_break":
            soft += 1
            for line in extra_quit:
                try:
                    device.session.write_line(line)
                except Exception:  # noqa: BLE001
                    pass
            try:
                device.session.write(b"\x03\r\n")
                device.session.read_for(0.8)
            except Exception:  # noqa: BLE001
                pass
            if _shell_echo(device, tag, timeout=timeout):
                return True, "recovered with foreground break (attempt %d)" % soft
        elif action == "hard_reset":
            hard_done = True
            try:
                if hasattr(device, "reboot"):
                    device.reboot()
                else:
                    device.session.hard_reset()
                note = "hard reset performed"
            except PanicError:
                raise
            except Exception as exc:  # noqa: BLE001
                note = "hard reset failed: %s: %s" % (type(exc).__name__, exc)
            if _shell_echo(device, tag, timeout=timeout):
                return True, note + "; shell answered"
        else:
            return False, ("shell did not answer after %d break(s) and a hard "
                           "reset%s" % (soft, (" (" + note + ")") if note else ""))


def _prepare_shell(device) -> None:
    safe_run(device, "draw hold off", timeout=15)
    safe_run(device, "draw close", timeout=15)
    safe_run(device, "draw fullscreen off", timeout=15)
    safe_run(device, "keyboard hide", timeout=15)
    # Keep the app sweep in its baseline (non-VGA-panel) mode: a prior shell
    # session may have left P4_VGA=1, which routes draw apps through the VGA
    # panel path and makes their TUI grid legitimately inactive.
    safe_run(device, "set P4_VGA=0", timeout=15)
    safe_run(device, "cls", timeout=15)


def _list_remote_dir(device, dir_name: str) -> List[str]:
    cmd = "dir /b" if not dir_name else "dir /b %s" % dir_name
    return parse_dir_listing(safe_run(device, cmd, timeout=20))


def _read_until_text(session, marker: str, timeout: float) -> str:
    try:
        data = session.read_until(str(marker).encode("utf-8"), max(0.5, float(timeout)))
        return data.decode("utf-8", "replace")
    except Exception:  # noqa: BLE001 - a timeout is reported by marker absence
        return ""


def _wait_modal_state(device, want: str, timeout: float,
                      dismiss_dialog: bool = True) -> Tuple[str, str]:
    """Poll ``ui state /b`` (console-claimed while a modal owns the worker)."""
    deadline = time.time() + max(0.5, float(timeout))
    last_text = ""
    modal = "?"
    while time.time() < deadline:
        text = console_command(device, "ui state /b", timeout=1.5, quiet=0.15)
        last_text = text
        parsed = parse_ui_state(text)
        if parsed and "modal" in parsed:
            modal = str(parsed.get("modal"))
            if want == "any":
                if modal not in ("none", ""):
                    return modal, text
            elif modal == want:
                return modal, text
            if dismiss_dialog and modal == "dialog":
                try:
                    device.session.write_line("ok")
                except Exception:  # noqa: BLE001
                    pass
                time.sleep(0.2)
        time.sleep(0.15)
    return modal, last_text


def _collect_until_text(session, needle: str, timeout: float) -> str:
    text = ""
    deadline = time.time() + max(0.5, float(timeout))
    while time.time() < deadline:
        text += session.read_for(min(0.4, max(0.05, deadline - time.time())))
        if needle in text:
            text += session.read_for(0.25)
            break
    return text


def _deploy_missing(device, out_dir: str) -> Tuple[List[Dict[str, object]], Dict[str, object]]:
    """Ensure the shipped app payload + support files are on the SD card."""
    checks: List[Dict[str, object]] = []
    data: Dict[str, object] = {"pushed": [], "errors": []}
    manifest = load_app_manifest()
    for dir_name in sorted(set(v for v in TARGET_DIRS.values() if v)):
        safe_run(device, "md %s" % dir_name, timeout=15)

    listings: Dict[str, set] = {}
    for group, dir_name in TARGET_DIRS.items():
        names = _list_remote_dir(device, dir_name)
        listings[group] = set(names)

    payloads: List[Tuple[str, bytes, str, str]] = []
    for subdir, filename, target in (manifest.APP_PAYLOADS
                                     + manifest.COMPANION_PAYLOADS):
        local = manifest.payload_path(subdir, filename)
        remote = manifest.remote_target(filename, target)
        try:
            with open(local, "rb") as fh:
                body = fh.read()
        except OSError as exc:
            data["errors"].append("%s: %s" % (local, exc))
            continue
        payloads.append((group_for_target(target), filename.upper(), remote, body))
    for name in ("NOTE.MD", "LETTER.MD", "LOG.MD"):
        local = str(APPS_DIR / "templates" / name)
        try:
            with open(local, "rb") as fh:
                body = fh.read()
        except OSError as exc:
            data["errors"].append("%s: %s" % (local, exc))
            continue
        payloads.append(("templates", name.upper(), "TEMPLATES/" + name, body))
    local = str(APPS_DIR / "dicts" / "en.words")
    try:
        with open(local, "rb") as fh:
            body = fh.read()
    except OSError as exc:
        data["errors"].append("%s: %s" % (local, exc))
    else:
        payloads.append(("dicts", "EN.WORDS", "DICTS/en.words", body))
    for name, body in make_sprite_bmps().items():
        payloads.append(("root", name, name, body))

    missing = []
    for group, filename, remote, body in payloads:
        if filename not in listings.get(group, set()):
            missing.append((group, filename, remote, body))

    for group, filename, remote, body in missing:
        try:
            device.push_file(remote, body)
            data["pushed"].append(remote)
        except PanicError:
            raise
        except Exception as exc:  # noqa: BLE001
            data["errors"].append("push %s: %s: %s" % (
                remote, type(exc).__name__, exc))

    # Re-list after pushing so the deploy checks reflect the real card state.
    for group, dir_name in TARGET_DIRS.items():
        listings[group] = set(_list_remote_dir(device, dir_name))

    launchable = manifest_launchable_names()
    missing_bats = sorted("%s.BAT" % name for name in launchable
                          if ("%s.BAT" % name) not in listings["root"])
    missing_info = sorted("%s.APPINFO" % name for name in launchable
                          if ("%s.APPINFO" % name) not in listings["apps"])
    # Every manifest + support payload must be present after the push.
    missing_support = []
    for group, filename, remote, _body in payloads:
        if filename not in listings.get(group, set()):
            missing_support.append(remote)

    pushed_count = len(data["pushed"])
    errors = data["errors"]
    checks.append(check(
        "apps: deploy - every launchable .bat is on the SD card",
        not missing_bats,
        "launchable=%d missing=%r pushed=%d errors=%r" % (
            len(launchable), missing_bats, pushed_count, errors[:4])))
    checks.append(check(
        "apps: deploy - every launchable .APPINFO is on the SD card",
        not missing_info,
        "launchable=%d missing=%r" % (len(launchable), missing_info)))
    checks.append(check(
        "apps: deploy - manifest and support payloads are on the SD card",
        not missing_support,
        "files=%d missing=%r pushed=%r" % (
            len(payloads), missing_support[:12], data["pushed"])))
    if errors:
        checks.append(check("apps: deploy - no push errors", False,
                            "; ".join(errors[:6])))

    listed_text = safe_run(device, "launch /list", timeout=30)
    listed = parse_launch_list(listed_text)
    missing_listed = sorted(set(launchable) - set(listed))
    checks.append(check(
        "apps: deploy - launch /list lists every launchable app",
        not missing_listed,
        "listed=%d missing=%r output=%r" % (
            len(listed), missing_listed, listed_text[-160:])))
    data["launchable"] = launchable
    data["launch_list"] = listed
    return checks, data


def group_for_target(target: str) -> str:
    return target if target in TARGET_DIRS else "root"


def _capture(device, out_dir: str, name: str, timeout: float):
    bmp = capture_shot(device.session, out_dir=out_dir, name=name,
                       timeout=max(10.0, float(timeout)), unwind=False)
    png = os.path.join(out_dir, name + ".png")
    if bmp is not None and not os.path.isfile(png):
        bmp.save_png(png)
    return bmp, png


def _probe_one_app(device, spec: Dict[str, object], idle_bmp,
                   out_dir: str, opts: Dict[str, object]
                   ) -> Tuple[List[Dict[str, object]], Dict[str, object], List[str]]:
    app = str(spec["app"])
    kind = str(spec.get("kind") or "tui")
    threshold = float(opts.get(
        "threshold_visual" if kind != "headless" else "threshold_headless",
        0.01 if kind != "headless" else 0.0005))
    start_timeout = float(opts.get("start_timeout", 45.0))
    prompt_timeout = float(spec.get("prompt_timeout",
                                    opts.get("prompt_timeout", 12.0)))
    ready_timeout = float(spec.get("ready_timeout",
                                   opts.get("ready_timeout", 15.0)))
    capture_timeout = float(opts.get("capture_timeout", 45.0))
    quit_timeout = float(spec.get("quit_timeout",
                                  opts.get("quit_timeout", 15.0)))
    shell_timeout = float(opts.get("shell_timeout", 12.0))
    tag = "P4APPSHELL"

    checks: List[Dict[str, object]] = []
    artifacts: List[str] = []
    record: Dict[str, object] = {
        "app": app, "kind": kind, "start": spec.get("start"),
        "quit": list(spec.get("quit") or []), "end": spec.get("end"),
        "launched": False, "start_detail": "", "screen": None,
        "tui_active": None, "html": None, "confirm_seen": None,
        "end_seen": None, "shell_ok": False, "recovery": "",
        "forbid_hit": [], "error": "",
    }
    launched = False
    start_detail = ""
    screen = {"ok": False, "reason": "app did not start"}
    tui_status = None
    tui_text = ""
    html_info = None
    html_text = ""
    end_seen = False
    end_detail = ""
    confirm_seen = None
    confirm_detail = ""
    shell_ok = False
    recovery_note = ""
    text_all = ""
    shot_png = ""
    quit_lines = list(spec.get("quit") or [])
    oneshot = bool(spec.get("oneshot"))
    try:
        _prepare_shell(device)
        session = device.session
        session.reset_input()
        session.write_line("launch %s" % app)
        head = _read_until_text(session, str(spec["start"]), start_timeout)
        text_all += head
        launched = str(spec["start"]) in head
        start_detail = head[-240:]
        if launched:
            record["launched"] = True
            if spec.get("ready"):
                ready_text = _read_until_text(session, str(spec["ready"]),
                                              ready_timeout)
                text_all += ready_text
                start_detail = (start_detail + " | ready=" + ready_text[-160:])
            if spec.get("wait_modal"):
                modal, modal_text = _wait_modal_state(
                    device, str(spec["wait_modal"]), ready_timeout)
                start_detail = (start_detail + " | modal=" + modal)
            if spec.get("prompt"):
                prompt_text = _read_until_text(session, str(spec["prompt"]),
                                               prompt_timeout)
                text_all += prompt_text
            if spec.get("html"):
                html_text += _collect_until_text(
                    session, "browser.open.verdict=", ready_timeout)
                text_all += html_text
                html_info = parse_browser_open_verdict(html_text)
                record["html"] = html_info
            if oneshot and spec.get("done"):
                done_text = _read_until_text(session, str(spec["done"]),
                                             float(spec.get("undo_timeout",
                                                            start_timeout)))
                text_all += done_text
                end_seen = str(spec["done"]) in done_text
                end_detail = done_text[-200:]
                record["end_seen"] = end_seen
                wait_quiet_safe(device, 2.0, 0.4)
            else:
                wait_quiet_safe(device, 1.5, 0.4)
            try:
                shot_bmp, shot_path = _capture(device, out_dir, app.lower(),
                                               capture_timeout)
            except PanicError:
                raise
            except Exception as exc:  # noqa: BLE001 - record, keep quitting
                shot_bmp, shot_path = None, ""
                screen = {"ok": False, "reason": "%s: %s" % (
                    type(exc).__name__, exc)}
            if shot_bmp is not None:
                shot_png = shot_path
                if os.path.isfile(shot_path):
                    artifacts.append(shot_path)
                screen = classify_screen_change(
                    idle_bmp, shot_bmp, threshold=threshold)
            elif not screen.get("reason"):
                screen = {"ok": False, "reason": "capture returned no frame"}
            record["screen"] = screen
            if spec.get("tui"):
                try:
                    tui_text = console_command(device, "tui status",
                                               timeout=2.5, quiet=0.25)
                except PanicError:
                    raise
                except Exception as exc:  # noqa: BLE001
                    tui_text = "tui status failed: %s: %s" % (
                        type(exc).__name__, exc)
                tui_status = parse_tui_status(tui_text)
                record["tui_status"] = tui_status
                active = bool(tui_status and tui_status.get("tui") == "active"
                              and int(tui_status.get("cols") or 0) > 0
                              and int(tui_status.get("rows") or 0) > 0
                              and int(tui_status.get("cell_w") or 0) > 0
                              and int(tui_status.get("cell_h") or 0) > 0)
                record["tui_active"] = active
            if not oneshot:
                confirm = spec.get("confirm")
                if confirm and len(quit_lines) >= 2:
                    session.write_line(quit_lines[0])
                    got = _read_until_text(session, str(confirm),
                                           min(10.0, quit_timeout))
                    confirm_seen = str(confirm) in got
                    confirm_detail = got[-160:]
                    record["confirm_seen"] = confirm_seen
                    session.read_for(0.3)
                    session.write_line(quit_lines[1])
                    tail_lines = list(quit_lines[2:])
                else:
                    for index, line in enumerate(quit_lines):
                        if index:
                            session.read_for(0.4)
                        session.write_line(line)
                    tail_lines = []
                end = spec.get("end")
                if end:
                    got = _read_until_text(session, str(end), quit_timeout)
                    if str(end) not in got:
                        for _attempt in range(2):
                            for line in quit_lines:
                                session.write_line(line)
                                session.read_for(0.5)
                            got += _read_until_text(session, str(end), 6.0)
                            if str(end) in got:
                                break
                    end_seen = str(end) in got
                    end_detail = got[-240:]
                    text_all += got
                    for line in tail_lines:
                        session.write_line(line)
                else:
                    end_seen = True
                    end_detail = "(end_shell)"
                record["end_seen"] = end_seen
            shell_ok, recovery_note = _recover_shell(
                device, quit_lines, tag=tag, timeout=shell_timeout)
        else:
            shell_ok, recovery_note = _recover_shell(
                device, quit_lines, tag=tag, timeout=shell_timeout)
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001 - one app's failure stays bounded
        record["error"] = "%s: %s" % (type(exc).__name__, exc)
        if not shell_ok:
            try:
                shell_ok, recovery_note = _recover_shell(
                    device, quit_lines, tag=tag, timeout=shell_timeout)
            except PanicError:
                raise
            except Exception:  # noqa: BLE001
                pass

    record["shell_ok"] = shell_ok
    record["recovery"] = recovery_note
    record["end_detail"] = end_detail
    record["confirm_detail"] = confirm_detail

    forbid = list(spec.get("forbid") or [])
    forbid_hits = [marker for marker in forbid if marker in text_all]
    record["forbid_hit"] = forbid_hits

    # Fixed per-app check order: launch, render, type-specific, exit.
    checks.append(check(
        "app %s: launched (%s)" % (app, spec["start"]),
        launched,
        start_detail if launched else
        (record["error"] or start_detail or "start marker not seen")))
    checks.append(check(
        "app %s: screen rendered and changed from idle" % app,
        bool(screen.get("ok")),
        str(screen.get("reason") or screen)))

    if spec.get("tui"):
        active = bool(record.get("tui_active"))
        detail = ""
        if tui_status:
            detail = ("tui=%s cols=%s rows=%s cell=%sx%s" % (
                tui_status.get("tui"), tui_status.get("cols"),
                tui_status.get("rows"), tui_status.get("cell_w"),
                tui_status.get("cell_h")))
        else:
            detail = (tui_text[-200:] if tui_text else "no tui status reply")
        checks.append(check(
            "app %s: tui status reports active grid while up" % app,
            active, detail if active else detail))

    if spec.get("html"):
        html_ok = bool(html_info and html_info.get("ok"))
        if html_info:
            detail = ("verdict=%r renderable=%r bytes=%r lines=%r request=%r"
                      % (html_info.get("verdict"), html_info.get("renderable"),
                         html_info.get("bytes"), html_info.get("line_count"),
                         html_info.get("request")))
        else:
            detail = (html_text[-240:] if html_text
                      else "no browser.open.* verdict lines")
        checks.append(check(
            "app %s: browser.open verdict ok and page rendered" % app,
            html_ok, detail))

    if spec.get("confirm"):
        checks.append(check(
            "app %s: close confirm %r armed" % (app, spec["confirm"]),
            bool(confirm_seen),
            confirm_detail if confirm_seen else
            (confirm_detail or "confirm prompt not seen")))

    if forbid:
        checks.append(check(
            "app %s: no failure marker" % app,
            not forbid_hits,
            "hits=%r" % forbid_hits if forbid_hits else "forbid=%r" % forbid))

    required_end = spec.get("done") if oneshot else spec.get("end")
    exited_ok = launched and shell_ok and (bool(end_seen) if required_end
                                           else True)
    if not launched:
        exit_detail = "app did not start"
    elif not shell_ok:
        exit_detail = recovery_note or "shell did not answer after quit"
    elif required_end and not end_seen:
        exit_detail = "end marker %s not seen (%s)" % (
            required_end, end_detail)
    elif recovery_note:
        exit_detail = recovery_note
    else:
        exit_detail = "end=%r shell=ok" % (required_end or "(echo)")
    checks.append(check(
        "app %s: exited cleanly to shell" % app,
        exited_ok, exit_detail))

    record["ok"] = all(c["ok"] for c in checks)
    record["shot"] = shot_png
    record["checks"] = [{"name": c["name"], "ok": c["ok"],
                         "detail": c["detail"]} for c in checks]
    return checks, record, artifacts


def wait_quiet_safe(device, budget: float, floor: float) -> bool:
    try:
        return device.wait_quiet(budget, floor)
    except Exception:  # noqa: BLE001 - legacy/mock devices may not expose it
        return False


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None
          ) -> Dict[str, object]:
    opts = opts or {}
    os.makedirs(out_dir, exist_ok=True)
    out_dir = os.path.abspath(out_dir)
    checks: List[Dict[str, object]] = []
    artifacts: List[str] = []
    data: Dict[str, object] = {}
    selected = list(APP_SPECS)
    wanted = opts.get("apps") or opts.get("only")
    if wanted:
        if isinstance(wanted, str):
            wanted_set = {part.strip().upper()
                          for part in wanted.split(",") if part.strip()}
        else:
            wanted_set = {str(part).strip().upper() for part in wanted}
        selected = [spec for spec in APP_SPECS
                    if str(spec["app"]).upper() in wanted_set]
        data["filter"] = sorted(wanted_set)

    problems = spec_table_problems()
    checks.append(check(
        "apps: spec table covers the manifest launchable set",
        not problems and
        sorted(s["app"] for s in APP_SPECS) == manifest_launchable_names(),
        "problems=%r manifest=%r" % (problems, manifest_launchable_names())))

    idle_bmp = None
    per_app: List[Dict[str, object]] = []
    try:
        _recover_shell(device, tag="P4APPSHELL", timeout=float(
            opts.get("shell_timeout", 12.0)))
        deploy_checks, deploy_data = _deploy_missing(device, out_dir)
        checks.extend(deploy_checks)
        data["deploy"] = deploy_data

        _prepare_shell(device)
        wait_quiet_safe(device, 3.0, 0.5)
        try:
            idle_bmp, idle_png = _capture(
                device, out_dir, "apps_idle",
                float(opts.get("capture_timeout", 45.0)))
            if idle_bmp is not None and os.path.isfile(idle_png):
                artifacts.append(idle_png)
            checks.append(check(
                "apps: idle shell frame captured",
                idle_bmp is not None and idle_bmp.width > 0 and
                idle_bmp.height > 0,
                "%dx%d" % (idle_bmp.width, idle_bmp.height)
                if idle_bmp is not None else "no frame"))
        except PanicError:
            raise
        except Exception as exc:  # noqa: BLE001
            idle_bmp = None
            checks.append(check(
                "apps: idle shell frame captured", False,
                "%s: %s" % (type(exc).__name__, exc)))

        total = len(selected)
        passed = 0
        for spec in selected:
            app_checks, record, app_artifacts = _probe_one_app(
                device, spec, idle_bmp, out_dir, opts)
            checks.extend(app_checks)
            artifacts.extend(app_artifacts)
            per_app.append(record)
            if record.get("ok"):
                passed += 1
        data["apps"] = per_app
        checks.append(check(
            "apps: all launchable apps start, render and exit",
            passed == total and total > 0,
            "%d/%d apps passed" % (passed, total)))
        data["passed"] = passed
        data["total"] = total
    finally:
        try:
            _recover_shell(device, extra_quit=("q",), tag="P4APPSFINAL",
                           timeout=float(opts.get("shell_timeout", 12.0)))
        except PanicError:
            raise
        except Exception:  # noqa: BLE001
            pass
        _prepare_shell(device)

    return make_result(
        "apps", checks, artifacts=artifacts, data=data,
        summary="apps: %s (%d/%d checks, %d/%d apps)" % (
            "ok" if all(c["ok"] for c in checks) else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks),
            int(data.get("passed", 0)), int(data.get("total", 0))))
