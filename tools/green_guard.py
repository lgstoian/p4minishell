#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""green_guard.py - reject false-green and false-positive tests.

A green test suite is only evidence if every test actually asserts something and
every declared test is actually run. This static guard finds the classic ways a
suite goes green without testing anything:

Unity (``test/main/test_*.c``)
  * a test function with no assertion macro (vacuous test);
  * a ``TEST_CASE`` block with no assertion (self-registering tests);
  * an ``extern`` test that is never ``RUN_TEST``-ed (declared but not run);
  * a ``RUN_TEST`` of a function nobody defines (link failure / typo);
  * a test file that is not in ``test/main/CMakeLists.txt`` (never compiled);
  * a ``TEST_CASE`` also listed in ``RUN_TEST`` (it self-registers);
  * a test function defined but never registered (never run).

Host suites (``tools/suites/*.py``, ``tools/p4test/agent.py``)
  * a ``Checklist`` with no ``check``/``expect``/``equals`` call;
  * a tautological check (``c.check(name, True)``, ``c.equals(n, x, x)``);
  * an always-true substring assertion (``c.expect(n, "", text)``);
  * ``assert True`` / ``assert 1``.

Host lane (``tools/host_test_manifest.json``)
  * a test source that is neither included nor excluded with a reason;
  * an exclusion with no reason;
  * a listed test source that does not exist.

Host-gate scripts (``tools/host_*.py``, ``gfx_toolkit_test.py``,
``indexed_proof_gate.py``, ``visual_proof_gate.py`` and ``make_*`` gates)
  * a script with no red path at all (no ``return 1``/``sys.exit(1)``/``raise``),
    so it could never report a failure;
  * a tautological ``assert True`` / ``assert 1``;
  * an unconditional ``if True:`` branch.

Helpers that assert are supported: a test that calls a same-file helper whose
body asserts is not vacuous. An explicit escape hatch for anything else is
``/* green-guard: helper-asserts */`` in the test body.

Usage:
    python tools/green_guard.py            # report; non-zero on errors
    python tools/green_guard.py --strict   # warnings become errors
    python tools/green_guard.py --json P   # write a machine-readable report
"""
from __future__ import annotations

import argparse
import ast
import glob
import json
import operator
import os
import re
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEST_DIR = os.path.join(ROOT, "test", "main")
SUITE_DIR = os.path.join(ROOT, "tools", "suites")
TOOLS_DIR = os.path.join(ROOT, "tools")
REPORT = os.path.join(ROOT, ".agent", "green-guard.json")

ASSERT_RE = re.compile(r"\bTEST_ASSERT\w*|\bTEST_FAIL\w*|\bUNITY_TEST_ASSERT\w*")
PASS_RE = re.compile(r"\bTEST_PASS\b")
IGNORE_RE = re.compile(r"\bTEST_IGNORE\w*")
HELPER_OK_RE = re.compile(r"green-guard:\s*helper-asserts")
FUNC_RE = re.compile(r"\bvoid\s+(test_[A-Za-z0-9_]+)\s*\(\s*void\s*\)\s*\{")
CASE_RE = re.compile(r"\bTEST_CASE\s*\(\s*\"([^\"]*)\"\s*,")
CALL_RE = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
# C/Unity tautologies: an assertion that cannot fail on a broken product is a
# defect, not a pass. The Python suite has had this guard for years; the C suite
# had eight `TEST_ASSERT_TRUE(1)` / placeholder `true` cases that counted green.
C_TRUE_TAUTOLOGY_RE = re.compile(
    r"\bTEST_ASSERT_TRUE\s*\(\s*(?:1|true)\s*\)", re.IGNORECASE)
C_EQUAL_TAUTOLOGY_RE = re.compile(
    r"\bTEST_ASSERT_EQUAL\w*\s*\(\s*([^,()]+?)\s*,\s*\1\s*\)")


def rel(path):
    return os.path.relpath(path, ROOT).replace("\\", "/")


def strip_c(text):
    """Blank comments and string/char literals, preserving offsets."""
    out = list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j):
                out[k] = " "
            i = j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                out[k] = " "
            i = j
        elif c in ("\"", "'"):
            quote = c
            out[i] = " "
            i += 1
            while i < n:
                if text[i] == "\\":
                    out[i] = " "
                    if i + 1 < n:
                        out[i + 1] = " "
                    i += 2
                    continue
                if text[i] == quote:
                    out[i] = " "
                    i += 1
                    break
                if text[i] == "\n":
                    break
                out[i] = " "
                i += 1
        else:
            i += 1
    return "".join(out)


def matching_brace(stripped, open_idx):
    depth = 0
    for i in range(open_idx, len(stripped)):
        if stripped[i] == "{":
            depth += 1
        elif stripped[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(stripped) - 1


def function_bodies(stripped):
    """Map every function name in a file to its (start, end) body span."""
    bodies = {}
    for m in re.finditer(r"\b[A-Za-z_]\w*\s+([A-Za-z_]\w*)\s*\([^;{)]*\)\s*\{", stripped):
        name = m.group(1)
        open_idx = stripped.find("{", m.end() - 1)
        close_idx = matching_brace(stripped, open_idx)
        bodies.setdefault(name, []).append((open_idx, close_idx))
    return bodies


def body_has_assert(name, bodies, seen=None):
    """True when the function (or a same-file callee) asserts."""
    seen = seen or set()
    if name in seen:
        return False
    seen.add(name)
    spans = bodies.get(name)
    if not spans:
        return False
    for start, end in spans:
        body = bodies["__text__"][start:end]
        if ASSERT_RE.search(body):
            return True
        for m in CALL_RE.finditer(body):
            callee = m.group(1)
            if callee != name and body_has_assert(callee, bodies, seen):
                return True
    return False


def scan_c_text(text, path):
    """Return (tests, errors, warnings) for one Unity test file's source."""
    errors, warnings, tests = [], [], []
    stripped = strip_c(text)
    bodies = function_bodies(stripped)
    bodies["__text__"] = stripped

    # Classic void test_x(void) { ... }
    for m in FUNC_RE.finditer(stripped):
        name = m.group(1)
        open_idx = stripped.find("{", m.end() - 1)
        close_idx = matching_brace(stripped, open_idx)
        body = stripped[open_idx:close_idx + 1]
        kind = "test"
        taut = (C_TRUE_TAUTOLOGY_RE.search(body)
                or C_EQUAL_TAUTOLOGY_RE.search(body))
        if taut and not IGNORE_RE.search(body):
            errors.append("%s: tautological assertion %r in %s (can never "
                          "report a broken product)" % (rel(path), taut.group(0), name))
        has_assert = bool(ASSERT_RE.search(body) or PASS_RE.search(body))
        if not has_assert and not IGNORE_RE.search(body) and not HELPER_OK_RE.search(text[open_idx:close_idx + 1]):
            has_assert = body_has_assert(name, bodies)
        ignored = bool(IGNORE_RE.search(body))
        tests.append((name, has_assert, ignored, "test"))
        if not has_assert and not ignored:
            errors.append("%s: test %s has no assertion (vacuous green)"
                          % (rel(path), name))
        elif not has_assert and ignored:
            warnings.append("%s: test %s is TEST_IGNORE-only" % (rel(path), name))

    # TEST_CASE("desc", "[tag]") { ... } self-registering tests.
    for m in CASE_RE.finditer(text):
        desc = m.group(1)
        open_idx = stripped.find("{", m.end() - 1)
        if open_idx < 0:
            continue
        close_idx = matching_brace(stripped, open_idx)
        body = stripped[open_idx:close_idx + 1]
        taut = (C_TRUE_TAUTOLOGY_RE.search(body)
                or C_EQUAL_TAUTOLOGY_RE.search(body))
        if taut and not IGNORE_RE.search(body):
            errors.append("%s: tautological assertion %r in TEST_CASE(%r) "
                          "(can never report a broken product)"
                          % (rel(path), taut.group(0), desc))
        has_assert = bool(ASSERT_RE.search(body) or PASS_RE.search(body))
        if not has_assert and not IGNORE_RE.search(body) and not HELPER_OK_RE.search(text[open_idx:close_idx + 1]):
            for cm in CALL_RE.finditer(body):
                if body_has_assert(cm.group(1), bodies):
                    has_assert = True
                    break
        ignored = bool(IGNORE_RE.search(body))
        tests.append(("TEST_CASE:" + desc, has_assert, ignored, "test_case"))
        if not has_assert and not ignored:
            errors.append("%s: TEST_CASE(%r) has no assertion (vacuous green)"
                          % (rel(path), desc))
        elif not has_assert and ignored:
            warnings.append("%s: TEST_CASE(%r) is TEST_IGNORE-only"
                            % (rel(path), desc))
    return tests, errors, warnings


def scan_c_file(path):
    """Return (tests, errors, warnings) for one Unity test file."""
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        return scan_c_text(fh.read(), path)


def parse_cmake_sources():
    path = os.path.join(TEST_DIR, "CMakeLists.txt")
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        text = fh.read()
    m = re.search(r"\bSRCS\b(.*?)\bINCLUDE_DIRS\b", text, re.DOTALL)
    if not m:
        return set()
    return set(re.findall(r"\b(test_[A-Za-z0-9_]+\.c)\b", m.group(1)))


def scan_c_suite():
    errors, warnings = [], []
    defined = set()
    defined_by_file = {}
    all_tests = []
    cmake = parse_cmake_sources()

    files = sorted(f for f in os.listdir(TEST_DIR)
                   if f.startswith("test_") and f.endswith(".c") and f != "test_main.c")
    for fn in files:
        path = os.path.join(TEST_DIR, fn)
        tests, e, w = scan_c_file(path)
        errors.extend(e)
        warnings.extend(w)
        all_tests.extend((fn, t[0]) for t in tests)
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            stripped = strip_c(fh.read())
        names = set(m.group(1) for m in FUNC_RE.finditer(stripped))
        defined.update(names)
        defined_by_file[fn] = names
        if fn not in cmake:
            errors.append("test/main/%s: not listed in test/main/CMakeLists.txt SRCS "
                          "(never compiled -> false green)" % fn)

    for fn in sorted(cmake):
        if not os.path.exists(os.path.join(TEST_DIR, fn)):
            errors.append("test/main/CMakeLists.txt: SRCS lists missing %s" % fn)

    # test_main.c registration checks.
    main_path = os.path.join(TEST_DIR, "test_main.c")
    with open(main_path, "r", encoding="utf-8", errors="replace") as fh:
        main_text = strip_c(fh.read())
    externs = set(re.findall(r"\bextern\s+void\s+(test_\w+)\s*\(\s*void\s*\)\s*;", main_text))
    runs = re.findall(r"\bRUN_TEST\s*\(\s*(test_\w+)\s*\)", main_text)
    run_set = set(runs)

    for name in sorted(externs - run_set):
        errors.append("test_main.c: %s is declared but never RUN_TEST-ed "
                      "(declared but not run -> false green)" % name)
    for name in sorted(run_set - externs - defined):
        errors.append("test_main.c: RUN_TEST(%s) has no extern/definition" % name)
    for name in sorted({n for n in runs if runs.count(n) > 1}):
        warnings.append("test_main.c: %s is RUN_TEST-ed more than once" % name)

    # A TEST_CASE block registers through a constructor, but nothing pulls the
    # object out of libmain.a, so the constructor never runs: the tests are
    # counted by the guard yet never execute. That false green shipped for 52
    # CAS/chat/EPUB tests. Any TEST_CASE in a compiled suite is therefore an
    # error until it is converted to void test_*(void) + RUN_TEST.
    test_case_files = sorted({fn for fn, name in all_tests
                              if name.startswith("TEST_CASE:")})
    for fn in test_case_files:
        if fn in cmake:
            errors.append(
                "test/main/%s: uses TEST_CASE self-registration, which the on-board "
                "linker never pulls in -> the tests silently never run; convert to "
                "void test_*(void) + RUN_TEST" % fn)

    for name in sorted(defined - run_set):
        owners = sorted(fn for fn, names in defined_by_file.items() if name in names)
        if any(fn in cmake for fn in owners):
            errors.append("test/main: %s is defined in a compiled suite but never "
                          "RUN_TEST-ed (never run -> false green)" % name)
        else:
            warnings.append("test/main: %s is defined but never RUN_TEST-ed "
                            "(never run -> false green risk)" % name)
    return errors, warnings, all_tests


HELP_TABLE_RE = re.compile(
    r"shell_core_help_entries\[\]\s*=\s*\{(.*?)\n\};", re.DOTALL)
DISPATCH_RE = re.compile(
    r'shell_text_equals_ignore_case\(\s*argv\[0\]\s*,\s*"([^"]+)"\s*\)')
COMMAND_C = os.path.join(ROOT, "components", "command", "command.c")
SHELL_CORE_C = os.path.join(ROOT, "components", "shell", "shell_core.c")


def help_table_missing(core_text, cmd_text):
    """Dispatched verbs the on-device help table never mentions."""
    match = HELP_TABLE_RE.search(core_text)
    if not match:
        return None
    table = match.group(1)
    verbs = sorted(set(DISPATCH_RE.findall(cmd_text)))
    return [v for v in verbs if not re.search(r"\b%s\b" % re.escape(v), table)]


def scan_help_table():
    """Every dispatched verb must be discoverable from the on-device help table.

    `help /all` and first-token Tab completion both read this table, so a verb
    missing from it is undiscoverable even though it works.
    """
    try:
        with open(SHELL_CORE_C, "r", encoding="utf-8", errors="replace") as fh:
            core = fh.read()
        with open(COMMAND_C, "r", encoding="utf-8", errors="replace") as fh:
            cmd = fh.read()
    except OSError as exc:
        return ["green_guard: cannot read help sources: %s" % exc]

    missing = help_table_missing(core, cmd)
    if missing is None:
        return ["green_guard: shell_core_help_entries table not found"]
    return [
        "components/command/command.c: '%s' is dispatched but absent from the "
        "on-device help table (undiscoverable: help /all + Tab completion)" % v
        for v in missing
    ]


_COMPARE_OPS = {
    ast.Eq: operator.eq, ast.NotEq: operator.ne,
    ast.Lt: operator.lt, ast.LtE: operator.le,
    ast.Gt: operator.gt, ast.GtE: operator.ge,
    ast.Is: operator.is_, ast.IsNot: operator.is_not,
}


def _const(node):
    """Return a literal's value (including a leading minus), else None."""
    if isinstance(node, ast.Constant):
        return node.value
    if (isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub)
            and isinstance(node.operand, ast.Constant)):
        return -node.operand.value
    return None


