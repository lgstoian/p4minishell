# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""One-off: regenerate host_browser_gate.BASELINES from the real renderer.

Run from the repo root after the host renderer was rebuilt:
    python tools/_regen_browser_baselines.py
The gate's own render/parse helpers are reused, so the stored lines are exactly
what --check compares. The malformed XML canary keeps its existing entry (its
render is an expected rejection).
"""
import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GATE = ROOT / "tools" / "host_browser_gate.py"
RENDERER = ROOT / "test" / "host" / "build" / "host_webapp_render.elf"


def load_gate():
    spec = importlib.util.spec_from_file_location("host_browser_gate", GATE)
    module = importlib.util.module_from_spec(spec)
    sys.modules["host_browser_gate"] = module
    spec.loader.exec_module(module)
    return module


def main():
    gate = load_gate()
    renderer = RENDERER.resolve()
    if not renderer.is_file():
        raise SystemExit("renderer not found: %s" % renderer)

    regenerated = {}
    for fixture in gate.FIXTURES:
        if fixture in gate.XML_MALFORMED:
            continue  # expected rejection: keep the existing entry
        raw = gate.renderer_output(renderer, fixture)
        regenerated[fixture] = gate.parse(raw, fixture).lines

    entries = []
    for fixture in gate.FIXTURES:
        lines = regenerated.get(fixture, gate.BASELINES[fixture])
        body = "".join("        %r,\n" % line for line in lines)
        entries.append("    %r: [\n%s    ],\n" % (fixture, body))

    text = GATE.read_text(encoding="utf-8")
    start = text.index("BASELINES = {")
    # The dict closes with a line that is exactly "}" at column 0; anything
    # after it (helper functions) must survive.
    end = text.index("\n}\n", start) + len("\n}\n")
    GATE.write_text(text[:start] + "BASELINES = {\n" + "".join(entries) + "}\n" + text[end:],
                    encoding="utf-8")
    print("regenerated %d fixture baseline(s) in %s" % (len(regenerated), GATE))


if __name__ == "__main__":
    main()
