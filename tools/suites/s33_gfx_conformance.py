# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""GFX conformance suite: deterministic primitives, pixels, repeatability.

Runs the ``gfx`` p4diag probe on the runner's device session: a scripted
canvas case set (pixel/line/rect/circle/ellipse/triangle/polygon/gradient/
text/blit/blitmany scale+rotate/composite/compositeq/tile/layer/dither) is
saved to BMP, checked against exact host-side 565 expectations, and run twice
to assert pixel-identical determinism and sane `gfx stats`.
"""
from __future__ import annotations

import os

import p4diag
from p4test.asserts import Checklist

NAME = "gfx_conformance"
TAGS = ["display", "gfx", "p4diag"]
OUT_DIR = os.path.join("screenshots", "diag", "gfx_conformance")


def run(dev, ctx):
    c = Checklist(NAME)
    result = p4diag.run_probe(None, "gfx", out_dir=OUT_DIR, device=dev)
    checks = result.get("checks", [])
    c.check("gfx probe recorded checks", len(checks) > 0,
            "probe returned %d checks" % len(checks))
    for item in checks:
        c.check(item.get("name", "gfx check"), bool(item.get("ok")),
                str(item.get("detail", "")))
    artifacts = result.get("artifacts", [])
    missing = [p for p in artifacts if not os.path.isfile(p)]
    c.check("gfx probe saved its canvas artifacts",
            len(artifacts) > 0 and not missing,
            "artifacts=%d missing=%r" % (len(artifacts), missing))
    return c
