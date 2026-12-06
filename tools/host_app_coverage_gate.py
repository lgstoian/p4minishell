#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_app_coverage_gate.py - every shipped batch app is exercised.

``apps/app_manifest.py`` deploys 29 launch apps: every ``.APPINFO`` payload in
``APP_PAYLOADS`` + ``COMPANION_PAYLOADS``. ``tools/host_apps_gate.py`` gates 21
entries - the 20 reference apps plus the shared ``APPLIB`` library, which has no
``.APPINFO`` of its own and so is not one of the 29. The 9 launch apps outside
that gated set are the COMPANION sub-apps and the PIM modules (``SYS FILES NET
FUN SET AGENDA CONTACTS TASKS TODAY``): they are modal/TUI menu apps with no
host-safe cell-grid fixture, so the host apps gate cannot drive them. They are
still shipped launch apps, so this gate covers them too.

For every covered app (29 launch + APPLIB = 30) it asserts, fail-closed:

  * suite   - a ``tools/suites/*.py`` driver mentions the app;
  * dogfood - ``tools/p4test/agent.py`` discovers apps dynamically via
              ``launch /list`` (no hardcoded app list to drift);
  * proof   - the app is rendered by ``tools/make_app_screenshots.py`` OR has an
              explicit ``NON_HEADLESS`` reason;
  * docs    - ``docs/apps.md`` names the app and every relative link in it
              resolves to a real file.

Board-free pre-gate only; it proves the coverage wiring, not device behaviour
(``harness.md`` 0/2.2).

Usage:
    python tools/host_app_coverage_gate.py --check
    python tools/host_app_coverage_gate.py --self-test
"""
from __future__ import annotations

import argparse
import importlib.util
import re
import sys
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
DOCS = ROOT / "docs"
DOCS_APPS = DOCS / "apps.md"

LINK_RE = re.compile(r"\]\(([^)\s]+)\)")
LINK_SKIP = ("#", "http://", "https://", "mailto:")


def _load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load %s" % path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def gated_apps() -> Dict[str, Tuple[str, str]]:
    """The host apps gate set: 20 launch apps + the shared APPLIB library."""
    return dict(_load("p4_host_apps_gate", TOOLS / "host_apps_gate.py").APPS)


def launch_apps() -> Dict[str, Tuple[str, str]]:
    """The 29 ``.APPINFO`` payloads app_manifest deploys (the launch set)."""
    mod = _load("p4_app_manifest", ROOT / "apps" / "app_manifest.py")
    out: Dict[str, Tuple[str, str]] = {}
    for subdir, filename, _target in mod.APP_PAYLOADS + mod.COMPANION_PAYLOADS:
        if not filename.upper().endswith(".APPINFO"):
            continue
        name = filename[:-len(".APPINFO")].upper()
        rel = "%s/%s.BAT" % (subdir, name) if subdir else "%s.BAT" % name
        out[name] = (rel, name)
    return out


def coverage_apps() -> Dict[str, Tuple[str, str]]:
    """The gated set plus every manifest launch app (APPLIB is the extra)."""
    apps = launch_apps()
    for name, value in gated_apps().items():
        apps.setdefault(name, value)
    return apps


def screenshot_apps() -> Tuple[Set[str], Dict[str, str]]:
    mod = _load("p4_make_app_screenshots", TOOLS / "make_app_screenshots.py")
    return set(mod.APPS), dict(getattr(mod, "NON_HEADLESS", {}))


def suite_text() -> str:
    return "\n".join(p.read_text(encoding="utf-8", errors="replace")
                     for p in sorted((TOOLS / "suites").glob("*.py")))


def dogfood_text() -> str:
    return (TOOLS / "p4test" / "agent.py").read_text(encoding="utf-8",
                                                     errors="replace")


def docs_text() -> str:
    return DOCS_APPS.read_text(encoding="utf-8", errors="replace") \
        if DOCS_APPS.is_file() else ""


def broken_links(docs: str) -> List[str]:
    """Relative markdown links in docs/apps.md that do not resolve to a file."""
    out: List[str] = []
    for target in LINK_RE.findall(docs):
        if target.startswith(LINK_SKIP):
            continue
        if not (DOCS / target).resolve().is_file():
            out.append(target)
    return out


def problems(apps: Dict[str, Tuple[str, str]], shots: Set[str],
             nonheadless: Dict[str, str], suites: str, dogfood: str,
             docs: str, links: Optional[List[str]] = None) -> List[str]:
    """The coverage defects for one set of inputs; [] means fully covered."""
    out: List[str] = []
    if not apps:
        out.append("the covered app set is empty")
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
    for link in links or []:
        out.append("docs/apps.md links to a missing file: %s" % link)
    return out


def check() -> int:
    launch = launch_apps()
    covered = coverage_apps()
    shots, nonheadless = screenshot_apps()
    docs = docs_text()
    items = problems(covered, shots, nonheadless, suite_text(),
                     dogfood_text(), docs, broken_links(docs))
    for item in items:
        print("APP COVERAGE FAIL: " + item)
    extra = len(covered) - len(launch)
    print("app coverage: %d launch app(s) + %d shared librar%s = %d covered, "
          "%d rendered proof(s), %d documented non-headless, dogfood=dynamic"
          % (len(launch), extra, "y" if extra == 1 else "ies", len(covered),
             len(shots), len(nonheadless)))
    print("APP COVERAGE %s" % ("OK" if not items else "FAIL"))
    return 1 if items else 0


def _self_test() -> int:
    """Red canaries: each coverage hole must be reported, not waved through."""
    apps = coverage_apps()
    gated = gated_apps()
    shots, nonheadless = screenshot_apps()
    suites = suite_text()
    dogfood = dogfood_text()
    docs = docs_text()
    links = broken_links(docs)
    victim = sorted(apps)[0]                       # a gated reference app
    module = next(n for n in sorted(apps) if n not in gated)   # AGENDA

    cases = [
        ("green tree accepted", apps, shots, nonheadless, suites, dogfood,
         docs, links, False),
        ("gated app missing from the suites rejected",
         apps, shots, nonheadless, suites.replace(victim, "x"), dogfood,
         docs, links, True),
        ("launch app missing from the suites rejected",
         apps, shots, nonheadless, suites.replace(module, "x"), dogfood,
         docs, links, True),
        ("gated app missing from the docs rejected",
         apps, shots, nonheadless, suites, dogfood, docs.replace(victim, "x"),
         links, True),
        ("launch app missing from the docs rejected",
         apps, shots, nonheadless, suites, dogfood, docs.replace(module, "x"),
         links, True),
        ("gated app with no proof and no reason rejected",
         apps, shots - {victim}, nonheadless, suites, dogfood, docs, links,
         True),
        ("launch app with no proof and no reason rejected",
         apps, shots, {k: v for k, v in nonheadless.items() if k != module},
         suites, dogfood, docs, links, True),
        ("empty NON_HEADLESS reason rejected",
         apps, shots - {victim}, {**nonheadless, victim: "  "}, suites,
         dogfood, docs, links, True),
        ("empty launch NON_HEADLESS reason rejected",
         apps, shots, {**nonheadless, module: ""}, suites, dogfood, docs,
         links, True),
        ("hardcoded dogfood app list rejected",
         apps, shots, nonheadless, suites,
         dogfood.replace("launch /list", "launch " + victim), docs, links,
         True),
        ("unknown extra app rejected",
         {**apps, "ZZFAKE": ("apps/zz/ZZFAKE.BAT", "ZZFAKE")}, shots,
         nonheadless, suites, dogfood, docs, links, True),
        ("broken docs link rejected",
         apps, shots, nonheadless, suites, dogfood,
         docs + "\n![ZZFAKE](../assets/apps-proof/ZZFAKE.png)\n",
         links + ["../assets/apps-proof/ZZFAKE.png"], True),
    ]
    bad = 0
    for name, a, s, nh, su, df, dc, lk, want_bad in cases:
        got = problems(a, s, nh, su, df, dc, lk)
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
