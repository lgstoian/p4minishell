#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""fw_tu_syntax_gate.py - type-check every firmware translation unit, hardware-free.

The host Unity lane deliberately stages a SUBSET of the firmware (it cannot
link LVGL, the BSP or the radio).  That subset excludes ``components/command/
command.c`` -- the largest firmware TU -- which is how an undefined macro
(``P4_CONFIG_DEBUG_EVENT_BYTES`` at command.c:1622, introduced with the v1.7
debugger) shipped green behind 87 passing gates and broke ``idf.py build``.

This gate replays the recorded ESP-IDF compile command for every project TU
with ``-fsyntax-only``.  It uses the real cross compiler and the real include
paths from ``compile_commands.json``, so an undefined macro, a missing header
or a bad type anywhere in ``components/``, ``main/`` or ``test/`` fails here
before a board is touched.

Run it inside WSL (the toolchain lives at ``/root/.espressif``); the build
directory is the first default whose recorded cross compiler actually runs on
this OS (a Windows-recorded database is unusable under WSL and would otherwise
silently SKIP), or pass one explicitly with ``--build-dir``.

This is a board-free pre-gate only; ``harness.md`` §0/§2.2 governs sign-off.

Usage:
    python3 tools/fw_tu_syntax_gate.py                 # --check (default)
    python3 tools/fw_tu_syntax_gate.py --check
    python3 tools/fw_tu_syntax_gate.py --build-dir build-fw-jc1060p470c
    python3 tools/fw_tu_syntax_gate.py --only command.c
    python3 tools/fw_tu_syntax_gate.py --jobs 8
    python3 tools/fw_tu_syntax_gate.py --self-test     # red canaries
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

ROOT = Path(__file__).resolve().parent.parent

# Build directories recorded on Windows carry ``C:\``/``D:\`` paths and the
# Windows toolchain.  Under WSL those are reachable at ``/mnt/<drive>/``; map
# every token so the Linux cross compiler can use a Windows-recorded database.
IN_WSL = Path("/mnt/c").exists() and Path("/proc/sys/kernel/osrelease").exists()


def wsl_map(token: str) -> str:
    if not IN_WSL:
        return token
    match = re.match(r"^([A-Za-z]):[\\/](.*)$", token)
    if not match:
        return token
    mapped = "/mnt/%s/%s" % (match.group(1).lower(), match.group(2).replace("\\", "/"))
    if mapped.lower().endswith(".exe"):
        mapped = mapped[:-4]
    return mapped

# A project TU is one the firmware or the on-board test image compiles.
# Match on whole path segments so absolute build paths work in every checkout.
PROJECT_SEGMENTS = ("components", "main", "test")
EXCLUDE_SEGMENTS = (
    "managed_components",
    "build",
    "boards",
    ".agent",
    "thirdparty",
)
# The host lane is a separate CMake with host headers; it is not a firmware TU.
EXCLUDE_SUBPATHS = ("/test/host/",)

DEFAULT_BUILD_DIRS = (
    "build-fw-jc1060p470c",
    "build",
    "build-gate-fw-com3",
    "build-gate-fw-tab5",
    "build-tab5",
    # The WSL lane builds (Linux-recorded db + Linux toolchain); on a Windows
    # host replayed under WSL these are the ones the sweep can actually run.
    "build-wsl-556",
    "build-wsl-556-tab5",
)


def db_toolchain_usable(db: Path) -> bool:
    """True when the db's recorded cross compiler exists on this OS.

    A database recorded on Windows names ``.../riscv32-esp-elf-gcc.exe``; under
    WSL the extension-less path does not exist, so replaying it there would
    silently SKIP every TU. Only a db whose compiler can actually run counts.
    """
    try:
        with db.open("r", encoding="utf-8", errors="replace") as handle:
            data = json.load(handle)
    except (OSError, ValueError):
        return False
    entries = [e for e in data if is_project_tu(str(e.get("file", "")))]
    if not entries:
        return False
    compiler = build_command(entries[0])[0][0]
    return Path(compiler).is_file() and os.access(compiler, os.X_OK)


