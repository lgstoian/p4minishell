#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_stubs_gate.py - hardware-free gate for the v1.7 stub removals.

The gate compiles the SHIPPED C code, not a Python re-implementation:

* CAS: every ``components/cas/src/*.c`` file (one parser, one evaluator) plus a
  generated harness driving ``cas_from_string``, ``cas_find_node_at``,
  bounded series/solve and small linear systems from
  ``tools/host/fixtures/cas/cases.json``.
* Archive: the real ``archive_create_zip`` block lifted from ``archive.c`` is
  compiled against the ONE ZIP writer (``components/zip/zip_writer.c``) and
  the ONE CRC (``components/strutil/strutil.c``); the produced archive is read
  back with Python's independent ``zipfile`` oracle. No firmware ZIP reader is
  duplicated.
* math_disp: the single real ANSI renderer is driven by node trees from
  ``tools/host/fixtures/math/cases.json``; a second compile with CONFIG_LVGL
  proves the hardware-coupled path refuses honestly instead of faking output.

A field whose value is unavailable must render an explicit verdict, never a
fabricated value. The parser rejects vacuous or inconsistent harness output,
and ``--self-test`` red-canaries stale expectations, a reverted stub, a forged
report and a broken one-owner wiring audit.

This is a board-free pre-gate only. It says nothing about on-device behaviour;
``harness.md`` §0/§2.2 still governs hardware sign-off.

Usage:
    python tools/host_stubs_gate.py              # --check (default)
    python tools/host_stubs_gate.py --check
    python tools/host_stubs_gate.py --cc gcc
    python tools/host_stubs_gate.py --self-test  # red canaries, no board
"""
from __future__ import annotations

import argparse
import copy
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
from typing import Any, Dict, List, Tuple

ROOT = Path(__file__).resolve().parent.parent

CAS_FIX = ROOT / "tools" / "host" / "fixtures" / "cas" / "cases.json"
ARCHIVE_FIX = ROOT / "tools" / "host" / "fixtures" / "archive" / "cases.json"
MATH_FIX = ROOT / "tools" / "host" / "fixtures" / "math" / "cases.json"

CAS_DIR = ROOT / "components" / "cas"
MATH_DIR = ROOT / "components" / "math_disp"
ARCHIVE_DIR = ROOT / "components" / "archive"
ZIP_DIR = ROOT / "components" / "zip"
STRUTIL_DIR = ROOT / "components" / "strutil"

CAS_SRCS = {
    name: CAS_DIR / "src" / name
    for name in ("cas.c", "cas_parser.c", "cas_diff.c", "cas_integrate.c",
                 "cas_solve.c", "cas_series.c", "cas_simplify.c")
}
MATH_SRCS = {
    name: MATH_DIR / "src" / name
    for name in ("math_disp.c", "math_disp_parse.c", "math_disp_layout.c",
                 "math_disp_edit.c", "math_disp_render.c")
}
ARCHIVE_SRCS = {
    "archive_format.c": ARCHIVE_DIR / "archive_format.c",
    "strutil.c": STRUTIL_DIR / "strutil.c",
    "zip_writer.c": ZIP_DIR / "zip_writer.c",
}

BEGIN = "stubs.gate.begin"
END = "stubs.gate.end"
SUMMARY = "stubs.gate.summary"
CHECK_RE = re.compile(r"^stub\.check\s+([A-Za-z0-9_.]+)\s+(ok|FAIL)$")
SUMMARY_RE = re.compile(r"^stubs\.gate\.summary\s+checks=(\d+)\s+fail=(\d+)$")

ZIP_BEGIN = "/* ARCHIVE_ZIP_CREATE_BEGIN */"
ZIP_END = "/* ARCHIVE_ZIP_CREATE_END */"

RUN_TIMEOUT = 180

