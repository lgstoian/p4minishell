#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_apps_gate.py - host pre-gate for the enriched reference apps.

Every updated ``apps/**/*.BAT`` carries a visible ``[M-RICH-*]`` block that
uses the additive v1.6 surfaces. This gate does NOT reimplement the batch
language: it loads ``tools/host_batch_run.py`` as a library and drives each
host-safe fixture in ``tools/host/fixtures/apps/`` through the SAME real
interpreter ELF. Baselines are the exact transcript lines emitted by that
interpreter.

Hardware surfaces (gfx, TUI, modal, webapp, native) are not faked. They are
detected in the *real app source* and reported as honest SKIPs, with the
reason named; the fixture itself never contains an unsupported verb, so a
false green is impossible (``host_batch_run.parse_emission`` rejects the
``batch: unsupported command on this host lane`` string and any missing done
marker).

Usage:
    python tools/host_apps_gate.py                 # --check (default)
    python tools/host_apps_gate.py --update        # rewrite all baselines
    python tools/host_apps_gate.py --self-test     # red canaries, no ELF
"""
from __future__ import annotations

import argparse
import importlib.util
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
FIXTURES = TOOLS / "host" / "fixtures" / "apps"
BASELINE = FIXTURES / "baseline"

# (fixture name, real source path relative to ROOT, [M-RICH-*] tag)
APPS: Dict[str, Tuple[str, str]] = {
    "APPLIB": ("apps/APPLIB.BAT", "LIB"),
    "ADVENT": ("apps/adventure/ADVENT.BAT", "ADV"),
    "TCMD": ("apps/tcmd/TCMD.BAT", "TCMD"),
    "BOUNCE": ("apps/gfxdemo/BOUNCE.BAT", "BOUNCE"),
    "GFXTOOL": ("apps/gfxdemo/GFXTOOL.BAT", "GFXTOOL"),
    "PLOT": ("apps/gfxdemo/PLOT.BAT", "PLOT"),
    "RICH": ("apps/gfxdemo/RICH.BAT", "RICHG"),
    "MOOD": ("apps/mood/MOOD.BAT", "MOOD"),
    "MOODSVC": ("apps/mood/MOODSVC.BAT", "MOODSVC"),
    "CHAT": ("apps/chat/CHAT.BAT", "CHAT"),
    "DIAG": ("apps/diag/DIAG.BAT", "DIAG"),
    "ELITE": ("apps/elite/ELITE.BAT", "ELITE"),
    "NOTES": ("apps/notes/NOTES.BAT", "NOTE"),
    "PALMTOP": ("apps/palmtop/PALMTOP.BAT", "PALM"),
    "PICS": ("apps/pics/PICS.BAT", "PICS"),
    "SNAKE": ("apps/snake/SNAKE.BAT", "SNAKE"),
    "WEBAPP": ("apps/webapp/WEBAPP.BAT", "WEBAPP"),
    "WEB": ("apps/website/WEB.BAT", "WEB"),
    "TASKMGR": ("apps/taskmgr/TASKMGR.BAT", "TMGR"),
    "CONTROL": ("apps/controlflow/CONTROL.BAT", "CONTROL"),
    "WRITER": ("apps/writer/WRITER.BAT", "WRITER"),
    "HYBRID": ("apps/hybrid/HYBRID.BAT", "HYBRID"),
    "PKGTEST": ("apps/pkgtest/PKGTEST.BAT", "PKGTEST"),
    "UITEST": ("apps/uitest/UITEST.BAT", "UITEST"),
    "COMPANION": ("apps/companion/COMPANION.BAT", "COMPANION"),
    "SYS": ("apps/companion/SYS.BAT", "SYS"),
    "FILES": ("apps/companion/FILES.BAT", "FILES"),
    "NET": ("apps/companion/NET.BAT", "NET"),
    "FUN": ("apps/companion/FUN.BAT", "FUN"),
    "SET": ("apps/companion/SET.BAT", "SET"),
    "AGENDA": ("apps/companion/AGENDA.BAT", "AGENDA"),
    "SHEET": ("apps/spreadsheet/SHEET.BAT", "SHEET"),
    "CALC": ("apps/spreadsheet/CALC.BAT", "CALC"),
    "SVC": ("apps/companion/SVC.BAT", "SVC"),
    "MEMLOG": ("apps/companion/MEMLOG.BAT", "MEMLOG"),
    "LIB": ("apps/companion/LIB.BAT", "LIB-COMPANION"),
    "SHOWCASE": ("apps/showcase/SHOWCASE.BAT", "SHOWCASE"),
    "TODAY": ("apps/companion/TODAY.BAT", "TODAY"),
    "CONTACTS": ("apps/companion/CONTACTS.BAT", "CONTACTS"),
    "TASKS": ("apps/companion/TASKS.BAT", "TASKS"),
}

# Host-unsupported surfaces, with the honest reason for the SKIP. A token is
# looked for in the REAL app source, never in the fixture.
HARDWARE: Tuple[Tuple[str, str], ...] = (
    ("gfx vga ", "320x200 256-colour VGA canvas (marker-extract only on host)"),
    ("gfx ", "gfx RGB565 canvas (lineaa/circleaa/gradient/composite/blitmany)"),
    ("draw run ", "TUI /fg|/bg colour-run surface"),
    ("draw sprite ", "TUI procedural sprite sampler"),
    ("tui frame ", "TUI frame/dirty-rect diagnostics"),
    ("tui focus ", "TUI focus ring"),
    ("tui layout ", "TUI layout geometry"),
    ("tui scroll ", "TUI named scroll regions"),
    ("tui route ", "TUI key routing"),
    ("mpick ", "modal scrollable picker"),
    ("mprog ", "modal async progress"),
    ("mformx ", "modal quick form"),
    ("mstack ", "modal suspended-session stack"),
    ("webapp ", "browser/JS webapp facade"),
    ("html ", "browser page surface"),
    ("natrun ", "signed native P4X loader"),
    # Modal/surface verbs: the host lane has no panel, so an app that uses one
    # is an honest SKIP (the fixture never contains the verb). Leading spaces
    # keep the match on the verb, not inside a longer word ("view" != "overview").
    (" form", "modal quick form"),
    (" ask", "modal text prompt"),
    (" list", "modal selection list"),
    (" dialog", "modal dialog"),
    (" choice", "modal key choice"),
    (" pause", "modal key wait"),
    (" edit ", "modal editor"),
    (" browse ", "modal file browser"),
    (" view ", "modal viewer"),
    (" hexview ", "modal hex viewer"),
    (" screenshot ", "screen capture"),
    (" notify ", "header notification"),
    (" title ", "console title"),
)

NEW_TOKENS = (
    "str /", "map /", "for /K", "func ", "trap /on",
    "gfx gradient", "gfx lineaa", "gfx circleaa", "gfx rectaa",
    "gfx composite", "gfx blitmany /a", "draw run ", "draw sprite ",
    "tui frame ", "tui focus ", "tui layout ", "tui scroll ", "tui route ",
    "mpick ", "mprog ", "mformx ", "mstack ",
    "webapp event", "webapp tick", "webapp js", "natrun ",
    "gfx vga ",
)

# ---- opt-in 320x200 256-colour VGA marker contract -----------------------
# The real apps drive the VGA canvas with `gfx vga init|close|palette|pixel|
# fill|image|present|scale|stats` (a hardware surface, reported as SKIP). The
# host-safe fixture emits the three stable markers through `echo`. This gate
# ties both sides together: a fixture with no real VGA source, a missing
# marker, a wrong scene token or a fake success can never go green.
VGA_EXCLUDE = ("SHEET", "CALC")  # spreadsheet track owns those sources
VGA_TAGS: Dict[str, str] = {
    name: tag for name, (_, tag) in APPS.items() if name not in VGA_EXCLUDE
}
VGA_VERBS = (
    "gfx vga init", "gfx vga palette", "gfx vga pixel", "gfx vga fill",
    "gfx vga image", "gfx vga present", "gfx vga scale", "gfx vga stats",
    "gfx vga close",
)
VGA_HELPERS = ("::vga-panel", "::vga-scene")
VGA_SCENE_TOKEN = "frame+fill+pixel+image+present+scale+stats"


def vga_markers(tag: str) -> Tuple[str, str, str]:
    """(start, scene, done) markers for one app's opt-in VGA panel."""
    return ("[M-VGA-%s]" % tag, "[M-VGA-%s-SCENE]" % tag,
            "[M-VGA-%s-DONE]" % tag)


