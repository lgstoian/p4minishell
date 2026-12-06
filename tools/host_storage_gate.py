#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_storage_gate.py - board-free gate for chunked file access + save slots.

Compiles the REAL firmware sources ``components/storage/storage_chunk.c`` and
``components/applib/applib_state.c`` against honest host shims in a temp dir,
then drives real host files under a per-run SD root. Nothing here reimplements
the chunk API, the atomic write or the CRC: a broken implementation cannot go
green.

The gate asserts:
  * chunk open / read / write / close round-trips,
  * out-of-range and over-cap refusals (no silent success),
  * closed-handle and SD-unmounted refusals,
  * exactly one guarded SD session per chunk operation, plus a free-space gate,
  * save-slot put/get with version + CRC round-trip, corruption verdicts,
    atomic commit, slot cap / payload cap / empty payload / small buffer.

``--self-test`` proves the gate is not vacuous by recompiling mutated copies
of the real sources. Every canary must turn the harness RED:

  * second filesystem layer  (static audit rejects FATFS calls in new code),
  * skipped CRC              (CRC compare mutated away),
  * lost atomicity           (temp+rename mutated away),
  * out-of-range silent OK   (bounds check mutated away),
  * slot overwrite w/o ver.  (version field write mutated away).

Usage:
    python tools/host_storage_gate.py                 # --check (default)
    python tools/host_storage_gate.py --self-test     # red canaries, no fixture files
    python tools/host_storage_gate.py --cc gcc --verbose
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
FIXTURES = TOOLS / "host" / "fixtures" / "storage"
INCLUDE = FIXTURES / "include"
STUB = FIXTURES / "storage_host_stubs.c"
HARNESS = FIXTURES / "storage_host_harness.c"
SCENARIO = FIXTURES / "scenario.json"
CHUNK_SRC = ROOT / "components" / "storage" / "storage_chunk.c"
STATE_SRC = ROOT / "components" / "applib" / "applib_state.c"
STORAGE_H = ROOT / "components" / "storage" / "storage.h"
STATE_H = ROOT / "components" / "applib" / "applib_state.h"
STORAGE_CMAKE = ROOT / "components" / "storage" / "CMakeLists.txt"

BEGIN = "storage.gate.begin"
END = "storage.gate.end"
SUMMARY = "storage.gate.summary"
CHECK_RE = re.compile(r"^storage\.check\s+([A-Za-z0-9_.]+)\s+(ok|FAIL)$")
SUMMARY_RE = re.compile(r"^storage\.gate\.summary\s+checks=(\d+)\s+fail=(\d+)$")

REQUIRED_CHECKS: Tuple[str, ...] = (
    "crc_core_delegate",
    "chunk_open", "chunk_read_roundtrip", "chunk_write_roundtrip",
    "chunk_read_bounds", "chunk_write_bounds", "chunk_overcap",
    "chunk_single_sd_session", "chunk_free_space_guard",
    "chunk_closed_handle", "chunk_unmounted_open", "chunk_unmounted_io",
    "slot_roundtrip", "slot_version_roundtrip", "slot_cap",
    "slot_max_bytes", "slot_zero_version", "slot_atomic_commit",
    "slot_missing", "slot_crc_corruption", "slot_bad_magic",
    "slot_overwrite_version", "slot_empty_payload", "slot_small_buffer",
)

# Text that would mean a SECOND filesystem layer slipped into the new code.
FORBIDDEN_FS = ("f_open(", "f_mount(", "f_read(", "f_write(", "FRESULT",
                "FF_DIR", "FILINFO", "f_chdrive(")
FORBIDDEN_NAMES = ("doom", "DOOM", "wad", "WAD", ".P4X")


class GateError(Exception):
    pass


