#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_app_coverage_gate.py - every shipped batch app is exercised.

The app suite was consolidated from 40 to 21 apps. A consolidation that silently
drops an app from the harness, the dogfood run, the screenshot set or the docs is
a regression, not a cleanup. This gate makes the coverage explicit and fails
closed: for every app in ``tools/host_apps_gate.py`` (the gated set, which is
``apps/app_manifest.py``'s launch set) it asserts

  * suite   - a ``tools/suites/*.py`` driver mentions the app;
  * dogfood - ``tools/p4test/agent.py`` discovers apps dynamically via
              ``launch /list`` (no hardcoded app list to drift);
  * proof   - the app is rendered by ``tools/make_app_screenshots.py`` OR has an
              explicit ``NON_HEADLESS`` reason;
  * docs    - ``docs/apps.md`` names the app.

Board-free pre-gate only; it proves the coverage wiring, not device behaviour
(``harness.md`` 0/2.2).

Usage:
    python tools/host_app_coverage_gate.py --check
    python tools/host_app_coverage_gate.py --self-test
"""
from __future__ import annotations

import argparse
import importlib.util
import sys
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"


def _load(name: str, filename: str):
    path = TOOLS / filename
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load %s" % path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def gated_apps() -> Dict[str, Tuple[str, str]]:
    return dict(_load("p4_host_apps_gate", "host_apps_gate.py").APPS)


def screenshot_apps() -> Tuple[Set[str], Dict[str, str]]:
    mod = _load("p4_make_app_screenshots", "make_app_screenshots.py")
    return set(mod.APPS), dict(getattr(mod, "NON_HEADLESS", {}))


def suite_text() -> str:
    return "\n".join(p.read_text(encoding="utf-8", errors="replace")
                     for p in sorted((TOOLS / "suites").glob("*.py")))


def dogfood_text() -> str:
    return (TOOLS / "p4test" / "agent.py").read_text(encoding="utf-8",
                                                     errors="replace")


def docs_text() -> str:
    path = ROOT / "docs" / "apps.md"
    return path.read_text(encoding="utf-8", errors="replace") if path.is_file() else ""


def problems(apps: Dict[str, Tuple[str, str]], shots: Set[str],
             nonheadless: Dict[str, str], suites: str, dogfood: str,
             docs: str) -> List[str]:
    """The coverage defects for one set of inputs; [] means fully covered."""
    out: List[str] = []
    if not apps:
        out.append("the gated app set is empty")
    for name in sorted(apps):
        if name not in suites:
            out.append("%s is not driven by any tools/suites/*.py driver" % name)
        if name not in docs:
            out.append("%s is not documented in docs/apps.md" % name)
        if name in shots:
            continue
        if name in nonheadless:
            if not nonheadless[name].strip():
                out.append("%s has an empty NON_HEADLESS reason" % name)
            continue
        out.append("%s has no screenshot proof and no NON_HEADLESS reason" % name)
    if "launch /list" not in dogfood:
        out.append("dogfood no longer discovers apps via `launch /list`")
    return out


def check() -> int:
    items = problems(gated_apps(), *screenshot_apps(), suite_text(),
                     dogfood_text(), docs_text())
    for item in items:
        print("APP COVERAGE FAIL: " + item)
    shots, nonheadless = screenshot_apps()
    print("app coverage: %d app(s), %d rendered proof(s), %d documented "
          "non-headless, dogfood=dynamic" % (len(gated_apps()), len(shots),
                                             len(nonheadless)))
    print("APP COVERAGE %s" % ("OK" if not items else "FAIL"))
    return 1 if items else 0


def _self_test() -> int:
    """Red canaries: each coverage hole must be reported, not waved through."""
    apps = gated_apps()
    shots, nonheadless = screenshot_apps()
    suites = suite_text()
    dogfood = dogfood_text()
    docs = docs_text()
    victim = sorted(apps)[0]

    cases = [
        ("green tree accepted", apps, shots, nonheadless, suites, dogfood, docs,
         False),
        ("app missing from the suites rejected",
         apps, shots, nonheadless, suites.replace(victim, "x"), dogfood, docs, True),
        ("app missing from the docs rejected",
         apps, shots, nonheadless, suites, dogfood, docs.replace(victim, "x"), True),
        ("app with no proof and no reason rejected",
         apps, shots - {victim}, nonheadless, suites, dogfood, docs, True),
        ("empty NON_HEADLESS reason rejected",
         apps, shots - {victim}, {**nonheadless, victim: "  "}, suites, dogfood,
         docs, True),
        ("hardcoded dogfood app list rejected",
         apps, shots, nonheadless, suites, dogfood.replace("launch /list", "launch "
                                                           + victim), docs, True),
        ("unknown extra app rejected",
         {**apps, "ZZFAKE": ("apps/zz/ZZFAKE.BAT", "ZZFAKE")}, shots, nonheadless,
         suites, dogfood, docs, True),
    ]
    bad = 0
    for name, a, s, nh, su, df, dc, want_bad in cases:
        got = problems(a, s, nh, su, df, dc)
        ok = bool(got) == want_bad
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        if not ok:
            for item in got:
                print("      unexpected: " + item)
        bad += 0 if ok else 1
    print("app coverage self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(cases)))
    return 1 if bad else 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)
    if args.self_test:
        return _self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main())