def _computed_tautology(node):
    """True when a check argument can never fail (a computed tautology).

    The old guard only caught the literal ``c.check(n, True)``. A check such as
    ``c.check(n, x == x)`` or ``c.check(n, frames >= 0)`` is just as vacuous,
    so inspect the expression as well. Both always-true and always-false
    expressions are defects: neither can report a broken product.
    """
    if isinstance(node, ast.Compare) and len(node.ops) == 1:
        op = node.ops[0]
        left, right = node.left, node.comparators[0]
        # x == x, x >= x, x <= x, x > x, x != x - all decided by structure.
        if ast.dump(left) == ast.dump(right):
            return True
        lv, rv = _const(left), _const(right)
        if lv is not None and rv is not None and type(op) in _COMPARE_OPS:
            try:
                return bool(_COMPARE_OPS[type(op)](lv, rv))
            except Exception:  # noqa: BLE001 - exotic literal types
                pass
        # A parsed count/length compared against zero cannot be negative;
        # assert a real bound instead (e.g. frames > 0).
        if isinstance(op, ast.GtE) and _const(right) in (0, 0.0):
            return True
    if isinstance(node, ast.BoolOp):
        truth = isinstance(node.op, ast.Or)
        return any((_const(v) is True) if truth else (_const(v) is False)
                   for v in node.values)
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
        value = _const(node.operand)
        return value is not None and not bool(value)
    if (isinstance(node, ast.Call) and isinstance(node.func, ast.Name)
            and node.func.id == "bool" and len(node.args) == 1):
        value = _const(node.args[0])
        return value is not None
    return False


