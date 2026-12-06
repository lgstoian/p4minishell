#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""p4dbg.py - host-side driver for the firmware's integrated debugger.

This is a thin CLI over the ONE serial harness (:mod:`p4test.session`,
itself built on :mod:`shell_session`); it adds no serial code, no second
prompt matcher and no second panic table. Every command is a firmware `debug`
or `trace` verb, so the board stays the single implementation.

A board session is required for the live verbs (`log`, `mem`, `peek`, `poke`,
`disk`, `tasks`, `trace`, `snapshot`, `watch`). `replay`, `artifacts`,
`coredump` and `gdb` are host-side and don't need a board.

Usage:
    python tools/debug/p4dbg.py log [--follow] [--clear] [--bare]
    python tools/debug/p4dbg.py mem <addr> [len] [--bare]
    python tools/debug/p4dbg.py peek <addr> [--bare]
    python tools/debug/p4dbg.py poke <addr> <hex..>
    python tools/debug/p4dbg.py disk <lba> [count] [--bare]
    python tools/debug/p4dbg.py tasks [name|handle] [--bare]
    python tools/debug/p4dbg.py trace [/on|/off|/level L|/status]
    python tools/debug/p4dbg.py snapshot [--bare]
    python tools/debug/p4dbg.py watch <command> [--every S] [--count N]
    python tools/debug/p4dbg.py replay <export.[txt|csv|json]>
    python tools/debug/p4dbg.py artifacts [--build DIR]
    python tools/debug/p4dbg.py coredump [pull|decode <file>]
    python tools/debug/p4dbg.py gdb [--board BOARD]
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import time

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

from p4test.session import (  # noqa: E402
    DeviceSession,
    PanicError,
    P4Error,
    default_port,
    rst_cause_strings,
)

CONFIRM_WORD = b"YES"


# ---------------------------------------------------------------------------
# session helper
# ---------------------------------------------------------------------------
def open_session(port):
    return DeviceSession(port)


def run(dev, cmd, timeout=30.0, settle=0.2):
    try:
        return dev.run(cmd, timeout=timeout, settle=settle)
    except PanicError:
        raise
    except P4Error as exc:
        return "p4dbg: %s" % exc


# ---------------------------------------------------------------------------
# live verbs
# ---------------------------------------------------------------------------
def cmd_log(dev, args):
    if args.clear:
        print(run(dev, "debug log /clear"))
        return 0
    bare = " /b" if args.bare else ""
    if args.follow:
        seen = None
        try:
            while True:
                out = run(dev, "debug log" + bare, timeout=30)
                if out != seen:
                    print(out, end="" if out.endswith("\n") else "\n")
                    seen = out
                time.sleep(args.every)
        except KeyboardInterrupt:
            return 0
    print(run(dev, "debug log" + bare, timeout=30))
    return 0


def cmd_mem(dev, args):
    length = args.length if args.length is not None else 128
    print(run(dev, "debug mem %s %d%s" % (args.addr, length, " /b" if args.bare else "")))
    return 0


def cmd_peek(dev, args):
    print(run(dev, "debug peek %s%s" % (args.addr, " /b" if args.bare else "")))
    return 0


def cmd_poke(dev, args):
    """Drive `debug poke`, answering the YES confirmation like the suites do."""
    cmd = "debug poke %s %s" % (args.addr, " ".join(args.hex))
    dev.reset_input()
    dev.write_line(cmd)
    reply = dev.read_until(b"Type YES to continue:", 15)
    if b"Type YES to continue:" not in reply:
        print(reply.decode("utf-8", "replace"))
        return 1
    dev.write_line(CONFIRM_WORD.decode())
    out = dev.read_until(b"poked", 15)
    print(reply.decode("utf-8", "replace") + out.decode("utf-8", "replace"))
    return 0


def cmd_disk(dev, args):
    count = args.count if args.count is not None else 1
    print(run(dev, "debug disk %s %d%s" % (args.lba, count, " /b" if args.bare else "")))
    return 0


def cmd_tasks(dev, args):
    selector = (" " + args.selector) if args.selector else ""
    print(run(dev, "debug task%s%s" % (selector, " /b" if args.bare else "")))
    return 0


def cmd_trace(dev, args):
    verb = args.verb or "/status"
    print(run(dev, "trace " + verb))
    return 0


def cmd_snapshot(dev, args):
    print(run(dev, "debug snapshot%s" % (" /b" if args.bare else "")))
    return 0


def cmd_watch(dev, args):
    """Poll a firmware command and print only changed output (a poor-man's
    watch; the board still owns the state)."""
    seen = None
    for _ in range(args.count):
        out = run(dev, args.command, timeout=30)
        if out != seen:
            print(out, end="" if out.endswith("\n") else "\n")
            seen = out
        time.sleep(args.every)
    return 0


# ---------------------------------------------------------------------------
# host-side verbs
# ---------------------------------------------------------------------------
def cmd_replay(args):
    import parse_debuglog

    fmt = os.path.splitext(args.file)[1].lstrip(".").lower()
    rows = parse_debuglog.LOADERS.get(fmt, parse_debuglog.load_txt)(args.file)
    counts = {}
    for row in rows:
        counts[row["severity"]] = counts.get(row["severity"], 0) + 1
    print("p4dbg replay: %d entries (%s)" % (
        len(rows), ", ".join("%s=%d" % kv for kv in sorted(counts.items()))))
    for row in rows:
        print("  [%d] %-7s %-10.10s %-10.10s %s" % (
            row["index"], row["severity"], row["task"], row["tag"], row["message"]))
    return 0


