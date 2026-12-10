# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Debugger suite: the firmware's integrated debug surface and its schema.

Exercises the one structured event ring and the `debug` verbs end to end:
`debug log` (text and /b csv), `debug log /clear`, `debug snapshot`,
`debug task`, `debug mem`/`peek` (including an honest refusal of an
unreadable address), the `trace` seam, `debug save` round-tripped through the
host parser, and the GDB/coredump status verbs. Board-only: every assertion is
a firmware behaviour, so this suite is an on-target authority, never a host
pre-gate.
"""
from p4test.asserts import Checklist

NAME = "debug"
TAGS = ["core", "fast"]

# ESP32-P4 internal DRAM base (0x4FF00000..0x4FFC0000). A readable address
# proves the peek path; an impossible one must be refused, not wrapped.
DRAM_BASE = "4FF00000"
BAD_ADDR = "FFFFFFFF"


def run(dev, ctx):
    c = Checklist(NAME)

    log = dev.debug_log(bare=True)
    c.expect("log summary", "debug.log:", log)
    c.expect("log csv header", "index,severity,task,tag,message", log)

    dev.debug_log(clear=True)
    cleared = dev.debug_log(bare=True)
    c.expect("clear empties the ring", "debug.log: 0 entries", cleared)

    snap = dev.debug_snapshot(bare=True)
    for key in ("uptime ", "free ", "tasks ", "ring ", "warnings "):
        c.expect("snapshot " + key.strip(), key, snap)

    tasks = dev.debug_tasks(bare=True)
    c.check("task list non-empty", len(tasks.strip().splitlines()) > 0, tasks[:120])

    peek = dev.debug_peek(DRAM_BASE, bare=True)
    c.check("peek readable DRAM", "not readable RAM" not in peek, peek[:120])

    bad = dev.run("debug peek %s /b" % BAD_ADDR)
    c.expect("peek refuses a bad address", "not readable RAM", bad)
    # Marker-bounded read: the bare `echo %ERRORLEVEL%` capture can carry the
    # prompt around the value ("PS /sdcard> 1"), which made this check flap.
    err_line = dev.run("echo ERRLVL=%ERRORLEVEL%")
    c.expect("peek refusal errorlevel", "ERRLVL=1", err_line)

    mem = dev.debug_mem(DRAM_BASE, 16, bare=True)
    c.check("mem dump has rows", len(mem.strip().splitlines()) > 0, mem[:120])

    c.expect("trace on", "trace: on", dev.debug_trace("/on"))
    status = dev.debug_trace("/status")
    c.expect("trace status", "level=", status)
    c.expect("trace off", "trace: off", dev.debug_trace("/off"))

    # Export round-trip through the ONE parser (components/shell/shell_debug.c
    # formatters -> sd:/DEBUG.LOG -> tools/parse_debuglog.py schema).
    save = dev.run("debug save DEBUG.LOG csv")
    c.expect("save reports the path", "DEBUG.LOG", save)
    data = dev.pull_file("sd:/DEBUG.LOG")
    text = data.decode("utf-8", "replace")
    c.expect("save csv header", "index,severity,task,tag,message", text)

    c.expect("gdb status", "debug.gdb:", dev.run("debug gdb status"))
    c.expect("coredump status", "debug.coredump:", dev.run("debug coredump status"))
    return c