def scan_python_text(text, label):
    """Inspect one host suite's source; return (errors, warnings)."""
    errors, warnings = [], []
    if "Checklist(" not in text:
        return errors, warnings
    calls = len(re.findall(r"\.(check|expect|equals)\s*\(", text))
    if calls == 0:
        errors.append("%s: Checklist created but no check/expect/equals call "
                      "(zero-check suite -> false green)" % label)
    # A tautology with a detail argument used to slip through the regex
    # (`c.check(name, True, detail)`), so allow anything after the literal.
    for m in re.finditer(r"\.check\s*\(\s*[^,]+,\s*(True|1)\b", text):
        errors.append("%s: tautological check %r" % (label, m.group(0)))
    # Note-heavy evidence. The hard error keeps its original threshold so the
    # 769 Unity tests and the existing suites keep their classification; a
    # smaller dominance pattern is only a warning (an error under --strict).
    notes = len(re.findall(r"\.note\s*\(", text))
    if notes > 20 and notes > 3 * calls:
        errors.append("%s: %d note() calls vs %d checks - evidence is "
                      "recorded but never asserted (false green)"
                      % (label, notes, calls))
    elif notes >= 6 and notes > calls:
        warnings.append("%s: %d note() calls vs %d checks (below the hard note "
                        "threshold) - evidence may be recorded but not asserted"
                        % (label, notes, calls))
    for m in re.finditer(r"\.equals\s*\(\s*[^,]+,\s*([^,]+),\s*([^,]+?)\s*\)", text):
        if m.group(1).strip() == m.group(2).strip():
            warnings.append("%s: tautological equals %r" % (label, m.group(0)))
    for m in re.finditer(r"\.expect\s*\(\s*[^,]+,\s*(\"\"|'')\s*,", text):
        warnings.append("%s: empty-needle expect always passes %r"
                        % (label, m.group(0)))
    for m in re.finditer(r"^\s*assert\s+(True|1)\s*$", text, re.MULTILINE):
        errors.append("%s: tautological assert %r" % (label, m.group(0).strip()))
    # Computed tautologies need the expression tree, not a textual match.
    try:
        tree = ast.parse(text)
    except SyntaxError as exc:
        warnings.append("%s: cannot parse for computed tautologies: %s"
                        % (label, exc))
        return errors, warnings
    for node in ast.walk(tree):
        if not (isinstance(node, ast.Call)
                and isinstance(node.func, ast.Attribute)
                and len(node.args) >= 2):
            continue
        attr = node.func.attr
        if attr == "check":
            arg = node.args[1]
            if _const(arg) in (True, 1):
                continue  # already reported by the literal regex above
            # A literal True would green-wash; a literal False is a deliberate,
            # loud failure record used by existing error paths, so it stays.
            const = _const(arg)
            if const is not None and bool(const):
                seg = ast.get_source_segment(text, arg) or ast.dump(arg)
                errors.append("%s: constant condition in .check %r (can never "
                              "report a broken product)" % (label, seg[:100]))
            elif _computed_tautology(arg):
                seg = ast.get_source_segment(text, arg) or ast.dump(arg)
                errors.append("%s: computed tautology in .check %r"
                              % (label, seg[:100]))
        elif attr == "expect" and len(node.args) >= 3:
            # c.expect(name, x, x) can never fail, whatever x evaluates to.
            if ast.dump(node.args[1]) == ast.dump(node.args[2]):
                seg = ast.get_source_segment(text, node) or ast.dump(node)
                errors.append("%s: tautological expect (needle == text) %r"
                              % (label, seg[:100]))
        elif attr == "equals" and len(node.args) >= 3:
            if ast.dump(node.args[1]) == ast.dump(node.args[2]):
                seg = ast.get_source_segment(text, node) or ast.dump(node)
                errors.append("%s: tautological equals (got == want) %r"
                              % (label, seg[:100]))
    return errors, warnings


