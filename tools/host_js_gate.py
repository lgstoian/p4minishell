#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_js_gate.py - host-only JS engine gate (pre-gate, never sign-off).

The gate drives ``host_js.elf`` once per fixture. That standalone harness links
the firmware's ONE QuickJS runtime, timer queue, DOM bindings and Canvas
rasterizer (``jsengine.c``, ``js_bindings_core.c``, ``js_dom.c``,
``js_canvas.c``, ``js_canvas_js.c``) with only honest host-only glue: a
fixture-backed fetch, a real monotonic clock and console capture. There is no
second interpreter and no fake success. The hardware binding tier is left out
on purpose; ``jsengine_init_core()`` installs the pure bindings.

Fixtures live under ``tools/host/fixtures/js/``. A pass says the real-code
host output is stable. It says nothing about a board: harness.md still governs
hardware sign-off.

Usage:
    python tools/host_js_gate.py                 # --check, all committed fixtures
    python tools/host_js_gate.py --fixture BASIC --check
    python tools/host_js_gate.py --self-test     # red canaries, no ELF needed
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"

# Static source-contract checks for the v1.7.0 bindings (PCM audio, microsecond
# timing + frame driver, gamepad). ONE shared helper across the three web gates.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_web_contract as HWC  # noqa: E402  (path set above)

FIXTURES = TOOLS / "host" / "fixtures" / "js"
BASELINE = FIXTURES / "baseline"
ELF_NAME = "host_js.elf"

BASELINE_TAG = "js-baseline-v1"
ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[ -/]*[@-~]")

# The ONLY five emission families the harness is allowed to print.
SCRIPT_RE = re.compile(r"^webapp\.js\.script (\S+) result=(\S+)$")
EVENT_RE = re.compile(
    r"^webapp\.js\.event type=(\S+) fired=([01]) hit=([01])$")
TIMER_RE = re.compile(
    r"^webapp\.js\.timer name=(\S+) fired=(\d+) pending=([01])$")
DOM_RE = re.compile(r"^webapp\.js\.dom text=(\S+) title=(\S+)$")
CANVAS_RE = re.compile(r"^webapp\.js\.canvas digest=([0-9a-f]{8})$")
EMISSION_RES = (SCRIPT_RE, EVENT_RE, TIMER_RE, DOM_RE, CANVAS_RE)
KINDS = ("script", "event", "timer", "dom", "canvas")

# An honest host run never emits an engine error, a missing canvas or a
# deliberately poisoned token. These are forged-output canaries too.
FORBIDDEN = (
    "error:", "no_canvas", "token_bad", "host_js:", "unavailable",
    "unsupported", "traceback", "segmentation fault",
)

DEFAULT_FIXTURES = ("basic", "canvas2d")
RUN_TIMEOUT = 60
MAX_DIFF_LINES = 8


class GateError(RuntimeError):
    """Any condition that must make the gate red."""


@dataclass
class RunResult:
    fixture: str
    lines: List[str] = field(default_factory=list)
    timers: int = 0
    assertions: int = 0

    @property
    def canonical(self) -> List[str]:
        return list(self.lines)


def discover_elf(explicit: Optional[Path]) -> Path:
    """Find the harness in the repo's host build dirs, preferring build-wsl."""
    if explicit is not None:
        path = explicit
    else:
        patterns = (
            "test/host/build-*/" + ELF_NAME,
            "tools/host/build-*/" + ELF_NAME,
            "build-*/" + ELF_NAME,
        )
        found = sorted({p for pattern in patterns for p in ROOT.glob(pattern)})
        if not found:
            raise GateError(
                "%s not found in a host build directory under %s (build test/host first)"
                % (ELF_NAME, ROOT)
            )

        def preference(path: Path) -> Tuple[int, str]:
            parts = {part.lower() for part in path.parts}
            if "build-wsl" in parts:
                return (0, str(path))
            if "build-win" in parts:
                return (1, str(path))
            return (2, str(path))

        path = min(found, key=preference)
    if not path.is_file():
        raise GateError("runner is missing: %s" % path)
    return path.resolve()


def is_posix_elf(path: Path) -> bool:
    try:
        with path.open("rb") as handle:
            return handle.read(4) == b"\x7fELF"
    except OSError as exc:
        raise GateError("cannot read %s: %s" % (path, exc)) from exc


def to_wsl_path(path: Path) -> str:
    text = str(path.resolve()).replace("\\", "/")
    match = re.match(r"^([A-Za-z]):/(.*)$", text)
    if match:
        return "/mnt/%s/%s" % (match.group(1).lower(), match.group(2))
    return text


