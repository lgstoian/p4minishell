#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""diag_v13_browser_modal_capture.py - capture the V13 console desync evidence.

bugs.md V13: a streaming `screenshot` while the `browser app` modal is open
desyncs the console. Root cause (source-verified): the transcript serial
mirror does not honour the frame-ownership gate, so during the BMPX frame any
task's `shell_transcript_appendf` (the 12 `browser.open.*` verdict lines the
modal emits at page open) interleaves into the binary stream. The host's
``read_exact(size)`` then consumes interleaved bytes as BMP payload and the
real BMP tail stays on the wire - the observed ``\\x18\\x08\\x10...`` pushback.

This probe records the whole story with the sanctioned byte tap
(``DeviceSession.mirror`` / ``feed_bytes``, session.py:163-167) so every byte
read is timestamped into a raw stream file plus an events log, then:

1.  Deploys the website fixtures (INDEX.HTML, PAGE2.HTML, LOGO.BMP) plus
    BROWSER.BAT / APPLIB.BAT, reusing the harness push helpers (no raw port).
2.  ``launch BROWSER`` and waits for ``[M-BROWSER]`` / ``[M-BROWSER-OPEN]``.
3.  Sends ``screenshot`` and frames the BMPX stream MANUALLY (magic, 4 size
    bytes, ``read_exact(size)``) so the host never relies on the suite
    capture's retry logic, and records full byte accounting.
4.  Parses the BMP header out of the payload (bfSize, width, height, bpp,
    offBits) and computes the interleave estimate K - how many consumed
    payload bytes were NOT part of the BMP data structure the frame header
    promised. Clean framing gives K == 0; interleaved transcript text gives
    K > 0 (pre-fix expectation).
5.  Inspects the session pushback after the frame (first 64 bytes): BMP tail
    binary vs prompt text.
6.  Probes the modal-close contract: the FIRST ``q`` only arms
    confirm_close ("Close browser? (y/n)" status, no ``[M-BROWSER-DONE]``);
    the SECOND ``q`` closes and ``[M-BROWSER-DONE]`` arrives. ``--full`` adds
    a mid-modal ``echo`` swallow probe in between.
7.  ``echo`` recovery probe: the shell answers commands again after close.

Exit code 0 only when the accounting is clean (K == 0, BMP header at payload
offset 0, structurally sane header, prompt-only pushback) AND the close /
recovery probes pass. Exit 1 = diagnostic findings (accounting dirty). Exit 2
= setup abort (no board, no modal, no frame).

Usage:
  python tools/diag_v13_browser_modal_capture.py COM3 [--out DIR] [--full]
