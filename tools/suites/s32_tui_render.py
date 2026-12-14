# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""TUI render conformance suite: draw page, dump /a runs, cell pixels.

Runs the ``tui`` p4diag probe on the runner's device session: a deterministic
``draw`` page is sampled from the tree screenshot, a pushed HTML page is read
back through ``tui dump [from] [to] /a`` (text + fg runs), and panel truth is
checked for the same TUI state.
"""
from __future__ import annotations

import os

import p4diag
from p4test.asserts import Checklist

NAME = "tui_render"
TAGS = ["display", "ui", "tui", "p4diag"]
OUT_DIR = os.path.join("screenshots", "diag", "tui_render")


def run(dev, ctx):
    c = Checklist(NAME)
    result = p4diag.run_probe(None, "tui", out_dir=OUT_DIR, device=dev)
    checks = result.get("checks", [])
    c.check("tui probe recorded checks", len(checks) > 0,
            "probe returned %d checks" % len(checks))
    for item in checks:
        c.check(item.get("name", "tui check"), bool(item.get("ok")),
                str(item.get("detail", "")))
    artifacts = result.get("artifacts", [])
    missing = [p for p in artifacts if not os.path.isfile(p)]
    c.check("tui probe saved its comparison artifacts",
            len(artifacts) > 0 and not missing,
            "artifacts=%d missing=%r" % (len(artifacts), missing))
    return c