def text_of(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace") if path.is_file() else ""


def audit_sources(chunk: str, state: str, header: str, state_header: str,
                  cmake: str) -> List[str]:
    """Static wiring audit: the real API, one storage core, no second FS."""
    problems: List[str] = []

    def require(body: str, marker: str, where: str) -> None:
        if marker not in body:
            problems.append("%s lost %s" % (where, marker))

    for marker in ("storage_chunk_open(", "storage_chunk_read_at(",
                   "storage_chunk_write_at(", "storage_chunk_close(",
                   "storage_crc32_update("):
        require(header, marker, "storage.h")
    for marker in ("shell_sd_begin(&session)", "shell_sd_end(&session",
                   "shell_fs_resolve_path(", "storage_check_free_space(",
                   "storage_get_file_size(", "strutil_crc32_update("):
        require(chunk, marker, "storage_chunk.c")
    for marker in ("app_save_slot_put(", "app_save_slot_get("):
        require(state_header, marker, "applib_state.h")
    for marker in ("shell_sd_begin(&session)", "storage_replace_file(tmp, dest)",
                   "storage_crc32_update(", "storage_mkdir_p("):
        require(state, marker, "applib_state.c")
    require(cmake, '"storage_chunk.c"', "storage/CMakeLists.txt")

    for name, body in (("storage_chunk.c", chunk), ("applib_state.c", state)):
        for token in FORBIDDEN_FS:
            if token in body:
                problems.append("%s contains second-filesystem token %s"
                                % (name, token))
        for token in FORBIDDEN_NAMES:
            if token in body:
                problems.append("%s contains game-specific token %s" % (name, token))
        if "// AI:" in body:
            problems.append("%s has a forbidden // AI: comment" % name)
    return problems


def audit_wiring() -> List[str]:
    missing = [str(p.relative_to(ROOT)) for p in
               (CHUNK_SRC, STATE_SRC, STORAGE_H, STATE_H, STORAGE_CMAKE,
                STUB, HARNESS, INCLUDE / "esp_err.h", INCLUDE / "storage.h",
                INCLUDE / "strutil.h", INCLUDE / "storage_host_test.h")
               if not p.is_file()]
    if missing:
        return ["missing shipped file(s): " + ", ".join(missing)]
    return audit_sources(text_of(CHUNK_SRC), text_of(STATE_SRC),
                         text_of(STORAGE_H), text_of(STATE_H),
                         text_of(STORAGE_CMAKE))


def find_cc(explicit: Optional[str]) -> str:
    found = explicit or os.environ.get("CC") or shutil.which("gcc") or shutil.which("cc")
    if found:
        return found
    if sys.platform == "win32":
        home = Path(os.environ.get("USERPROFILE", "C:/Users"))
        for rel in (".local/w64devkit/bin/gcc.exe", "msys64/mingw64/bin/gcc.exe"):
            candidate = home / rel
            if candidate.is_file():
                return str(candidate)
    raise GateError("no C compiler: install gcc or point CC at one")


def apply_mutations(body: str, edits: Sequence[Tuple[str, str]]) -> str:
    for old, new in edits:
        if old not in body:
            raise GateError("canary mutation target missing: %r" % old[:80])
        body = body.replace(old, new)
    return body


def compile_and_run(cc: str, work: Path, verbose: bool,
                    mutations: Optional[Dict[str, Sequence[Tuple[str, str]]]] = None
                    ) -> Tuple[str, int]:
    sd_root = (work / "sd").as_posix()
    (work / "sd").mkdir(parents=True, exist_ok=True)
    (work / "storage_host_paths.h").write_text(
        '#define STORAGE_HOST_SD_ROOT %s\n' % _cstr(sd_root), encoding="utf-8")

    chunk_copy = work / "storage_chunk.c"
    state_copy = work / "applib_state.c"
    chunk_copy.write_text(apply_mutations(
        text_of(CHUNK_SRC), (mutations or {}).get("chunk", ())), encoding="utf-8", newline="\n")
    state_copy.write_text(apply_mutations(
        text_of(STATE_SRC), (mutations or {}).get("state", ())), encoding="utf-8", newline="\n")

    binary = work / ("storage_host_harness" + (".exe" if os.name == "nt" else ""))
    cmd = [cc, "-std=gnu99", "-Wall", "-Wextra",
           "-I", str(work), "-I", str(INCLUDE),
           "-I", str(ROOT / "components" / "applib"),
           "-I", str(ROOT / "components" / "storage"),
           str(chunk_copy), str(state_copy), str(STUB), str(HARNESS),
           "-o", str(binary)]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True,
                              cwd=str(ROOT), timeout=180)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise GateError("cannot build storage harness: %s" % exc)
    if proc.returncode != 0 or not binary.is_file():
        raise GateError("harness compile failed (rc=%d): %s"
                        % (proc.returncode, (proc.stdout + proc.stderr)[-2400:]))
    if verbose and proc.stderr.strip():
        print(proc.stderr.strip())
    try:
        run = subprocess.run([str(binary)], capture_output=True, text=True,
                             cwd=str(work), timeout=90)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise GateError("harness run failed: %s" % exc)
    return run.stdout + run.stderr, run.returncode


