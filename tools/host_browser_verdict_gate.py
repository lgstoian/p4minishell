#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_browser_verdict_gate.py - host proof of the 12 `browser.open.*` lines.

Compiles the REAL header-only formatter (`components/command/browser_verdict.h`)
with a tiny sink main, then asserts the exact verdict contract: clean open,
explicit failure, cap bits, image outcomes and no blank-success green. No HTTP,
no board, no firmware build required.

Usage:
    python tools/host_browser_verdict_gate.py --check
    python tools/host_browser_verdict_gate.py --self-test
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER_DIRS = (
    os.path.join(ROOT, "components", "browser", "include"),
    os.path.join(ROOT, "components", "markdown"),
)

C_MAIN = r'''
#include "browser_verdict.h"
#include <string.h>

static void emit_line(void *ctx, const char *line)
{
    (void)ctx;
    printf("%s\n", line);
}

int main(void)
{
    browser_open_report_t r;
    memset(&r, 0, sizeof(r));
    r.request_url = "http://example.org/a";
    r.effective_url = "https://example.org/a";
    r.status = 200;
    r.mime = "text/html";
    r.charset = "utf-8";
    r.bytes = 1024;
    r.cap = 4194304;
    r.redirects = 1;
    r.renderable = 120;
    r.caps = 0;
    r.images = 2;
    r.images_ok = 1;
    r.images_missing = 1;
    r.ms = 250;
    r.ok = true;
    browser_verdict_emit(&r, emit_line, NULL);

    printf("---FAIL---\n");
    memset(&r, 0, sizeof(r));
    r.request_url = "https://example.org/big";
    r.effective_url = "https://example.org/big";
    r.status = 200;
    r.mime = "text/html";
    r.charset = "utf-8";
    r.bytes = 5000000;
    r.cap = 4194304;
    r.renderable = 0;
    r.caps = BROWSER_CAP_BODY | BROWSER_CAP_CSS_RULE;
    r.ok = false;
    r.reason = "body over cap";
    browser_verdict_emit(&r, emit_line, NULL);
    return 0;
}
'''

KEYS = (
    "browser.open.request=", "browser.open.effective=", "browser.open.status=",
    "browser.open.mime=", "browser.open.charset=", "browser.open.bytes=",
    "browser.open.redirects=", "browser.open.renderable=", "browser.open.caps=",
    "browser.open.images=", "browser.open.ms=", "browser.open.verdict=",
)


def check_output(text: str) -> list:
    """Return contract violations; empty means both opens are honest."""
    errors = []
    parts = text.split("---FAIL---")
    if len(parts) != 2:
        return ["missing clean/fail separator"]
    clean, fail = parts
    for label, block in (("clean", clean), ("fail", fail)):
        lines = [ln for ln in block.splitlines() if ln.startswith("browser.open.")]
        if len(lines) != len(KEYS):
            errors.append("%s open emitted %d lines, expected %d"
                          % (label, len(lines), len(KEYS)))
        for key in KEYS:
            if sum(1 for ln in lines if ln.startswith(key)) != 1:
                errors.append("%s open missing/duplicate %s" % (label, key))
    if "browser.open.caps=none" not in clean:
        errors.append("clean open must report caps=none")
    if "browser.open.verdict=ok" not in clean:
        errors.append("clean open must report verdict=ok")
    if "browser.open.caps=body_cap,css_rule_cap" not in fail:
        errors.append("fail open must report both cap bits in order")
    if "browser.open.verdict=fail:body over cap" not in fail:
        errors.append("fail open must carry a non-empty reason")
    if "browser.open.verdict=ok" in fail:
        errors.append("zero-renderable open reported green")
    return errors


def build_and_run() -> str:
    cc = os.environ.get("CC", "gcc")
    with tempfile.TemporaryDirectory(prefix="p4-browser-verdict-") as tmp:
        src = os.path.join(tmp, "verdict_main.c")
        exe = os.path.join(tmp, "verdict_main")
        with open(src, "w", encoding="utf-8") as fh:
            fh.write(C_MAIN)
        cmd = [cc, "-std=c11", "-Wall", "-Wextra", "-Werror"]
        html_read = os.path.join(ROOT, "components", "markdown", "html_read.c")
        cmd += ["-I" + p for p in HEADER_DIRS] + [src, html_read, "-o", exe]
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode:
            raise RuntimeError("compile failed: " + (proc.stderr or proc.stdout))
        proc = subprocess.run([exe], capture_output=True, text=True)
        if proc.returncode:
            raise RuntimeError("formatting harness failed: " + proc.stderr)
        return proc.stdout


def check() -> int:
    try:
        output = build_and_run()
    except RuntimeError as exc:
        print("browser verdict gate: " + str(exc))
        return 1
    errors = check_output(output)
    for item in errors:
        print("browser verdict gate: " + item)
    if not errors:
        # Print the two verdict lines for the evidence trail.
        for line in output.splitlines():
            if line.startswith("browser.open.verdict="):
                print("  " + line)
    print("browser verdict gate: %s (12 lines x 2 opens)"
          % ("FAIL" if errors else "PASS"))
    return 1 if errors else 0


def self_test() -> int:
    good = "\n".join(k + "x" for k in KEYS) + "\n---FAIL---\n" + \
           "\n".join(k + "x" for k in KEYS) + "\n"
    good = good.replace("browser.open.caps=x", "browser.open.caps=none", 1)
    good = good.replace("browser.open.verdict=x", "browser.open.verdict=ok", 1)
    good = good.replace("browser.open.caps=x", "browser.open.caps=body_cap,css_rule_cap", 1)
    good = good.replace("browser.open.verdict=x", "browser.open.verdict=fail:body over cap", 1)
    cases = [
        ("clean contract accepted", good, True),
        ("missing line rejected", good.replace("browser.open.ms=x\n", ""), False),
        ("duplicate line rejected",
         good.replace("browser.open.ms=x\n", "browser.open.ms=x\nbrowser.open.ms=x\n"), False),
        ("blank success rejected",
         good.replace("browser.open.verdict=fail:body over cap", "browser.open.verdict=ok"), False),
        ("missing reason rejected",
         good.replace("browser.open.verdict=fail:body over cap", "browser.open.verdict=fail:"), False),
        ("cap order rejected",
         good.replace("browser.open.caps=body_cap,css_rule_cap", "browser.open.caps=css_rule_cap,body_cap"), False),
    ]
    bad = 0
    for name, text, expect_clean in cases:
        errors = check_output(text)
        ok = (not errors) if expect_clean else bool(errors)
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        bad += 0 if ok else 1
    print("browser verdict self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(cases)))
    return 1 if bad else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main())
