# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``layout`` probe - shell/display geometry invariants and two-state truth."""
from __future__ import annotations

import os
from typing import Dict, List, Optional, Tuple

from p4test.screenshot import TOL_DIFF, capture as capture_shot, diff_ratio

from .common import (
    capture_panel_truth, check, collect_layout_state, console_command,
    header_fit_problem, make_result, mask_rects_from_layout, parse_display_info,
    parse_header_status, parse_ui_state, safe_run, wait_modal, wait_quiet,
)

LIST_REMOTE = "P4DIAGL.TXT"


def _rect_on_screen(rect: Dict[str, int], disp_w: int, disp_h: int) -> bool:
    x, y = int(rect.get("x", 0)), int(rect.get("y", 0))
    w, h = int(rect.get("w", 0)), int(rect.get("h", 0))
    return (x >= 0 and y >= 0 and w >= 0 and h >= 0 and
            x + w <= disp_w and y + h <= disp_h)


def _check_layout_state(device, prefix: str, checks: List[Dict[str, object]],
                        display_info: Optional[Dict[str, object]],
                        extra_header: Optional[Dict[str, object]] = None
                        ) -> Tuple[Dict[str, object], List[Tuple[int, int, int, int]]]:
    layout = collect_layout_state(device)
    ui_state = layout.get("ui_state")
    header = layout.get("header")
    windows = layout.get("windows")
    keyboard = layout.get("keyboard")
    tui = layout.get("tui")

    checks.append(check(
        prefix + "ui state parsed",
        ui_state is not None and "modal" in ui_state and
        "keyboard" in ui_state,
        ("modal=%s keyboard=%s" % (
            ui_state.get("modal"), ui_state.get("keyboard")))
        if ui_state else (layout.get("raw", {}).get("ui_state") or "")[-200:]))
    checks.append(check(
        prefix + "keyboard status parsed",
        keyboard is not None,
        ("visible=%s height=%s external=%s" % (
            keyboard.get("visible"), keyboard.get("height"),
            keyboard.get("external"))) if keyboard else
        (layout.get("raw", {}).get("keyboard") or "")[-200:]))
    checks.append(check(
        prefix + "windows info parsed",
        windows is not None and
        all(name in (windows.get("rects") or {})
            for name in ("header", "transcript", "input_row", "keyboard")),
        ("display=%r rects=%r" % (
            (windows or {}).get("display"),
            sorted(((windows or {}).get("rects") or {}).keys())))
        if windows else (layout.get("raw", {}).get("windows") or "")[-200:]))
    checks.append(check(
        prefix + "header status parsed",
        header is not None and "widths" in header and "height" in header,
        ("mode=%s height=%s visible=%s widths=%s" % (
            (header or {}).get("mode"), (header or {}).get("height"),
            (header or {}).get("visible"), (header or {}).get("widths")))
        if header else (layout.get("raw", {}).get("header") or "")[-200:]))
    checks.append(check(
        prefix + "tui status parsed",
        tui is not None and int(tui.get("cols") or 0) > 0 and
        int(tui.get("rows") or 0) > 0,
        ("tui=%s cols/rows=%sx%s cell=%sx%s" % (
            (tui or {}).get("tui"), (tui or {}).get("cols"),
            (tui or {}).get("rows"), (tui or {}).get("cell_w"),
            (tui or {}).get("cell_h"))) if tui else
        (layout.get("raw", {}).get("tui") or "")[-200:]))

    if not windows or not header or not ui_state or not keyboard:
        return layout, []

    rects = windows.get("rects") or {}
    disp_w, disp_h = windows.get("display") or (0, 0)
    current = (display_info or {}).get("current")
    checks.append(check(
        prefix + "display geometry agrees across commands",
        current is not None and tuple(current) == (int(disp_w), int(disp_h)),
        "windows.display=%dx%d display.info=%r" % (
            disp_w, disp_h, current)))

    onscreen = {name: _rect_on_screen(rect, disp_w, disp_h)
                for name, rect in rects.items()}
    checks.append(check(
        prefix + "all window rects are on-screen",
        all(onscreen.values()) and len(onscreen) == 4,
        "%r display=%dx%d" % (rects, disp_w, disp_h)))

    head = rects["header"]
    trans = rects["transcript"]
    inp = rects["input_row"]
    kb = rects["keyboard"]
    header_visible = bool(header.get("visible"))
    checks.append(check(
        prefix + "header rect matches header status",
        (int(head["h"]) == int(header.get("height", -1))) and
        ((int(head["h"]) > 0) == header_visible) and
        (not header_visible or int(head["y"]) == 0),
        "rect=%r height=%r visible=%r" % (
            head, header.get("height"), header_visible)))

    no_overlap = (int(trans["y"]) >= int(head["y"]) + int(head["h"]) and
                  int(trans["y"]) + int(trans["h"]) <= int(inp["y"]) and
                  int(inp["y"]) + int(inp["h"]) <= int(kb["y"]) and
                  int(kb["y"]) + int(kb["h"]) <= int(disp_h))
    checks.append(check(
        prefix + "header/transcript/input/keyboard bands do not overlap",
        no_overlap,
        "header=%r transcript=%r input=%r keyboard=%r" % (
            head, trans, inp, kb)))

    os_ok, os_detail = header_fit_problem(header)
    checks.append(check(prefix + "header widths fit screen", os_ok, os_detail))
    if extra_header is not None:
        ok2, detail2 = header_fit_problem(extra_header)
        free1 = None
        if header.get("widths"):
            w1 = header["widths"]
            free1 = int(w1["screen"]) - sum(int(w1["actual"][k])
                                            for k in ("left", "center", "right"))
        free2 = None
        if extra_header.get("widths"):
            w2 = extra_header["widths"]
            free2 = int(w2["screen"]) - sum(int(w2["actual"][k])
                                            for k in ("left", "center", "right"))
        stable = (free1 is not None and free2 is not None and
                  0 <= free1 <= int(header["widths"]["screen"]) and
                  0 <= free2 <= int(extra_header["widths"]["screen"]))
        checks.append(check(
            prefix + "header free space does not overflow/saturate",
            ok2 and stable, "sample1_free=%r sample2_free=%r (%s)" % (
                free1, free2, detail2)))

    ui_kb = str(ui_state.get("keyboard"))
    kb_vis = bool(keyboard.get("visible"))
    rect_vis = int(kb.get("h", 0)) > 0
    checks.append(check(
        prefix + "OSK visibility matches ui state, keyboard status, rect",
        (ui_kb == ("visible" if kb_vis else "hidden")) and
        (rect_vis == kb_vis),
        "ui_state.keyboard=%r keyboard.visible=%r keyboard_rect.h=%d" % (
            ui_kb, kb_vis, int(kb.get("h", 0)))))

    tui_rect = tui.get("transcript_rect") if tui else None
    if tui_rect:
        tw, th, tx, ty = tui_rect
        match = (int(tx) == int(trans["x"]) and int(ty) == int(trans["y"]) and
                 int(tw) == int(trans["w"]) and int(th) == int(trans["h"]))
    else:
        match = False
    checks.append(check(
        prefix + "tui status transcript rect matches windows info",
        match, "tui=%r windows=%r" % (tui_rect, trans)))

    mask_rects = mask_rects_from_layout(layout)
    return layout, mask_rects


