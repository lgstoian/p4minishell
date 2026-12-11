# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""One-shot verification probe for the serial-stream observability round.

Not a suite: this drives the shipped `send`/`receive` paths and one
streaming screenshot on one board and prints what the firmware reports,
so the observability lines and the byte-exactness can be recorded for the
verification log. Byte-exact round trip + CRC, one framed screenshot, and
the two firmware verdict lines are the evidence.
"""
from __future__ import annotations

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from p4test.session import DeviceSession, P4Error, PanicError  # noqa: E402
from p4test import sdbridge  # noqa: E402
from p4test import screenshot as p4shot  # noqa: E402

ROUND_BYTES = 256 * 1024   # exercises ACK-paced RX + a multi-chunk framed TX
REMOTE = "VERIFY.BIN"


def main() -> int:
    port = sys.argv[1] if len(sys.argv) > 1 else "COM3"
    checks = []

    with DeviceSession(port) as s:
        dev = s
        # A test helper needs a shell; the runner's boot() lives on Device,
        # so wait for the prompt the plain way and prove the shell answers.
        dev.wait_prompt(timeout=45.0)
        tag = "P4VERIFY"
        out = dev.run("echo " + tag, timeout=25)
        checks.append(("shell answers", tag in out))

        # -- byte-exact receive -> send round -----------------------------
        data = os.urandom(ROUND_BYTES)
        started = time.time()
        try:
            sdbridge.push_file(dev, REMOTE, data, retries=2)
            checks.append(("receive %d bytes accepted" % ROUND_BYTES, True))
        except (P4Error, PanicError) as exc:
            checks.append(("receive %d bytes accepted" % ROUND_BYTES, False,
                           str(exc)[-300:]))
            data = None
        if data is not None:
            try:
                got = sdbridge.pull_file(dev, REMOTE, timeout=300.0)
                checks.append(("send returns byte-exact payload",
                               got == data,
                               "got %d/%d bytes" % (len(got), len(data))))
            except (P4Error, PanicError) as exc:
                checks.append(("send returns byte-exact payload", False,
                               str(exc)[-300:]))

        # -- firmware verdict lines (the observability round) -------------
        # receive prints its own line when it succeeds (already existing);
        # capture it from the transcript via the CRC-checked receive path.
        try:
            dev.reset_input()
            dev.write_line("del /f %s" % REMOTE)
            dev.read_for(1.0)
            # One more push with /crc so the device prints its verdict line.
            data2 = os.urandom(64 * 1024)
            import struct
            import zlib
            dev.reset_input()
            dev.write_line("receive %s %d /crc" % (REMOTE, len(data2)))
            dev.read_until(b"=== RX READY ===", 15.0, required=True)
            sent = 0
            crc = zlib.crc32(data2) & 0xFFFFFFFF
            while sent < len(data2):
                dev.write(data2[sent:sent + 4096])
                sent += 4096
            dev.write(struct.pack("<I", crc))
            tail = dev.read_until(b"=== RX DONE ===", 30.0)
            checks.append(("crc-checked receive completes", b"=== RX DONE ===" in tail))
        except (P4Error, PanicError) as exc:
            checks.append(("crc-checked receive completes", False, str(exc)[-300:]))

        # -- streaming screenshot + the new byte-accounted verdict ---------
        try:
            bmp = p4shot.capture(dev, name="verify_stream")
            checks.append(("streaming capture %dx%d" % (bmp.width, bmp.height),
                           bmp.width > 0 and bmp.height > 0))
            tail = dev.read_for(2.5)
            verdict = [line for line in tail.splitlines()
                       if "screenshot: streamed" in line]
            checks.append(("firmware byte verdict printed", bool(verdict),
                           verdict[0].strip() if verdict else tail[-160:]))
            rate = [line for line in tail.splitlines() if "KB/s" in line]
            checks.append(("stream rate reported", bool(rate),
                           rate[0].strip() if rate else ""))
        except (P4Error, PanicError) as exc:
            checks.append(("streaming capture", False, str(exc)[-300:]))

        try:
            dev.write_line("del /f %s" % REMOTE)
            dev.read_for(1.0)
        except Exception:  # noqa: BLE001 - cleanup is best effort
            pass

    failed = 0
    for item in checks:
        name, ok = item[0], item[1]
        detail = item[2] if len(item) > 2 else ""
        print("  [%s] %s%s" % ("PASS" if ok else "FAIL", name,
                               (" (%s)" % detail) if detail else ""))
        if not ok:
            failed += 1
    print("verify %s: %d/%d checks" % (port, len(checks) - failed, len(checks)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