def scan_python_suite():
    errors, warnings = [], []
    targets = []
    if os.path.isdir(SUITE_DIR):
        targets += [os.path.join(SUITE_DIR, f) for f in sorted(os.listdir(SUITE_DIR))
                    if f.endswith(".py") and not f.startswith("_")]
    agent = os.path.join(ROOT, "tools", "p4test", "agent.py")
    if os.path.exists(agent):
        targets.append(agent)

    for path in targets:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
        e, w = scan_python_text(text, rel(path))
        errors.extend(e)
        warnings.extend(w)
    return errors, warnings


# --- host-gate scripts -------------------------------------------------
# Real-code pre-gates are not Checklist suites, so the vacuous-check rules do
# not apply. What still matters is that the gate can go red at all: a script
# whose only exits are success is a false green by construction.
HOST_GATE_FIXED = ("gfx_toolkit_test.py", "indexed_proof_gate.py",
                   "visual_proof_gate.py")
RED_PATH_RE = re.compile(
    r"\breturn\s+1\b|\bsys\.exit\s*\(\s*1\s*\)|\braise\b|\bexit\s*\(\s*1\s*\)")


def _host_gate_paths():
    """The shipped host-gate scripts to scan (existing files only)."""
    paths = [os.path.join(TOOLS_DIR, name) for name in HOST_GATE_FIXED]
    try:
        entries = sorted(os.listdir(TOOLS_DIR))
    except OSError:
        entries = []
    paths += [os.path.join(TOOLS_DIR, f) for f in entries
              if f.startswith("host_") and f.endswith(".py")]
    # ``make_*`` is broad; only proof gates with --check/--self-test are gates.
    for f in entries:
        if not (f.startswith("make_") and f.endswith(".py")):
            continue
        path = os.path.join(TOOLS_DIR, f)
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as fh:
                text = fh.read()
        except OSError:
            continue
        if "--check" in text or "--self-test" in text:
            paths.append(path)
    seen, out = set(), []
    for path in paths:
        if os.path.isfile(path) and path not in seen:
            seen.add(path)
            out.append(path)
    return out


