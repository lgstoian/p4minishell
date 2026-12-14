# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``panel`` probe - present-level truth: panel framebuffer vs LVGL tree."""
from __future__ import annotations

from typing import Dict, Optional

from .common import capture_panel_truth, check, make_result


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None) -> Dict[str, object]:
    opts = opts or {}
    max_diff_ratio = float(opts.get("max_diff_ratio", 0.02))
    tol = int(opts.get("tol", 16))
    truth = capture_panel_truth(
        device, out_dir, prefix="panel", max_diff_ratio=max_diff_ratio,
        tol=tol)
    checks = truth["checks"]
    result = make_result(
        "panel", checks, artifacts=truth["artifacts"], data=truth["data"],
        summary="panel truth: %s (%d/%d checks, diff ratio %s)" % (
            "ok" if truth["ok"] else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks),
            (truth["data"].get("diff") or {}).get("ratio", "n/a")))
    return result