STUBS: Dict[str, str] = {
    "esp_err.h": """#ifndef HOST_STUB_ESP_ERR_H
#define HOST_STUB_ESP_ERR_H
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_NO_MEM 2
#define ESP_FAIL 3
#define ESP_ERR_NOT_SUPPORTED 4
#define ESP_ERR_NOT_FOUND 5
#define ESP_ERR_INVALID_STATE 6
#define ESP_ERR_INVALID_SIZE 7
#endif
""",
    "p4minishell_config.h": """#ifndef HOST_STUB_P4CONFIG_H
#define HOST_STUB_P4CONFIG_H
#include <stdio.h>
#define P4_CONFIG_CALC_STR_BYTES 64
#define P4_CONFIG_SD_PATH_BYTES 320
#define P4_CONFIG_ARCHIVE_MAX_ENTRIES 512
#define P4_CONFIG_ARCHIVE_CHUNK_BYTES 4096
#define P4_CONFIG_DIR_RECURSE_DEPTH_MAX 8
#define P4_CONFIG_COMMAND_BYTES 256
#define strlcpy(dst, src, sz) snprintf((dst), (sz), "%s", (src))
#endif
""",
    "calc.h": """#ifndef HOST_STUB_CALC_H
#define HOST_STUB_CALC_H
#include <stdbool.h>
#include <stddef.h>
#include "p4minishell_config.h"
typedef struct {
    bool is_string;
    double num;
    char str[P4_CONFIG_CALC_STR_BYTES];
} calc_value_t;
bool calc_evaluate(const char *expression, calc_value_t *result_out,
                   const char **error_out);
bool calc_angle_is_degrees(void);
void calc_set_angle_mode(bool degrees);
void calc_format_number(double value, char *out, size_t size);
#endif
""",
    "esp_log.h": """#ifndef HOST_STUB_ESP_LOG_H
#define HOST_STUB_ESP_LOG_H
extern int host_stub_log_errors;
#define ESP_LOGE(tag, fmt, ...) do { (void)(tag); host_stub_log_errors++; } while (0)
#define ESP_LOGW(tag, fmt, ...) do { (void)(tag); } while (0)
#define ESP_LOGI(tag, fmt, ...) do { (void)(tag); } while (0)
#define ESP_LOGD(tag, fmt, ...) do { (void)(tag); } while (0)
#endif
""",
    "esp_heap_caps.h": """#ifndef HOST_STUB_HEAP_CAPS_H
#define HOST_STUB_HEAP_CAPS_H
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static inline void *heap_caps_calloc(size_t n, size_t s, unsigned caps)
{ (void)caps; return calloc(n, s); }
static inline void *heap_caps_alloc(size_t s, unsigned caps)
{ (void)caps; return malloc(s); }
static inline void heap_caps_free(void *p) { free(p); }
#endif
""",
    "p4heap.h": """#ifndef HOST_STUB_P4HEAP_H
#define HOST_STUB_P4HEAP_H
#include <stdlib.h>
static inline void *p4heap_calloc_psram(size_t n, size_t s) { return calloc(n, s); }
static inline void *p4heap_calloc_any(size_t n, size_t s) { return calloc(n, s); }
static inline void *p4heap_alloc_psram(size_t s) { return malloc(s); }
#endif
""",
}

STUB_CALC_C = """#include "calc.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
int host_stub_log_errors = 0;
bool calc_evaluate(const char *expression, calc_value_t *result_out,
                   const char **error_out)
{
    (void)expression;
    if (error_out) *error_out = "host stub: calc evaluator unavailable";
    if (result_out) memset(result_out, 0, sizeof(*result_out));
    return false;
}
bool calc_angle_is_degrees(void) { return true; }
void calc_set_angle_mode(bool degrees) { (void)degrees; }
void calc_format_number(double value, char *out, size_t size)
{ if (out && size) snprintf(out, size, "%g", value); }
"""

COMMON_C = """static int s_checks = 0;
static int s_failures = 0;
#define CHECK(name, cond) do { s_checks++; if (cond) { \\
    printf("stub.check %s ok\\n", (name)); } else { s_failures++; \\
    printf("stub.check %s FAIL\\n", (name)); } } while (0)
static inline bool stub_near(double a, double b, double tol)
{ return a == b || (a - b <= tol && b - a <= tol); }
"""

SOLUTION_HELPER_C = """static int stub_solution_values(cas_node_t *node, double *out, int cap)
{
    int count = 0;
    while (node && count < cap) {
        if (node->type != CAS_NODE_NUMBER || node->value.type != CAS_VAL_DOUBLE) {
            if (node->child_count >= 2) {
                int got = stub_solution_values(node->children[0], out + count, cap - count);
                if (got < 0) return -1;
                count += got;
                if (count >= cap) return count;
                node = node->children[1];
                continue;
            }
            return -1;
        }
        out[count++] = node->value.v.d;
        if (node->child_count == 0) break;
        node = node->children[1];
    }
    return count;
}
"""


class GateError(RuntimeError):
    """Any condition that must make the gate red."""


def cstr(value: Any) -> str:
    return '"' + str(value).replace("\\", "\\\\").replace('"', '\\"') + '"'


def load_fixture(path: Path) -> Dict[str, Any]:
    if not path.is_file():
        raise GateError("fixture is missing: %s" % path)
    try:
        data = json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, json.JSONDecodeError) as exc:
        raise GateError("fixture unreadable: %s" % exc)
    if not isinstance(data.get("tag"), str) or not data["tag"]:
        raise GateError("fixture has no tag: %s" % path)
    cases = data.get("cases")
    if not isinstance(cases, list) or not cases:
        raise GateError("fixture has no cases: %s" % path)
    seen = set()
    for case in cases:
        name = case.get("name")
        if not isinstance(name, str) or not name or name in seen:
            raise GateError("bad/duplicate case name: %r" % name)
        seen.add(name)
    return data


def extract_block(text: str, begin: str, end: str) -> str:
    start = text.find(begin)
    if start < 0:
        raise GateError("missing block marker: %s" % begin)
    start += len(begin)
    stop = text.find(end, start)
    if stop < 0:
        raise GateError("missing block marker: %s" % end)
    return text[start:stop]


def audit_wiring(src: Dict[str, str]) -> List[str]:
    """Reject a tree where a stub quietly returns or a second owner appears."""
    problems: List[str] = []
    archive = src["archive.c"]
    for needle in ("zip_writer_create(", "zip_writer_add(", "zip_writer_close("):
        if needle not in archive:
            problems.append("archive_create_zip lost the one ZIP writer call %s" % needle)
    for forbidden in ("static bool zip_parse_local_header(", "static bool zip_parse_eocd(",
                      "ZIP_LOCAL_HEADER_SIG"):
        if forbidden in archive:
            problems.append("archive.c grew a second ZIP reader: %s" % forbidden)
    if "return ESP_ERR_NOT_SUPPORTED;" in extract_block_safe(archive):
        problems.append("archive_create_zip fell back to the old refusal stub")
    series = src["cas_series.c"]
    if "cas_diff_partial(" not in series or "cas_eval_num(" not in series:
        problems.append("cas_series no longer uses the one CAS derivative/evaluator")
    if "// AI:" in "".join(src.values()):
        problems.append("machine-readable comments must use tag blocks, not // AI:")
    return problems