def scan_host_gate_text(text, label):
    """Inspect one host-gate script's source; return (errors, warnings)."""
    errors, warnings = [], []
    if not RED_PATH_RE.search(text):
        errors.append("%s: no red path (no `return 1`, `sys.exit(1)` or "
                      "`raise`) - a gate that can never fail is a false green"
                      % label)
    try:
        tree = ast.parse(text)
    except SyntaxError as exc:
        warnings.append("%s: cannot parse for host-gate checks: %s" % (label, exc))
        return errors, warnings
    for node in ast.walk(tree):
        if isinstance(node, ast.Assert):
            const = _const(node.test)
            truthy = const is not None and bool(const)
            seg = ast.get_source_segment(text, node) or "assert"
            if truthy:
                errors.append("%s: tautological assert %r" % (label, seg[:80]))
            elif _computed_tautology(node.test):
                errors.append("%s: computed tautology in assert %r"
                              % (label, seg[:80]))
        elif isinstance(node, ast.If) and _const(node.test) is True:
            seg = ast.get_source_segment(text, node) or "if True:"
            errors.append("%s: unconditional `if True:` branch %r "
                          "(dead failure path)" % (label, seg[:80]))
    return errors, warnings


def scan_host_gate_scripts():
    errors, warnings = [], []
    for path in _host_gate_paths():
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
        e, w = scan_host_gate_text(text, rel(path))
        errors.extend(e)
        warnings.extend(w)
    return errors, warnings



