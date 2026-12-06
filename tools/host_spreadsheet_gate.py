#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_spreadsheet_gate.py - hardware-free pre-gate for the spreadsheet app.

The gate compiles the REAL shipped sources - the pure half of
``components/command/csv_commands.c``, the pure ``storage_csv.c`` parser and
the ONE ``calc.c`` evaluator - with a small C harness into a native executable.
It drives that harness over temporary copies of the fixtures in
``tools/host/fixtures/apps/spreadsheet/`` and checks the ``[M-SHEET-*]`` report:
load, clamped navigation, ``=A1+B1`` recalculation, explicit cycle/value error
cells, and a save round-trip through the ONE RFC-4180 formatter.

It also checks that the two real ``apps/spreadsheet/*.BAT`` sources publish the
same stable marker contract and use the existing csv/calc/modal/TUI verbs.
No serial port is opened and no board behaviour is simulated. A pass says the
host code path is stable; it is NOT hardware sign-off (harness.md 0/2.2).

Usage:
    python tools/host_spreadsheet_gate.py              # --check (default)
    python tools/host_spreadsheet_gate.py --check
    python tools/host_spreadsheet_gate.py --self-test  # red canaries, no build
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
FIXTURES = ROOT / "tools" / "host" / "fixtures" / "apps" / "spreadsheet"
HARNESS = FIXTURES / "host_spreadsheet_core.c"
STUBS = FIXTURES / "stubs"
COMPONENTS = ROOT / "components"

SOURCES: Tuple[Path, ...] = (
    HARNESS,
    COMPONENTS / "command" / "csv_commands.c",
    COMPONENTS / "storage" / "storage_csv.c",
    COMPONENTS / "batch" / "calc.c",
    COMPONENTS / "strutil" / "strutil.c",
)
INCLUDES: Tuple[Path, ...] = (
    STUBS,
    COMPONENTS / "command",
    COMPONENTS / "storage",
    COMPONENTS / "batch",
    COMPONENTS / "shell",
    COMPONENTS / "header",
    COMPONENTS / "ansi",
    COMPONENTS / "strutil" / "include",
    ROOT,
)

MARKER_RE = re.compile(r"^\[M-SHEET-([A-Z]+)\]\s*(.*)$")
KV_RE = re.compile(r"([A-Za-z][A-Za-z0-9]*)=(\S+)")
REM_RE = re.compile(r"(?i)^@?rem(\s|$)|^::")

CORE = "CORE"
REQUIRED_COUNTS = {"LOAD": 1, "NAV": 4, "RECALC": 1, "SAVE": 1, "ROUNDTRIP": 1}
NAV_KEYS = ("RIGHT", "DOWN", "LEFT", "UP")

# (fixture, expected load grid, expected recalc fields, saved grid text)
SCENARIOS: Tuple[Tuple[str, Dict[str, str], Dict[str, str], str], ...] = (
    ("basic",
     {"rows": "2", "cols": "3", "r1c1": "10", "r1c2": "20", "r1c3": "=A1+B1"},
     {"errors": "0", "r1c1": "10", "r1c2": "20", "r1c3": "30",
      "r2c1": "30", "r2c3": "20"},
     "10,20,30\n30,hello,20\n"),
    ("cycle",
     {"rows": "1", "cols": "2", "r1c1": "=B1", "r1c2": "=A1"},
     {"errors": "2", "r1c1": "#CYCLE!", "r1c2": "#CYCLE!"},
     "#CYCLE!,#CYCLE!\n"),
    ("value",
     {"rows": "1", "cols": "2", "r1c1": "=NOSUCHFUNC(1)"},
     {"errors": "1", "r1c1": "#VALUE!", "r1c2": "5"},
     "#VALUE!,5\n"),
    ("save",
     {"rows": "1", "cols": "3", "r1c1": "7", "r1c2": "8", "r1c3": "=A1+B1"},
     {"errors": "0", "r1c3": "15"},
     "7,8,15\n"),
)

# Real app source, stable markers, and the existing surfaces each must use.
APP_CONTRACT: Tuple[Tuple[str, str, Tuple[str, ...], Tuple[str, ...]], ...] = (
    ("SHEET", "apps/spreadsheet/SHEET.BAT",
     ("[M-SHEET-LOAD]", "[M-SHEET-NAV]", "[M-SHEET-RECALC]",
      "[M-SHEET-SAVE]", "[M-DOS-SHEET]"),
     ("csv ", "draw ", "choice ", "ask ")),
    ("CALC", "apps/spreadsheet/CALC.BAT",
     ("[M-SHEET-CALC-RESULT]", "[M-SHEET-CALC-HISTORY]", "[M-DOS-CALC]"),
     ("mpick ", "calc ", "on ")),
)


class GateError(RuntimeError):
    """Any condition that must make the gate red."""


def wsl_path(path: Path) -> str:
    text = str(path.resolve()).replace("\\", "/")
    if len(text) >= 2 and text[1] == ":":
        return "/mnt/" + text[0].lower() + text[2:]
    return text


class Compiler:
    """A gcc invocation, native or through WSL, with translated paths."""

    def __init__(self, native: bool, program: str) -> None:
        self.native = native
        self.program = program

    def arg(self, path: Path) -> str:
        return str(path) if self.native else wsl_path(path)

    @staticmethod
    def discover() -> "Compiler":
        found = shutil.which("gcc") or shutil.which("cc")
        if found:
            return Compiler(True, found)
        if sys.platform == "win32":
            try:
                probe = subprocess.run(
                    ["wsl", "-e", "sh", "-lc", "command -v gcc"],
                    capture_output=True, text=True, timeout=30)
            except (OSError, subprocess.TimeoutExpired):
                probe = None
            if probe is not None and probe.returncode == 0 and probe.stdout.strip():
                return Compiler(False, "gcc")
        raise GateError(
            "no C compiler: install gcc (or WSL2 Ubuntu with gcc); a host gate "
            "without a compiler cannot prove the real recalculation path")

    def _shell(self, parts: List[str], timeout: int) -> subprocess.CompletedProcess:
        if self.native:
            return subprocess.run(parts, capture_output=True, text=True,
                                  timeout=timeout)
        script = " ".join("'" + a.replace("'", "'\\''") + "'" for a in parts)
        return subprocess.run(["wsl", "-e", "sh", "-lc", script],
                              capture_output=True, text=True, timeout=timeout)

    def run(self, args: List[str]) -> subprocess.CompletedProcess:
        return self._shell([self.program] + args, 180)

    def execute(self, exe: Path, extra: Sequence[str] = ()) -> subprocess.CompletedProcess:
        return self._shell([self.arg(exe)] + list(extra), 60)


def build(compiler: Compiler, exe: Path) -> None:
    for source in SOURCES:
        if not source.is_file():
            raise GateError("production/harness source is missing: %s" % source)
    if not STUBS.is_dir():
        raise GateError("host stub directory is missing: %s" % STUBS)
    args = ["-std=c11", "-Wall", "-Wextra", "-DP4_CSV_PURE_CORE=1",
            "-D_GNU_SOURCE"]
    args += ["-I" + compiler.arg(p) for p in INCLUDES]
    args += ["-o", compiler.arg(exe)]
    args += [compiler.arg(p) for p in SOURCES]
    args += ["-lm"]
    result = compiler.run(args)
    if result.returncode != 0:
        raise GateError("harness build failed:\n%s%s" %
                        (result.stdout[-2000:], result.stderr[-2000:]))
    # Zero warnings is a hard rule, on the host lane too.
    warnings = [line for line in result.stderr.splitlines() if "warning:" in line]
    if warnings:
        raise GateError("harness build emitted %d warning(s):\n%s" %
                        (len(warnings), "\n".join(warnings[:8])))


def parse_report(raw: str) -> Dict[str, List[Dict[str, str]]]:
    """Validate a harness report and return marker -> list of key/value maps."""
    markers: Dict[str, List[Dict[str, str]]] = {}
    begin = end = 0
    for line in raw.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        line = line.strip()
        if not line:
            continue
        match = MARKER_RE.match(line)
        if match is None:
            if line.startswith("[M-SHEET-"):
                raise GateError("malformed sheet marker: %s" % line)
            continue
        name, tail = match.group(1), match.group(2).strip()
        if name == CORE:
            if tail == "begin":
                begin += 1
            elif tail == "end":
                end += 1
            else:
                raise GateError("malformed core marker: %s" % line)
            continue
        fields: Dict[str, str] = {}
        for token in tail.split():
            pair = KV_RE.fullmatch(token)
            if pair is None:
                raise GateError("malformed marker field %r in %s" % (token, line))
            fields[pair.group(1)] = pair.group(2)
        markers.setdefault(name, []).append(fields)
    if begin != 1 or end != 1:
        raise GateError("report needs exactly one begin/end pair (%d/%d)" %
                        (begin, end))
    for name, expected in REQUIRED_COUNTS.items():
        got = len(markers.get(name, []))
        if got != expected:
            raise GateError("marker %s appeared %d time(s), expected %d" %
                            (name, got, expected))
    nav = markers.get("NAV", [])
    keys = tuple(item.get("key") for item in nav)
    if keys != NAV_KEYS:
        raise GateError("navigation keys %s, expected %s" % (keys, NAV_KEYS))
    for item in nav:
        row, col = int(item["row"]), int(item["col"])
        if row < 1 or col < 1 or row > 256 or col > 32:
            raise GateError("navigation left the grid: %s" % item)
    return markers


def check_fields(label: str, fields: Dict[str, str],
                 expected: Dict[str, str]) -> int:
    """Assert every expected field; return the assertion count."""
    for key, value in expected.items():
        if fields.get(key) != value:
            raise GateError("%s: %s=%r, expected %r" %
                            (label, key, fields.get(key), value))
    return len(expected)


def check_cycle(recalc: Dict[str, str]) -> int:
    """A cycle must be an explicit error cell, never a silent zero."""
    if int(recalc.get("errors", "0")) < 2:
        raise GateError("cycle did not produce two error cells: %s" % recalc)
    return check_fields("cycle", recalc,
                        {"r1c1": "#CYCLE!", "r1c2": "#CYCLE!"})


def check_roundtrip(content: str, expected: str) -> int:
    """The saved CSV must survive a real reload byte for byte."""
    normalized = content.replace("\r\n", "\n").replace("\r", "\n")
    if not normalized or normalized != expected:
        raise GateError("save round-trip lost data: got %r, expected %r" %
                        (normalized[:120], expected))
    return 2


def executable_lines(source: str) -> str:
    """Never satisfy a marker contract from a `rem` comment."""
    return "\n".join(line for line in source.splitlines()
                     if REM_RE.match(line.strip()) is None)


def check_app_source(name: str, source: str, markers: Sequence[str],
                     verbs: Sequence[str]) -> int:
    body = executable_lines(source)
    for marker in markers:
        if marker not in body:
            raise GateError("%s executable lines miss %s" % (name, marker))
    for verb in verbs:
        if verb not in body:
            raise GateError("%s executable lines miss %r" % (name, verb))
    return len(markers) + len(verbs)


def check_appinfo(name: str, text: str) -> int:
    for key in ("title=", "description=", "version="):
        if key not in text:
            raise GateError("%s APPINFO misses %s" % (name, key))
    return 3


def run_scenario(compiler: Compiler, exe: Path, temp: Path,
                 spec: Tuple[str, Dict[str, str], Dict[str, str], str]) -> int:
    name, load_expected, recalc_expected, saved = spec
    source = FIXTURES / (name + ".csv")
    if not source.is_file():
        raise GateError("fixture is missing: %s" % source)
    work = temp / name
    work.mkdir(parents=True, exist_ok=True)
    input_path = work / (name + ".csv")
    output_path = work / (name + ".saved.csv")
    input_path.write_text(source.read_text(encoding="utf-8"), encoding="utf-8",
                          newline="\n")
    return run_with_paths(compiler, exe, input_path, output_path,
                          name, load_expected, recalc_expected, saved)


def run_with_paths(compiler: Compiler, exe: Path, input_path: Path,
                   output_path: Path, name: str, load_expected: Dict[str, str],
                   recalc_expected: Dict[str, str], saved: str) -> int:
    raw = compiler.execute(exe, (compiler.arg(input_path),
                                 compiler.arg(output_path)))
    if raw.returncode != 0:
        raise GateError("harness exited %d on %s:\n%s%s" %
                        (raw.returncode, name, raw.stdout[-600:], raw.stderr[-600:]))
    markers = parse_report(raw.stdout)
    checks = check_fields("load", markers["LOAD"][0], load_expected)
    checks += check_fields("recalc", markers["RECALC"][0], recalc_expected)
    if name == "cycle":
        checks += check_cycle(markers["RECALC"][0])
    checks += check_fields("roundtrip", markers["ROUNDTRIP"][0],
                           {"rows": load_expected["rows"],
                            "cols": load_expected["cols"]})
    if not output_path.is_file():
        raise GateError("save produced no file: %s" % output_path)
    checks += check_roundtrip(
        output_path.read_text(encoding="utf-8", errors="replace"), saved)
    return checks


def check_source_contract() -> int:
    checks = 0
    for name, relative, markers, verbs in APP_CONTRACT:
        path = ROOT / relative
        if not path.is_file():
            raise GateError("app source is missing: %s" % path)
        source = path.read_text(encoding="utf-8", errors="replace")
        checks += check_app_source(name, source, markers, verbs)
        info = path.with_suffix(".APPINFO")
        if not info.is_file():
            raise GateError("%s APPINFO is missing: %s" % (name, info))
        checks += check_appinfo(name, info.read_text(encoding="utf-8",
                                                     errors="replace"))
    return checks


def run_check() -> int:
    compiler = Compiler.discover()
    with tempfile.TemporaryDirectory(prefix="host_spreadsheet_gate_") as tmp:
        temp = Path(tmp)
        exe = temp / "host_spreadsheet_core"
        build(compiler, exe)
        checks = 0
        for spec in SCENARIOS:
            count = run_scenario(compiler, exe, temp, spec)
            checks += count
            print("  PASS %-7s %d host assertion(s): load/nav/recalc/save"
                  % (spec[0], count))
        checks += check_source_contract()
        print("  PASS app marker contract: SHEET.BAT + CALC.BAT + APPINFO")
    print("host spreadsheet gate: %d scenario(s), %d host assertion(s) PASS "
          "(pre-gate, not hardware sign-off)" % (len(SCENARIOS), checks))
    return 0


def self_test() -> int:
    """Red canaries: wrong value, missing cycle error, lost save, loose marker."""
    checks: List[Tuple[str, bool]] = []
    good_report = "\n".join([
        "[M-SHEET-CORE] begin",
        "[M-SHEET-LOAD] rows=2 cols=3 r1c3==A1+B1",
        "[M-SHEET-NAV] key=RIGHT row=1 col=2",
        "[M-SHEET-NAV] key=DOWN row=2 col=2",
        "[M-SHEET-NAV] key=LEFT row=2 col=1",
        "[M-SHEET-NAV] key=UP row=1 col=1",
        "[M-SHEET-RECALC] errors=0 r1c3=30",
        "[M-SHEET-SAVE] bytes=8",
        "[M-SHEET-ROUNDTRIP] rows=2 cols=3",
        "[M-SHEET-CORE] end",
    ]) + "\n"

    def must_fail(label: str, fn) -> None:
        try:
            fn()
        except GateError:
            checks.append((label, True))
        else:
            checks.append((label, False))

    try:
        report = parse_report(good_report)
        checks.append(("clean report accepted", len(report) == len(REQUIRED_COUNTS)))
    except GateError as exc:
        print("  clean report unexpectedly failed: %s" % exc)
        checks.append(("clean report accepted", False))

    must_fail("missing navigation rejected",
              lambda: parse_report("\n".join(
                  l for l in good_report.splitlines()
                  if "[M-SHEET-NAV]" not in l) + "\n"))
    must_fail("unclosed report rejected",
              lambda: parse_report(good_report.replace(
                  "[M-SHEET-CORE] end\n", "")))

    # Wrong value: the most dangerous green is a sheet that recalculates to 31.
    must_fail("wrong recalc value rejected",
              lambda: check_fields("recalc", {"r1c3": "31"}, {"r1c3": "30"}))
    checks.append(("correct recalc value accepted",
                   check_fields("recalc", {"r1c3": "30"}, {"r1c3": "30"}) == 1))

    # Missing cycle error: a cycle silently reading as zero must go red.
    must_fail("missing cycle error rejected",
              lambda: check_cycle({"errors": "0", "r1c1": "0", "r1c2": "0"}))
    must_fail("half cycle error rejected",
              lambda: check_cycle({"errors": "2", "r1c1": "#CYCLE!", "r1c2": "0"}))
    checks.append(("explicit cycle accepted",
                   check_cycle({"errors": "2", "r1c1": "#CYCLE!",
                                "r1c2": "#CYCLE!"}) == 2))

    # Lost save: an empty/short file may never satisfy the round-trip.
    must_fail("lost save rejected",
              lambda: check_roundtrip("", "10,20,30\n"))
    must_fail("truncated save rejected",
              lambda: check_roundtrip("10,20\n", "10,20,30\n"))
    checks.append(("complete save accepted",
                   check_roundtrip("10,20,30\n", "10,20,30\n") == 2))

    # A marker only present in a `rem` comment is not an app contract.
    must_fail("comment-only marker rejected",
              lambda: check_app_source("X", "rem [M-SHEET-SAVE]\n",
                                       ("[M-SHEET-SAVE]",), ()))
    must_fail("missing app verb rejected",
              lambda: check_app_source("X", "echo [M-SHEET-LOAD]\n",
                                       ("[M-SHEET-LOAD]",), ("csv ",)))
    must_fail("incomplete APPINFO rejected",
              lambda: check_appinfo("X", "title=T\nversion=1\n"))
    checks.append(("APPINFO accepted",
                   check_appinfo("X", "title=T\ndescription=D\nversion=1\n") == 3))

    for label, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", label))
    ok = bool(checks) and all(item[1] for item in checks)
    print("host spreadsheet gate self-test: %s (%d canaries)" %
          ("PASS" if ok else "FAIL", len(checks)))
    return 0 if ok else 1


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true",
                      help="build the real core and check all scenarios (default)")
    mode.add_argument("--self-test", action="store_true",
                      help="red canaries only (no compiler needed)")
    args = parser.parse_args(argv)
    try:
        if args.self_test:
            return self_test()
        return run_check()
    except GateError as exc:
        print("host spreadsheet gate: FAIL - %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