def check_vga_source(source: str, name: str, tag: str) -> None:
    """The real app must carry a VGA scene: verbs or one APPLIB helper call."""
    body = executable_lines(source)
    if name == "APPLIB":
        if ":vga-panel" not in body or ":vga-scene" not in body:
            raise GateError("APPLIB source is missing :vga-panel/:vga-scene")
        if not any(verb in body for verb in VGA_VERBS):
            raise GateError("APPLIB VGA helpers do not drive a gfx vga verb")
        if "[M-VGA-" not in source or "-DONE]" not in source:
            raise GateError("APPLIB VGA helpers do not emit VGA markers")
        return
    start, _scene, done = vga_markers(tag)
    has_verbs = any(verb in body for verb in VGA_VERBS)
    has_helper = any("%s %s" % (helper, tag) in body for helper in VGA_HELPERS)
    if has_helper:
        return  # the helper emits the markers; the fixture proves the contract
    if start not in source or done not in source:
        raise GateError("%s source is missing %s / %s" % (name, start, done))
    if not has_verbs:
        raise GateError("%s source has no gfx vga verb or APPLIB VGA helper" % name)


def check_vga_transcript(transcript: Sequence[str], name: str, tag: str) -> None:
    """Assert one ordered, non-empty, non-faked VGA marker block."""
    start, scene, done = vga_markers(tag)

    def matches(line: str, token: str) -> bool:
        text = line.strip()
        return text == token or text.startswith(token + " ")

    starts = [i for i, line in enumerate(transcript) if matches(line, start)]
    dones = [i for i, line in enumerate(transcript) if matches(line, done)]
    if len(starts) != 1 or len(dones) != 1:
        raise GateError("%s emitted %d VGA starts / %d VGA dones (need 1/1)"
                        % (name, len(starts), len(dones)))
    if dones[0] <= starts[0]:
        raise GateError("%s VGA done marker precedes its start" % name)
    scenes = [i for i, line in enumerate(transcript)
              if matches(line, scene) and starts[0] < i < dones[0]]
    if len(scenes) != 1:
        raise GateError("%s emitted %d VGA scene lines between start and done"
                        % (name, len(scenes)))
    if VGA_SCENE_TOKEN not in transcript[scenes[0]].strip():
        raise GateError("%s VGA scene token is wrong: %r"
                        % (name, transcript[scenes[0]]))