def find_compile_db(build_dir: Optional[str]) -> Path:
    if build_dir:
        path = ROOT / build_dir / "compile_commands.json"
        if not path.is_file():
            raise SystemExit("no compile_commands.json in %s" % path)
        return path
    for name in DEFAULT_BUILD_DIRS:
        path = ROOT / name / "compile_commands.json"
        if path.is_file() and db_toolchain_usable(path):
            return path
    raise SystemExit(
        "no compile_commands.json with a cross compiler usable on this OS found "
        "(looked in %s); run an idf.py build on this OS first"
        % ", ".join(DEFAULT_BUILD_DIRS)
    )


def resolve_source(file_path: str) -> Optional[Path]:
    """Map a compile_commands path (POSIX or Windows) to a real file.

    Build directories recorded on Windows carry ``D:/...`` paths; under WSL
    those are reachable at ``/mnt/d/...``.  Resolve both, else return None.
    """
    norm = str(file_path).replace("\\", "/")
    root_posix = str(ROOT).replace("\\", "/")
    match = re.match(r"^([A-Za-z]):/(.*)$", norm)
    if match:
        # A Windows drive spelling: prefer the WSL mount, never treat it as relative.
        mapped = "/mnt/%s/%s" % (match.group(1).lower(), match.group(2))
        candidates = [mapped, norm]
    else:
        candidates = [norm]
        if not norm.startswith("/"):
            candidates.append(str(Path(root_posix) / norm))
    for cand in candidates:
        try:
            return Path(cand).resolve()
        except Exception:  # noqa: BLE001 - try the next spelling
            continue
    return None


def is_project_tu(file_path: str) -> bool:
    path = resolve_source(file_path)
    if path is None:
        return False
    try:
        rel = path.relative_to(ROOT).as_posix()
    except Exception:  # noqa: BLE001 - outside the project tree (IDF, managed)
        return False
    parts = rel.split("/")
    if not any(seg in PROJECT_SEGMENTS for seg in parts):
        return False
    if any(seg in EXCLUDE_SEGMENTS for seg in parts):
        return False
    if any(sub.strip("/") in rel for sub in EXCLUDE_SUBPATHS):
        return False
    return rel.endswith((".c", ".cpp"))


def strip_output(parts: List[str]) -> List[str]:
    """Drop ``-o <file>`` so -fsyntax-only does not try to write an object."""
    out: List[str] = []
    i = 0
    while i < len(parts):
        if parts[i] == "-o":
            i += 2
            continue
        out.append(parts[i])
        i += 1
    return out


def split_command(command: str) -> List[str]:
    """Split a recorded compile command without eating Windows backslashes.

    ``shlex.split`` in POSIX mode treats ``\\`` as an escape, which destroys
    ``C:\\path\\to\\gcc`` spellings.  Detect a drive-letter path and fall back
    to quote-preserving tokenisation for those databases.
    """
    if re.search(r"[A-Za-z]:[\\/]", command):
        parts = shlex.split(command, posix=False)
        return [
            part[1:-1]
            if len(part) >= 2 and part[0] == part[-1] and part[0] in "\"'"
            else part
            for part in parts
        ]
    return shlex.split(command)


def build_command(entry: Dict[str, Any], out_path: Optional[Path] = None) -> Tuple[List[str], str]:
    if entry.get("command"):
        parts = split_command(entry["command"])
    else:
        parts = list(entry["arguments"])
    parts = strip_output(parts)
    parts = [wsl_map(part) for part in parts]
    if out_path is None:
        parts.append("-fsyntax-only")
    else:
        # Real codegen, not just parsing: -Wrestrict and the other
        # optimizer-driven warnings only fire when the compiler analyses the
        # optimised flow. A real -Werror=restrict bug in browser_engine.c was
        # invisible to -fsyntax-only and only the firmware build caught it.
        parts += ["-c", "-o", str(out_path)]
    directory = resolve_source(entry.get("directory", str(ROOT)))
    return parts, str(directory if directory is not None else ROOT)