MANIFEST = os.path.join(ROOT, "tools", "host_test_manifest.json")


def scan_host_manifest():
    """Every test source is either in the host lane or excluded with a reason.

    The host lane (test/host) is the hardware-free pre-gate, so a new
    test_*.c that nobody classified would silently never run there. That is a
    false-green risk, hence a gate rather than a convention.
    """
    if not os.path.isfile(MANIFEST):
        return ["tools/host_test_manifest.json is missing"]
    try:
        with open(MANIFEST, "r", encoding="utf-8-sig") as fh:
            manifest = json.load(fh)
    except (OSError, json.JSONDecodeError) as exc:
        return ["tools/host_test_manifest.json is unreadable: %s" % exc]

    errors = []
    included = manifest.get("tests", [])
    excluded = manifest.get("excluded", {})

    for name in included:
        if not os.path.isfile(os.path.join(TEST_DIR, name)):
            errors.append("host manifest lists a missing test source: %s" % name)

    on_disk = sorted(f for f in os.listdir(TEST_DIR)
                     if f.startswith("test_") and f.endswith(".c"))
    for name in on_disk:
        if name not in included and name not in excluded:
            errors.append("%s is neither in the host lane nor excluded with a "
                          "reason (tools/host_test_manifest.json)"
                          % rel(os.path.join(TEST_DIR, name)))

    for name, reason in sorted(excluded.items()):
        if not str(reason).strip():
            errors.append("%s is excluded from the host lane with no reason"
                          % name)
    return errors