# The v1.7 DOS redesign publishes ONE structural line from each real app and
# its host-safe fixture. Parsing that line is an assertion on the app's own
# output (baselined by host_batch_run), not a second app model.
DOS_LINE_RE = re.compile(
    r'^\[M-DOS-([A-Z0-9_-]+)\]\s+screen=(\S+)\s+panels=(\d+)\s+'
    r'head="([^"]*)"\s+theme=(amber|green|ice|mono)\s+bars=(\d+)\s+'
    r'table=([YN])\s+spark=(\d+)\s+status=([YN])\s*$')
DOS_THEMES = ("amber", "green", "ice", "mono")


@dataclass(frozen=True)
class DosStructure:
    tag: str
    screen: str
    panels: int
    head: str
    theme: str
    bars: int
    table: str
    spark: int
    status: str

    @property
    def fingerprint(self) -> Tuple[str, ...]:
        """Every field that must distinguish one app's DOS page from another."""
        return (self.screen, self.head, str(self.panels), self.theme,
                str(self.bars), self.table, str(self.spark), self.status)


def parse_dos_structure(transcript: Sequence[str], name: str) -> DosStructure:
    """Assert one well-formed DOS structure line, then return its fields."""
    matches = [DOS_LINE_RE.match(line.strip()) for line in transcript]
    lines = [m for m in matches if m is not None]
    if len(lines) != 1:
        raise GateError("%s emitted %d DOS structure lines (expected exactly 1)"
                        % (name, len(lines)))
    m = lines[0]
    st = DosStructure(m.group(1), m.group(2), int(m.group(3)), m.group(4),
                      m.group(5), int(m.group(6)), m.group(7), int(m.group(8)),
                      m.group(9))
    if st.tag.upper() != name.upper() and st.tag not in ("LIB-COMPANION", "RICHG"):
        raise GateError("%s DOS tag %r does not name the app" % (name, st.tag))
    if st.theme not in DOS_THEMES:
        raise GateError("%s has an unknown DOS theme %r" % (name, st.theme))
    if st.screen.endswith("-HEADLESS"):
        if (st.panels or st.bars or st.spark or st.table != "N" or
                st.status != "N" or st.head != "NONE" or st.theme != "mono"):
            raise GateError("%s headless DOS line is not an honest empty page: %s"
                            % (name, st.fingerprint))
    else:
        if st.panels < 2:
            raise GateError("%s DOS page has %d panels (needs a framed layout)"
                            % (name, st.panels))
        if len(st.head) < 3 or st.head.upper() == "NONE":
            raise GateError("%s DOS page has no real header: %r" % (name, st.head))
        if st.theme == "mono":
            raise GateError("%s DOS page has no DOS colour theme" % name)
        if not (st.bars or st.spark or st.table == "Y" or st.status == "Y"):
            raise GateError("%s DOS page has no panel content at all" % name)
    return st