def run_one(entry: Dict[str, Any], out_path: Optional[Path] = None) -> Tuple[str, int, str]:
    parts, directory = build_command(entry, out_path)
    try:
        proc = subprocess.run(
            parts,
            cwd=directory,
            capture_output=True,
            text=True,
            timeout=900,
        )
    except Exception as exc:  # noqa: BLE001 - report, do not abort the sweep
        return entry["file"], 1, "%s: %s" % (type(exc).__name__, exc)
    return entry["file"], proc.returncode, proc.stderr


def collect(db: Path, only: Optional[str]) -> List[Dict[str, Any]]:
    with db.open("r", encoding="utf-8", errors="replace") as handle:
        data = json.load(handle)
    entries = [e for e in data if is_project_tu(str(e.get("file", "")))]
    if only:
        entries = [e for e in entries if only in str(e.get("file", ""))]
    return entries


def first_errors(stderr: str, limit: int = 6) -> List[str]:
    """Keep the compiler's own error/warning lines, trimmed."""
    keep: List[str] = []
    for line in stderr.splitlines():
        if re.search(r"error:|Error|undeclared|undefined", line):
            line = line.strip()
            if line and line not in keep:
                keep.append(line)
        if len(keep) >= limit:
            break
    return keep


def check(args: argparse.Namespace) -> int:
    try:
        db = find_compile_db(args.build_dir)
    except SystemExit as exc:
        print("FW TU SYNTAX: SKIP - %s" % exc)
        print("              run an idf.py build first, or use --require")
        return 1 if args.require else 0
    entries = collect(db, args.only)
    if not entries:
        print("FW TU SYNTAX: SKIP - no project TUs matched (db=%s)" % db)
        print("              the compile database belongs to another machine/OS; "
              "run inside WSL")
        return 1 if args.require else 0

    # The cross toolchain is only present where ESP-IDF is installed.  Without
    # it the gate cannot run; report an honest SKIP instead of a false green.
    compiler = wsl_map(build_command(entries[0])[0][0])
    if not (Path(compiler).is_file() and os.access(compiler, os.X_OK)):
        print("FW TU SYNTAX: SKIP - cross compiler unavailable (%s)" % compiler)
        print("              run inside WSL with the ESP-IDF toolchain, or use --require")
        return 1 if args.require else 0

    jobs = args.jobs or min(16, (os.cpu_count() or 8) + 2)
    failures: List[Tuple[str, List[str]]] = []
    done = 0
    work = Path(tempfile.mkdtemp(prefix="fw_tu_syntax_", dir=os.path.join(ROOT, ".agent")))
    try:
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            futures = {}
            for index, entry in enumerate(entries):
                out_path = work / ("tu_%04d.o" % index)
                futures[pool.submit(run_one, entry, out_path)] = entry
            for fut in as_completed(futures):
                file_path, rc, stderr = fut.result()
                done += 1
                if rc != 0:
                    failures.append((file_path, first_errors(stderr)))
                if args.verbose and done % 25 == 0:
                    print("  ... %d/%d" % (done, len(entries)))
    finally:
        shutil.rmtree(work, ignore_errors=True)

    print("FW TU SYNTAX: %d project TU(s) from %s" % (len(entries), db.name))
    if failures:
        print("FW TU SYNTAX: %d FAILURE(S)" % len(failures))
        for file_path, errs in sorted(failures):
            print("  FAIL %s" % file_path)
            for line in errs:
                print("       %s" % line)
        return 1
    print("FW TU SYNTAX: OK (0 errors)")
    return 0