def self_test():
    """Red canary: prove every new guard rejects a source that must be red.

    The checks run on synthetic source strings only; the real tree and its
    report are untouched. If one guard stops firing, this exits non-zero even
    though the shipped suites are all green.
    """
    global TEST_DIR
    header = ('from p4test.asserts import Checklist\n'
              'def run(dev, ctx):\n'
              '    c = Checklist("selftest")\n')

    def body(*lines):
        return header + "".join("    %s\n" % line for line in lines)

    def scan(*lines):
        return scan_python_text(body(*lines), "selftest.py")

    clean_e, clean_w = scan('c.check("real", dev.run("about") != "")',
                            'c.note("context")')
    checks = [("clean suite accepted", not clean_e and not clean_w)]
    cases = [
        ("literal tautology rejected",
         'c.check("n", True, "detail")', "tautological check"),
        ("computed self-comparison rejected",
         'c.check("n", x == x)', "computed tautology"),
        ("computed non-negative floor rejected",
         'c.check("n", stats.frames >= 0)', "computed tautology"),
        ("computed or-True rejected",
         'c.check("n", ok or True)', "computed tautology"),
        ("constant comparison rejected",
         'c.check("n", 2 > 1)', "computed tautology"),
        ("truthy string condition rejected",
         'c.check("n", "yes")', "constant condition"),
        ("truthy numeric condition rejected",
         'c.check("n", 2)', "constant condition"),
        ("self-comparing expect rejected",
         'c.expect("n", text, text)', "tautological expect"),
        ("self-comparing equals rejected",
         'c.equals("n", value, value)', "tautological equals"),
        ("tautological assert rejected",
         'assert True', "tautological assert"),
    ]
    for name, line, needle in cases:
        e, _w = scan(line)
        checks.append((name, any(needle in item for item in e)))
    notes = ['c.note("evidence %d")' % i for i in range(8)]
    e, w = scan(*(notes + ['c.check("one", ok)']))
    checks.append(("note-heavy evidence rejected",
                   any("note()" in item for item in e + w)))
    _tests, c_e, _c_w = scan_c_text('void test_x(void) { int y = 1; }\n',
                                    os.path.join(TEST_DIR, "test_selftest.c"))
    checks.append(("vacuous Unity test rejected",
                   any("vacuous green" in item for item in c_e)))
    _tests, c_e2, _c_w2 = scan_c_text(
        'void test_x(void) { TEST_ASSERT_TRUE(1); }\n',
        os.path.join(TEST_DIR, "test_selftest.c"))
    checks.append(("C tautological assertion rejected",
                   any("tautological assertion" in item for item in c_e2)))

    # Suite-level false-green canaries: a compiled TEST_CASE block and a
    # compiled-but-never-RUN_TEST function must both be errors.
    saved_test_dir = TEST_DIR
    try:
        with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, ".agent")) as tmp:
            TEST_DIR = tmp
            with open(os.path.join(tmp, "CMakeLists.txt"), "w",
                      encoding="utf-8") as fh:
                fh.write("idf_component_register(SRCS test_case_suite.c "
                         "test_orphan_suite.c INCLUDE_DIRS .)\n")
            with open(os.path.join(tmp, "test_main.c"), "w",
                      encoding="utf-8") as fh:
                fh.write("void app_main(void) { UNITY_BEGIN(); UNITY_END(); }\n")
            with open(os.path.join(tmp, "test_case_suite.c"), "w",
                      encoding="utf-8") as fh:
                fh.write('#include "unity.h"\n'
                         'TEST_CASE("never linked", "[x]")\n'
                         '{\n'
                         '    TEST_ASSERT_TRUE(1);\n'
                         '}\n')
            with open(os.path.join(tmp, "test_orphan_suite.c"), "w",
                      encoding="utf-8") as fh:
                fh.write('#include "unity.h"\n'
                         'void test_orphan_never_run(void)\n'
                         '{\n'
                         '    TEST_ASSERT_TRUE(1);\n'
                         '}\n')
            suite_e, _suite_w, _suite_t = scan_c_suite()
        checks.append(("compiled TEST_CASE block rejected",
                       any("TEST_CASE self-registration" in item
                           for item in suite_e)))
        checks.append(("compiled-but-never-RUN_TEST function rejected",
                       any("never RUN_TEST-ed" in item for item in suite_e)))
    finally:
        TEST_DIR = saved_test_dir

    # Canary: a dispatched verb absent from the help table must be reported.
    fake_core = ("const shell_help_entry_t shell_core_help_entries[] = {\n"
                 '    { "known", "known - documented" },\n'
                 "};\n")
    fake_cmd = ('if (shell_text_equals_ignore_case(argv[0], "known") ||\n'
                '    shell_text_equals_ignore_case(argv[0], "secretverb")) {}\n')
    missing = help_table_missing(fake_core, fake_cmd)
    ok = missing == ["secretverb"]
    print("canary: dispatched verb missing from help table rejected %s"
          % ("OK" if ok else "FAIL"))
    checks.append(("dispatched verb missing from help table rejected", ok))

    gate_e, _gw = scan_host_gate_text("def check():\n    return 0\n",
                                      "host_gate_selftest.py")
    checks.append(("host gate without a red path rejected",
                   any("no red path" in item for item in gate_e)))
    gate_e2, _gw2 = scan_host_gate_text("assert True\n",
                                        "host_gate_selftest.py")
    checks.append(("host gate tautological assert rejected",
                   any("tautological assert" in item for item in gate_e2)))
    gate_clean, _gw3 = scan_host_gate_text(
        "import sys\n"
        "def main(ok):\n"
        "    if not ok:\n"
        "        return 1\n"
        "    return 0\n", "host_gate_selftest.py")
    checks.append(("host gate with a real red path accepted", not gate_clean))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    bad = sum(1 for _n, ok in checks if not ok)
    print("green_guard self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description="Reject false-green / false-positive tests")
    ap.add_argument("--strict", action="store_true", help="warnings become errors")
    ap.add_argument("--json", default=REPORT, help="machine-readable report path")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--self-test", action="store_true",
                    help="red-canary check that each guard can still go red")
    args = ap.parse_args(argv)

    if args.self_test:
        return self_test()

    c_errors, c_warnings, tests = scan_c_suite()
    py_errors, py_warnings = scan_python_suite()
    host_errors = scan_host_manifest()
    gate_errors, gate_warnings = scan_host_gate_scripts()
    errors = c_errors + py_errors + host_errors + gate_errors + scan_help_table()
    warnings = c_warnings + py_warnings + gate_warnings

    if not args.quiet:
        for e in errors:
            print("ERROR: %s" % e)
        for w in warnings:
            print("WARN: %s" % w)

    print("green_guard: %d unity test(s), %d error(s), %d warning(s)"
          % (len(tests), len(errors), len(warnings)))
    if not args.quiet:
        print("green_guard: %d host-gate script(s) scanned"
              % len(_host_gate_paths()))

    os.makedirs(os.path.dirname(args.json), exist_ok=True)
    with open(args.json, "w", encoding="utf-8", newline="\n") as fh:
        json.dump({"version": 1, "generated_by": "tools/green_guard.py",
                   "tests": [{"file": f, "name": n} for f, n in tests],
                   "errors": errors, "warnings": warnings},
                  fh, indent=2, sort_keys=True)
        fh.write("\n")

    if args.strict:
        return 1 if (errors or warnings) else 0
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
