#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""dep_lock_gate.py - keep dependencies.lock portable.

ESP-IDF's component manager records local (vendored) components in
``dependencies.lock`` with the absolute path of the machine that last ran
``idf.py reconfigure``.  Committed as-is, that path points at a directory
which does not exist on any other machine (CI included), so a fresh checkout
cannot resolve its own managed components.

This gate rejects any absolute ``source.path`` (or drive-letter path) in the
lock.  ``--write`` rewrites the project's own prefix to a project-relative
path, which the component manager resolves correctly everywhere.

Usage:
    python tools/dep_lock_gate.py            # --check (default)
    python tools/dep_lock_gate.py --check
    python tools/dep_lock_gate.py --write    # normalise in place
    python tools/dep_lock_gate.py --self-test
"""
from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path
from typing import List, Optional

ROOT = Path(__file__).resolve().parent.parent
LOCKS = [
    ROOT / "dependencies.lock",
    ROOT / "test" / "dependencies.lock",
]

# A local source path, e.g. "    path: /mnt/d/Code/.../managed_components/x"
PATH_RE = re.compile(r"^(\s*)path:\s*(.+?)\s*$")


def is_absolute(path: str) -> bool:
    if path.startswith(("/", "\\")):
        return True
    if re.match(r"^[A-Za-z]:[\\/]", path):
        return True
    return False


def project_relative(value: str) -> Optional[str]:
    """Return the project-relative form when @p value points inside this
    project's managed_components, else None."""
    norm = value.replace("\\", "/")
    marker = "managed_components/"
    idx = norm.find(marker)
    if idx < 0:
        return None
    rel = norm[idx:]
    if (ROOT / rel).is_dir():
        return rel
    return None


def scan(text: str):
    """Return (absolute_paths, project_prefixed_paths)."""
    absolute: List[str] = []
    prefixed: List[str] = []
    for line in text.splitlines():
        match = PATH_RE.match(line)
        if not match:
            continue
        value = match.group(2).strip().strip("'\"")
        if not is_absolute(value):
            continue
        absolute.append(value)
        if project_relative(value) is not None:
            prefixed.append(value)
    return absolute, prefixed


def normalise(text: str) -> str:
    out = []
    for line in text.splitlines():
        match = PATH_RE.match(line)
        if match:
            value = match.group(2).strip().strip("'\"")
            rel = project_relative(value)
            if rel is not None:
                line = "%spath: %s" % (match.group(1), rel)
        out.append(line)
    return "\n".join(out) + ("\n" if text.endswith("\n") else "")


def check(args: argparse.Namespace) -> int:
    files = [path for path in LOCKS if path.is_file()]
    if not files:
        print("dep_lock_gate: SKIP - no dependencies.lock")
        return 0
    failures = 0
    for lock in files:
        text = lock.read_text(encoding="utf-8")
        absolute, _prefixed = scan(text)
        total = sum(1 for line in text.splitlines() if PATH_RE.match(line))
        if absolute:
            print("dep_lock_gate: %s: %d absolute local source path(s):"
                  % (lock.relative_to(ROOT), len(absolute)))
            for path in absolute[:8]:
                print("  %s" % path)
            failures += 1
        else:
            print("dep_lock_gate: %s: %d local source path(s), all "
                  "project-relative" % (lock.relative_to(ROOT), total))
    if failures:
        print("dep_lock_gate: FAIL - run 'python tools/dep_lock_gate.py --write'")
        return 1
    print("dep_lock_gate: OK")
    return 0


def write(args: argparse.Namespace) -> int:
    changed = 0
    for lock in LOCKS:
        if not lock.is_file():
            continue
        text = lock.read_text(encoding="utf-8")
        updated = normalise(text)
        if updated != text:
            lock.write_text(updated, encoding="utf-8")
            changed += 1
    print("dep_lock_gate: normalised %d lock file(s)" % changed)
    return 0


def self_test(args: argparse.Namespace) -> int:
    checks = 0
    bad = 0

    ok = is_absolute("/mnt/d/x") and is_absolute(r"C:\x") and not is_absolute("managed_components/x")
    print("canary: absolute path detection %s" % ("OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    sample = ("dependencies:\n  a:\n    source:\n      path: %s/managed_components/"
              "espressif__cmake_utilities\n" % str(ROOT))
    absolute, prefixed = scan(sample)
    ok = len(absolute) == 1 and len(prefixed) == 1
    print("canary: project-prefixed path detected %s" % ("OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    fixed = normalise(sample)
    ok = ("path: managed_components/espressif__cmake_utilities" in fixed
          and str(ROOT) not in fixed)
    print("canary: normalise makes the path relative %s" % ("OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    print("dep_lock_gate self-test: %d/%d canaries green" % (checks - bad, checks))
    return 0 if bad == 0 else 1


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test(args)
    if args.write:
        return write(args)
    return check(args)


if __name__ == "__main__":
    raise SystemExit(main())