def extract_block_safe(archive: str) -> str:
    try:
        return extract_block(archive, ZIP_BEGIN, ZIP_END)
    except GateError:
        return ""


def write_stubs(work: Path) -> None:
    stub_dir = work / "stubs"
    stub_dir.mkdir(parents=True, exist_ok=True)
    for name, text in STUBS.items():
        (stub_dir / name).write_text(text, encoding="utf-8", newline="\n")
    (stub_dir / "stub_calc.c").write_text(STUB_CALC_C, encoding="utf-8", newline="\n")


def prepare_sources(work: Path, sources: Dict[str, Path],
                    overrides: Dict[str, str] | None) -> List[Path]:
    out_dir = work / "src"
    out_dir.mkdir(parents=True, exist_ok=True)
    paths: List[Path] = []
    for name, path in sources.items():
        if not path.is_file():
            raise GateError("source is missing: %s" % path)
        text = (overrides or {}).get(name)
        target = out_dir / name
        target.write_text(path.read_text(encoding="utf-8") if text is None else text,
                          encoding="utf-8", newline="\n")
        paths.append(target)
    return paths


def compile_and_run(sources: List[Path], includes: List[Path], cc: str,
                    work: Path, tag: str, defines: Tuple[str, ...] = ()) -> Tuple[str, int]:
    binary = work / ("harness_%s.exe" % tag if os.name == "nt" else "harness_%s" % tag)
    cmd = [cc, "-std=gnu99", "-Wall", "-I", str(work / "stubs")]
    for inc in includes:
        cmd += ["-I", str(inc)]
    cmd += [str(p) for p in sources]
    cmd += list(defines) + ["-lm", "-o", str(binary)]
    proc = subprocess.run(cmd, capture_output=True, text=True, cwd=str(ROOT),
                          timeout=RUN_TIMEOUT)
    if proc.returncode != 0 or not binary.is_file():
        raise GateError("harness compile failed for %s (rc=%d): %s"
                        % (tag, proc.returncode, (proc.stdout + proc.stderr)[-2000:]))
    if "warning:" in proc.stderr:
        raise GateError("compiler warning in %s harness: %s"
                        % (tag, proc.stderr[-1200:]))
    run = subprocess.run([str(binary)], capture_output=True, text=True,
                         cwd=str(work), timeout=RUN_TIMEOUT)
    return run.stdout, run.returncode


def parse_output(raw: str, returncode: int, min_checks: int) -> Tuple[int, int]:
    lines = [line.strip() for line in raw.replace("\r\n", "\n").replace("\r", "\n").split("\n")]
    begins = [line for line in lines if line.startswith(BEGIN + " ")]
    ends = [line for line in lines if line == END]
    summaries = [m for m in (SUMMARY_RE.match(line) for line in lines) if m]
    checks = [m for m in (CHECK_RE.match(line) for line in lines) if m]
    if len(begins) != 1 or len(ends) != 1 or len(summaries) != 1:
        raise GateError("expected one begin/end/summary marker, got %d/%d/%d (output: %s)"
                        % (len(begins), len(ends), len(summaries), raw[:800]))
    count = int(summaries[0].group(1))
    fails = int(summaries[0].group(2))
    names = [m.group(1) for m in checks]
    if len(names) != len(set(names)):
        raise GateError("duplicate stub.check name in harness output")
    failing = [m.group(1) for m in checks if m.group(2) == "FAIL"]
    if count != len(checks):
        raise GateError("summary checks=%d but %d check lines (false green)"
                        % (count, len(checks)))
    if fails != len(failing):
        raise GateError("summary fail=%d but %d FAIL lines (false green)"
                        % (fails, len(failing)))
    if len(checks) < min_checks:
        raise GateError("vacuous harness: %d checks, need >= %d" % (len(checks), min_checks))
    if returncode != 0 or failing:
        raise GateError("harness red: rc=%d, failing checks: %s"
                        % (returncode, ", ".join(failing[:8]) or "(summary only)"))
    return len(checks), len(failing)


def finish_harness(tag: str, lines: List[str], body: List[str]) -> str:
    return "\n".join([
        "/* GENERATED by tools/host_stubs_gate.py - do not edit. */",
        "#include <stdbool.h>",
        "#include <stddef.h>",
        "#include <stdio.h>",
        "#include <string.h>",
        "#include <stdlib.h>",
        "#include <math.h>",
    ] + lines + [
        "int main(void)",
        "{",
        '    printf("' + BEGIN + ' tag=' + tag + '\\n");',
    ] + body + [
        '    printf("' + SUMMARY + ' checks=%d fail=%d\\n", s_checks, s_failures);',
        '    printf("' + END + '\\n");',
        "    return s_failures == 0 ? 0 : 1;",
        "}",
        "",
    ])


# ---------------------------------------------------------------------------
# CAS harness
# ---------------------------------------------------------------------------

