# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``soak`` probe - bounded state transitions with panel-truth checks."""
from __future__ import annotations

import os
import re
from typing import Dict, List, Optional, Tuple

from p4test.screenshot import TOL_DIFF, capture as capture_shot, diff_ratio

from .common import (
    capture_panel_truth, check, console_command, make_result, parse_ui_state,
    safe_run, wait_modal, wait_quiet,
)

THEMES = ("default", "amber", "ice", "mono")


def _prefixed(truth: Dict[str, object], prefix: str) -> List[Dict[str, object]]:
    return [check(prefix + str(c["name"]), bool(c["ok"]), str(c["detail"]))
            for c in truth.get("checks", [])]


def _active_theme(device) -> str:
    out = safe_run(device, "theme list", timeout=20)
    m = re.search(r"(?m)^\s*\*\s+(\S+)", out)
    return m.group(1) if m else "default"


def _dismiss_modal(device) -> bool:
    targets = console_command(device, "ui targets", timeout=4.0)
    target_id = None
    for line in targets.splitlines():
        parts = line.strip().split()
        if len(parts) >= 6 and (parts[-1] == "OK" or
                                parts[-1].startswith("kbd:OK")):
            try:
                target_id = int(parts[0])
                break
            except ValueError:
                pass
    if target_id is not None:
        console_command(device, "ui target %d" % target_id, timeout=3.0)
    state, _ = wait_modal(device, "none", timeout=6.0)
    if state != "none":
        try:
            device.session.write(b"\x03\r\n")
            device.session.read_for(0.5)
        except Exception:  # noqa: BLE001
            pass
        state, _ = wait_modal(device, "none", timeout=6.0)
    return state == "none"


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None) -> Dict[str, object]:
    opts = opts or {}
    os.makedirs(out_dir, exist_ok=True)
    out_dir = os.path.abspath(out_dir)
    checks: List[Dict[str, object]] = []
    artifacts: List[str] = []
    data: Dict[str, object] = {}
    original_theme = "default"
    max_diff = float(opts.get("max_diff_ratio", 0.02))
    tol = int(opts.get("tol", 16))
    try:
        safe_run(device, "draw hold off", timeout=15)
        safe_run(device, "draw close", timeout=15)
        safe_run(device, "draw fullscreen off", timeout=15)
        wait_quiet(device, budget=4.0, floor=0.8)

        # State 1: idle shell.
        idle = capture_panel_truth(device, out_dir, prefix="soak_idle",
                                   max_diff_ratio=max_diff, tol=tol)
        checks.extend(_prefixed(idle, "soak idle: "))
        artifacts.extend(idle["artifacts"])
        data["idle"] = idle["data"]
        idle_tree = idle.get("tree_bmp")

        # State 2: help output.
        safe_run(device, "help dir", timeout=20)
        wait_quiet(device, budget=3.0, floor=0.6)
        help_truth = capture_panel_truth(device, out_dir, prefix="soak_help",
                                         max_diff_ratio=max_diff, tol=tol)
        checks.extend(_prefixed(help_truth, "soak help: "))
        artifacts.extend(help_truth["artifacts"])
        data["help"] = help_truth["data"]
        help_tree = help_truth.get("tree_bmp")
        if idle_tree is not None and help_tree is not None:
            moved = diff_ratio(idle_tree, help_tree, tol=TOL_DIFF)
            checks.append(check(
                "soak help: help output changed the rendered screen",
                moved > 0.001, "diff_ratio=%.5f" % moved))
        else:
            checks.append(check(
                "soak help: help output changed the rendered screen", False,
                "tree screenshot unavailable"))

        # State 3: modal dialog; panel capture needs the worker, so the modal
        # state proves the tree capture + state and the post-close panel truth
        # proves the modal pixels are fully gone.
        session = device.session
        session.reset_input()
        session.write_line(
            'dialog /t:30 "P4DIAG SOAK" "modal" "OK" "Cancel"')
        state, _ = wait_modal(device, "dialog", timeout=8.0)
        checks.append(check(
            "soak modal: dialog opened", state == "dialog", "modal=%r" % state))
        modal_tree = None
        if state == "dialog":
            try:
                modal_tree = capture_shot(
                    session, out_dir=out_dir, name="soak_modal_tree",
                    timeout=90.0, unwind=False)
                artifacts.append(os.path.join(out_dir, "soak_modal_tree.bmp"))
                artifacts.append(os.path.join(out_dir, "soak_modal_tree.png"))
            except Exception as exc:  # noqa: BLE001
                checks.append(check(
                    "soak modal: tree capture while modal is up", False,
                    "%s: %s" % (type(exc).__name__, exc)))
            checks.append(check(
                "soak modal: tree capture while modal is up",
                modal_tree is not None and modal_tree.width > 0 and
                modal_tree.height > 0,
                "%dx%d" % (modal_tree.width, modal_tree.height)
                if modal_tree is not None else "capture failed"))
            if help_tree is not None and modal_tree is not None:
                moved = diff_ratio(help_tree, modal_tree, tol=TOL_DIFF)
                checks.append(check(
                    "soak modal: modal changed the rendered screen",
                    moved > 0.005, "diff_ratio=%.5f" % moved))
            else:
                checks.append(check(
                    "soak modal: modal changed the rendered screen", False,
                    "help or modal tree unavailable"))
        else:
            checks.append(check(
                "soak modal: tree capture while modal is up", False,
                "dialog did not open"))
            checks.append(check(
                "soak modal: modal changed the rendered screen", False,
                "dialog did not open"))
        dismissed = _dismiss_modal(device) if state == "dialog" else False
        checks.append(check(
            "soak modal: dialog dismissed cleanly", dismissed,
            "dismissed=%s" % dismissed))
        safe_run(device, "echo P4SOAKMODALDONE", timeout=15)
        wait_quiet(device, budget=3.0, floor=0.6)
        post_modal = capture_panel_truth(device, out_dir,
                                         prefix="soak_post_modal",
                                         max_diff_ratio=max_diff, tol=tol)
        checks.extend(_prefixed(post_modal, "soak post-modal: "))
        artifacts.extend(post_modal["artifacts"])
        data["post_modal"] = post_modal["data"]
        post_tree = post_modal.get("tree_bmp")
        if post_tree is not None and modal_tree is not None:
            moved = diff_ratio(modal_tree, post_tree, tol=TOL_DIFF)
            checks.append(check(
                "soak post-modal: modal overlay pixels are gone",
                moved > 0.005, "diff_ratio=%.5f" % moved))
        else:
            checks.append(check(
                "soak post-modal: modal overlay pixels are gone", False,
                "modal or post-modal tree unavailable"))

        # State 4: theme change and restore.
        original_theme = _active_theme(device)
        alt_theme = next((t for t in THEMES if t != original_theme), "amber")
        data["themes"] = {"original": original_theme, "alternate": alt_theme}
        set_out = safe_run(device, "theme set %s" % alt_theme, timeout=20)
        checks.append(check(
            "soak theme: alternate theme applied",
            ("-> %s" % alt_theme) in set_out,
            "theme set %s -> %r" % (alt_theme, set_out[-160:])))
        wait_quiet(device, budget=3.0, floor=0.6)
        alt_truth = capture_panel_truth(device, out_dir,
                                        prefix="soak_theme_alt",
                                        max_diff_ratio=max_diff, tol=tol)
        checks.extend(_prefixed(alt_truth, "soak theme: "))
        artifacts.extend(alt_truth["artifacts"])
        data["theme_alt"] = alt_truth["data"]
        alt_tree = alt_truth.get("tree_bmp")
        if idle_tree is not None and alt_tree is not None:
            moved = diff_ratio(idle_tree, alt_tree, tol=TOL_DIFF)
            checks.append(check(
                "soak theme: theme change repainted the screen",
                moved > 0.005, "diff_ratio=%.5f" % moved))
        else:
            checks.append(check(
                "soak theme: theme change repainted the screen", False,
                "idle or theme tree unavailable"))
        restore_out = safe_run(device, "theme set %s" % original_theme,
                               timeout=20)
        checks.append(check(
            "soak theme: original theme restored",
            ("-> %s" % original_theme) in restore_out,
            "theme set %s -> %r" % (original_theme, restore_out[-160:])))
        wait_quiet(device, budget=3.0, floor=0.6)
        restored = capture_panel_truth(device, out_dir,
                                       prefix="soak_theme_restored",
                                       max_diff_ratio=max_diff, tol=tol)
        checks.extend(_prefixed(restored, "soak restore: "))
        artifacts.extend(restored["artifacts"])
        data["theme_restored"] = restored["data"]
        show_out = safe_run(device, "theme show", timeout=20)
        checks.append(check(
            "soak theme: active theme reports the restored name",
            original_theme in show_out, show_out[-200:]))
    finally:
        safe_run(device, "draw hold off", timeout=15)
        safe_run(device, "draw close", timeout=15)
        try:
            active = _active_theme(device)
            if active != original_theme:
                safe_run(device, "theme set %s" % original_theme, timeout=20)
        except Exception:  # noqa: BLE001
            pass

    return make_result(
        "soak", checks, artifacts=artifacts, data=data,
        summary="soak: %s (%d/%d checks)" % (
            "ok" if all(c["ok"] for c in checks) else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks)))