def cmd_artifacts(args):
    """Locate the firmware ELF/map for symbolisation (no second build logic)."""
    root = os.path.dirname(TOOLS)
    build = args.build or os.path.join(root, "build")
    found = []
    for base, _dirs, files in os.walk(build):
        for name in files:
            if name in ("p4minishell.elf", "p4minishell.map"):
                found.append(os.path.join(base, name))
    for path in sorted(found):
        print(path)
    if not found:
        print("p4dbg: no artifacts under %s" % build)
        return 1
    return 0


def cmd_coredump(args):
    """Pull or decode a flash coredump with Espressif's esp-coredump tool."""
    if args.action == "pull":
        print("p4dbg: coredump pull is not wired yet; use `debug coredump save` "
              "and tools/pull.py, or `esp-coredump` directly")
        return 1
    tool = os.environ.get("ESP_COREDUMP", "esp-coredump")
    cmd = [tool, "info_corefile", "--core-format", "raw", "--core", args.file]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.TimeoutExpired) as exc:
        print("p4dbg: cannot run %s (%s)" % (tool, exc))
        return 1
    print(proc.stdout)
    if proc.stderr:
        print(proc.stderr, file=sys.stderr)
    return proc.returncode


def cmd_gdb(args):
    """Launch OpenOCD from tools/debug/openocd and the RISC-V ESP GDB."""
    board = args.board or os.environ.get("P4_BOARD", "jc1060p470c")
    openocd_cfg = os.path.join(TOOLS, "debug", "openocd", "%s.cfg" % board)
    if not os.path.isfile(openocd_cfg):
        print("p4dbg: missing OpenOCD config %s" % openocd_cfg)
        return 1
    openocd = os.environ.get("OPENOCD", "openocd")
    gdb = os.environ.get("ESP_GDB", "riscv32-esp-elf-gdb")
    try:
        proc = subprocess.Popen([openocd, "-f", openocd_cfg])
    except OSError as exc:
        print("p4dbg: cannot start %s (%s)" % (openocd, exc))
        return 1
    print("p4dbg: OpenOCD started (pid %d); connect with %s" % (proc.pid, gdb))
    print("p4dbg: run `debug gdb on` on the board first, then:")
    print("  %s --eval-command=\"target remote :3333\"" % gdb)
    return 0


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
def build_parser():
    ap = argparse.ArgumentParser(prog="p4dbg", description=__doc__.splitlines()[0])
    ap.add_argument("port", nargs="?", default=None, help="COMx (argv/P4_PORT)")
    ap.add_argument("--board", default=None, help="board slug for gdb")
    sub = ap.add_subparsers(dest="command", required=True)

    p = sub.add_parser("log", help="show the event ring")
    p.add_argument("--follow", action="store_true")
    p.add_argument("--clear", action="store_true")
    p.add_argument("--bare", action="store_true")
    p.add_argument("--every", type=float, default=1.0)
    p.set_defaults(func=cmd_log)

    p = sub.add_parser("mem", help="dump RAM")
    p.add_argument("addr")
    p.add_argument("length", nargs="?", type=int, default=None)
    p.add_argument("--bare", action="store_true")
    p.set_defaults(func=cmd_mem)

    p = sub.add_parser("peek", help="read one byte")
    p.add_argument("addr")
    p.add_argument("--bare", action="store_true")
    p.set_defaults(func=cmd_peek)

    p = sub.add_parser("poke", help="write bytes (YES-confirmed)")
    p.add_argument("addr")
    p.add_argument("hex", nargs="+")
    p.set_defaults(func=cmd_poke)

    p = sub.add_parser("disk", help="dump sectors")
    p.add_argument("lba")
    p.add_argument("count", nargs="?", type=int, default=None)
    p.add_argument("--bare", action="store_true")
    p.set_defaults(func=cmd_disk)

    p = sub.add_parser("tasks", help="list or inspect tasks")
    p.add_argument("selector", nargs="?", default=None)
    p.add_argument("--bare", action="store_true")
    p.set_defaults(func=cmd_tasks)

    p = sub.add_parser("trace", help="control the trace seam")
    p.add_argument("verb", nargs="?", default=None)
    p.set_defaults(func=cmd_trace)

    p = sub.add_parser("snapshot", help="compose a system snapshot")
    p.add_argument("--bare", action="store_true")
    p.set_defaults(func=cmd_snapshot)

    p = sub.add_parser("watch", help="poll a command and print changes")
    p.add_argument("command")
    p.add_argument("--every", type=float, default=1.0)
    p.add_argument("--count", type=int, default=1)
    p.set_defaults(func=cmd_watch)

    p = sub.add_parser("replay", help="replay a debug export host-side")
    p.add_argument("file")
    p.set_defaults(func=cmd_replay)

    p = sub.add_parser("artifacts", help="locate firmware ELF/map")
    p.add_argument("--build", default=None)
    p.set_defaults(func=cmd_artifacts)

    p = sub.add_parser("coredump", help="pull/decode a coredump")
    p.add_argument("action", choices=("pull", "decode"))
    p.add_argument("file", nargs="?", default=None)
    p.set_defaults(func=cmd_coredump)

    p = sub.add_parser("gdb", help="launch OpenOCD + GDB")
    p.set_defaults(func=cmd_gdb)
    return ap


def main(argv=None):
    ap = build_parser()
    args = ap.parse_args(argv)

    host_only = args.command in ("replay", "artifacts", "coredump", "gdb")
    if host_only:
        return args.func(args)

    port = args.port or default_port()
    with open_session(port) as dev:
        return args.func(dev, args)


if __name__ == "__main__":
    sys.exit(main())