def cas_case(idx: int, case: Dict[str, Any]) -> List[str]:
    p = "cas%d" % idx
    kind = case["kind"]
    body: List[str] = ["    {"]
    if kind == "from_string":
        body += [
            "        cas_expr_t *e = cas_expr_new();",
            '        CHECK(%s, e != NULL);' % cstr(p + ".new"),
            "        int rc = cas_from_string(e, %s);" % cstr(case["input"]),
            '        CHECK(%s, rc == %d);' % (cstr(p + ".rc"), int(case["expect_rc"])),
        ]
        if int(case["expect_rc"]) == 0:
            body += [
                '        CHECK(%s, e->root != NULL);' % cstr(p + ".root"),
                '        CHECK(%s, strcmp(cas_node_type_str(e->root->type), %s) == 0);'
                % (cstr(p + ".type"), cstr(case["expect_root"])),
            ]
        body += ["        cas_expr_free(e);", "    }"]
        return body

    if kind == "find_node":
        l, r, root = case["left"], case["right"], case["root"]
        expect = {"left": "l", "right": "r", "root": "root", "none": "NULL"}[case["expect"]]
        body += [
            "        cas_expr_t *e = cas_expr_new();",
            '        CHECK(%s, e != NULL);' % cstr(p + ".new"),
            "        cas_node_t *l = cas_node_new_int(e, 2);",
            '        cas_node_t *r = cas_node_new_variable(e, "x");',
            "        cas_node_t *root = cas_node_new_binary(e, CAS_NODE_ADD, l, r);",
            "        e->root = root;",
            "        l->layout.x=%d; l->layout.y=%d; l->layout.w=%d; l->layout.h=%d;" % tuple(l),
            "        r->layout.x=%d; r->layout.y=%d; r->layout.w=%d; r->layout.h=%d;" % tuple(r),
            "        root->layout.x=%d; root->layout.y=%d; root->layout.w=%d; root->layout.h=%d;" % tuple(root),
            "        cas_node_t *hit = cas_find_node_at(e, %d, %d);" % (int(case["x"]), int(case["y"])),
            '        CHECK(%s, hit == %s);' % (cstr(p + ".hit"), expect),
            "        cas_expr_free(e);", "    }",
        ]
        return body

    if kind == "transform":
        fn = {"simplify": "cas_simplify", "expand": "cas_expand",
              "factor": "cas_factor",
              "collect": "cas_collect"}[case["transform"]]
        call = "%s(e, e->root)" % fn
        if case["transform"] == "collect":
            call = "%s(e, e->root, %s)" % (fn, cstr(case.get("var", "x")))
        body += [
            "        cas_expr_t *e = cas_expr_new();",
            '        CHECK(%s, e != NULL);' % cstr(p + ".new"),
            "        cas_from_string(e, %s);" % cstr(case["expr"]),
            '        CHECK(%s, e->root != NULL);' % cstr(p + ".parsed"),
            "        cas_node_t *out = %s;" % call,
            '        CHECK(%s, out != NULL);' % cstr(p + ".result"),
        ]
        if case.get("expect_root"):
            body += [
                '        CHECK(%s, strcmp(cas_node_type_str(out->type), %s) == 0);'
                % (cstr(p + ".type"), cstr(case["expect_root"])),
            ]
        body += [
            "        cas_node_t *vnode = cas_eval_at(e, out, %s, %s);"
            % (cstr(case.get("var", "x")), repr(float(case["eval_x"]))),
            "        double v = 0;",
            "        bool ok = vnode && cas_eval_num(e, vnode, &v);",
            '        CHECK(%s, ok && stub_near(v, %s, %s));' %
            (cstr(p + ".eval"), repr(float(case["expect"])), repr(float(case["tol"]))),
            "        cas_expr_free(e);", "    }",
        ]
        return body

    if kind in ("series", "series_term", "solve"):
        body += [
            "        cas_expr_t *e = cas_expr_new();",
            '        CHECK(%s, e != NULL);' % cstr(p + ".new"),
            "        cas_from_string(e, %s);" % cstr(case["expr"]),
            '        CHECK(%s, e->root != NULL);' % cstr(p + ".parsed"),
        ]
        if kind == "series":
            body += [
                "        cas_node_t *s = cas_series(e, e->root, %s, %s, %d);"
                % (cstr(case["var"]), repr(float(case["point"])), int(case["order"])),
                '        CHECK(%s, s %s NULL);' % (
                    cstr(p + ".result"), "==" if case.get("expect_null") else "!="),
            ]
            if not case.get("expect_null"):
                body += [
                    "        cas_node_t *vnode = cas_eval_at(e, s, %s, %s);" %
                    (cstr(case["var"]), repr(float(case["eval_x"]))),
                    "        double v = 0;",
                    "        bool ok = vnode && cas_eval_num(e, vnode, &v);",
                    '        CHECK(%s, ok && stub_near(v, %s, %s));' %
                    (cstr(p + ".eval"), repr(float(case["expect"])), repr(float(case["tol"]))),
                ]
        elif kind == "series_term":
            body += [
                "        cas_node_t *s = cas_series_term(e, e->root, %s, %s, %d);"
                % (cstr(case["var"]), repr(float(case["point"])), int(case["n"])),
                '        CHECK(%s, s != NULL);' % cstr(p + ".result"),
                "        cas_node_t *vnode = cas_eval_at(e, s, %s, %s);" %
                (cstr(case["var"]), repr(float(case["eval_x"]))),
                "        double v = 0;",
                "        bool ok = vnode && cas_eval_num(e, vnode, &v);",
                '        CHECK(%s, ok && stub_near(v, %s, %s));' %
                (cstr(p + ".eval"), repr(float(case["expect"])), repr(float(case["tol"]))),
            ]
        else:
            body += [
                "        cas_node_t *s = cas_solve(e, e->root, %s);" % cstr(case["var"]),
                '        CHECK(%s, s != NULL);' % cstr(p + ".result"),
                "        double vals[8] = {0};",
                "        int n = stub_solution_values(s, vals, 8);",
                '        CHECK(%s, n == %d);' % (cstr(p + ".count"), len(case["expect"])),
            ]
            for i, want in enumerate(case["expect"]):
                body.append('        CHECK(%s, n > %d && stub_near(vals[%d], %s, %s));'
                            % (cstr(p + ".root%d" % i), i, i,
                               repr(float(want)), repr(float(case["tol"]))))
        body += ["        cas_expr_free(e);", "    }"]
        return body

    if kind == "solve_system":
        eqs = case["equations"]
        vars_ = case["vars"]
        body += [
            "        cas_expr_t *e = cas_expr_new();",
            "        cas_expr_t *tmp = cas_expr_new();",
            '        CHECK(%s, e != NULL && tmp != NULL);' % cstr(p + ".new"),
            "        cas_node_t *eqs[%d];" % len(eqs),
            "        const char *vars[%d] = {%s};" %
            (len(vars_), ", ".join(cstr(v) for v in vars_)),
        ]
        for i, eq in enumerate(eqs):
            body += [
                "        cas_from_string(tmp, %s);" % cstr(eq),
                "        eqs[%d] = cas_node_copy(e, tmp->root);" % i,
                '        CHECK(%s, eqs[%d] != NULL);' % (cstr(p + ".eq%d" % i), i),
            ]
        body += [
            "        cas_node_t *s = cas_solve_system(e, eqs, %d, vars, %d);"
            % (len(eqs), len(vars_)),
            '        CHECK(%s, s %s NULL);' % (
                cstr(p + ".result"), "==" if case.get("expect_null") else "!="),
        ]
        if case.get("expect_null"):
            body.append('        CHECK(%s, e->error_msg[0] != \'\\0\');' % cstr(p + ".reason"))
        else:
            body += [
                "        double vals[8] = {0};",
                "        int n = stub_solution_values(s, vals, 8);",
                '        CHECK(%s, n == %d);' % (cstr(p + ".count"), len(case["expect"])),
            ]
            for i, want in enumerate(case["expect"]):
                body.append('        CHECK(%s, n > %d && stub_near(vals[%d], %s, %s));'
                            % (cstr(p + ".root%d" % i), i, i,
                               repr(float(want)), repr(float(case["tol"]))))
        body += ["        cas_expr_free(tmp);", "        cas_expr_free(e);", "    }"]
        return body

    raise GateError("unknown CAS case kind: %s" % kind)