def parse_output(raw: str, returncode: int) -> Tuple[int, Dict[str, str]]:
    lines = raw.splitlines()
    if lines.count(BEGIN) != 1 or lines.count(END) != 1:
        raise GateError("expected one begin/end marker, got %d/%d"
                        % (lines.count(BEGIN), lines.count(END)))
    if lines.index(END) <= lines.index(BEGIN):
        raise GateError("storage gate end marker precedes begin")
    summaries = [SUMMARY_RE.match(line) for line in lines if line.startswith(SUMMARY + " ")]
    summaries = [m for m in summaries if m is not None]
    checks = [CHECK_RE.match(line) for line in lines if line.startswith("storage.check ")]
    checks = [m for m in checks if m is not None]
    if len(summaries) != 1:
        raise GateError("expected one summary, got %d" % len(summaries))
    names = [m.group(1) for m in checks]
    if len(names) != len(set(names)):
        raise GateError("duplicate storage.check name in harness output")
    count = int(summaries[0].group(1))
    fails = int(summaries[0].group(2))
    if count != len(checks):
        raise GateError("summary checks=%d but %d check lines" % (count, len(checks)))
    if fails != sum(1 for m in checks if m.group(2) == "FAIL"):
        raise GateError("summary fail=%d disagrees with FAIL lines" % fails)
    result = {name: verdict for name, verdict in
              zip(names, (m.group(2) for m in checks))}
    missing = [name for name in REQUIRED_CHECKS if name not in result]
    if missing:
        raise GateError("mandatory checks missing: " + ", ".join(missing))
    if returncode != 0 or fails:
        bad = [name for name, verdict in result.items() if verdict == "FAIL"]
        raise GateError("harness red: rc=%d, failing checks: %s"
                        % (returncode, ", ".join(bad[:8]) or "(summary only)"))
    return count, result


def run_check(cc: str, verbose: bool) -> int:
    problems = audit_wiring()
    if problems:
        raise GateError("wiring audit failed: " + "; ".join(problems))
    with tempfile.TemporaryDirectory(prefix="storage-gate-") as tmp:
        raw, rc = compile_and_run(cc, Path(tmp), verbose)
    if verbose:
        print(raw)
    count, _ = parse_output(raw, rc)
    minimum = len(REQUIRED_CHECKS)
    if SCENARIO.is_file():
        try:
            minimum = max(minimum, int(json.loads(SCENARIO.read_text(encoding="utf-8"))
                                       .get("min_checks", minimum)))
        except (ValueError, OSError) as exc:
            raise GateError("unreadable scenario fixture: %s" % exc)
    if count < minimum:
        raise GateError("vacuous harness: %d checks, need >= %d" % (count, minimum))
    return count


