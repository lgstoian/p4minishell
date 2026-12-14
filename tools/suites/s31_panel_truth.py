# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Panel-truth suite: the glass framebuffer vs the LVGL object tree.

Runs the ``panel`` p4diag probe on the runner's device session: captures the
MIPI-DSI framebuffer (``screenshot /panel``) and the streaming tree snapshot
in one ``@echo off`` batch state, rotates the native panel image by the live
display rotation, masks header/input-row/OSK chrome, and compares pixels.
Every probe check becomes a suite check (no vacuous green).
"""
from __future__ import annotations

import os

import p4diag
from p4test.asserts import Checklist

NAME = "panel_truth"
TAGS = ["display", "ui", "p4diag"]
OUT_DIR = os.path.join("screenshots", "diag", "panel_truth")


def run(dev, ctx):
    c = Checklist(NAME)
    result = p4diag.run_probe(None, "panel", out_dir=OUT_DIR, device=dev)
    checks = result.get("checks", [])
    c.check("panel probe recorded checks", len(checks) > 0,
            "probe returned %d checks" % len(checks))
    for item in checks:
        c.check(item.get("name", "panel check"), bool(item.get("ok")),
                str(item.get("detail", "")))
    artifacts = result.get("artifacts", [])
    missing = [p for p in artifacts if not os.path.isfile(p)]
    c.check("panel probe saved its comparison artifacts",
            len(artifacts) > 0 and not missing,
            "artifacts=%d missing=%r" % (len(artifacts), missing))
    return c
