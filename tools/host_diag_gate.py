#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_diag_gate.py - board-free contract gate for the v1.7.3 diagnostics.

Checks, without opening a serial port:

* the p4diag self-test canaries pass (diff/rotation/mask/parser/blend logic);
* every new diagnostics/suite/setup/coverage source compiles and carries an
  SPDX header;
* the new suites (s31..s34) import, advertise NAME/TAGS/run, and are discovered
  by the shipped ``p4test.runner.discover()``;
* an injected mock device is used by ``p4diag.run_probe(device=...)`` without
  constructing a real ``Device`` (no double-open), and a failing probe check
  never reads as ok.

A pass is a board-free pre-gate only, never hardware sign-off.
"""
from __future__ import annotations

import argparse
import inspect
import os
import py_compile
import sys
import tempfile
from typing import Dict, List, Optional, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
if HERE not in sys.path:
    sys.path.insert(0, HERE)

NEW_SOURCES = [
    "tools/p4diag/__init__.py",
    "tools/p4diag/common.py",
    "tools/p4diag/probe_panel.py",
    "tools/p4diag/probe_display.py",
    "tools/p4diag/probe_tui.py",
    "tools/p4diag/probe_gfx.py",
    "tools/p4diag/probe_layout.py",
    "tools/p4diag/probe_soak.py",
    "tools/p4diag/probe_apps.py",
    "tools/p4diag/selftest.py",
    "tools/p4diag.py",
    "tools/setup_board.py",
    "tools/coverage_gate.py",
    "tools/suites/s31_panel_truth.py",
    "tools/suites/s32_tui_render.py",
    "tools/suites/s33_gfx_conformance.py",
    "tools/suites/s34_shell_display.py",
    "tools/host_diag_gate.py",
]

NEW_SUITES = [
    "s31_panel_truth",
    "s32_tui_render",
    "s33_gfx_conformance",
    "s34_shell_display",
]

# Built by concatenation so the detector source itself is not a hit.
RAW_SERIAL_MARKERS = ("serial" + ".Serial(", "import " + "serial",
                      "from " + "serial")


def compile_file(path: str, cfile_dir: Optional[str] = None) -> Tuple[bool, str]:
    if not os.path.isfile(path):
        return False, "missing file: %s" % path
    if cfile_dir:
        cfile = os.path.join(cfile_dir, os.path.basename(path) + "c")
        try:
            py_compile.compile(path, cfile=cfile, doraise=True)
            return True, "compiled"
        except py_compile.PyCompileError as exc:
            return False, str(exc)
    try:
        with open(path, "r", encoding="utf-8") as fh:
            source = fh.read()
        compile(source, path, "exec")
        return True, "compiled"
    except (OSError, SyntaxError) as exc:
        return False, str(exc)


def check_spdx(path: str) -> Tuple[bool, str]:
    if not os.path.isfile(path):
        return False, "missing file: %s" % path
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        head = fh.read(600)
    ok = ("SPDX-FileCopyrightText:" in head and
          "SPDX-License-Identifier: MIT" in head)
    return ok, "ok" if ok else "missing SPDX header"


def check_no_raw_serial(paths: List[str]) -> Tuple[bool, List[str]]:
    hits = []
    for rel in paths:
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            continue
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
        for marker in RAW_SERIAL_MARKERS:
            if marker in text:
                hits.append("%s: %s" % (rel, marker))
    return not hits, hits


def check_suite_imports() -> Tuple[bool, str]:
    import p4test.runner as runner
    discovered = {mod.__name__.split(".")[-1]: mod
                  for mod in runner.discover("suites")}
    problems = []
    details = []
    for name in NEW_SUITES:
        mod = discovered.get(name)
        if mod is None:
            problems.append("%s not discovered" % name)
            continue
        if not hasattr(mod, "NAME") or not hasattr(mod, "TAGS"):
            problems.append("%s missing NAME/TAGS" % name)
        if not callable(getattr(mod, "run", None)):
            problems.append("%s has no run(dev, ctx)" % name)
        sig = inspect.signature(mod.run)
        if len(sig.parameters) < 2:
            problems.append("%s run signature %s" % (name, sig))
        source = inspect.getsource(mod)
        if "Checklist(" not in source or "p4diag" not in source:
            problems.append("%s does not convert p4diag checks" % name)
        details.append(name)
    return not problems, ("loaded: " + ", ".join(details)
                          if not problems else "; ".join(problems))


class _MockDevice:
    """Minimal injected device stand-in; must never be opened/closed."""

    def __init__(self) -> None:
        self.closed = False

    def close(self) -> None:
        self.closed = True

    def board_id(self) -> str:
        return "mock_board"


def check_mock_roundtrip() -> Tuple[bool, str]:
    import p4diag
    from p4diag.common import check, make_result

    fake = _MockDevice()
    seen = {}

    def mock_probe(dev, out_dir, opts):
        seen["device"] = dev is fake
        return make_result("mockprobe",
                           [check("mock: injected device received", dev is fake,
                                  "identity match")],
                           artifacts=[], data={"out_dir": out_dir})

    original = p4diag._PROBE_CACHE
    try:
        p4diag._PROBE_CACHE = {"mockprobe": mock_probe}
        with tempfile.TemporaryDirectory() as tmp:
            res = p4diag.run_probe(None, "mockprobe", out_dir=tmp, device=fake)
        original_device = p4test_device_guard()
    finally:
        p4diag._PROBE_CACHE = original
    ok = (res.get("ok") is True and seen.get("device") is True and
          fake.closed is False and original_device is True)
    detail = "ok=%r seen=%r closed=%r no_real_device=%r" % (
        res.get("ok"), seen, fake.closed, original_device)

    # A probe with a failing check must produce ok=False.
    def bad_probe(dev, out_dir, opts):
        return make_result("badprobe", [check("mock: impossible", False, "red")])

    try:
        p4diag._PROBE_CACHE = {"badprobe": bad_probe}
        with tempfile.TemporaryDirectory() as tmp:
            bad = p4diag.run_probe(None, "badprobe", out_dir=tmp, device=fake)
    finally:
        p4diag._PROBE_CACHE = original
    ok = ok and bad.get("ok") is False and \
        any(not c["ok"] for c in bad.get("checks", []))
    return ok, detail + "; failing_check_ok=%r" % bad.get("ok")


def p4test_device_guard() -> bool:
    """Confirm run_probe(device=...) never constructs p4test Device."""
    import p4test.device as pdev

    called = {"n": 0}
    original = pdev.Device

    def guard(*args, **kwargs):
        called["n"] += 1
        raise RuntimeError("Device must not be constructed with device= given")

    pdev.Device = guard
    try:
        import p4diag
        from p4diag.common import check, make_result
        fake = _MockDevice()

        def probe(dev, out_dir, opts):
            return make_result("guardprobe", [check("guard ok", dev is fake, "")])

        cache = p4diag._PROBE_CACHE
        try:
            p4diag._PROBE_CACHE = {"guardprobe": probe}
            with tempfile.TemporaryDirectory() as tmp:
                res = p4diag.run_probe(None, "guardprobe", out_dir=tmp,
                                       device=fake)
        finally:
            p4diag._PROBE_CACHE = cache
        return called["n"] == 0 and res.get("ok") is True
    finally:
        pdev.Device = original


def run_checks() -> List[Tuple[str, bool, str]]:
    checks: List[Tuple[str, bool, str]] = []

    def add(name: str, ok: bool, detail: str = "") -> None:
        checks.append((name, bool(ok), str(detail)))

    from p4diag.selftest import run_selftest
    rc = run_selftest(verbose=False)
    add("p4diag self-test canaries pass", rc == 0,
        "run_selftest rc=%d" % rc)

    with tempfile.TemporaryDirectory() as tmp:
        compile_errors = []
        for rel in NEW_SOURCES:
            ok, detail = compile_file(os.path.join(ROOT, rel), tmp)
            if not ok:
                compile_errors.append("%s: %s" % (rel, detail))
        add("all new diagnostics files compile", not compile_errors,
            "; ".join(compile_errors))

    spdx_errors = []
    for rel in NEW_SOURCES:
        ok, detail = check_spdx(os.path.join(ROOT, rel))
        if not ok:
            spdx_errors.append("%s: %s" % (rel, detail))
    add("all new files carry an SPDX header", not spdx_errors,
        "; ".join(spdx_errors))

    raw_ok, raw_hits = check_no_raw_serial(NEW_SOURCES)
    add("new diagnostics use only the sanctioned device harness", raw_ok,
        "raw serial references: %r" % raw_hits)

    suites_ok, suites_detail = check_suite_imports()
    add("new suites import and are discovered", suites_ok, suites_detail)

    mock_ok, mock_detail = check_mock_roundtrip()
    add("run_probe injects an existing device without a second open",
        mock_ok, mock_detail)

    env = os.environ.get("P4_HOST_DIAG_GATE_BREAK")
    if env:
        add("injected failure canary", False, "P4_HOST_DIAG_GATE_BREAK=%s" % env)
    return checks


def report(checks: List[Tuple[str, bool, str]]) -> int:
    for name, ok, detail in checks:
        suffix = "" if ok else "  (%s)" % detail
        print("  [%s] %s%s" % ("PASS" if ok else "FAIL", name, suffix))
    bad = sum(1 for _n, ok, _d in checks if not ok)
    print("host_diag_gate: %s (%d checks)" %
          ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


def self_test() -> int:
    """Red canaries: each gate check must be able to fail."""
    cases: List[Tuple[str, bool]] = []

    def expect(name: str, got_bad: bool) -> None:
        print("  [%s] %s" % ("PASS" if got_bad else "FAIL", name))
        cases.append((name, got_bad))

    with tempfile.TemporaryDirectory() as tmp:
        broken = os.path.join(tmp, "broken.py")
        with open(broken, "w", encoding="utf-8") as fh:
            fh.write("def broken(:\n    pass\n")
        ok, _ = compile_file(broken, tmp)
        expect("syntax error source is rejected", not ok)
        ok, _ = compile_file(os.path.join(tmp, "missing.py"), tmp)
        expect("missing source is rejected", not ok)
        no_spdx = os.path.join(tmp, "nospdx.py")
        with open(no_spdx, "w", encoding="utf-8") as fh:
            fh.write("print('x')\n")
        ok, _ = check_spdx(no_spdx)
        expect("missing SPDX header is rejected", not ok)
        good_spdx = os.path.join(tmp, "good.py")
        with open(good_spdx, "w", encoding="utf-8") as fh:
            fh.write("# SPDX-FileCopyrightText: 2026 Stoian Alexandru\n"
                     "# SPDX-License-Identifier: MIT\nprint('x')\n")
        ok, _ = check_spdx(good_spdx)
        expect("SPDX header control accepted", ok)
        ok, hits = check_no_raw_serial(["does/not/exist.py"])
        expect("raw serial scanner accepts clean/missing input", ok and not hits)
        # Feed a synthetic raw-serial file through the same scanner logic.
        raw_file = os.path.join(ROOT, "tools", "p4diag", "_selftest_raw.tmp")
        try:
            with open(raw_file, "w", encoding="utf-8") as fh:
                fh.write("serial" + ".Serial('COM3', 115200)\n")
            ok, hits = check_no_raw_serial(["tools/p4diag/_selftest_raw.tmp"])
            expect("raw serial scanner rejects serial.Serial", not ok and bool(hits))
        finally:
            if os.path.exists(raw_file):
                os.remove(raw_file)
        expect("suite discovery check rejects an unknown suite",
               check_suite_fake(["s99_missing"])[0] is False)
        expect("suite discovery control accepts the real new suites",
               check_suite_fake(NEW_SUITES)[0] is True)

    bad = sum(1 for _n, ok in cases if not ok)
    print("host_diag_gate self-test: %s (%d canaries)" %
          ("PASS" if bad == 0 else "FAIL", len(cases)))
    return 1 if bad else 0


def check_suite_fake(names: List[str]) -> Tuple[bool, str]:
    import p4test.runner as runner
    discovered = {mod.__name__.split(".")[-1]
                  for mod in runner.discover("suites")}
    missing = [n for n in names if n not in discovered]
    return not missing, "missing=%r" % missing


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="p4diag host contract gate")
    ap.add_argument("--check", action="store_true", default=True)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    return report(run_checks())


if __name__ == "__main__":
    sys.exit(main())
