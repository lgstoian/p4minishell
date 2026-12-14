# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Minimal USB-Serial-JTAG session driver for P4MiniShell bring-up.

Port selection (first match wins): explicit Shell(port=...), the P4_PORT
environment variable, a trailing COMx argv token, else COM11.
"""
import os
import re
import serial
import subprocess
import sys
import time

PROMPT_RE = re.compile(rb"PS .*>\s?$", re.M)
PANICS = [b"Guru Meditation", b"Stack protection", b"Backtrace",
          b"assert failed", b"abort()"]


def default_port():
    """Resolve the serial port for the active board.

    Resolution order (first match wins):
      1. an explicit trailing ``COMx`` argv token;
      2. ``P4_PORT`` (explicit override for a single board);
      3. ``P4_BOARD=<slug>`` resolved through ``tools/board_ports.py`` so two
         boards can be driven at once by exporting a different slug per shell;
      4. ``COM11`` (the historical default).
    """
    for arg in sys.argv[1:]:
        if arg.upper().startswith("COM"):
            return arg.upper()
    explicit = os.environ.get("P4_PORT")
    if explicit:
        return explicit
    board = os.environ.get("P4_BOARD")
    if board:
        try:
            import board_ports
            port = board_ports.resolve_port(board)
            if port:
                return port
        except Exception:
            pass
    return "COM11"


def open_port(port=None, baud=115200, timeout=1):
    """Open the USB-Serial/JTAG port WITHOUT rebooting the board.

    pyserial asserts DTR when a port is opened and the P4 resets on that
    transition. Dropping DTR *after* open() is too late — the reset has already
    fired. Pre-setting the line state on an unopened Serial object makes the
    OS open the port with DTR/RTS low, so the board keeps running.
    """
    ser = serial.Serial()
    ser.port = port or default_port()
    ser.baudrate = baud
    ser.timeout = timeout
    # A dead USB-Serial-JTAG endpoint can block a write forever when
    # write_timeout is unset (observed on a held COM3, 2026-12-14). A bounded
    # write turns that into a SerialTimeoutException the probes already treat
    # as "silent".
    ser.write_timeout = 2.0
    try:
        ser.dtr = False
        ser.rts = False
    except Exception:
        pass
    ser.open()
    time.sleep(0.2)
    return ser


def looks_like_flood(buf):
    """True when a console capture is the COM3 USB-Serial-JTAG flood (V12).

    Pure so it can be canary-tested without a board: a flood is a large capture
    dominated by the repeating ``OKOK`` pattern, while a normal boot emits a few
    KB of log lines in the same window.
    """
    if len(buf) < 32768:
        return False
    alpha = buf.count(b"O") + buf.count(b"K")
    return alpha * 100 > len(buf) * 90


def console_state(port, seconds=1.0):
    """Sample the console and classify it: ``flood``, ``output`` or ``silent``.

    On the JC1060P470C a watchdog (TWDT) reset leaves the USB-Serial-JTAG
    peripheral in a state where the application's first console write makes it
    emit ``OKOKOK...`` at ~512 KB/s (bugs.md V12). Every marker-synchronised
    read then hangs - the drain loop keeps reading and re-scanning an
    ever-growing buffer - so the whole ladder stalls and the board looks wedged
    even though the firmware is running.
    """
    try:
        ser = open_port(port, 115200, timeout=0.15)
    except Exception:
        return "silent"
    try:
        buf = b""
        end = time.time() + seconds
        while time.time() < end:
            chunk = ser.read(65536)
            if chunk:
                buf += chunk
    finally:
        ser.close()
    if looks_like_flood(buf):
        return "flood"
    return "output" if buf else "silent"


def flood_self_test():
    """Red canaries for looks_like_flood(): pure flood, boot log, silence."""
    checks = []
    flood = b"OK" * 200000
    checks.append(("pure flood detected", looks_like_flood(flood)))
    checks.append(("short flood not flagged", not looks_like_flood(b"OK" * 10)))
    boot = (b"I (1658) cpu_start: Pro cpu start user code\r\n"
            b"./main/test_main.c:949:test_shell_parser_split_args:PASS\r\n") * 100
    checks.append(("boot log not flagged", not looks_like_flood(boot)))
    checks.append(("empty not flagged", not looks_like_flood(b"")))
    checks.append(("binary noise not flagged",
                   not looks_like_flood(bytes(range(256)) * 400)))
    bad = sum(1 for _, ok in checks if not ok)
    for name, ok in checks:
        print("canary: flood detection %s %s" % (name, "OK" if ok else "FAIL"))
    print("flood self-test: %d check(s), %d failure(s)" % (len(checks), bad))
    return 1 if bad else 0


def hard_reset(port=None, baud=460800, chip="esp32p4"):
    """Reboot the board via esptool and prove the console came up usable.

    open_port() deliberately does NOT reset (it would otherwise reboot on
    every host session), so callers that need a fresh boot - unit_run,
    boot_regression - use this. The port must not be held open by the caller.

    A watchdog reset is deliberately NOT used. On the JC1060P470C it floods the
    console as described in console_state() (3/3 reproductions), while the RTS
    hard reset starts the image cleanly (3/3 with a prompt). Earlier notes
    warned that RTS intermittently does not restart the application, so the
    reset is verified and retried rather than trusted blindly.
    """
    port = port or default_port()
    cmd = [sys.executable, "-m", "esptool", "--chip", chip,
           "-p", port, "-b", str(baud),
           "--before", "default-reset", "--after", "hard-reset", "read-mac"]
    for attempt in range(3):
        try:
            rc = subprocess.run(cmd, capture_output=True, timeout=90).returncode
        except Exception:
            rc = 1
        if rc == 0 and console_state(port) != "flood":
            return True
        time.sleep(1.0)
    return False


def boot_probe_classify(buf):
    """Pure decision for the plug-in boot probe: 'prompt' | 'output' | 'silent'.

    Any byte at all means the ROM/application is alive - a chip held by the
    USB-Serial/JTAG host line state (bugs.md V24) emits nothing - so the
    caller must never reset an 'output' board: it may be mid-boot or running
    an app. Only 'silent' justifies the reset ritual.
    """
    if not buf:
        return "silent"
    if PROMPT_RE.search(buf[-200:]):
        return "prompt"
    return "output"


def boot_probe_state(port, seconds=2.0):
    """Send one newline and classify what came back (see boot_probe_classify).

    Runs on its own DTR-safe open (open_port pre-sets both lines low, so a
    live board keeps running). Run this at connect time, not mid-session: a
    live app can also be silent for the probe window.
    """
    ser = open_port(port, 115200, timeout=0.2)
    try:
        ser.reset_input_buffer()
        try:
            ser.write(b"\r\n")
        except Exception:  # noqa: BLE001 - a held peripheral times out writes
            # The chip is held dead: the USB-Serial-JTAG endpoint accepts the
            # open but times out every write (bugs.md V12/V24). That is the
            # strongest "silent" signal there is - let the caller run the
            # reset ritual instead of crashing here.
            return "silent"
        buf = b""
        end = time.time() + seconds
        while time.time() < end:
            chunk = ser.read(4096)
            if chunk:
                buf += chunk
                if PROMPT_RE.search(buf[-200:]):
                    break
    finally:
        ser.close()
    return boot_probe_classify(buf)


def ensure_booted(port=None, probe_s=2.0):
    """Boot a board that sits silent after a USB plug-in (bugs.md V24).

    The ROM's USB-Serial/JTAG reset logic holds the chip while the host
    drives DTR/RTS asserted; application firmware cannot fix this because it
    never runs. A silent newline probe means the chip is held (or wedged in
    download mode), so the hard_reset() ritual runs and the probe is
    repeated once. Any traffic or a prompt means the board is alive and
    open_port() semantics are kept - a running board is never reset here.

    Returns True when the console answers (before or after the reset),
    False when even the reset could not produce console traffic.
    """
    port = port or default_port()
    if boot_probe_state(port, probe_s) != "silent":
        return True
    if not hard_reset(port):
        return False
    return boot_probe_state(port, probe_s + 2.0) != "silent"


def boot_probe_self_test():
    """Red canaries for boot_probe_classify(): pure, no board."""
    checks = []
    checks.append(("prompt is detected",
                   boot_probe_classify(b"PS /sdcard> ") == "prompt"))
    checks.append(("boot text is output, not silent",
                   boot_probe_classify(b"rst:0x17 (USB_UART)\r\n"
                                       b"boot:0x20f\r\n") == "output"))
    checks.append(("silence is silent",
                   boot_probe_classify(b"") == "silent"))
    checks.append(("flood traffic is output (alive, never reset)",
                   boot_probe_classify(b"OK" * 100) == "output"))
    bad = sum(1 for _, ok in checks if not ok)
    for name, ok in checks:
        print("canary: boot probe %s %s" % (name, "OK" if ok else "FAIL"))
    print("boot probe self-test: %d check(s), %d failure(s)"
          % (len(checks), bad))
    return 1 if bad else 0


class Shell:
    def __init__(self, port=None, baud=115200):
        self.s = open_port(port, baud, timeout=10)
        self.s.reset_input_buffer()

    def run(self, cmd, timeout=15, settle=0.6):
        self.s.reset_input_buffer()
        self.s.write((cmd + "\r\n").encode())
        time.sleep(settle)
        out = b""
        end = time.time() + timeout
        while time.time() < end:
            chunk = self.s.read(4096)
            if chunk:
                out += chunk
                for p in PANICS:
                    if p in out:
                        raise RuntimeError("PANIC marker %r after %r" % (p, cmd))
                if PROMPT_RE.search(out[-200:]):
                    break
            else:
                if PROMPT_RE.search(out[-200:]):
                    break
        ansi = re.compile(rb"\x1b\[[0-9;]*m")
        return ansi.sub(b"", out).decode("utf-8", errors="replace")

    def close(self):
        self.s.close()