def build_cas_harness(data: Dict[str, Any], work: Path) -> Path:
    lines = [
        '#include "cas.h"',
        '#include "calc.h"',
        COMMON_C,
        SOLUTION_HELPER_C,
        "",
    ]
    body: List[str] = []
    for idx, case in enumerate(data["cases"]):
        body += cas_case(idx, case)
    src = work / "cas_harness.c"
    src.write_text(finish_harness(data["tag"], lines, body), encoding="utf-8", newline="\n")
    return src


def run_cas(data: Dict[str, Any], cc: str, work: Path,
            overrides: Dict[str, str] | None) -> int:
    sources = prepare_sources(work, CAS_SRCS, overrides)
    harness = build_cas_harness(data, work)
    stub_calc = work / "stubs" / "stub_calc.c"
    raw, rc = compile_and_run(sources + [stub_calc, harness],
                              [CAS_DIR / "include", ROOT / "components" / "batch"],
                              cc, work, "cas")
    count, _ = parse_output(raw, rc, int(data.get("min_checks", 0)))
    return count


# ---------------------------------------------------------------------------
# Archive harness + independent ZIP oracle
# ---------------------------------------------------------------------------

def archive_case(idx: int, case: Dict[str, Any], archive_path: str) -> List[str]:
    p = "zip%d" % idx
    sources = case["sources"]
    expect = case.get("expect_rc", "ESP_OK")
    body: List[str] = [
        "    {",
        "        archive_stats_t st;",
        "        const char *sources[%d] = {%s};" %
        (len(sources), ", ".join(cstr(s) for s in sources)),
        "        memset(&st, 0, sizeof(st));",
        "        esp_err_t rc = archive_create_zip(%s, sources, %d, &st);"
        % (cstr(archive_path), len(sources)),
        '        CHECK(%s, rc == %s);' % (cstr(p + ".rc"), expect),
        "        CHECK(%s, st.files == %d);" % (cstr(p + ".files"),
                                                int(case.get("expect_stats", {}).get("files", 0))),
        "        CHECK(%s, st.dirs == %d);" % (cstr(p + ".dirs"),
                                               int(case.get("expect_stats", {}).get("dirs", 0))),
        "        CHECK(%s, st.skipped == %d);" % (cstr(p + ".skipped"),
                                                 int(case.get("expect_stats", {}).get("skipped", 0))),
        "    }",
    ]
    return body


