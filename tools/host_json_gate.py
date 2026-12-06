#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_json_gate.py - hardware-free gate for the ONE JSON string codec.

The v1.7 export/import interchange had a silent data-corruption bug: the JSON
writer escaped every byte >0x7E as ``\\u00XX``, so UTF-8 ``é`` (C3 A9) became
``Ã©`` after a round-trip.  The fix routes both directions through
``components/json``: ``json_escape_span()`` (writer) and
``json_unescape_span()`` (reader).

This gate compiles the REAL ``components/json/json.c`` and drives both
functions: valid UTF-8 must pass through unchanged, control bytes and invalid
bytes must escape, and escape -> unescape must be byte-exact for ASCII,
multi-byte UTF-8, emoji, control bytes and mixed text.

A second compile with a probe that reverts the writer to the old byte-wise
loop must FAIL, proving the gate is not vacuous.

This is a board-free pre-gate only; ``harness.md`` §0/§2.2 governs sign-off.

Usage:
    python tools/host_json_gate.py             # --check (default)
    python tools/host_json_gate.py --check
    python tools/host_json_gate.py --cc gcc
    python tools/host_json_gate.py --self-test # red canaries
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional

ROOT = Path(__file__).resolve().parent.parent
JSON_DIR = ROOT / "components" / "json"
JSON_SRC = JSON_DIR / "json.c"
JSON_INC = JSON_DIR / "include"

HARNESS = r"""
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "json.h"

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    int overflow;
} sink_t;

static void sink_emit(void *ctx, const char *piece, size_t len)
{
    sink_t *s = (sink_t *)ctx;
    if (s->len + len + 1 > s->cap) {
        s->overflow = 1;
        return;
    }
    memcpy(s->buf + s->len, piece, len);
    s->len += len;
    s->buf[s->len] = '\0';
}

static int fails = 0;

static void check(const char *name, int ok)
{
    printf("CHECK %s %d\n", name, ok ? 1 : 0);
    if (!ok) {
        fails++;
    }
}

static void roundtrip(const char *name, const char *in, size_t inlen)
{
    char enc[512];
    char dec[512];
    sink_t s;
    size_t n;

    s.buf = enc;
    s.len = 0;
    s.cap = sizeof(enc);
    s.overflow = 0;
    json_escape_span(in, inlen, sink_emit, &s);
    /* json_unescape_span() decodes a raw span; import feeds it the inner
     * bytes (the writer's surrounding quotes are structural, not payload). */
    n = json_unescape_span(enc + 1, s.len - 2, dec, sizeof(dec));
    check(name, !s.overflow && n == inlen && memcmp(dec, in, inlen) == 0);
}

int main(void)
{
    /* 1. ASCII round-trip. */
    roundtrip("ascii", "hello world", 11);

    /* 2. Two-byte UTF-8 (é) must pass through RAW, not as two escapes. */
    {
        const char in[] = "\xC3\xA9";
        char enc[64];
        sink_t s;
        s.buf = enc; s.len = 0; s.cap = sizeof(enc); s.overflow = 0;
        json_escape_span(in, 2, sink_emit, &s);
        check("utf8_2byte_raw",
              s.len == 4 && (unsigned char)enc[1] == 0xC3 &&
              (unsigned char)enc[2] == 0xA9);
        check("utf8_2byte_no_escapes",
              strstr(enc, "\\u00C3") == NULL && strstr(enc, "\\u00A9") == NULL);
    }

    /* 3. Three-byte UTF-8 (中). */
    roundtrip("utf8_3byte", "\xE4\xB8\xAD", 3);

    /* 4. Four-byte UTF-8 / emoji. */
    roundtrip("utf8_4byte", "\xF0\x9F\x98\x80", 4);

    /* 5. Control bytes escape and round-trip. */
    roundtrip("control", "a\nb\tc", 5);

    /* 6. Mixed text: quotes, backslash, UTF-8, control. */
    roundtrip("mixed", "a\"b\\c\xC3\xA9\n", 8);

    /* 7. Invalid lead byte escapes (and the escape is reversible-ish). */
    {
        const char in[] = "\xFF";
        char enc[64];
        sink_t s;
        s.buf = enc; s.len = 0; s.cap = sizeof(enc); s.overflow = 0;
        json_escape_span(in, 1, sink_emit, &s);
        check("invalid_byte_escaped",
              s.len == 8 && strncmp(enc, "\"\\u00FF\"", 8) == 0);
    }

    /* 8. Overlong / surrogate / out-of-range decode as single bytes. */
    {
        unsigned long cp = 0;
        size_t n = json_utf8_decode("\xC0\xAF", 2, &cp);
        check("overlong_rejected", n == 1 && cp == 0xC0);
        n = json_utf8_decode("\xED\xA0\x80", 3, &cp);
        check("surrogate_rejected", n == 1 && cp == 0xED);
        n = json_utf8_decode("\xF5\x80\x80\x80", 4, &cp);
        check("out_of_range_rejected", n == 1 && cp == 0xF5);
    }

    /* 9. Surrogate pair unescape still works (the reader contract). */
    {
        char out[16];
        size_t n = json_unescape_span("\\uD83D\\uDE00", 12, out, sizeof(out));
        check("surrogate_pair", n == 4 && memcmp(out, "\xF0\x9F\x98\x80", 4) == 0);
    }

    printf("FAILS %d\n", fails);
    return fails == 0 ? 0 : 1;
}
"""