def register_structure(structures: Dict[str, str], name: str,
                       structure: DosStructure) -> None:
    """Two apps may not publish the same DOS fingerprint."""
    seen = structures.setdefault(structure.fingerprint, name)
    if seen != name:
        raise GateError("%s duplicate DOS structure of %s: %s"
                        % (name, seen, " ".join(structure.fingerprint)))


def executable_lines(source: str) -> str:
    """Comments are opaque in batch; never count a verb mentioned in `rem`."""
    keep = []
    for line in source.splitlines():
        stripped = line.strip()
        if stripped.startswith("::") or re.match(r"(?i)^@?rem(\s|$)", stripped):
            continue
        keep.append(line)
    return "\n".join(keep)


class GateError(RuntimeError):
    """Any condition that must make the gate red."""


def load_batch_runner():
    """Import the existing gate as a library - no second interpreter/gate."""
    path = TOOLS / "host_batch_run.py"
    if not path.is_file():
        raise GateError("host batch gate library is missing: %s" % path)
    spec = importlib.util.spec_from_file_location("p4_host_batch_run", path)
    if spec is None or spec.loader is None:
        raise GateError("cannot load %s" % path)
    module = importlib.util.module_from_spec(spec)
    # dataclasses in the imported module need it registered before exec.
    sys.modules[spec.name] = module
    try:
        spec.loader.exec_module(module)
    except Exception as exc:  # pragma: no cover - surfaced honestly
        raise GateError("cannot import %s: %s" % (path, exc)) from exc
    return module


# The v1.6 rich tour has ONE implementation (APPLIB :rich). An app either
# inlines the sub-markers or delegates with `gosub ...APPLIB.BAT::rich <TAG>`;
# the gate accepts either, but the fixture may only claim sub-markers the real
# app actually emits.
RICH_SUBMARKERS = ("K", "F", "S", "T")
DOS_THEME_RE = re.compile(r"(?im)^\s*set\s+DOS_THEME\s*=\s*(amber|green|ice|mono)\s*$")
ON_GOTO_RE = re.compile(
    r"(?im)^\s*on\s+%errorlevel%\+(\d+)\s+(?:goto|gosub)\s+(.+?)\s*$")
LABEL_RE = re.compile(r"(?m)^\s*:([A-Za-z_][\w-]*)")

# App-specific dispatch contracts: a `list` whose item order must map onto an
# `on %errorlevel()+N` target list. This is the regression test for the
# off-by-one class (TASKMGR's Services submenu).
DISPATCH_CONTRACTS: Dict[str, Tuple[str, str]] = {
    "TASKMGR": (
        'list "Services" "Start service" "Stop service" "Back"',
        "on %errorlevel%+1 goto :svc_start,:svc_stop,:svc_back",
    ),
}


def rich_submarkers(source: str, tag: str) -> Set[str]:
    """Sub-markers a source emits for one tag, literally or via the shared
    APPLIB tour (`[M-RICH-%RTAG%-X]` with the tag substituted)."""
    found: Set[str] = set()
    for suffix in RICH_SUBMARKERS:
        if "[M-RICH-%s-%s]" % (tag, suffix) in source:
            found.add(suffix)
        elif "[M-RICH-%%RTAG%%-%s]" % suffix in source:
            found.add(suffix)
    return found


def fixture_rich_submarkers(source: str, tag: str) -> Set[str]:
    """Sub-markers the host fixture claims for one tag."""
    return {s for s in RICH_SUBMARKERS if "[M-RICH-%s-%s]" % (tag, s) in source}


def applib_rich_submarkers(applib_source: str) -> Set[str]:
    """Sub-markers the shared APPLIB tour can emit for any tag."""
    return {s for s in RICH_SUBMARKERS if "[M-RICH-%%RTAG%%-%s]" % s in applib_source}


