# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``display`` probe - display manager state, geometry and panel truth summary."""
from __future__ import annotations

from typing import Dict, Optional

from .common import (
    BOARD_NATIVE_GEOMETRY, capture_panel_truth, check, expected_current_resolution,
    make_result, parse_display_info, parse_display_refresh,
    parse_display_resolution, parse_tui_status, safe_run,
)


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None) -> Dict[str, object]:
    opts = opts or {}
    checks = []
    data: Dict[str, object] = {}

    info_text = safe_run(device, "display info", timeout=25)
    res_text = safe_run(device, "display resolution", timeout=20)
    ref_text = safe_run(device, "display refresh", timeout=20)
    tui_text = safe_run(device, "tui status", timeout=20)
    info = parse_display_info(info_text)
    res = parse_display_resolution(res_text)
    ref = parse_display_refresh(ref_text)
    tui = parse_tui_status(tui_text)
    data["display_info"] = info
    data["resolution"] = res
    data["refresh"] = ref
    data["tui_status"] = tui

    checks.append(check(
        "display: `display info` reported resolution and state",
        info is not None and "current" in info and "rotation" in info,
        ("current=%r native=%r rotation=%r driver=%r" % (
            info.get("current"), info.get("native"), info.get("rotation"),
            info.get("panel_driver"))) if info else info_text[-240:]))

    checks.append(check(
        "display: `display resolution` parsed",
        res is not None,
        ("current=%r native=%r" % (res["current"], res["native"]))
        if res else res_text[-240:]))

    driver = (info or {}).get("panel_driver") or ""
    checks.append(check(
        "display: panel driver identified",
        bool(str(driver).strip()),
        "panel_driver=%r" % driver))

    board = ""
    try:
        board = device.board_id()
    except Exception as exc:  # noqa: BLE001
        data["board_error"] = "%s: %s" % (type(exc).__name__, exc)
    data["board"] = board
    expected_native = BOARD_NATIVE_GEOMETRY.get(board)
    native = res.get("native") if res else (info or {}).get("native")
    checks.append(check(
        "display: native geometry matches the board profile",
        expected_native is not None and native == expected_native,
        "board=%r native=%r expected=%r known=%r" % (
            board, native, expected_native, sorted(BOARD_NATIVE_GEOMETRY))))

    rotation = int((info or {}).get("rotation", 0))
    data["rotation_deg"] = rotation
    current = res.get("current") if res else (info or {}).get("current")
    expected_current = (expected_current_resolution(native, rotation)
                        if native else None)
    checks.append(check(
        "display: effective resolution matches native + rotation",
        current is not None and expected_current is not None and
        tuple(current) == tuple(expected_current),
        "current=%r native=%r rotation=%d expected=%r" % (
            current, native, rotation, expected_current)))

    if info and res:
        checks.append(check(
            "display: info and resolution agree",
            tuple(info["current"]) == tuple(res["current"]) and
            tuple(info["native"]) == tuple(res["native"]),
            "info=%r/%r resolution=%r/%r" % (
                info["current"], info["native"], res["current"], res["native"])))
    else:
        checks.append(check(
            "display: info and resolution agree", False,
            "one of the two commands did not parse"))

    checks.append(check(
        "display: refresh configuration sane",
        ref is not None and ref["target_hz"] > 0 and ref["current_hz"] > 0 and
        ref["pclk_mhz"] > 0 and ref["bitrate_mbps"] > 0,
        ("target=%dHz current=%dHz pclk=%dMHz dsi=%dMbps" % (
            ref["target_hz"], ref["current_hz"], ref["pclk_mhz"],
            ref["bitrate_mbps"])) if ref else ref_text[-240:]))

    checks.append(check(
        "display: tui status reported grid geometry",
        tui is not None and int(tui.get("cols") or 0) > 0 and
        int(tui.get("rows") or 0) > 0,
        ("cols/rows=%sx%s cell=%sx%s" % (
            tui.get("cols"), tui.get("rows"),
            tui.get("cell_w"), tui.get("cell_h"))) if tui else tui_text[-240:]))

    # Panel truth summary in the same screen state.
    truth = capture_panel_truth(
        device, out_dir, prefix="display_panel",
        max_diff_ratio=float(opts.get("max_diff_ratio", 0.02)),
        tol=int(opts.get("tol", 16)))
    data["panel_truth"] = truth["data"]
    checks.extend(truth["checks"])
    artifacts = list(truth["artifacts"])

    return make_result(
        "display", checks, artifacts=artifacts, data=data,
        summary="display: %s (%d/%d checks, board=%s native=%r rotation=%d)" % (
            "ok" if all(c["ok"] for c in checks) else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks), board or "?",
            native, rotation))