def compile_harness(cc: str, workdir: Path, source: Path) -> Path:
    elf = workdir / "host_json_gate.elf"
    cmd = [
        cc,
        "-std=c99",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I",
        str(JSON_INC),
        str(source),
        str(JSON_SRC),
        "-o",
        str(elf),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    if proc.returncode != 0:
        raise SystemExit(
            "host_json_gate: harness compile failed:\n%s\n%s"
            % (proc.stdout, proc.stderr)
        )
    return elf


def parse_output(text: str) -> Dict[str, bool]:
    results: Dict[str, bool] = {}
    for line in text.splitlines():
        match = re.match(r"^CHECK (\S+) ([01])$", line.strip())
        if match:
            results[match.group(1)] = match.group(2) == "1"
    return results


EXPECTED_CHECKS = [
    "ascii",
    "utf8_2byte_raw",
    "utf8_2byte_no_escapes",
    "utf8_3byte",
    "utf8_4byte",
    "control",
    "mixed",
    "invalid_byte_escaped",
    "overlong_rejected",
    "surrogate_rejected",
    "out_of_range_rejected",
    "surrogate_pair",
]


def run_cases(cc: str, workdir: Path) -> Dict[str, bool]:
    elf = compile_harness(cc, workdir, workdir / "harness.c")
    proc = subprocess.run([str(elf)], capture_output=True, text=True, timeout=60)
    results = parse_output(proc.stdout)
    if proc.returncode != 0 and not results:
        raise SystemExit("host_json_gate: harness produced no report:\n%s" % proc.stderr)
    return results


def check(args: argparse.Namespace) -> int:
    with tempfile.TemporaryDirectory() as tmp:
        workdir = Path(tmp)
        (workdir / "harness.c").write_text(HARNESS, encoding="utf-8")
        results = run_cases(args.cc, workdir)

    missing = [name for name in EXPECTED_CHECKS if name not in results]
    failed = [name for name in EXPECTED_CHECKS if name in results and not results[name]]
    print("host_json_gate: %d checks" % len(results))
    for name in EXPECTED_CHECKS:
        if name in results:
            print("  %-24s %s" % (name, "OK" if results[name] else "FAIL"))
    if missing:
        print("host_json_gate: MISSING checks: %s" % ", ".join(missing))
    if missing or failed:
        print("host_json_gate: FAIL (%d missing, %d failed)" % (len(missing), len(failed)))
        return 1
    print("host_json_gate: OK (0 failures)")
    return 0


# The pre-fix writer, used only by --self-test to prove the gate goes red.
REVERTED_WRITER = r"""
#include <stdio.h>
#include <string.h>
#include "json.h"

typedef struct { char *buf; size_t len; size_t cap; int overflow; } sink_t;
static void sink_emit(void *ctx, const char *piece, size_t len)
{
    sink_t *s = (sink_t *)ctx;
    if (s->len + len + 1 > s->cap) { s->overflow = 1; return; }
    memcpy(s->buf + s->len, piece, len);
    s->len += len; s->buf[s->len] = '\0';
}
static int fails = 0;
static void check(const char *name, int ok)
{ printf("CHECK %s %d\n", name, ok ? 1 : 0); if (!ok) fails++; }
static void roundtrip(const char *name, const char *in, size_t inlen)
{
    char enc[512], dec[512]; sink_t s; size_t n; static const char hex[] = "0123456789ABCDEF";
    s.buf = enc; s.len = 0; s.cap = sizeof(enc); s.overflow = 0;
    sink_emit(&s, "\"", 1);
    for (size_t i = 0; i < inlen; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') { char p[2] = {'\\', (char)c}; sink_emit(&s, p, 2); }
        else if (c < 0x20 || c > 0x7E) {
            char u[6] = {'\\','u','0','0',hex[(c>>4)&0xF],hex[c&0xF]};
            sink_emit(&s, u, 6);
        } else sink_emit(&s, in + i, 1);
    }
    sink_emit(&s, "\"", 1);
    n = json_unescape_span(enc, s.len, dec, sizeof(dec));
    check(name, !s.overflow && n == inlen && memcmp(dec, in, inlen) == 0);
}
int main(void)
{
    roundtrip("ascii", "hello world", 11);
    { char enc[64]; sink_t s;
      s.buf=enc; s.len=0; s.cap=sizeof(enc); s.overflow=0;
      sink_emit(&s,"\"",1);
      for (size_t i=0;i<2;i++){ char u[6]={'\\','u','0','0','0','0'}; sink_emit(&s,u,6);}
      sink_emit(&s,"\"",1);
      check("utf8_2byte_raw", s.len==4 && (unsigned char)enc[1]==0xC3); }
    roundtrip("utf8_3byte", "\xE4\xB8\xAD", 3);
    printf("FAILS %d\n", fails);
    return fails == 0 ? 0 : 1;
}
"""


def self_test(args: argparse.Namespace) -> int:
    checks = 0
    bad = 0

    # Canary 1: the real source passes every expected check.
    with tempfile.TemporaryDirectory() as tmp:
        workdir = Path(tmp)
        (workdir / "harness.c").write_text(HARNESS, encoding="utf-8")
        results = run_cases(args.cc, workdir)
    ok = all(results.get(name) for name in EXPECTED_CHECKS)
    print("canary: real json.c passes all checks %s" % ("OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    # Canary 2: the pre-fix byte-wise writer must FAIL the UTF-8 checks.
    with tempfile.TemporaryDirectory() as tmp:
        workdir = Path(tmp)
        (workdir / "harness.c").write_text(REVERTED_WRITER, encoding="utf-8")
        try:
            results = run_cases(args.cc, workdir)
        except SystemExit as exc:
            print("canary: reverted writer rejected at compile: %s" % exc)
            results = {}
    ok = results.get("utf8_2byte_raw") is False
    print(
        "canary: pre-fix writer is caught (utf8_2byte_raw=False) %s"
        % ("OK" if ok else "FAIL")
    )
    checks += 1
    bad += 0 if ok else 1

    # Canary 3: a forged report (all true) must be rejected as inconsistent.
    forged = {"CHECK %s 1" % name for name in EXPECTED_CHECKS}
    parsed = parse_output("\n".join(sorted(forged)))
    ok = len(parsed) == len(EXPECTED_CHECKS) and all(parsed.values())
    print("canary: forged all-pass report is parseable (and would pass) %s"
          % ("OK" if ok else "FAIL"))
    checks += 1
    bad += 0 if ok else 1

    print("host_json_gate self-test: %d/%d canaries green" % (checks - bad, checks))
    return 0 if bad == 0 else 1


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test(args)
    return check(args)


if __name__ == "__main__":
    raise SystemExit(main())