"""
from __future__ import annotations

import argparse
import os
import re
import struct
import sys
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

from p4test import Checklist, P4Error  # noqa: E402
from p4test.device import Device  # noqa: E402

ROOT = os.path.dirname(TOOLS)
APPS = os.path.join(ROOT, "apps")

# Fixture pairs, exactly the s20_website deployment list (suite is the
# reproduction; the diag must drive the same board state).
FIXTURES = [
    (os.path.join(APPS, "website", "INDEX.HTML"), "WEB/INDEX.HTML"),
    (os.path.join(APPS, "website", "PAGE2.HTML"), "WEB/PAGE2.HTML"),
    (os.path.join(APPS, "website", "LOGO.BMP"), "WEB/LOGO.BMP"),
    (os.path.join(APPS, "browser", "BROWSER.BAT"), "BROWSER.BAT"),
    (os.path.join(APPS, "APPLIB.BAT"), "APPLIB.BAT"),
]

BMP_HEADER_BYTES = 54
# A screenshot frame is 1-2.8 MB at USB-Serial/JTAG speed; 180 s leaves room
# for a slow host without ever being the limiting factor.
FRAME_DATA_TIMEOUT = 180.0
# Text pollution inside what should be BGR pixel soup. Legit pixel bytes are
# mostly >= 0x80 or 0x00; structured CRLF-terminated ASCII lines are the
# transcript/prompt writer's fingerprint.
TEXT_LINE_RE = re.compile(
    rb"(?:[\x20-\x7E]{8,}\r?\n){2,}"                 # structured text lines
    rb"|browser\.open\.[A-Za-z_]+:"                  # the verdict prefix
    rb"|\[M-[A-Z-]+\]"                               # BAT markers
    rb"|PS [^\r\n]{0,48}>\s*\r?\n")                  # serial prompts


class ByteTape:
    """``DeviceSession.mirror`` consumer: timestamped record of every byte read.

    The raw file is the pure device-to-host byte stream (no markers inserted,
    so offline analysis sees the wire exactly); the events log carries one
    line per chunk with the timestamp, offset, length, a hex head, plus the
    host-to-device lines this probe wrote (annotated, not part of the raw
    stream).
    """

    def __init__(self, out_dir: str):
        os.makedirs(out_dir, exist_ok=True)
        self.raw_path = os.path.join(out_dir, "v13_raw_stream.bin")
        self.events_path = os.path.join(out_dir, "v13_events.log")
        self.raw = open(self.raw_path, "wb")
        self.events = open(self.events_path, "w", encoding="utf-8")
        self.t0 = time.time()
        self.offset = 0
        self.rx_bytes = 0
        self.events.write("# v13 byte tap events (times relative to tap start)\n")

    def feed_bytes(self, data: bytes) -> None:
        """Called by DeviceSession._read_serial for every chunk read."""
        t = time.time() - self.t0
        self.raw.write(data)
        self.raw.flush()
        self.events.write("%12.6f RX %6d off=%9d head=%s\n" % (
            t, len(data), self.offset, data[:32].hex()))
        self.offset += len(data)
        self.rx_bytes += len(data)

    def tx(self, line: str) -> None:
        self.events.write("%12.6f TX line=%r\n" % (time.time() - self.t0, line))

    def close(self) -> None:
        self.events.write("# total RX bytes: %d\n" % self.rx_bytes)
        self.raw.close()
        self.events.close()


def le32(data: bytes, off: int) -> int:
    return struct.unpack_from("<I", data, off)[0]


def le16(data: bytes, off: int) -> int:
    return struct.unpack_from("<H", data, off)[0]


def locate_bmp_header(payload: bytes, declared: int) -> int:
    """Find the 54-byte BMP header inside the consumed payload.

    Returns the offset of the 'BM' signature whose file-size field matches the
    frame's declared size (a strong fingerprint that survives pixel data that
    merely happens to contain 'BM'). -1 when no header is present at all.
    """
    start = payload.find(b"BM")
    while start >= 0 and start + BMP_HEADER_BYTES <= len(payload):
        if le32(payload, start + 2) == declared and le16(payload, start + 28) == 24:
            return start
        start = payload.find(b"BM", start + 1)
    # Degraded fallback: any 24-bpp header with a plausible bfSize.
    start = payload.find(b"BM")
    while start >= 0 and start + BMP_HEADER_BYTES <= len(payload):
        if le16(payload, start + 28) == 24:
            return start
        start = payload.find(b"BM", start + 1)
    return -1


def count_text_pollution(payload: bytes, from_off: int) -> int:
    """Bytes of structured ASCII text inside the BMP data region.

    Overlap-free scan so one blob is never counted twice.
    """
    total = 0
    pos = from_off
    while pos < len(payload):
        m = TEXT_LINE_RE.search(payload, pos)
        if m is None:
            break
        total += m.end() - m.start()
        pos = m.end()
    return total


def classify_tail(tail: bytes) -> str:
    """Prompt text vs binary garbage for the post-frame pushback sample."""
    if not tail:
        return "empty"
    binary = sum(1 for b in tail if (b < 0x20 and b not in (9, 10, 13)) or b >= 0x80)
    if binary == 0:
        return "text"
    if binary / len(tail) > 0.5:
        return "binary"
    return "mixed"


def main() -> int:
    ap = argparse.ArgumentParser(
        description="V13 browser-modal screenshot desync probe (bugs.md V13)")
    ap.add_argument("port", help="serial port, e.g. COM3")
    ap.add_argument("--out", default=None,
                    help="output directory (default screenshots/v13_diag)")
    ap.add_argument("--full", action="store_true",
                    help="also prove a mid-modal command is swallowed")
    args = ap.parse_args()

    out_dir = args.out or os.path.join("screenshots", "v13_diag")
    tape = None
    c = Checklist("V13 browser-modal capture diag")

    try:
        dev = Device(args.port, boot=True)
    except Exception as exc:  # noqa: BLE001 - setup abort, not a finding
        print("setup: could not open/boot %s: %s" % (args.port, exc))
        return 2
    session = dev.session
    tape = ByteTape(out_dir)
    session.mirror = tape          # the sanctioned tap: every read is recorded

    print("board %s: deployed fixtures, tap -> %s" % (args.port, out_dir))

    try:
        dev.run("md WEB", timeout=20)
        for local, remote in FIXTURES:
            with open(local, "rb") as f:
                dev.push_file(remote, f.read())
            tape.tx("push %s -> %s" % (local, remote))
        c.check("website fixtures deployed", True,
                "INDEX.HTML + PAGE2.HTML + LOGO.BMP + BROWSER.BAT + APPLIB.BAT")

        # -- open the browser modal (the s20_website flow) ------------------
        session.reset_input()
        tape.tx("launch BROWSER")
        session.write_line("launch BROWSER")
        try:
            session.read_until(b"[M-BROWSER]", 60, required=True)
            session.read_until(b"[M-BROWSER-OPEN]", 60, required=True)
            c.check("browser modal opened", True, "[M-BROWSER-OPEN] seen")
        except P4Error as exc:
            c.check("browser modal opened", False, str(exc)[-400:])
            return 2

        # -- manual BMPX framing --------------------------------------------
        session.reset_input()
        tape.tx("screenshot")
        session.write_line("screenshot")
        try:
            session.read_until(b"BMPX", 30.0, required=True)
            size_raw = session.read_exact(4, 15.0)
            declared = int.from_bytes(size_raw, "little")
            c.check("frame header read", True,
                    "declared payload size %d" % declared)
        except P4Error as exc:
            c.check("frame header read", False, str(exc)[-400:])
            return 2

        payload = None
        try:
            # The payload is a long byte stream, not a status read: the stall
            # window (no byte for 45 s) fails early on a genuinely dead
            # device, while a healthy-but-slow stream keeps the full wall
            # clock (the s25 streaming shortfalls; the stall must exceed the
            # board's measured worst-case inter-byte gap).
            payload = session.read_exact(declared, FRAME_DATA_TIMEOUT,
                                         stall=45.0)
            c.check("payload read (read_exact always succeeds)",
                    len(payload) == declared,
                    "%d/%d bytes" % (len(payload), declared))
        except P4Error as exc:
            c.check("payload read (read_exact always succeeds)", False,
                    str(exc)[-400:])
            return 2

        with open(os.path.join(out_dir, "v13_payload.bin"), "wb") as f:
            f.write(payload)

        # -- byte accounting -------------------------------------------------
        bmp_off = locate_bmp_header(payload, declared)
        if bmp_off < 0:
            c.check("BMP header located in payload", False,
                    "no 24bpp 'BM' header with bfSize %d found" % declared)
            k = declared
            c.check("interleave estimate K == 0 (clean frame ownership)", False,
                    "K unknown: no BMP header (interleaving swallowed it)")
        else:
            bf_size = le32(payload, bmp_off + 2)
            off_bits = le32(payload, bmp_off + 10)
            width = le32(payload, bmp_off + 18)
            height = le32(payload, bmp_off + 22)
            bpp = le16(payload, bmp_off + 28)
            img_size = le32(payload, bmp_off + 34)
            c.check("BMP header located in payload", True,
                    "offset=%d bfSize=%d %dx%d bpp=%d offBits=%d imgSize=%d"
                    % (bmp_off, bf_size, width, height, bpp, off_bits, img_size))
            sane = (bpp == 24 and width > 0 and height > 0
                    and off_bits == BMP_HEADER_BYTES
                    and bf_size == BMP_HEADER_BYTES + width * height * 3
                    and img_size == width * height * 3)
            c.check("BMP header fields self-consistent", sane,
                    "bpp=%d bfSize=%d imgSize=%d" % (bpp, bf_size, img_size))

            # Interleave estimate K: how many consumed payload bytes were NOT
            # part of the BMP data structure the frame header promised.
            #   - K_struct: declared vs what the parsed header implies
            #     (nonzero means the header itself was corrupted)
            #   - bmp_off: pollution ahead of the 'BM' signature
            #   - text runs: transcript/prompts inside the BGR pixel region
            bmp_implied = BMP_HEADER_BYTES + width * height * 3
            k_struct = declared - bmp_implied
            text_bytes = count_text_pollution(payload, bmp_off + BMP_HEADER_BYTES)
            k = bmp_off + text_bytes
            c.check("interleave estimate K == 0 (clean frame ownership)", k == 0,
                    "K=%d (header-offset %d + text-pollution %d bytes; "
                    "K_struct=%d, declared=%d, bmp_implied=%d)"
                    % (k, bmp_off, text_bytes, k_struct, declared, bmp_implied))

        # -- post-frame pushback ----------------------------------------------
        # Pull everything still on the wire into the pushback (read_until with
        # an absent optional marker keeps every byte it read), then sample it.
        session.read_until(b"V13-DIAG-ABSENT-MARKER", 2.0, required=False)
        tail = bytes(session._rx)[:64]
        tail_class = classify_tail(tail)
        c.check("post-frame pushback is prompt text, not BMP tail binary",
                tail_class in ("text", "empty"),
                "class=%s first-64=%s" % (tail_class, tail.hex()))

        # -- modal-close contract probe ----------------------------------------
        tape.tx("q (first: arms confirm_close)")
        session.write_line("q")
        first = session.read_until(b"Close browser?", 6.0, required=False)
        c.check("first q arms 'Close browser?' (no immediate close)",
                b"Close browser?" in first,
                first.decode("utf-8", "replace")[-200:])

        if args.full:
            tape.tx("echo V13DIAG-SWALLOW (mid-modal, before close)")
            session.write_line("echo V13DIAG-SWALLOW")

        tape.tx("q (second: closes the modal)")
        session.write_line("q")
        try:
            rest = session.read_until(b"[M-BROWSER-DONE]", 90, required=True)
            c.check("second q closes the modal ([M-BROWSER-DONE])", True, "")
        except P4Error as exc:
            rest = session.read_until(b"V13-DIAG-ABSENT-MARKER", 1.0,
                                      required=False)
            c.check("second q closes the modal ([M-BROWSER-DONE])", False,
                    str(exc)[-500:])

        if args.full:
            between = rest.decode("utf-8", "replace")
            c.check("mid-modal echo swallowed by the modal router",
                    "V13DIAG-SWALLOW" not in between,
                    between[-300:] if "V13DIAG-SWALLOW" in between else "")

        # -- recovery -----------------------------------------------------------
        try:
            out = dev.run("echo V13DIAG-RECOVERY", timeout=30)
            c.expect("shell answers commands again after close",
                     "V13DIAG-RECOVERY", out)
        except P4Error as exc:
            c.check("shell answers commands again after close", False,
                    str(exc)[-400:])

    except Exception as exc:  # noqa: BLE001 - keep the report, classify as abort
        c.check("probe completed without harness error", False, repr(exc)[:400])
    finally:
        tape.close()
        try:
            session.close()
        except Exception:  # noqa: BLE001
            pass

    print("\nartifacts: %s (raw stream, events log, payload copy)" % out_dir)
    return 0 if c.ok else 1


if __name__ == "__main__":
    sys.exit(main())
