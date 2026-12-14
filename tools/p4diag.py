#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""p4diag.py - thin CLI for the p4diag diagnostics package.

Usage:
    python tools/p4diag.py --port COM3 --list
    python tools/p4diag.py --port COM3 --probe panel
    python tools/p4diag.py --port COM3 --profile quick
    python tools/p4diag.py --port COM3 --profile full --out screenshots/diag/run
    python tools/p4diag.py --port COM3 --probe display --json
    python tools/p4diag.py --self-test

A board run is the on-target authority; the self-test is a board-free red
canary over the pure comparators/parsers (never hardware sign-off).
"""
from __future__ import annotations

import argparse
import json
import os
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

import p4diag  # noqa: E402


def _print_probe(result, as_json: bool) -> None:
    if as_json:
        print(json.dumps(p4diag.jsonable(result), indent=2))
        return
    print(result.get("summary", ""))
    for c in result.get("checks", []):
        tag = "PASS" if c.get("ok") else "FAIL"
        detail = ("  (%s)" % c.get("detail")) if c.get("detail") else ""
        print("  [%s] %s%s" % (tag, c.get("name"), detail))
    artifacts = result.get("artifacts") or []
    if artifacts:
        print("  artifacts (%d):" % len(artifacts))
        for path in artifacts:
            print("    " + path)


def _print_profile(report, as_json: bool) -> None:
    if as_json:
        print(json.dumps(p4diag.jsonable(report), indent=2))
        return
    print("profile=%s port=%s board=%s duration=%sms verdict=%s" % (
        report.get("profile"), report.get("port"), report.get("board"),
        report.get("duration_ms"), "PASS" if report.get("ok") else "FAIL"))
    for result in report.get("results", []):
        checks = result.get("checks", [])
        passed = sum(1 for c in checks if c.get("ok"))
        print("  [%s] %-8s %d/%d  %s" % (
            "PASS" if result.get("ok") else "FAIL",
            result.get("name"), passed, len(checks),
            result.get("summary", "")))
        for c in checks:
            if not c.get("ok"):
                print("        FAIL %s: %s" % (
                    c.get("name"), c.get("detail", "")))
    out_dir = report.get("artifacts_dir", "")
    print("artifacts_dir: %s" % out_dir)
    print("report: %s" % os.path.join(out_dir, "report.json"))
    print("        %s" % os.path.join(out_dir, "report.md"))


def main(argv=None) -> int:
    # Details may contain box-drawing/UTF-8 glyphs (TUI mirror checks): never
    # crash printing them on a cp1252 Windows console.
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:  # noqa: BLE001 - older/captured streams have no reconfigure
        pass
    ap = argparse.ArgumentParser(description="P4MiniShell board diagnostics")
    ap.add_argument("--port", help="serial port (default: harness resolution)")
    ap.add_argument("--probe", help="run one probe (%s)" %
                    ", ".join(p4diag.list_probes()))
    ap.add_argument("--profile", default="full",
                    choices=p4diag.list_profiles(),
                    help="profile to run when --probe is not given")
    ap.add_argument("--out", help="artifact/report directory")
    ap.add_argument("--json", action="store_true", help="print JSON")
    ap.add_argument("--list", action="store_true",
                    help="list probes and profiles and exit")
    ap.add_argument("--self-test", action="store_true",
                    help="run pure board-free canaries and exit")
    args = ap.parse_args(argv)

    if args.self_test:
        from p4diag.selftest import run_selftest
        return run_selftest(verbose=True)
    if args.list:
        if args.json:
            print(json.dumps(p4diag.jsonable({
                "probes": p4diag.list_probes(),
                "profiles": p4diag.PROFILES,
            }), indent=2))
        else:
            print("probes: " + ", ".join(p4diag.list_probes()))
            for name in p4diag.list_profiles():
                print("profile %-6s: %s" % (
                    name, ", ".join(p4diag.PROFILES[name])))
        return 0

    try:
        if args.probe:
            result = p4diag.run_probe(args.port, args.probe, out_dir=args.out)
            _print_probe(result, args.json)
            return 0 if result.get("ok") else 1
        report = p4diag.run_profile(args.port, args.profile, args.out)
        _print_profile(report, args.json)
        return 0 if report.get("ok") else 1
    except KeyboardInterrupt:
        print("p4diag: interrupted", file=sys.stderr)
        return 130
    except Exception as exc:  # noqa: BLE001 - CLI reports every failure
        print("p4diag: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
