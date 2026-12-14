#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""coverage_gate.py - every component module must have an owning test.

Scans the tagged component modules (``components/*`` primary headers with a
``@module`` tag, plus ``main`` from the generated module map) and requires
each module to be referenced by at least one owning test source:

  * a Unity/host test file ``test_*.c`` under ``test/main/`` or ``test/host/``
    (filename token, include/component path, or the header's ``@test`` tag);
  * a host gate ``tools/host_*_gate.py`` (component path/header reference);
  * a hardware suite ``tools/suites/s*.py`` (component path or module token in
    code/strings; comments and docstrings are ignored);
  * a p4diag diagnostic probe ``tools/p4diag/*.py``.

Genuinely uncovered modules must be listed in ``tools/coverage_registry.json``
with a non-empty ``reason`` (the v1.7.3 gap list). The gate fails closed on a
module with neither an owner nor a registry reason, on an empty reason, on an
unknown registry key, and on a stale registry entry that now has an owner.

Board-free pre-gate only; never hardware sign-off.

Usage:
    python tools/coverage_gate.py --check
    python tools/coverage_gate.py --self-test
"""
from __future__ import annotations

import argparse
import glob
import io
import json
import os
import re
import sys
import tokenize
from typing import Dict, List, Optional, Set, Tuple

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REGISTRY_PATH = os.path.join(ROOT, "tools", "coverage_registry.json")


# ---------------------------------------------------------------------------
# Module scan
# ---------------------------------------------------------------------------
def scan_modules(root: str = ROOT) -> Dict[str, str]:
    """Return {module_name: primary_header_or_path} for tagged components."""
    modules: Dict[str, str] = {}
    comp_root = os.path.join(root, "components")
    if os.path.isdir(comp_root):
        for name in sorted(os.listdir(comp_root)):
            path = os.path.join(comp_root, name)
            if not os.path.isdir(path):
                continue
            found = None
            headers = []
            primary = os.path.join(path, name + ".h")
            if os.path.isfile(primary):
                headers.append(primary)
            for dirpath, _dirs, files in os.walk(path):
                for fname in sorted(files):
                    if not fname.endswith(".h"):
                        continue
                    full = os.path.join(dirpath, fname)
                    if full not in headers:
                        headers.append(full)
            tag_re = re.compile(r"@module\s+%s\b" % re.escape(name))
            for header in headers:
                try:
                    with open(header, "r", encoding="utf-8",
                              errors="replace") as fh:
                        text = fh.read()
                except OSError:
                    continue
                if tag_re.search(text):
                    found = os.path.relpath(header, root).replace("\\", "/")
                    break
            if found:
                modules[name] = found
    # The generated module map (comment-index/breadcrumbs) also treats the
    # top-level entry module as `main` even without a component header.
    if "main" not in modules and os.path.isdir(os.path.join(root, "main")):
        modules["main"] = "main"
    return modules


def header_test_tags(header_path: str, root: str = ROOT) -> List[str]:
    """Extract @test paths from a primary header (comma-separated)."""
    full = header_path if os.path.isabs(header_path) else os.path.join(root, header_path)
    if not os.path.isfile(full):
        return []
    try:
        with open(full, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
    except OSError:
        return []
    out = []
    for m in re.finditer(r"@test\s+([^\n*]+)", text):
        for item in m.group(1).split(","):
            item = item.strip()
            if item:
                out.append(item.replace("\\", "/"))
    return out


# ---------------------------------------------------------------------------
# Owner corpus (tests / host gates / suites / p4diag)
# ---------------------------------------------------------------------------
def _strip_python_code(text: str) -> str:
    """Drop comments and docstring-only string tokens (keep code + commands)."""
    try:
        toks = list(tokenize.generate_tokens(io.StringIO(text).readline))
    except (tokenize.TokenError, IndentationError):
        return text
    skip: Set[int] = set()
    for i, tok in enumerate(toks):
        if tok.type == tokenize.COMMENT:
            skip.add(i)
        elif tok.type == tokenize.STRING:
            j = i - 1
            while j >= 0 and toks[j].type in (
                    tokenize.NL, tokenize.NEWLINE, tokenize.INDENT,
                    tokenize.DEDENT, tokenize.COMMENT):
                j -= 1
            is_doc = (j < 0 or
                      (toks[j].type == tokenize.OP and toks[j].string == ":") or
                      toks[j].type == tokenize.NEWLINE)
            line = tok.line.strip()
            if is_doc and line.startswith(('"""', "'''")):
                skip.add(i)
    parts = []
    for i, tok in enumerate(toks):
        if i in skip:
            continue
        if tok.type in (tokenize.NAME, tokenize.STRING, tokenize.OP,
                        tokenize.NUMBER):
            parts.append(tok.string)
    return " ".join(parts)


def owner_files(root: str = ROOT) -> List[Tuple[str, str, str]]:
    """Return [(rel_path, kind, stripped_text)] for the four owner classes."""
    out: List[Tuple[str, str, str]] = []
    patterns = [
        ("test", "test/main/test_*.c"),
        ("test", "test/host/**/test_*.c"),
        ("gate", "tools/host_*_gate.py"),
        ("suite", "tools/suites/s*.py"),
        ("p4diag", "tools/p4diag/*.py"),
    ]
    seen: Set[str] = set()
    for kind, pattern in patterns:
        for path in glob.glob(os.path.join(root, pattern), recursive=True):
            rel = os.path.relpath(path, root).replace("\\", "/")
            if rel in seen:
                continue
            seen.add(rel)
            try:
                with open(path, "r", encoding="utf-8", errors="replace") as fh:
                    text = fh.read()
            except OSError:
                continue
            if kind != "test":
                text = _strip_python_code(text)
            out.append((rel, kind, text))
    return sorted(out)


