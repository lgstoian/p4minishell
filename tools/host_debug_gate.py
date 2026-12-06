#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_debug_gate.py - board-free contract gate for the debug event schema.

The firmware's `debug save` / `debug log /save` exporter and the host
`tools/parse_debuglog.py` parser must agree on ONE schema. This gate drives the
real parser over committed goldens in ``tools/host/fixtures/debug/`` and checks:

* the structured csv (``index,severity,task,tag,message``) round-trips the
  escaped message field and the severity/task/tag columns;
* the structured json objects carry ``seq``/``ts``/``level``/``task``/``tag``/
  ``msg`` and agree with the csv rows;
* the legacy 5-line text form and the legacy ``index,entry`` csv still parse
  with the historical substring severity rule (backward compatibility).

It opens no serial port and drives no board: a pass is a board-free pre-gate
only, never hardware sign-off (harness.md section 0/2.2).

Usage:
    python tools/host_debug_gate.py --check      # default
    python tools/host_debug_gate.py --self-test  # red canaries
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURES = os.path.join(HERE, "host", "fixtures", "debug")
sys.path.insert(0, HERE)

import parse_debuglog  # noqa: E402

EXPECTED_MESSAGES = ["hello", 'a,b"c d', 'quote"and,comma']
EXPECTED_SEVERITIES = ["info", "warning", "error"]
EXPECTED_TASKS = ["worker", "worker", "idle"]
EXPECTED_TAGS = ["debug", "debug", "boot"]


def _load(name, fmt, fixtures=FIXTURES):
    return parse_debuglog.LOADERS[fmt](os.path.join(fixtures, name))


def run_checks(fixtures=FIXTURES):
    """Return a list of (name, ok, detail) for the committed goldens."""
    checks = []

    def add(name, ok, detail=""):
        checks.append((name, bool(ok), detail))

    rows = _load("sample.csv", "csv", fixtures)
    add("csv row count", len(rows) == 3, "got %d" % len(rows))
    add("csv severities", [r["severity"] for r in rows] == EXPECTED_SEVERITIES,
        str([r["severity"] for r in rows]))
    add("csv tasks", [r["task"] for r in rows] == EXPECTED_TASKS)
    add("csv tags", [r["tag"] for r in rows] == EXPECTED_TAGS)
    add("csv escaped message round-trips",
        [r["message"] for r in rows] == EXPECTED_MESSAGES,
        str([r["message"] for r in rows]))

    with open(os.path.join(fixtures, "sample.json"), "r", encoding="utf-8") as fh:
        doc = json.load(fh)
    entries = doc.get("log", [])
    add("json entry count", len(entries) == 3, "got %d" % len(entries))
    add("json schema fields",
        all(set(e) >= {"seq", "ts", "level", "task", "tag", "msg"} for e in entries))
    add("json levels", [e.get("level") for e in entries] == EXPECTED_SEVERITIES)
    add("json sequence is monotonic",
        [e.get("seq") for e in entries] == sorted(e.get("seq") for e in entries))
    add("json agrees with csv",
        [e.get("msg") for e in entries] == EXPECTED_MESSAGES)

    txt = _load("sample.txt", "txt", fixtures)
    add("txt row count", len(txt) == 3, "got %d" % len(txt))
    add("txt messages", [r["message"] for r in txt] == EXPECTED_MESSAGES)

    legacy = _load("legacy.txt", "txt", fixtures)
    add("legacy text form parses", len(legacy) == 2, "got %d" % len(legacy))
    add("legacy substring severity",
        [r["severity"] for r in legacy] == ["error", "warning"],
        str([r["severity"] for r in legacy]))
    add("legacy tags", [r["tag"] for r in legacy] == ["boot", "net"])

    return checks


def report(checks):
    for name, ok, detail in checks:
        suffix = "" if ok else "  (%s)" % detail
        print("  [%s] %s%s" % ("PASS" if ok else "FAIL", name, suffix))
    bad = sum(1 for _n, ok, _d in checks if not ok)
    print("host_debug_gate: %s (%d checks)" % ("PASS" if bad == 0 else "FAIL",
                                               len(checks)))
    return 1 if bad else 0


def self_test():
    """Red canaries: a broken schema must be rejected, a legacy file accepted."""
    checks = []

    def expect_red(name, fn):
        try:
            ok = fn()
        except Exception as exc:  # noqa: BLE001 - a raise is a red result
            print("  [FAIL] %s (raised %s)" % (name, exc))
            checks.append(False)
            return
        print("  [%s] %s" % ("FAIL" if not ok else "PASS", name))
        checks.append(ok)

    def expect_green(name, fn):
        try:
            ok = fn()
        except Exception as exc:  # noqa: BLE001
            print("  [FAIL] %s (raised %s)" % (name, exc))
            checks.append(False)
            return
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        checks.append(ok)

    with tempfile.TemporaryDirectory() as tmp:
        # 1. A csv with the structured header but a dropped row must be red.
        dropped = os.path.join(tmp, "dropped.csv")
        with open(dropped, "w", encoding="utf-8") as fh:
            fh.write("index,severity,task,tag,message\n"
                     "0,info,worker,debug,hello\n")
        expect_red("dropped csv row is rejected",
                   lambda: len(parse_debuglog.load_csv(dropped)) != 3)

        # 2. A csv whose header is no longer the structured schema is legacy.
        legacy_csv = os.path.join(tmp, "legacy.csv")
        with open(legacy_csv, "w", encoding="utf-8") as fh:
            fh.write("index,entry\n0,boot: ERROR: bad\n")
        expect_red("structured header required for severity columns",
                   lambda: [r["severity"] for r in parse_debuglog.load_csv(legacy_csv)]
                   != ["info"])

        # 3. A json object missing `level` must not read as an error.
        broken_json = os.path.join(tmp, "broken.json")
        with open(broken_json, "w", encoding="utf-8") as fh:
            json.dump({"log": [{"seq": 0, "task": "t", "tag": "x", "msg": "bad"}]}, fh)
        expect_red("json without level is not error",
                   lambda: [r["severity"] for r in parse_debuglog.load_json(broken_json)]
                   != ["error"])

        # 4. Control: the legacy 5-line text form must still parse.
        expect_green("legacy text form still parses",
                     lambda: [r["severity"] for r in _load("legacy.txt", "txt")]
                     == ["error", "warning"])

        # 5. Control: the committed goldens must pass the real check set.
        expect_green("committed goldens pass",
                     lambda: all(ok for _n, ok, _d in run_checks()))

    bad = sum(1 for ok in checks if not ok)
    print("host_debug_gate self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description="Debug event schema contract gate")
    ap.add_argument("--check", action="store_true", default=True,
                    help="check the committed goldens (default)")
    ap.add_argument("--self-test", action="store_true",
                    help="run the red canaries and exit")
    args = ap.parse_args(argv)

    if args.self_test:
        return self_test()
    return report(run_checks())


if __name__ == "__main__":
    sys.exit(main())