def _idf_env(build_dir: Path) -> dict:
    """Return the environment ninja's cmake regeneration needs.

    Ninja re-runs cmake (``--regenerate-during-build``) whenever a CMake input
    changed, and the IDF toolchain file includes ``$ENV{IDF_PATH}``. Without the
    variable the regeneration dies with ``include could not find
    /tools/cmake/project.cmake``, which looks like a link failure but is an
    environment gap. Derive it from the build cache so the gate is
    self-contained (the recorded IDF, not whatever the caller exports).

    ``ESP_IDF_VERSION`` matters as much: the vendored esp_wifi_remote Kconfig
    resolves its version-pinned ``orsource "./Kconfig.idf_v$ESP_IDF_VERSION.in"``
    from it, so a regeneration without the variable silently drops the
    ``WIFI_RMT_*`` options from the regenerated sdkconfig and the relink dies
    on ``undeclared`` identifiers in the esp_hosted wifi TU. idf_tools.py
    exports MAJOR.MINOR from ``version.txt`` or the version header; mirror that.
    """
    env = dict(os.environ)
    cache = build_dir / "CMakeCache.txt"
    idf_path = None
    if cache.is_file():
        try:
            text = cache.read_text(encoding="utf-8", errors="replace")
        except OSError:
            text = ""
        match = re.search(r"^esp-idf_SOURCE_DIR:STATIC=(.+)$", text, re.M)
        if match:
            idf_path = match.group(1).strip()
        if idf_path is None:
            match = re.search(r"^CMAKE_TOOLCHAIN_FILE:FILEPATH=(.+)$", text, re.M)
            if match:
                tool = Path(match.group(1).strip())
                # <idf>/tools/cmake/toolchain-<target>.cmake
                if tool.parent.name == "cmake" and tool.parent.parent.name == "tools":
                    idf_path = str(tool.parent.parent.parent)
    if idf_path:
        env["IDF_PATH"] = wsl_map(idf_path)
        version_header = (Path(env["IDF_PATH"]) / "components" / "esp_common" /
                          "include" / "esp_idf_version.h")
        if version_header.is_file():
            header = version_header.read_text(encoding="utf-8", errors="replace")
            version = re.search(
                r"^#define\s+ESP_IDF_VERSION_MAJOR\s+(\d+).*?"
                r"^#define\s+ESP_IDF_VERSION_MINOR\s+(\d+)",
                header, re.DOTALL | re.MULTILINE)
            if version:
                env["ESP_IDF_VERSION"] = "%s.%s" % (version.group(1),
                                                    version.group(2))
    return env


def link_check(args: argparse.Namespace) -> int:
    """Link the firmware image on the warm build dir (catches undefined symbols).

    The compile-only sweep cannot see a missing symbol; this replays ninja's own
    link step on the already-built tree. SKIP when there is no build directory.
    """
    try:
        db = find_compile_db(args.build_dir)
    except SystemExit:
        print("FW LINK: SKIP - no compile_commands.json (run an idf.py build first)")
        return 1 if args.require else 0
    build_dir = db.parent
    target = args.target
    elf = build_dir / target
    if elf.is_file():
        elf.unlink()
    proc = subprocess.run(
        ["ninja", "-C", str(build_dir), target],
        capture_output=True, text=True, timeout=1800,
        env=_idf_env(build_dir),
    )
    if proc.returncode != 0:
        print("FW LINK: FAIL - %s did not link" % target)
        for line in (proc.stderr or proc.stdout).splitlines():
            if "undefined reference" in line or "error:" in line or "Error" in line:
                print("       %s" % line.strip()[:200])
        return 1
    missing = [line.strip()[:200] for line in (proc.stderr or "").splitlines()
               if "undefined reference" in line]
    if missing:
        print("FW LINK: FAIL - %d undefined reference(s)" % len(missing))
        for line in missing[:8]:
            print("       %s" % line)
        return 1
    print("FW LINK: OK - %s linked (%d bytes)" % (target, elf.stat().st_size))
    return 0