def check_source(source: str, name: str, tag: str, fixture_source: str,
                 applib_source: str) -> None:
    """Tie the host extract to a real app that carries the same rich markers.

    The fixture is a host-safe extract, so it may only claim `[M-RICH-<tag>-
    (K|F|S|T)]` sub-markers the REAL app emits - literally, or through the one
    shared APPLIB :rich tour when the app delegates. A fixture that invents a
    tour the app does not perform is a red gate.
    """
    marker = "[M-RICH-%s]" % tag
    body = executable_lines(source)
    if marker not in body and "[M-RICH-%RTAG%]" not in body:
        raise GateError("%s source is missing %s" % (name, marker))
    used = [token for token in NEW_TOKENS if token in body]
    delegates = ("::rich %s" % tag) in body
    if not used and not delegates:
        raise GateError("%s source has no additive surface in executable lines" % name)
    need = fixture_rich_submarkers(fixture_source, tag)
    have = rich_submarkers(source, tag)
    if delegates:
        have |= applib_rich_submarkers(applib_source)
    missing = need - have
    if missing:
        raise GateError("%s does not emit %s (its fixture claims them)"
                        % (name, ", ".join(sorted(missing))))


def check_theme(source: str, name: str, structure: DosStructure) -> None:
    """The declared DOS theme must be the theme the app actually sets."""
    if structure.screen.endswith("-HEADLESS"):
        return
    match = DOS_THEME_RE.search(executable_lines(source))
    if match is None:
        raise GateError("%s declares theme=%s but never sets DOS_THEME"
                        % (name, structure.theme))
    theme = match.group(1).lower()
    if theme != structure.theme:
        raise GateError("%s sets DOS_THEME=%s but declares theme=%s"
                        % (name, theme, structure.theme))


def check_on_targets(source: str, name: str) -> None:
    """Every `on %errorlevel()+N goto` target must be a defined label.

    The `+N` is the 1-based offset, not the target count, so this checks label
    integrity (a typo or a stale rename); the item-order contract lives in
    DISPATCH_CONTRACTS.
    """
    body = executable_lines(source)
    defined = set(LABEL_RE.findall(body))
    defined.add("eof")
    for match in ON_GOTO_RE.finditer(body):
        targets = [t.strip().lstrip(":") for t in match.group(2).split(",")]
        for target in targets:
            if target and target not in defined:
                raise GateError("%s `on` target %s is not a defined label"
                                % (name, target))


def check_dispatch_contracts(source: str, name: str) -> None:
    """App-specific `list` -> `on` order contracts (regression tests)."""
    contract = DISPATCH_CONTRACTS.get(name)
    if contract is None:
        return
    list_line, on_line = contract
    body = executable_lines(source)
    if list_line not in body or on_line not in body:
        raise GateError("%s services dispatch contract is missing" % name)
    if body.index(list_line) > body.index(on_line):
        raise GateError("%s services dispatch does not follow its list" % name)


def hardware_skips(source: str) -> List[Tuple[str, str]]:
    """List hardware surfaces found in the real app, each an honest SKIP.

    A broad token that is a prefix of a more specific one already found (the
    `gfx` prefix also matches `gfx vga `) is dropped, so every surface is
    reported exactly once.
    """
    found: List[Tuple[str, str]] = []
    body = executable_lines(source)
    for token, reason in HARDWARE:
        if token in body:
            found.append((token.strip(), reason))
    if not any(tok.startswith("draw ") for tok, _ in found):
        if re.search(r"(?im)^\s*draw\s", body):
            found.append(("draw", "TUI cell surface"))
    deduped: List[Tuple[str, str]] = []
    for token, reason in sorted(found, key=lambda item: len(item[0]), reverse=True):
        if any(other != token and other.startswith(token) for other, _ in deduped):
            continue
        deduped.append((token, reason))
    return deduped


def format_app(name: str, assertions: int, skips: List[Tuple[str, str]]) -> str:
    if skips:
        parts = ", ".join("%s (%s)" % (tok, reason) for tok, reason in skips)
        return "SKIP %-11s %3d host assertion(s); %d hardware surface(s) not host-tested: %s" % (
            name, assertions, len(skips), parts)
    return "PASS %-11s %3d host assertion(s); 0 hardware surfaces" % (name, assertions)