def build_archive_harness(data: Dict[str, Any], work: Path, block: str,
                          paths: List[str]) -> Path:
    lines = [
        '#include "archive.h"',
        '#include "zip_writer.h"',
        '#include "p4minishell_config.h"',
        '#include "esp_log.h"',
        '#include <sys/stat.h>',
        '#include <dirent.h>',
        '#define ARCHIVE_TAG "archive"',
        COMMON_C,
        block,
        "",
    ]
    body: List[str] = []
    for idx, (case, path) in enumerate(zip(data["cases"], paths)):
        body += archive_case(idx, case, path)
    src = work / "archive_harness.c"
    src.write_text(finish_harness(data["tag"], lines, body), encoding="utf-8", newline="\n")
    return src


def run_archive(data: Dict[str, Any], cc: str, work: Path,
                overrides: Dict[str, str] | None) -> int:
    src_text = (overrides or {}).get("archive.c")
    if src_text is None:
        src_text = (ARCHIVE_DIR / "archive.c").read_text(encoding="utf-8")
    block = extract_block(src_text, ZIP_BEGIN, ZIP_END)
    sources = prepare_sources(work, ARCHIVE_SRCS, overrides)

    cases = data["cases"]
    paths: List[str] = []
    file_root = work / "inputs"
    file_root.mkdir(parents=True, exist_ok=True)
    for idx, case in enumerate(cases):
        case_dir = file_root / ("case%d" % idx)
        case_dir.mkdir(parents=True, exist_ok=True)
        for rel, content in case.get("files", {}).items():
            target = case_dir / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8", newline="\n")
        archive = case_dir / case["archive"]
        # Forward slashes match the VFS layout contract and keep the C-side
        # basename logic correct on Windows as well as on the device.
        paths.append(archive.as_posix())
        case["_sources"] = [(case_dir / s).as_posix() for s in case["sources"]]

    # The harness needs the resolved source paths, not the relative names.
    patched = copy.deepcopy(data)
    for case, resolved in zip(patched["cases"], [c["_sources"] for c in cases]):
        case["sources"] = resolved

    harness = build_archive_harness(patched, work, block, paths)
    raw, rc = compile_and_run(
        sources + [harness],
        [ARCHIVE_DIR, STRUTIL_DIR / "include", ZIP_DIR / "include"],
        cc, work, "archive")
    count, _ = parse_output(raw, rc, int(data.get("min_checks", 0)))

    # Independent read-back oracle: Python's zipfile, never a second firmware
    # ZIP reader. A CRC mismatch raises BadZipFile and makes the gate red.
    for case, archive in zip(cases, paths):
        ap = Path(archive)
        if case.get("expect_no_archive"):
            if ap.exists():
                raise GateError("%s: archive published despite explicit refusal" % case["name"])
            continue
        if not ap.is_file():
            raise GateError("%s: no archive produced" % case["name"])
        payload_map: Dict[str, bytes] = {}
        for rel, content in case.get("files", {}).items():
            payload_map[rel] = content.encode("utf-8")
            payload_map[Path(rel).name] = content.encode("utf-8")
        with zipfile.ZipFile(ap, "r") as zf:
            names = sorted(zf.namelist())
            want = sorted(e["path"] for e in case["expect_entries"])
            if names != want:
                raise GateError("%s: entry names %s != %s" % (case["name"], names, want))
            for entry in case["expect_entries"]:
                payload = zf.read(entry["path"])  # validates the stored CRC-32
                if len(payload) != int(entry["size"]):
                    raise GateError("%s: %s size %d != %d"
                                    % (case["name"], entry["path"], len(payload), entry["size"]))
                expected = payload_map.get(entry["path"])
                if expected is not None and payload != expected:
                    raise GateError("%s: %s payload differs from fixture"
                                    % (case["name"], entry["path"]))
        # Reject a stale size expectation in the fixture itself.
    return count


# ---------------------------------------------------------------------------
# math_disp harness
# ---------------------------------------------------------------------------

def math_tree(spec: Dict[str, Any], counter: List[int], indent: str) -> Tuple[str, List[str]]:
    idx = counter[0]
    counter[0] += 1
    var = "n%d" % idx
    op = spec["op"]
    out: List[str] = []
    if op == "int":
        out.append("%smath_disp_node_t *%s = math_disp_node_new_int(e, %d);" %
                   (indent, var, int(spec["value"])))
    elif op == "number":
        out.append("%smath_disp_node_t *%s = math_disp_node_new_number(e, %s);" %
                   (indent, var, repr(float(spec["value"]))))
    elif op == "var":
        out.append("%smath_disp_node_t *%s = math_disp_node_new_variable(e, %s);" %
                   (indent, var, cstr(spec["name"])))
    elif op == "text":
        out.append("%smath_disp_node_t *%s = math_disp_pool_alloc(e);" % (indent, var))
        out.append("%s%s->type = MATH_DISP_NODE_TEXT;" % (indent, var))
        out.append("%s%s->value.type = MATH_DISP_VAL_STRING;" % (indent, var))
        out.append("%s%s->value.v.str = strdup(%s);" % (indent, var, cstr(spec["text"])))
    elif op in ("binary", "frac"):
        lname, lcode = math_tree(spec["left"] if op == "binary" else spec["num"], counter, indent)
        rname, rcode = math_tree(spec["right"] if op == "binary" else spec["den"], counter, indent)
        out += lcode + rcode
        typ = "MATH_DISP_NODE_FRAC" if op == "frac" else spec["type"]
        out.append("%smath_disp_node_t *%s = math_disp_node_new_binary(e, %s, %s, %s);"
                   % (indent, var, typ, lname, rname))
    elif op in ("unary", "func"):
        cname, ccode = math_tree(spec["child"], counter, indent)
        out += ccode
        typ = spec["type"]
        out.append("%smath_disp_node_t *%s = math_disp_node_new_unary(e, %s, %s);"
                   % (indent, var, typ, cname))
    elif op == "root":
        iname, icode = math_tree(spec["index"], counter, indent)
        rname, rcode = math_tree(spec["rad"], counter, indent)
        out += icode + rcode
        out.append("%smath_disp_node_t *%s = math_disp_node_new_binary(e, MATH_DISP_NODE_ROOT, %s, %s);"
                   % (indent, var, iname, rname))
    else:
        raise GateError("unknown math tree op: %s" % op)
    return var, out