def find_owners(modules: List[str], root: str = ROOT,
                files: Optional[List[Tuple[str, str, str]]] = None
                ) -> Dict[str, List[str]]:
    """Map each module name to the owner references that cover it."""
    corpus = files if files is not None else owner_files(root)
    mod_headers = scan_modules(root)
    owners: Dict[str, List[str]] = {m: [] for m in modules}
    for module in modules:
        path_re = re.compile(
            r"components/%s/|(?:^|[^A-Za-z0-9_])%s\.h\b|(?:^|[^A-Za-z0-9_])%s\.c\b|test_%s\b"
            % (re.escape(module), re.escape(module), re.escape(module),
               re.escape(module)))
        word_re = re.compile(r"\b%s\b" % re.escape(module), re.I)
        found: List[str] = []
        header = mod_headers.get(module)
        if header and header != "main":
            for tag in header_test_tags(header, root):
                if os.path.isfile(os.path.join(root, tag)):
                    found.append("header-tag:" + tag)
        for rel, kind, text in corpus:
            base = os.path.basename(rel).lower()
            stem = base[:-2] if base.endswith(".c") else base
            if kind == "test":
                name_hit = re.search(
                    r"(?:^|_)%s(?:_|$)" % re.escape(module.lower()), stem) is not None
                if name_hit or path_re.search(text):
                    found.append(rel)
            elif kind == "gate":
                if path_re.search(text):
                    found.append(rel)
            elif kind in ("suite", "p4diag"):
                if path_re.search(text) or word_re.search(text):
                    found.append(rel)
        # de-duplicate while keeping deterministic order
        seen = set()
        owners[module] = [x for x in found
                          if not (x in seen or seen.add(x))]
    return owners


# ---------------------------------------------------------------------------
# Registry + problems
# ---------------------------------------------------------------------------
def load_registry(path: str = REGISTRY_PATH) -> Dict[str, dict]:
    if not os.path.isfile(path):
        return {}
    try:
        with open(path, "r", encoding="utf-8") as fh:
            doc = json.load(fh)
    except (OSError, ValueError):
        return {"__invalid__": {"reason": "invalid JSON: %s" % path}}
    entries = doc.get("entries", doc)
    if not isinstance(entries, dict):
        return {"__invalid__": {"reason": "entries must be an object"}}
    return entries