def run_gate(hbr, update: bool) -> int:
    if not FIXTURES.is_dir():
        raise GateError("fixture directory is missing: %s" % FIXTURES)
    runner = hbr.discover_elf(None)
    applib_path = ROOT / "apps" / "APPLIB.BAT"
    if not applib_path.is_file():
        raise GateError("shared app library is missing: %s" % applib_path)
    applib_source = applib_path.read_text(encoding="utf-8", errors="replace")
    total_assertions = 0
    total_skips = 0
    structures: Dict[str, str] = {}
    failures: List[str] = []
    for name, (source_rel, tag) in APPS.items():
        fixture = FIXTURES / (name + ".BAT")
        if not fixture.is_file():
            raise GateError("fixture is missing: %s" % fixture)
        source_path = ROOT / source_rel
        if not source_path.is_file():
            raise GateError("app source is missing: %s" % source_path)
        source = source_path.read_text(encoding="utf-8", errors="replace")
        fixture_source = fixture.read_text(encoding="utf-8", errors="replace")
        try:
            check_source(source, name, tag, fixture_source, applib_source)
            check_on_targets(source, name)
            check_dispatch_contracts(source, name)
            raw = hbr.run_elf(runner, FIXTURES, name)
            _note, result = hbr.evaluate(raw, name, BASELINE, update)
        except (GateError, hbr.GateError) as exc:
            failures.append("FAIL %-11s %s" % (name, exc))
            continue
        skips = hardware_skips(source)
        if name in VGA_TAGS:
            try:
                check_vga_source(source, name, tag)
                check_vga_transcript(result.transcript, name, tag)
            except GateError as exc:
                failures.append("FAIL %-11s %s" % (name, exc))
                continue
        try:
            structure = parse_dos_structure(result.transcript, name)
        except GateError as exc:
            failures.append("FAIL %-11s %s" % (name, exc))
            continue
        try:
            check_theme(source, name, structure)
        except GateError as exc:
            failures.append("FAIL %-11s %s" % (name, exc))
            continue
        try:
            register_structure(structures, name, structure)
        except GateError as exc:
            failures.append("FAIL %-11s %s" % (name, exc))
            continue
        assertions = result.assertions + 12   # tag, fields, panel/header/theme/content, uniqueness, rich markers, theme, on-targets, dispatch
        if name in VGA_TAGS:
            assertions += 6   # source verbs, start, scene, token, done, order
        total_assertions += assertions
        total_skips += len(skips)
        print("  " + format_app(name, assertions, skips))
        print("      DOS %s panels=%d head=%r theme=%s bars=%d table=%s "
              "spark=%d status=%s" % (structure.screen, structure.panels,
                                      structure.head, structure.theme,
                                      structure.bars, structure.table,
                                      structure.spark, structure.status))
    if failures:
        for line in failures:
            print("  " + line, file=sys.stderr)
        print("apps gate %s: FAIL (%d/%d apps failed)" % (
            "UPDATE" if update else "CHECK", len(failures), len(APPS)), file=sys.stderr)
        return 1
    print("apps gate %s: %d apps, %d host assertion(s) PASS, "
          "%d hardware surface(s) SKIP (honest, not faked)" % (
              "UPDATE" if update else "CHECK", len(APPS), total_assertions, total_skips))
    return 0