def run_elf(elf: Path, fixture: str, root: Path) -> str:
    """Run the harness, routing a POSIX ELF through WSL when on Windows."""
    uses_wsl = os.name == "nt" and is_posix_elf(elf)
    if uses_wsl:
        wsl = shutil.which("wsl.exe") or shutil.which("wsl")
        if wsl is None:
            raise GateError("ELF is POSIX but wsl.exe is not available")
        command = [wsl, "--exec", to_wsl_path(elf),
                   to_wsl_path(root), fixture]
        cwd = None
    else:
        command = [str(elf), str(root.resolve()), fixture]
        cwd = str(ROOT)

    env = dict(os.environ)
    env["P4_HOST_JS_FIXTURES"] = str(root.resolve())
    try:
        proc = subprocess.run(command, cwd=cwd, env=env, capture_output=True,
                              text=True, timeout=RUN_TIMEOUT)
    except OSError as exc:
        raise GateError("cannot run %s here (%s); use a POSIX host" % (elf, exc)) from exc
    except subprocess.TimeoutExpired:
        raise GateError("runner timed out after %ds on %s" % (RUN_TIMEOUT, fixture))
    if proc.returncode != 0:
        raise GateError("runner exited %d on %s: %s" % (
            proc.returncode, fixture,
            (proc.stderr or proc.stdout)[-400:].replace("\r\n", "\n")))
    return proc.stdout


def parse_emission(raw: str, fixture: str) -> RunResult:
    """Normalise harness output and reject stale, empty or dishonest reports."""
    text = ANSI_RE.sub("", raw.replace("\r\n", "\n").replace("\r", "\n"))
    lines: List[str] = []
    counts: Dict[str, int] = {kind: 0 for kind in KINDS}

    for line in text.split("\n"):
        line = line.rstrip()
        if not line.startswith("webapp.js."):
            continue
        match = None
        kind = None
        for index, pattern in enumerate(EMISSION_RES):
            candidate = pattern.match(line)
            if candidate is not None:
                match = candidate
                kind = KINDS[index]
                break
        if match is None or kind is None:
            raise GateError("malformed emission line for %s: %r" % (fixture, line))
        if kind == "script" and match.group(1) != fixture:
            raise GateError("script fixture mismatch for %s: %r" % (fixture, line))
        counts[kind] += 1
        lines.append(line)

    if not lines:
        raise GateError("zero assertions: no emission lines for %s" % fixture)
    for kind in KINDS:
        if counts[kind] < 1:
            raise GateError("missing webapp.js.%s line for %s" % (kind, fixture))
    if counts["script"] != 1 or counts["event"] != 1 or counts["dom"] != 1 or \
            counts["canvas"] != 1:
        raise GateError("expected one script/event/dom/canvas line for %s" % fixture)

    flat = "\n".join(lines)
    lowered = flat.lower()
    for needle in FORBIDDEN:
        if needle in lowered:
            raise GateError("dishonest/incomplete run for %s: found %r" % (
                fixture, needle))

    return RunResult(fixture=fixture, lines=lines,
                     timers=counts["timer"], assertions=len(lines))


def write_baseline(path: Path, fixture: str, result: RunResult) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    body = ["# %s fixture=%s" % (BASELINE_TAG, fixture)] + result.canonical
    path.write_text("\n".join(body) + "\n", encoding="utf-8")


def read_baseline(path: Path, fixture: str) -> List[str]:
    if not path.is_file():
        raise GateError("missing baseline %s (run with --update once the ELF is built)" % path)
    body = path.read_text(encoding="utf-8").splitlines()
    if not body or not body[0].startswith("# " + BASELINE_TAG):
        raise GateError("stale baseline marker in %s (expected %s)" % (
            path, BASELINE_TAG))
    fields = dict(re.findall(r"(\w+)=(\S+)", body[0]))
    if fields.get("fixture") != fixture:
        raise GateError("stale baseline marker in %s (fixture mismatch)" % path)
    return [line.rstrip() for line in body[1:] if line.strip()]


def compare_lines(actual: Sequence[str], expected: Sequence[str],
                  fixture: str) -> None:
    if list(actual) == list(expected):
        return
    diffs = []
    for index in range(max(len(actual), len(expected))):
        got = actual[index] if index < len(actual) else "<missing>"
        want = expected[index] if index < len(expected) else "<missing>"
        if got != want:
            diffs.append("  line %d: baseline=%r emitted=%r" % (index + 1, want, got))
        if len(diffs) >= MAX_DIFF_LINES:
            break
    raise GateError("text diff for %s (%d emitted, %d baselined):\n%s" % (
        fixture, len(actual), len(expected), "\n".join(diffs)))


def evaluate(raw: str, fixture: str, baseline_dir: Path, update: bool) -> Tuple[str, RunResult]:
    result = parse_emission(raw, fixture)
    if result.assertions < len(KINDS):
        raise GateError("zero assertions for %s" % fixture)
    base = baseline_dir / (fixture + ".txt")
    if update:
        write_baseline(base, fixture, result)
        return "updated %s" % base, result
    compare_lines(result.canonical, read_baseline(base, fixture), fixture)
    return "matched %s" % base, result


def run_gate(fixture: str, root: Path, baseline_dir: Path,
             elf: Optional[Path], update: bool) -> int:
    if not (root / (fixture + ".js")).is_file() or not (root / (fixture + ".html")).is_file():
        raise GateError("fixture is missing: %s.js / %s.html" % (fixture, fixture))
    if not root.is_dir():
        raise GateError("fixture root is not a directory: %s" % root)
    runner = discover_elf(elf)
    note, result = evaluate(run_elf(runner, fixture, root),
                            fixture, baseline_dir, update)
    print("  " + note)
    print("  %s: %d emission line(s), %d timer(s), %d assertion(s)" % (
        fixture, len(result.lines), result.timers, result.assertions))
    print("js gate %s: 1 fixture, %d assertion(s) -> OK" % (
        "UPDATE" if update else "CHECK", result.assertions))
    return 0


