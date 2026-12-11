# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Reproduce the s25 gallery capture path on one board with read timing.

Instrumented clone of the s25 streaming leg: TUI mirror attached (like the
suite), app on screen, `screenshot` with unwind=False, capture() through
read_binary_frame. Every _read_serial call and every mirror.feed_bytes is
timed, so a host-side throttle (mirror) is distinguishable from a board-side
stall (no bytes available).

Usage: python tools/repro_s25_capture.py COM3
"""
from __future__ import annotations

import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from p4test.session import DeviceSession  # noqa: E402
from p4test.mirror import MirrorFeeder  # noqa: E402
from p4test import screenshot as p4shot  # noqa: E402


def log(msg):
    print("  [repro] %s" % msg, flush=True)


def main() -> int:
    port = sys.argv[1] if len(sys.argv) > 1 else "COM3"
    with DeviceSession(port) as s:
        s.wait_prompt(timeout=45.0)
        out = s.run("echo P4REPRO", timeout=25)
        assert "P4REPRO" in out

        # live grid like the suite's _probe_grid
        rows, cols = 25, 80
        try:
            status = s.run("tui status", timeout=20)
            m = re.search(r"grid fit \S+ ->\s*(\d+)\s*x\s*(\d+)", status)
            if m:
                cols, rows = int(m.group(1)), int(m.group(2))
        except Exception:  # noqa: BLE001
            pass
        mirror = MirrorFeeder(rows=rows, cols=cols)
        s.mirror = mirror

        orig_read = s._read_serial
        orig_feed = mirror.feed_bytes
        stats = {"read_calls": 0, "read_empty": 0, "feed_calls": 0,
                 "feed_s": 0.0, "max_read_s": 0.0, "max_feed_s": 0.0}

        def timed_read(n, timeout):
            t0 = time.time()
            r = orig_read(n, timeout)
            dt = time.time() - t0
            stats["read_calls"] += 1
            if dt > stats["max_read_s"]:
                stats["max_read_s"] = dt
            if not r:
                stats["read_empty"] += 1
            return r

        def timed_feed(chunk):
            t0 = time.time()
            r = orig_feed(chunk)
            dt = time.time() - t0
            stats["feed_calls"] += 1
            stats["feed_s"] += dt
            if dt > stats["max_feed_s"]:
                stats["max_feed_s"] = dt
            return r

        s._read_serial = timed_read
        mirror.feed_bytes = timed_feed

        for app_cmd, marker in (("launch DIAG", "[M-DIAG-MENU]"),
                                ("launch TASKMGR", "[M-TMGR]")):
            log("--- %s ---" % app_cmd)
            s.reset_input()
            s.write_line(app_cmd)
            s.read_until(marker.encode(), 90.0, required=True)
            s.read_for(3.0)
            stats.update(read_calls=0, read_empty=0, feed_calls=0,
                         feed_s=0.0, max_read_s=0.0, max_feed_s=0.0)
            t0 = time.time()
            try:
                bmp = p4shot.capture(s, name="repro_stream", unwind=False)
                dt = time.time() - t0
                log("capture OK %dx%d in %.1fs" % (bmp.width, bmp.height, dt))
                tail = s.read_for(2.0)
                verdict = [l for l in tail.splitlines() if "streamed" in l]
                log("verdict: %s" % (verdict[0].strip() if verdict else "(none)"))
            except Exception as exc:  # noqa: BLE001
                dt = time.time() - t0
                log("capture FAILED in %.1fs: %s" % (dt, exc))
            log("read calls=%d empty=%d max=%.2fs | mirror feeds=%d "
                "total=%.2fs max=%.3fs"
                % (stats["read_calls"], stats["read_empty"],
                   stats["max_read_s"], stats["feed_calls"],
                   stats["feed_s"], stats["max_feed_s"]))
            # close the app (the documented menu quit key)
            s.write_line("9")
            s.read_for(3.0)
    return 0


if __name__ == "__main__":
    sys.exit(main())