def self_test(hbr) -> int:
    """Red canaries: a lax gate would be a defect, not a pass."""
    good = "\n".join([
        hbr.BEGIN,
        "[M-RICH-X] ok",
        hbr.DONE_MARKER,
        hbr.DONE,
        "ERRORLEVEL 0",
    ]) + "\n"
    checks: List[Tuple[str, bool]] = []
    import tempfile

    with tempfile.TemporaryDirectory(prefix="apps_gate_selftest_") as tmp:
        base = Path(tmp) / "baseline"
        result = hbr.parse_emission(good, "X")
        hbr.write_baseline(base / "X.txt", "X", result)
        try:
            hbr.evaluate(good, "X", base, update=False)
            checks.append(("clean host report accepted", True))
        except hbr.GateError:
            checks.append(("clean host report accepted", False))

        try:
            hbr.evaluate(good.replace("[M-RICH-X] ok", "[M-RICH-X] BAD"),
                         "X", base, update=False)
            checks.append(("changed baseline rejected", False))
        except hbr.GateError:
            checks.append(("changed baseline rejected", True))

        try:
            hbr.evaluate(good.replace(hbr.DONE_MARKER + "\n", ""),
                         "X", base, update=False)
            checks.append(("missing done marker rejected", False))
        except hbr.GateError:
            checks.append(("missing done marker rejected", True))

        stale = base / "X.txt"
        stale.write_text(stale.read_text(encoding="utf-8").replace(
            hbr.BASELINE_TAG, "batch-baseline-v0"), encoding="utf-8")
        try:
            hbr.evaluate(good, "X", base, update=False)
            checks.append(("stale baseline tag rejected", False))
        except hbr.GateError:
            checks.append(("stale baseline tag rejected", True))

        try:
            hbr.parse_emission(good.replace("[M-RICH-X] ok",
                                            "batch: unsupported command on this host lane: gfx"),
                               "X")
            checks.append(("unsupported verb rejected", False))
        except hbr.GateError:
            checks.append(("unsupported verb rejected", True))

        fixture_src = "[M-RICH-X] host extract\n[M-RICH-X-K] a=b\n"
        applib_src = ("[M-RICH-%RTAG%-K]\n[M-RICH-%RTAG%-F]\n"
                      "[M-RICH-%RTAG%-S]\n[M-RICH-%RTAG%-T]\n")
        try:
            check_source("[M-RICH-X] only", "X", "X", fixture_src, applib_src)
            checks.append(("source without new verbs rejected", False))
        except GateError:
            checks.append(("source without new verbs rejected", True))

        try:
            check_source("str /rev A B\nmap /set M k v", "X", "OTHER",
                         fixture_src, applib_src)
            checks.append(("source without rich marker rejected", False))
        except GateError:
            checks.append(("source without rich marker rejected", True))

        try:
            check_source("rem [M-RICH-X]\nstr /rev A B", "X", "X",
                         fixture_src, applib_src)
            checks.append(("comment-only rich marker rejected", False))
        except GateError:
            checks.append(("comment-only rich marker rejected", True))

        try:
            check_source("[M-RICH-X]\ngosub %APPROOT%/APPLIB.BAT::rich X", "X", "X",
                         fixture_src, applib_src)
            checks.append(("delegated rich tour accepted", True))
        except GateError:
            checks.append(("delegated rich tour accepted", False))
        try:
            check_source("[M-RICH-X]\n[M-RICH-X-K]", "X", "X",
                         "[M-RICH-X-K]\n[M-RICH-X-T]", applib_src)
            checks.append(("fixture-invented sub-marker rejected", False))
        except GateError:
            checks.append(("fixture-invented sub-marker rejected", True))

    # DOS-structure canaries: a fixture with no distinct dashboard identity
    # must never satisfy this gate, even when its baseline matches exactly.
    dos_good = '[M-DOS-X] screen=X-OVERVIEW panels=3 head="EXPLORER" theme=amber bars=2 table=Y spark=1 status=Y'
    try:
        parse_dos_structure([dos_good], "X")
        checks.append(("clean DOS structure accepted", True))
    except GateError:
        checks.append(("clean DOS structure accepted", False))
    for label, lines in (
        ("missing DOS structure rejected", []),
        ("two DOS structures rejected", [dos_good, dos_good]),
        ("fake headless DOS page rejected",
         ['[M-DOS-X] screen=X-HEADLESS panels=3 head="NONE" theme=mono '
          'bars=0 table=N spark=0 status=N']),
        ("unframed DOS page rejected",
         ['[M-DOS-X] screen=X-OVERVIEW panels=1 head="EXPLORER" theme=amber '
          'bars=0 table=N spark=0 status=Y']),
    ):
        try:
            parse_dos_structure(lines, "X")
            checks.append((label, False))
        except GateError:
            checks.append((label, True))
    try:
        seen: Dict[str, str] = {}
        register_structure(seen, "X", parse_dos_structure([dos_good], "X"))
        register_structure(seen, "Y", parse_dos_structure(
            [dos_good.replace("[M-DOS-X]", "[M-DOS-Y]")], "Y"))
        checks.append(("duplicate DOS structure rejected", False))
    except GateError:
        checks.append(("duplicate DOS structure rejected", True))

    # VGA marker canaries: a lax contract would bless a fake high-colour panel.
    _s, _sc, _d = vga_markers("X")
    vga_good = [_s + " mode=320x200 colors=256",
                _sc + " " + VGA_SCENE_TOKEN, _d]
    vga_source = "\n".join(["[M-RICH-X] ok", _s, _sc, _d,
                            "gfx vga init", "gfx vga present", "gfx vga close"])
    try:
        check_vga_source(vga_source, "X", "X")
        check_vga_transcript(vga_good, "X", "X")
        checks.append(("clean VGA contract accepted", True))
    except GateError:
        checks.append(("clean VGA contract accepted", False))
    for label, lines in (
        ("missing VGA start rejected", vga_good[1:]),
        ("missing VGA done rejected", vga_good[:2]),
        ("fake VGA success rejected", [_d]),
        ("VGA done-before-start rejected", [_d, vga_good[0], vga_good[1]]),
        ("wrong VGA scene token rejected",
         [vga_good[0], _sc + " bogus-token", _d]),
        ("duplicate VGA start rejected", vga_good + [vga_good[0]]),
    ):
        try:
            check_vga_transcript(lines, "X", "X")
            checks.append((label, False))
        except GateError:
            checks.append((label, True))
    try:
        check_vga_source("[M-VGA-X]\n[M-VGA-X-DONE]", "X", "X")
        checks.append(("VGA source without gfx vga verb rejected", False))
    except GateError:
        checks.append(("VGA source without gfx vga verb rejected", True))
    try:
        check_vga_source("\n".join(["[M-VGA-LIB]", "[M-VGA-LIB-DONE]",
                                    ":vga-panel", ":vga-scene",
                                    "gfx vga init"]), "APPLIB", "LIB")
        checks.append(("APPLIB VGA helper source accepted", True))
    except GateError:
        checks.append(("APPLIB VGA helper source accepted", False))

    # Theme canaries: the declared DOS theme must match the app's DOS_THEME.
    try:
        check_theme("set DOS_THEME=amber\n", "X",
                    parse_dos_structure([dos_good], "X"))
        checks.append(("matching DOS theme accepted", True))
    except GateError:
        checks.append(("matching DOS theme accepted", False))
    for label, src in (
        ("contradictory DOS theme rejected", "set DOS_THEME=mono\n"),
        ("missing DOS_THEME rejected", "draw box 1 1 80 3\n"),
    ):
        try:
            check_theme(src, "X", parse_dos_structure([dos_good], "X"))
            checks.append((label, False))
        except GateError:
            checks.append((label, True))
    try:
        check_theme("set DOS_THEME=mono\n", "X",
                    parse_dos_structure(
                        ['[M-DOS-X] screen=X-HEADLESS panels=0 head="NONE" '
                         'theme=mono bars=0 table=N spark=0 status=N'], "X"))
        checks.append(("headless DOS theme exempt", True))
    except GateError:
        checks.append(("headless DOS theme exempt", False))

    # `on` dispatch canaries: targets must exist and match the count.
    try:
        check_on_targets(
            'list "Services" "Start" "Stop" "Back"\n'
            'on %errorlevel%+1 goto :svc_start,:svc_stop,:svc_back\n'
            ':svc_start\n:svc_stop\n:svc_back\n', "X")
        checks.append(("valid on dispatch accepted", True))
    except GateError:
        checks.append(("valid on dispatch accepted", False))
    for label, src in (
        ("dangling on target rejected",
         'on %errorlevel%+1 goto :svc_start,:svc_nope\n:svc_start\n'),
        ("dangling on gosub target rejected",
         'on %errorlevel%+1 gosub :svc_start,:svc_nope\n:svc_start\n'),
    ):
        try:
            check_on_targets(src, "X")
            checks.append((label, False))
        except GateError:
            checks.append((label, True))

    # Dispatch-order contract canary (the TASKMGR off-by-one regression).
    try:
        check_dispatch_contracts(
            'list "Services" "Start service" "Stop service" "Back"\n'
            'on %errorlevel%+1 goto :svc_start,:svc_stop,:svc_back\n', "TASKMGR")
        checks.append(("dispatch contract accepted", True))
    except GateError:
        checks.append(("dispatch contract accepted", False))
    try:
        check_dispatch_contracts(
            'on %errorlevel%+1 goto :svc_start,:svc_stop,:svc_back\n'
            'list "Services" "Start service" "Stop service" "Back"\n', "TASKMGR")
        checks.append(("dispatch order rejected", False))
    except GateError:
        checks.append(("dispatch order rejected", True))

    # Hardware-skip de-dup: the broad `gfx` prefix must not be reported beside
    # the more specific `gfx vga` surface.
    gfx_tokens = [tok for tok, _ in hardware_skips("gfx vga init\ngfx lineaa 0 0 1 1\n")]
    checks.append(("gfx prefix de-duplicated", "gfx" not in gfx_tokens
                   and "gfx vga" in gfx_tokens))

    for label, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", label))
    ok = bool(checks) and all(item[1] for item in checks)
    print("apps gate self-test: %s (%d canaries)" % ("PASS" if ok else "FAIL", len(checks)))
    return 0 if ok else 1


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true",
                      help="compare all app fixtures against baselines (default)")
    mode.add_argument("--update", action="store_true",
                      help="rewrite all app baselines from the real ELF output")
    parser.add_argument("--self-test", action="store_true",
                        help="red canaries for the gate itself (no ELF needed)")
    args = parser.parse_args(argv)
    try:
        hbr = load_batch_runner()
        if args.self_test:
            return self_test(hbr)
        return run_gate(hbr, args.update)
    except GateError as exc:
        print("apps gate: FAIL - %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
