# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Shell/display layout suite: geometry invariants and two-state truth.

Runs the ``display`` and ``layout`` p4diag probes on the runner's device
session: display info/resolution/refresh/rotation checks, transcript/input-row/
OSK rectangle invariants, header free-space accounting, a modal tree capture,
and tree+panel truth in the idle shell and a TUI list page.
"""
from __future__ import annotations

import os

import p4diag
from p4test.asserts import Checklist

NAME = "shell_display"
TAGS = ["display", "ui", "p4diag"]
OUT_DIR = os.path.join("screenshots", "diag", "shell_display")


def run(dev, ctx):
    c = Checklist(NAME)
    total = 0
    artifacts = []
    for probe_name in ("display", "layout"):
        result = p4diag.run_probe(None, probe_name, out_dir=OUT_DIR, device=dev)
        checks = result.get("checks", [])
        total += len(checks)
        c.check("%s probe recorded checks" % probe_name, len(checks) > 0,
                "probe returned %d checks" % len(checks))
        for item in checks:
            c.check("%s: %s" % (probe_name, item.get("name", "check")),
                    bool(item.get("ok")), str(item.get("detail", "")))
        artifacts.extend(result.get("artifacts", []))
    missing = [p for p in artifacts if not os.path.isfile(p)]
    c.check("shell/display probes saved their comparison artifacts",
            total > 0 and len(artifacts) > 0 and not missing,
            "total_checks=%d artifacts=%d missing=%r" % (
                total, len(artifacts), missing))
    return c