def self_test(args: argparse.Namespace) -> int:
    """Red canaries: prove the harness can actually go red, then green."""
    db = find_compile_db(args.build_dir)
    entries = collect(db, None)
    if not entries:
        print("FW TU SYNTAX self-test: SKIP - no project TUs matched (db=%s)" % db)
        print("              run inside WSL with the ESP-IDF toolchain")
        return 1 if args.require else 0
    checks = 0
    bad = 0

    # Canary 1: the sweep must find a realistic number of project TUs.
    ok = len(entries) >= 100
    print("canary: found %d project TUs (>=100) %s" % (len(entries), "OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    # Canary 2: a real TU with an injected #error must be reported as a failure.
    probe_entry = None
    for entry in entries:
        if str(entry["file"]).replace("\\", "/").endswith("components/command/command.c"):
            probe_entry = entry
            break
    if probe_entry is None:
        probe_entry = entries[0]
    src = resolve_source(probe_entry["file"])
    assert src is not None, "cannot resolve %s" % probe_entry["file"]
    directory = resolve_source(probe_entry.get("directory", str(ROOT)))
    if directory is None:
        directory = ROOT
    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / src.name
        original = src.read_text(encoding="utf-8", errors="replace")
        probe.write_text("#error fw_tu_syntax_gate canary\n" + original, encoding="utf-8")
        parts, _ = build_command(dict(probe_entry, file=str(probe)))
        # Repoint the compile at the probe file (the command names the original).
        parts = [
            str(probe) if (p == probe_entry["file"] or resolve_source(p) == src) else p
            for p in parts
        ]
        proc = subprocess.run(
            parts, cwd=str(directory), capture_output=True, text=True, timeout=900
        )
    ok = proc.returncode != 0 and "fw_tu_syntax_gate canary" in proc.stderr
    print(
        "canary: injected #error in %s is caught %s"
        % (src.name, "OK" if ok else "FAIL")
    )
    checks += 1
    bad += 0 if ok else 1

    # Canary 3: the gate must reproduce the build's -Werror policy. A real
    # -Werror=restrict violation (self-overlapping snprintf) shipped in
    # browser_engine.c and only the firmware build caught it.
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, ".agent")) as tmp:
        probe_dir = Path(tmp)
        probe = probe_dir / "restrict_probe.c"
        probe.write_text(
            '#include <stdio.h>\n'
            'static char storage[8][32];\n'
            'static char (*tabs)[32];\n'
            'void probe_restrict(int i)\n'
            '{\n'
            '    tabs = storage;\n'
            '    snprintf(tabs[i], 32, "%s", tabs[i + 1]);\n'
            '}\n',
            encoding="utf-8",
        )
        parts, _ = build_command(probe_entry, probe_dir / "restrict_probe.o")
        parts = [
            str(probe) if (p == probe_entry["file"] or resolve_source(p) == src) else p
            for p in parts
        ]
        # Drop the original source; keep the real include paths and -W flags.
        parts = [p for p in parts if resolve_source(p) != src]
        proc = subprocess.run(
            parts, cwd=str(ROOT), capture_output=True, text=True, timeout=900
        )
    ok = proc.returncode != 0 and "restrict" in proc.stderr
    print("canary: -Werror=restrict violation is caught %s" % ("OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    # Canary 4: the recorded command must carry the cross compiler and includes.
    parts, _ = build_command(probe_entry)
    compiler = Path(parts[0]).name
    has_includes = any(p.startswith("-I") or p == "-isystem" for p in parts)
    ok = ("esp-elf" in compiler or "gcc" in compiler) and has_includes
    print(
        "canary: cross compiler %s + include flags %s"
        % (compiler, "OK" if ok else "FAIL")
    )
    checks += 1
    bad += 0 if ok else 1

    print("fw_tu_syntax_gate self-test: %d/%d canaries green" % (checks - bad, checks))
    return 0 if bad == 0 else 1


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="run the sweep (default)")
    parser.add_argument("--build-dir", default=None, help="idf.py build directory")
    parser.add_argument("--only", default=None, help="only TUs whose path contains this")
    parser.add_argument("--jobs", type=int, default=None)
    parser.add_argument("--verbose", action="store_true")
    parser.add_argument("--require", action="store_true",
                        help="fail (instead of SKIP) when the toolchain/build is absent")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--link", action="store_true",
                        help="link the firmware ELF on the warm build dir")
    parser.add_argument("--target", default="p4minishell.elf")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test(args)
    if args.link:
        return link_check(args)
    return check(args)


if __name__ == "__main__":
    raise SystemExit(main())