def problems(modules: List[str], owners: Dict[str, List[str]],
             registry: Dict[str, object]) -> List[str]:
    """Return coverage defects; [] means every module is owned or explained."""
    out: List[str] = []
    if not modules:
        out.append("module list is empty (nothing was scanned)")
    module_set = set(modules)
    if "__invalid__" in registry:
        out.append("coverage_registry.json is invalid: %s" % (
            (registry.get("__invalid__") or {}).get("reason", "?")))
    for name in sorted(module_set):
        owner_list = owners.get(name) or []
        entry = registry.get(name)
        if owner_list:
            if entry is not None:
                reason = (entry.get("reason") if isinstance(entry, dict)
                          else entry)
                if isinstance(reason, str) and reason.strip():
                    out.append(
                        "%s now has owners (%s) but is still listed as a gap in "
                        "coverage_registry.json" % (
                            name, ", ".join(owner_list[:3])))
            continue
        if not isinstance(entry, dict) or not str(entry.get("reason", "")).strip():
            out.append(
                "%s has no owning test/gate/suite/p4diag reference and no "
                "registry reason" % name)
    for name in sorted(k for k in registry if k not in module_set):
        if name == "__invalid__":
            continue
        out.append("coverage_registry.json names unknown module %r" % name)
    return out


def _check_impl() -> int:
    modules = scan_modules()
    owners = find_owners(sorted(modules))
    registry = load_registry()
    defects = problems(sorted(modules), owners, registry)
    covered = [m for m in sorted(modules) if owners.get(m)]
    gaps = [m for m in sorted(modules) if not owners.get(m)]
    for item in defects:
        print("COVERAGE FAIL: " + item)
    print("component modules: %d tagged; %d owned by tests/gates/suites/p4diag; "
          "%d registry gap(s)" % (len(modules), len(covered), len(gaps)))
    for name in gaps:
        entry = registry.get(name) or {}
        reason = entry.get("reason", "(no reason)") if isinstance(entry, dict) \
            else "(no reason)"
        print("  GAP %-16s %s" % (name, reason))
    print("coverage gate: %s" % ("OK" if not defects else "FAIL"))
    return 1 if defects else 0


def _self_test() -> int:
    cases: List[Tuple[str, bool]] = []

    def expect(name: str, got_bad: bool) -> None:
        print("  [%s] %s" % ("PASS" if got_bad else "FAIL", name))
        cases.append((name, got_bad))

    # Red canary: a fake module with no owner must fail.
    fake_defects = problems(["p4diag_fake_module"], {"p4diag_fake_module": []}, {})
    expect("module with no owner and no reason is rejected", bool(fake_defects))
    # Registry entry with a reason resolves a gap.
    ok_defects = problems(
        ["p4diag_fake_module"], {"p4diag_fake_module": []},
        {"p4diag_fake_module": {"reason": "v1.7.3 gap - fake gap"}})
    expect("registry entry with a reason resolves a gap", not ok_defects)
    empty_reason = problems(
        ["p4diag_fake_module"], {"p4diag_fake_module": []},
        {"p4diag_fake_module": {"reason": "  "}})
    expect("registry entry with an empty reason is rejected", bool(empty_reason))
    owner_control = problems(
        ["p4diag_fake_module"], {"p4diag_fake_module": ["tools/suites/s99_x.py"]},
        {})
    expect("owned module passes without a registry entry", not owner_control)
    unknown = problems(
        ["p4diag_fake_module"],
        {"p4diag_fake_module": ["tools/suites/s99_x.py"]},
        {"stale_module": {"reason": "old"}})
    expect("unknown registry key is rejected", bool(unknown))
    stale = problems(
        ["p4diag_fake_module"],
        {"p4diag_fake_module": ["tools/suites/s99_x.py"]},
        {"p4diag_fake_module": {"reason": "v1.7.3 gap - stale"}})
    expect("stale gap entry for a covered module is rejected", bool(stale))
    empty = problems([], {}, {})
    expect("empty module list is rejected", bool(empty))
    invalid = problems(["x"], {"x": ["owner"]}, {"__invalid__": {"reason": "bad"}})
    expect("invalid registry marker is rejected", bool(invalid))

    # Real-tree control: the committed tree must pass the gate.
    modules = scan_modules()
    owners = find_owners(sorted(modules))
    registry = load_registry()
    real_defects = problems(sorted(modules), owners, registry)
    expect("real component tree passes the coverage gate",
           len(modules) > 0 and not real_defects)

    bad = sum(1 for _n, ok in cases if not ok)
    print("coverage_gate self-test: %s (%d canaries)" %
          ("PASS" if bad == 0 else "FAIL", len(cases)))
    return 1 if bad else 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="component coverage registry gate")
    parser.add_argument("--check", action="store_true", default=True)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args(argv)
    if args.self_test:
        return _self_test()
    return _check_impl()


if __name__ == "__main__":
    sys.exit(main())