def _prefix_truth_checks(truth: Dict[str, object], prefix: str
                         ) -> List[Dict[str, object]]:
    return [check(prefix + str(c["name"]), bool(c["ok"]), str(c["detail"]))
            for c in truth.get("checks", [])]


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None) -> Dict[str, object]:
    os.makedirs(out_dir, exist_ok=True)
    out_dir = os.path.abspath(out_dir)
    checks: List[Dict[str, object]] = []
    artifacts: List[str] = []
    data: Dict[str, object] = {}
    idle_tree = None
    try:
        # ------------------------------------------------------------------
        # State A: idle shell - invariants + tree/panel truth.
        # ------------------------------------------------------------------
        safe_run(device, "draw hold off", timeout=15)
        safe_run(device, "draw close", timeout=15)
        safe_run(device, "draw fullscreen off", timeout=15)
        wait_quiet(device, budget=4.0, floor=0.8)
        info_text = safe_run(device, "display info", timeout=25)
        display_info = parse_display_info(info_text)
        checks.append(check(
            "layout: display info parsed for geometry",
            display_info is not None,
            info_text[-200:] if display_info is None else
            "current=%r rotation=%r" % (
                display_info.get("current"), display_info.get("rotation"))))
        header2_text = safe_run(device, "header status", timeout=20)
        header2 = parse_header_status(header2_text)
        layout_idle, mask_idle = _check_layout_state(
            device, "layout idle: ", checks, display_info, header2)
        data["idle_layout"] = {
            k: layout_idle.get(k) for k in
            ("ui_state", "header", "windows", "keyboard", "tui")
        }
        truth_idle = capture_panel_truth(
            device, out_dir, prefix="layout_idle", mask_rects=mask_idle,
            max_diff_ratio=float(opts.get("max_diff_ratio", 0.02)),
            tol=int(opts.get("tol", 16)))
        checks.extend(_prefix_truth_checks(truth_idle, "layout idle: "))
        artifacts.extend(truth_idle["artifacts"])
        idle_tree = truth_idle.get("tree_bmp")
        data["idle_panel_truth"] = truth_idle["data"]

        # ------------------------------------------------------------------
        # State B: modal dialog - tree snapshot while the modal is up.
        # ------------------------------------------------------------------
        session = device.session
        session.reset_input()
        session.write_line('dialog /t:30 "P4DIAG" "layout modal" "OK" "Cancel"')
        state, _txt = wait_modal(device, "dialog", timeout=8.0)
        checks.append(check(
            "layout modal: dialog opened", state == "dialog",
            "modal=%r" % state))
        modal_tree = None
        if state == "dialog":
            try:
                modal_tree = capture_shot(
                    session, out_dir=out_dir, name="layout_modal_tree",
                    timeout=90.0, unwind=False)
                artifacts.append(os.path.join(
                    out_dir, "layout_modal_tree.bmp"))
                artifacts.append(os.path.join(
                    out_dir, "layout_modal_tree.png"))
            except Exception as exc:  # noqa: BLE001
                checks.append(check(
                    "layout modal: tree capture while modal is up", False,
                    "%s: %s" % (type(exc).__name__, exc)))
            if modal_tree is not None:
                checks.append(check(
                    "layout modal: tree capture while modal is up",
                    modal_tree.width > 0 and modal_tree.height > 0,
                    "%dx%d" % (modal_tree.width, modal_tree.height)))
            # Confirm the modal was still active when captured.
            after = parse_ui_state(console_command(
                device, "ui state /b", timeout=2.5))
            checks.append(check(
                "layout modal: modal still active after capture",
                bool(after and after.get("modal") and
                     after.get("modal") != "none"),
                "modal=%r" % (after or {}).get("modal")))
            if idle_tree is not None and modal_tree is not None:
                moved = diff_ratio(idle_tree, modal_tree, tol=TOL_DIFF)
                checks.append(check(
                    "layout modal: modal changes the rendered screen",
                    moved > 0.005, "diff_ratio=%.5f" % moved))
                data["modal_diff_ratio"] = moved
            else:
                checks.append(check(
                    "layout modal: modal changes the rendered screen", False,
                    "idle or modal tree unavailable"))
        else:
            checks.append(check(
                "layout modal: tree capture while modal is up", False,
                "dialog did not open (modal=%r)" % state))
            checks.append(check(
                "layout modal: modal still active after capture", False,
                "dialog did not open"))
            checks.append(check(
                "layout modal: modal changes the rendered screen", False,
                "dialog did not open"))

        # Dismiss the modal through the documented semantic target path.
        dismissed = False
        if state == "dialog":
            targets_text = console_command(device, "ui targets", timeout=4.0)
            target_id = None
            for line in targets_text.splitlines():
                parts = line.strip().split()
                if len(parts) >= 6 and parts[-1] in ("OK", "button") or \
                        (len(parts) >= 6 and parts[-1].startswith("kbd:OK")):
                    try:
                        target_id = int(parts[0])
                        break
                    except ValueError:
                        pass
            if target_id is not None:
                console_command(device, "ui target %d" % target_id, timeout=3.0)
            none_state, _ = wait_modal(device, "none", timeout=6.0)
            dismissed = none_state == "none"
            if not dismissed:
                try:
                    session.write(b"\x03\r\n")
                    session.read_for(0.5)
                except Exception:  # noqa: BLE001
                    pass
                none_state, _ = wait_modal(device, "none", timeout=6.0)
                dismissed = none_state == "none"
        checks.append(check(
            "layout modal: dialog dismissed cleanly", dismissed,
            "dismissed=%s" % dismissed))
        safe_run(device, "echo P4LAYOUTMODALDONE", timeout=15)

        # ------------------------------------------------------------------
        # State C: list page (TUI draw list) - tree+panel truth in a second
        # state the worker can serve. /panel cannot run while a modal blocks
        # the worker, so the list page supplies the second panel reading.
        # ------------------------------------------------------------------
        list_lines = ("alpha\r\nbeta\r\ngamma\r\ndelta\r\nepsilon\r\n")
        device.push_file(LIST_REMOTE, list_lines.encode())
        safe_run(device, "draw close", timeout=15)
        list_draw = [
            "draw hold on",
            "draw clear screen",
            'draw box 1 1 79 22 single 7 0 "LIST"',
            "draw list 4 4 50 12 %s 7 0 /title:LIST" % LIST_REMOTE,
            "draw refresh",
            "draw hold off",
        ]
        # Draw the page so TUI is active for the state probes; the status
        # commands below print to the transcript and hide the page, so the
        # pixel capture re-draws the same page inside its own capture batch.
        for line in list_draw:
            safe_run(device, line, timeout=20)
        wait_quiet(device, budget=3.0, floor=0.6)
        header3_text = safe_run(device, "header status", timeout=20)
        header3 = parse_header_status(header3_text)
        layout_list, mask_list = _check_layout_state(
            device, "layout list: ", checks, display_info, header3)
        checks.append(check(
            "layout list: TUI list page is active",
            bool(layout_list.get("tui") and
                 layout_list["tui"].get("tui") == "active" and
                 layout_list.get("ui_state", {}).get("keyboard") == "hidden"),
            "tui=%r ui_state.keyboard=%r" % (
                (layout_list.get("tui") or {}).get("tui"),
                (layout_list.get("ui_state") or {}).get("keyboard"))))
        data["list_layout"] = {
            k: layout_list.get(k) for k in
            ("ui_state", "header", "windows", "keyboard", "tui")
        }
        truth_list = capture_panel_truth(
            device, out_dir, prefix="layout_list", mask_rects=mask_list,
            max_diff_ratio=float(opts.get("max_diff_ratio", 0.02)),
            tol=int(opts.get("tol", 16)),
            prelude=list_draw + ["delay 300"], epilogue=["draw close"])
        checks.extend(_prefix_truth_checks(truth_list, "layout list: "))
        artifacts.extend(truth_list["artifacts"])
        data["list_panel_truth"] = truth_list["data"]
        if idle_tree is not None and truth_list.get("tree_bmp") is not None:
            moved = diff_ratio(idle_tree, truth_list["tree_bmp"], tol=TOL_DIFF)
            checks.append(check(
                "layout list: list page changes the rendered screen",
                moved > 0.005, "diff_ratio=%.5f" % moved))
    finally:
        safe_run(device, "draw hold off", timeout=15)
        safe_run(device, "draw close", timeout=15)
        safe_run(device, "del /f %s" % LIST_REMOTE, timeout=20)

    return make_result(
        "layout", checks, artifacts=artifacts, data=data,
        summary="layout: %s (%d/%d checks)" % (
            "ok" if all(c["ok"] for c in checks) else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks)))
