# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Measure the arrival-gap structure of a streaming BMPX/SDFX frame on one board.

Not a suite: this is the measurement probe behind the s25 streaming-tail
investigation. It drives the board exactly like the gallery does (an app on
screen, the bare `screenshot` token claimed while the app owns input) and
logs every >=1 s gap in the byte stream with its position, so the tail-gap
behaviour can be quantified instead of guessed.

Usage: python tools/measure_stream_gaps.py COM3 [--sdfx FILE]
"""
from __future__ import annotations

import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from p4test.session import DeviceSession  # noqa: E402

BMP_HEADER_BYTES = 54
LOG_GAP_THRESHOLD = 1.0
READ_WINDOW = 0.3


def log(msg):
    print("  [gap-probe] %s" % msg, flush=True)


def stream_with_gap_log(dev, target_bytes, window_s=180.0, stall_s=60.0):
    """Read `target_bytes` with per-gap logging; return (payload, stats).

    The session pushback (`_rx`) is consumed first, exactly like
    read_exact does: bytes read past the frame prelude legally belong to
    the payload, and bypassing the pushback undercounts by whatever the
    prelude scan buffered.
    """
    payload = bytearray()
    if dev._rx:
        take = min(target_bytes, len(dev._rx))
        payload.extend(dev._rx[:take])
        del dev._rx[:take]
    start = time.time()
    last = time.time()
    max_gap = 0.0
    max_gap_pos = -1
    gaps = []
    end = start + window_s
    stall_deadline = last + stall_s
    while len(payload) < target_bytes:
        if time.time() > end:
            break
        chunk = dev.ser.read(min(65536, target_bytes - len(payload)))
        if chunk:
            now = time.time()
            gap = now - last
            if gap >= LOG_GAP_THRESHOLD:
                gaps.append((len(payload), gap))
                if gap > max_gap:
                    max_gap = gap
                    max_gap_pos = len(payload)
            payload.extend(chunk)
            last = now
            stall_deadline = now + stall_s
        else:
            if time.time() >= stall_deadline:
                break
    elapsed = time.time() - start
    stats = dict(elapsed=elapsed, got=len(payload), max_gap=max_gap,
                 max_gap_pos=max_gap_pos, gaps=gaps,
                 rate=(len(payload) / elapsed / 1024.0) if elapsed else 0.0)
    return bytes(payload), stats


def capture_under_app(dev, app_cmd, marker):
    log("launching %s" % app_cmd)
    dev.reset_input()
    dev.write_line(app_cmd)
    dev.read_until(marker.encode(), 90.0, required=True)
    dev.read_for(4.0)   # let the screen settle, like the gallery's shot_delay
    dev.reset_input()
    dev.write_line("screenshot")
    dev.read_until(b"BMPX", 30.0, required=True)
    size = int.from_bytes(dev.read_exact(4, 15.0), "little")
    log("frame declared %d bytes" % size)
    payload, stats = stream_with_gap_log(dev, size)
    log("got %d/%d bytes in %.1fs (%.1f KB/s), max gap %.1fs at +%d"
        % (stats["got"], size, stats["elapsed"], stats["rate"],
           stats["max_gap"], stats["max_gap_pos"]))
    for pos, gap in stats["gaps"][:12]:
        log("    gap %.1fs at +%d (%.0f%% into the frame)"
            % (gap, pos, 100.0 * pos / max(1, size)))
    ok = stats["got"] == size
    # Drain the tail (verdict line + prompt) for the next leg.
    dev.read_for(3.0)
    return ok, stats


def main() -> int:
    port = sys.argv[1] if len(sys.argv) > 1 else "COM3"
    with DeviceSession(port) as dev:
        dev.wait_prompt(timeout=45.0)
        tag = "P4GAP"
        out = dev.run("echo " + tag, timeout=25)
        assert tag in out, "shell did not answer"

        # 1) idle screenshot baseline
        dev.reset_input()
        dev.write_line("screenshot")
        dev.read_until(b"BMPX", 30.0, required=True)
        size = int.from_bytes(dev.read_exact(4, 15.0), "little")
        log("idle frame declared %d bytes" % size)
        payload, stats = stream_with_gap_log(dev, size)
        log("idle: got %d/%d in %.1fs (%.1f KB/s), max gap %.1fs"
            % (stats["got"], size, stats["elapsed"], stats["rate"],
               stats["max_gap"]))
        dev.read_for(3.0)

        # 2) screenshot while an app owns the screen (the gallery path)
        ok1, s1 = capture_under_app(dev, "launch DIAG", "[M-DIAG-MENU]")
        # quit the app for a clean state
        dev.write_line("9")
        dev.read_for(3.0)

        # 3) one more app with a heavier TUI
        ok2, s2 = capture_under_app(dev, "launch TASKMGR", "[M-TMGR]")
        dev.write_line("9")
        dev.read_for(3.0)

        verdict = [line for line in
                   (dev.read_for(2.0) + "").splitlines()
                   if "streamed" in line]
        log("tail text: %r" % verdict[:2])
        print("RESULT %s" % ("OK" if (ok1 and ok2) else "GAPS"))
        return 0 if (ok1 and ok2) else 1


if __name__ == "__main__":
    sys.exit(main())