def math_case(idx: int, case: Dict[str, Any]) -> List[str]:
    p = "math%d" % idx
    counter = [0]
    root, code = math_tree(case["tree"], counter, "        ")
    body = [
        "    {",
        "        math_disp_expr_t *e = math_disp_expr_new();",
        '        CHECK(%s, e != NULL);' % cstr(p + ".new"),
    ] + code + [
        "        e->root = %s;" % root,
        "        math_disp_layout(e);",
        "        char out[8192];",
        "        memset(out, 0, sizeof(out));",
        "        size_t len = 0;",
        "        math_disp_render_ansi(e, out, sizeof(out), &len);",
        '        CHECK(%s, len > 0 && len < sizeof(out));' % cstr(p + ".len"),
        '        CHECK(%s, out[len] == \'\\0\');' % cstr(p + ".terminated"),
    ]
    for i, want in enumerate(case.get("expect", [])):
        body.append('        CHECK(%s, strstr(out, %s) != NULL);'
                    % (cstr(p + ".has%d" % i), cstr(want)))
    for i, want in enumerate(case.get("forbid", [])):
        body.append('        CHECK(%s, strstr(out, %s) == NULL);'
                    % (cstr(p + ".not%d" % i), cstr(want)))
    body += ["        math_disp_expr_free(e);", "    }"]
    return body


def lvgl_harness(tag: str) -> str:
    return "\n".join([
        "/* GENERATED by tools/host_stubs_gate.py - do not edit. */",
        '#include "math_disp.h"',
        '#include "esp_log.h"',
        "#include <stdio.h>",
        "#include <string.h>",
        "#include <stdbool.h>",
        COMMON_C,
        "int main(void)",
        "{",
        '    printf("' + BEGIN + ' tag=' + tag + '\\n");',
        "    unsigned char canvas[8] = {1,2,3,4,5,6,7,8};",
        "    unsigned char before[8];",
        "    memcpy(before, canvas, sizeof(canvas));",
        "    math_disp_render_lvgl(NULL, canvas, 0, 0, 4, 4);",
        '    CHECK("lvgl.honest_error", host_stub_log_errors == 1);',
        '    CHECK("lvgl.no_canvas_write", memcmp(before, canvas, sizeof(canvas)) == 0);',
        '    printf("' + SUMMARY + ' checks=%d fail=%d\\n", s_checks, s_failures);',
        '    printf("' + END + '\\n");',
        "    return s_failures == 0 ? 0 : 1;",
        "}",
        "",
    ])


def build_math_harnesses(data: Dict[str, Any], work: Path) -> Tuple[Path, Path]:
    lines = ['#include "math_disp.h"', '#include "calc.h"', COMMON_C, ""]
    body: List[str] = []
    for idx, case in enumerate(data["cases"]):
        body += math_case(idx, case)
    ansi = work / "math_ansi_harness.c"
    ansi.write_text(finish_harness(data["tag"], lines, body), encoding="utf-8", newline="\n")
    lvgl = work / "math_lvgl_harness.c"
    lvgl.write_text(lvgl_harness(data["tag"]), encoding="utf-8", newline="\n")
    return ansi, lvgl


def run_math(data: Dict[str, Any], cc: str, work: Path,
             overrides: Dict[str, str] | None) -> int:
    sources = prepare_sources(work, MATH_SRCS, overrides)
    stub_calc = work / "stubs" / "stub_calc.c"
    ansi, lvgl = build_math_harnesses(data, work)
    inc = [MATH_DIR / "include"]
    raw, rc = compile_and_run(sources + [stub_calc, ansi], inc, cc, work, "math_ansi")
    count, _ = parse_output(raw, rc, int(data.get("min_checks", 0)))
    raw2, rc2 = compile_and_run(sources + [stub_calc, lvgl], inc, cc, work, "math_lvgl",
                               defines=("-DCONFIG_LVGL",))
    count2, _ = parse_output(raw2, rc2, 2)
    return count + count2


# ---------------------------------------------------------------------------
# Driver / self-test
# ---------------------------------------------------------------------------