def self_test(cc: str, verbose: bool) -> int:
    """Each canary must make the gate reject a mutated real source."""
    problems = audit_wiring()
    if problems:
        raise GateError("wiring audit failed: " + "; ".join(problems))

    canaries: List[Tuple[str, Dict[str, Sequence[Tuple[str, str]]]]] = [
        ("no guarded SD session (second filesystem layer)", {
            "chunk": [("error = shell_sd_begin(&session);", "error = ESP_OK;")],
        }),
        ("out-of-range silent success", {
            "chunk": [("if ((uint64_t)off + (uint64_t)n > (uint64_t)chunk->size) {\n"
                       "        return ESP_ERR_INVALID_ARG;     /* out-of-range offset */",
                       "if (0) {\n"
                       "        return ESP_ERR_INVALID_ARG;     /* out-of-range offset */")],
        }),
        ("skipped CRC compare", {
            "state": [("if ((~crc) != stored_crc) {", "if (0) {")],
        }),
        ("lost atomicity (no temp+rename)", {
            "state": [("error = storage_replace_file(tmp, dest);", "error = ESP_OK;")],
        }),
        ("slot overwrite loses version", {
            "state": [("save_put_le32(header + 4, version);",
                       "save_put_le32(header + 4, 0);")],
        }),
    ]

    passed = 0
    results: List[Tuple[str, bool]] = []

    # The clean sources must be accepted first, or a red canary proves nothing.
    with tempfile.TemporaryDirectory(prefix="storage-clean-") as tmp:
        raw, rc = compile_and_run(cc, Path(tmp), verbose)
    try:
        count, _ = parse_output(raw, rc)
        results.append(("clean report accepted", count >= len(REQUIRED_CHECKS)))
    except GateError as exc:
        print("  clean report unexpectedly failed: %s" % exc)
        results.append(("clean report accepted", False))

    for name, mutations in canaries:
        try:
            with tempfile.TemporaryDirectory(prefix="storage-canary-") as tmp:
                raw, rc = compile_and_run(cc, Path(tmp), False, mutations)
            parse_output(raw, rc)
            ok = False
            detail = "mutated harness still went green"
        except GateError as exc:
            ok = True
            detail = str(exc)[:160]
        print("  canary %-46s %s (%s)" % (name, "RED" if ok else "GREEN!", detail))
        results.append((name, ok))

    # Static canary: a second filesystem layer in either new source must be
    # rejected by the wiring audit without compiling anything.
    chunk = text_of(CHUNK_SRC) + "\nFRESULT canary; f_open(&canary, \"x\", 0);\n"
    static_ok = bool(audit_sources(chunk, text_of(STATE_SRC), text_of(STORAGE_H),
                                   text_of(STATE_H), text_of(STORAGE_CMAKE)))
    print("  canary %-46s %s" % ("second FS layer (static audit)",
                                 "RED" if static_ok else "GREEN!"))
    results.append(("second FS layer (static audit)", static_ok))

    passed = sum(1 for _, ok in results if ok)
    for name, ok in results:
        print("  %-4s %s" % ("ok" if ok else "FAIL", name))
    if passed != len(results):
        raise GateError("self-test: %d/%d canaries red" % (passed, len(results)))
    return passed


def _cstr(value: str) -> str:
    return '"%s"' % value.replace("\\", "\\\\").replace('"', '\\"')


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="run the real-source gate (default)")
    parser.add_argument("--self-test", action="store_true", help="red canaries only")
    parser.add_argument("--cc", default=None, help="C compiler (default: gcc/cc)")
    parser.add_argument("--verbose", action="store_true", help="show compiler + harness output")
    args = parser.parse_args(argv)
    cc = find_cc(args.cc)

    try:
        if args.self_test:
            canaries = self_test(cc, args.verbose)
            print("host_storage_gate self-test: %d/%d canaries red" % (canaries, canaries))
            return 0
        count = run_check(cc, args.verbose)
        print("host_storage_gate: %d checks passed" % count)
        return 0
    except GateError as exc:
        print("host_storage_gate: FAIL - %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