def run_suite(fixtures: Sequence[str], root: Path, baseline_dir: Path,
              elf: Optional[Path], update: bool) -> int:
    runner = discover_elf(elf)
    total = 0
    for fixture in fixtures:
        note, result = evaluate(run_elf(runner, fixture, root),
                                fixture, baseline_dir, update)
        total += result.assertions
        print("  %s: %s" % (fixture, note))
        print("  %s: %d emission line(s), %d timer(s), %d assertion(s)" % (
            fixture, len(result.lines), result.timers, result.assertions))
    print("js gate %s: %d fixture(s), %d assertion(s) -> OK" % (
        "UPDATE" if update else "CHECK", len(fixtures), total))
    return 0


def self_test() -> int:
    """Red canaries: a forged report must never go green."""
    good_lines = [
        "webapp.js.script basic result=TOKEN_BASIC",
        "webapp.js.timer name=once fired=1 pending=0",
        "webapp.js.timer name=repeat fired=2 pending=1",
        "webapp.js.timer name=cancelled fired=0 pending=0",
        "webapp.js.event type=click fired=1 hit=1",
        "webapp.js.dom text=FETCH_OK title=TITLE_OK",
        "webapp.js.canvas digest=90be86a5",
    ]
    good = "\n".join(good_lines) + "\n"
    checks: List[Tuple[str, bool]] = []

    with tempfile.TemporaryDirectory(prefix="js_gate_selftest_") as tmp:
        base = Path(tmp) / "baseline"
        write_baseline(base / "basic.txt", "basic", parse_emission(good, "basic"))
        try:
            evaluate(good, "basic", base, update=False)
            checks.append(("clean report accepted", True))
        except GateError as exc:
            print("  clean report unexpectedly failed: %s" % exc)
            checks.append(("clean report accepted", False))

        for label, forged in (
            ("missing script line rejected",
             "\n".join(good_lines[1:]) + "\n"),
            ("wrong token rejected",
             good.replace("result=TOKEN_BASIC", "result=TOKEN_BAD")),
            ("handler removed rejected",
             good.replace("fired=1 hit=1", "fired=1 hit=0")),
            ("clock not advanced rejected",
             good.replace("name=once fired=1", "name=once fired=0")),
            ("cancelled timer fires rejected",
             good.replace("name=cancelled fired=0", "name=cancelled fired=1")),
            ("wrong DOM text rejected",
             good.replace("text=FETCH_OK", "text=WRONG")),
            ("wrong pixel digest rejected",
             good.replace("digest=90be86a5", "digest=deadbeef")),
            ("dishonest error line rejected",
             good.replace("result=TOKEN_BASIC", "result=Error:fetch failed")),
            ("zero assertions rejected", "nothing to report\n"),
        ):
            try:
                evaluate(forged, "basic", base, update=False)
                checks.append((label, False))
            except GateError:
                checks.append((label, True))

        stale = base / "basic.txt"
        stale.write_text(stale.read_text(encoding="utf-8").replace(
            "# " + BASELINE_TAG, "# js-baseline-v0"), encoding="utf-8")
        try:
            evaluate(good, "basic", base, update=False)
            checks.append(("stale baseline marker rejected", False))
        except GateError:
            checks.append(("stale baseline marker rejected", True))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    ok = bool(checks) and all(item[1] for item in checks)
    print("js gate self-test: %s (%d canaries)" % ("PASS" if ok else "FAIL",
                                                    len(checks)))
    return 0 if ok else 1


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true",
                      help="compare fixtures against baselines (default)")
    mode.add_argument("--update", action="store_true",
                      help="rewrite baselines from the current ELF output")
    parser.add_argument("--self-test", action="store_true",
                        help="run the red-canary self-test (no ELF needed)")
    parser.add_argument("--fixture", default=None,
                        help="single fixture name without extension (default: all)")
    parser.add_argument("--root", type=Path, default=FIXTURES,
                        help="directory holding the .js/.html fixtures")
    parser.add_argument("--baseline", type=Path, default=BASELINE,
                        help="directory holding committed baselines")
    parser.add_argument("--elf", type=Path, default=None,
                        help="explicit runner path (otherwise discovered)")
    args = parser.parse_args(argv)

    if args.self_test:
        rc = self_test()
        found, total = HWC.self_test(ROOT)
        return 0 if rc == 0 and found == total else 1
    try:
        found, total = HWC.check(ROOT, "js")
        if found != total:
            raise GateError("js source-contract: %d/%d capability contract(s)"
                            % (found, total))
        fixtures = (args.fixture,) if args.fixture else DEFAULT_FIXTURES
        return run_suite(fixtures, args.root.resolve(), args.baseline.resolve(),
                         args.elf, args.update)
    except GateError as exc:
        print("js gate: FAIL - %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