def read_sources_for_audit(overrides: Dict[str, str] | None = None) -> Dict[str, str]:
    paths = {
        "archive.c": ARCHIVE_DIR / "archive.c",
        "cas_series.c": CAS_DIR / "src" / "cas_series.c",
        "cas_solve.c": CAS_DIR / "src" / "cas_solve.c",
        "cas.c": CAS_DIR / "src" / "cas.c",
        "math_disp_render.c": MATH_DIR / "src" / "math_disp_render.c",
    }
    out: Dict[str, str] = {}
    for name, path in paths.items():
        if not path.is_file():
            raise GateError("source is missing: %s" % path)
        text = (overrides or {}).get(name)
        out[name] = path.read_text(encoding="utf-8") if text is None else text
    return out


def run_gate(cc: str, overrides: Dict[str, str] | None = None,
             fixtures: Dict[str, Dict[str, Any]] | None = None) -> int:
    problems = audit_wiring(read_sources_for_audit(overrides))
    if problems:
        raise GateError("wiring audit failed: " + "; ".join(problems))
    fx = fixtures or {
        "cas": load_fixture(CAS_FIX),
        "archive": load_fixture(ARCHIVE_FIX),
        "math": load_fixture(MATH_FIX),
    }
    total = 0
    with tempfile.TemporaryDirectory(prefix="stubs-gate-") as tmp:
        work = Path(tmp)
        write_stubs(work)
        total += run_cas(fx["cas"], cc, work, overrides)
        total += run_archive(fx["archive"], cc, work, overrides)
        total += run_math(fx["math"], cc, work, overrides)
    return total


def self_test(cc: str) -> int:
    """Red canaries: each mutation must make the gate fail, never silently pass."""
    canaries = 0
    fixtures = {
        "cas": load_fixture(CAS_FIX),
        "archive": load_fixture(ARCHIVE_FIX),
        "math": load_fixture(MATH_FIX),
    }

    # 1. Stale numeric baseline: the gate must reject the old expected value.
    stale = copy.deepcopy(fixtures)
    stale["cas"]["cases"][6]["expect"] = 999.0
    try:
        run_gate(cc, fixtures=stale)
    except GateError:
        canaries += 1
    else:
        raise GateError("stale series baseline canary went green")

    # 2. Reverted stub: a placeholder return must be caught by the real code.
    src = (CAS_DIR / "src" / "cas.c").read_text(encoding="utf-8")
    broken = src.replace("int cas_from_string(cas_expr_t *expr, const char *str)\n{",
                         "int cas_from_string(cas_expr_t *expr, const char *str)\n{\n"
                         "    (void)expr; (void)str; return -1;", 1)
    if broken == src:
        raise GateError("could not build the reverted-stub canary")
    try:
        run_gate(cc, overrides={"cas.c": broken}, fixtures=fixtures)
    except GateError:
        canaries += 1
    else:
        raise GateError("reverted cas_from_string canary went green")

    # 3. False green: a summary that disagrees with its checks is rejected.
    raw = (BEGIN + " tag=canary\n"
           "stub.check tautology ok\n"
           "stub.check tautology ok\n" +
           SUMMARY + " checks=1 fail=0\n" + END + "\n")
    try:
        parse_output(raw, 0, 1)
    except GateError:
        canaries += 1
    else:
        raise GateError("false-green canary went green")

    # 4. One-owner audit: removing the zip_writer delegation must be caught.
    archive = (ARCHIVE_DIR / "archive.c").read_text(encoding="utf-8")
    no_writer = archive.replace("zip_writer_create(tmp, &writer)",
                                "zip_writer_create_absent(tmp, &writer)", 1)
    if no_writer == archive:
        raise GateError("could not build the one-owner canary")
    problems = audit_wiring(read_sources_for_audit({"archive.c": no_writer}))
    if not problems:
        raise GateError("one-owner audit canary went green")
    canaries += 1

    # 5. LVGL honesty canary: an empty LVGL body must fail the refusal check.
    render = (MATH_DIR / "src" / "math_disp_render.c").read_text(encoding="utf-8")
    fake = render.replace("ESP_LOGE(\"math_disp\",\n             \"math_disp_render_lvgl:",
                          "/* removed */ ESP_LOGD(\"math_disp\",\n             \"math_disp_render_lvgl:", 1)
    if fake == render:
        raise GateError("could not build the LVGL honesty canary")
    try:
        run_gate(cc, overrides={"math_disp_render.c": fake}, fixtures=fixtures)
    except GateError:
        canaries += 1
    else:
        raise GateError("LVGL fake-success canary went green")

    print("host_stubs_gate self-test: PASS (%d canaries)" % canaries)
    return canaries


def main(argv: List[str]) -> int:
    parser = argparse.ArgumentParser(description="host stub-removal pre-gate")
    parser.add_argument("--check", action="store_true", help="verify (default)")
    parser.add_argument("--cc", default=os.environ.get("CC") or
                        shutil.which("gcc") or shutil.which("cc") or "gcc",
                        help="C compiler for the real-code harnesses")
    parser.add_argument("--self-test", action="store_true",
                        help="run red canaries, no board")
    args = parser.parse_args(argv)
    try:
        if args.self_test:
            self_test(args.cc)
            return 0
        count = run_gate(args.cc)
        print("host_stubs_gate: PASS (%d checks, no board sign-off)" % count)
        return 0
    except GateError as exc:
        print("host_stubs_gate: FAIL (%s)" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
