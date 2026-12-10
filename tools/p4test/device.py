# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Device - a high-level facade over :class:`DeviceSession`.

Bundles the operations every suite and deployment tool needs: boot-and-quiesce,
run a command, capture the screen, push/pull SD files, and drive the EXISTING
destructive commands (``config factory`` / ``format``) that the firmware
already provides - no duplicated reset logic lives here.
"""
from __future__ import annotations

import os
import re
import time
from typing import Dict, Iterable, Optional, Sequence, Tuple

from . import screenshot as shot
from . import sdbridge
from .session import DeviceSession, P4Error, strip_ansi
from shell_session import ensure_booted  # noqa: E402  (V24 plug-in boot)


class Device:
    def __init__(self, port: Optional[str] = None, baud: int = 115200,
                 boot: bool = True, settle_ms: int = 0):
        if boot:
            # A board freshly plugged in may still be held by the ROM
            # USB-Serial/JTAG host line state (bugs.md V24): no firmware
            # runs, so wait_prompt and the echo timeouts below can never
            # answer. One cheap newline probe up front; on silence the
            # reset ritual runs BEFORE the long waits. Any traffic (boot
            # text, an app, a flood) means the board is alive and this
            # returns without touching it. Must run before the session
            # claims the port.
            try:
                ensure_booted(port)
            except Exception:  # noqa: BLE001 - best effort; the boot
                pass           # ladder below still fails loudly
        self.session = DeviceSession(port, baud)
        if boot:
            self.boot(settle_ms)

    # -- lifecycle -------------------------------------------------------
    def boot(self, settle_ms: int = 0) -> None:
        """Wait until the shell is genuinely ready, not just printing.

        Boot is not over when the banner appears: the Wi-Fi/C6 workflow runs on
        the command worker afterwards and queues a burst of lines (a saved
        network that is unreachable retries with 1/2/4/8/16 s delays for up to
        half a minute). A fixed settle let suites start while the worker was
        still chewing that burst, so a command's marker arrived tens of seconds
        late and the suite failed somewhere unrelated.

        `wifi status` reports `state: starting` while that workflow runs, so
        poll until it is no longer starting, drain the trailing lines, then
        prove the worker is free with an event-driven sentinel instead of the
        old fixed `delay N` sleep: the marker only prints once the worker
        actually reaches it. ``settle_ms`` is accepted for call compatibility
        and ignored.
        """
        _ = settle_ms
        self.session.wait_prompt(timeout=45.0)
        deadline = time.time() + 300.0
        quiet_state = ("starting", "stopping", "unknown")
        while time.time() < deadline:
            try:
                status = self.session.run("wifi status", timeout=30)
            except P4Error:
                time.sleep(2.0)
                continue
            match = re.search(r"state:\s*(\w+)", status)
            state = match.group(1) if match else "unknown"
            if state not in quiet_state:
                break
            time.sleep(2.0)

        # Let the trailing lines of the workflow drain, then prove the worker
        # is free: the echo marker prints only when the command actually ran.
        last = time.time()
        while time.time() < deadline and time.time() - last < 3.0:
            if self.session.read_for(0.3):
                last = time.time()
        attempt = 0
        reset_done = False
        while True:
            try:
                self.session.run("echo P4BOOTPROBE", timeout=60)
                return
            except P4Error:
                attempt += 1
                if attempt >= 6 or time.time() > deadline:
                    raise
                if attempt == 1 and self.session.ser is not None:
                    # A surface left open by an earlier run (editor/modal) owns
                    # the input and swallows the probe; send the documented
                    # foreground break (Ctrl-C) before retrying.
                    try:
                        self.session.ser.write(b"\x03")
                    except Exception:  # noqa: BLE001
                        pass
                elif attempt == 3 and not reset_done:
                    # Some surfaces (an app's list widget) ignore the
                    # foreground break entirely. One hard reset is the
                    # documented recovery; give the boot a fresh budget.
                    reset_done = True
                    self.session.hard_reset()
                    deadline = time.time() + 300.0
                time.sleep(1.0)

    def reboot(self, settle_ms: int = 0) -> None:
        self.session.hard_reset()
        self.boot(settle_ms)

    def close(self) -> None:
        self.session.close()

    def __enter__(self) -> "Device":
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    # -- commands / screen ----------------------------------------------
    def run(self, cmd: str, timeout: float = 30.0, settle: float = 0.0) -> str:
        return self.session.run(cmd, timeout=timeout, settle=settle)

    def run_script(self, lines, timeout: float = 90.0, settle: float = 0.0,
                   labels=None) -> dict:
        """Queue several read-only commands at once; ``{tag/label: response}``."""
        return self.session.run_script(lines, timeout=timeout, settle=settle,
                                       labels=labels)

    def send(self, text: str, settle: float = 0.4) -> str:
        return self.session.send(text, settle)

    def read_for(self, seconds: float) -> str:
        return self.session.read_for(seconds)

    def wait_quiet(self, budget: float = 4.0, floor: float = 0.8) -> bool:
        """Drain device chatter until quiet for ``floor`` (budget is a cap)."""
        return self.session.quiet_for(budget, floor)

    def screenshot(self, out_dir: Optional[str] = None,
                   name: Optional[str] = None,
                   unwind: bool = True) -> shot.Bmp:
        return shot.capture(self.session, out_dir, name, unwind=unwind)

    # -- cursor simulation + links (serial-driven, same indev as HID) ----
    def cursor_move(self, x: int, y: int, timeout: float = 20.0) -> str:
        """Place the shared mouse cursor at native-panel (x, y)."""
        return self.run("usb mouse move %d %d" % (x, y), timeout=timeout)

    def cursor_click(self, hold_ms: int = 80, timeout: float = 20.0) -> str:
        """Synthesize one click at the tracked cursor position."""
        return self.run("usb mouse click %d" % hold_ms, timeout=timeout)

    def ui_links(self, timeout: float = 20.0) -> str:
        """List transcript link/anchor regions (dense indices)."""
        return self.run("ui links", timeout=timeout)

    def ui_link(self, index: int, timeout: float = 20.0) -> str:
        """Semantically activate link <index> (confirm-gated like a tap)."""
        return self.run("ui link %d" % index, timeout=timeout)

    # -- board capabilities ---------------------------------------------
    def sysinfo(self) -> str:
        """`sysinfo` text (ANSI-stripped), cached for the session."""
        cached = getattr(self, "_sysinfo_cache", None)
        if cached is None:
            cached = strip_ansi(self.run("sysinfo", timeout=25))
            self._sysinfo_cache = cached
        return cached

    def board_id(self) -> str:
        """The active board profile slug (e.g. ``jc1060p470c``)."""
        m = re.search(r"board\.id:\s*([A-Za-z0-9_\-]+)", self.sysinfo())
        return m.group(1) if m else ""

    def display_size(self) -> Tuple[int, int]:
        """The live landscape display size as ``(width, height)``.

        Declared per board: 1024x600 on the reference board, 1280x720 on the
        Tab5. Suites must assert against this rather than a hardcoded panel.
        """
        m = re.search(r"display:\s*(\d+)\s*x\s*(\d+)", self.sysinfo())
        if not m:
            return (1024, 600)
        return (int(m.group(1)), int(m.group(2)))

    def rgb_available(self) -> bool:
        """True when the board exposes a controllable WS2812 status LED.

        The Tab5 has no on-board LED; its keyboard adds one when attached, so
        the firmware reports ``hardware.rgb: gpio=-1`` without it.
        """
        m = re.search(r"hardware\.rgb:\s*gpio=(-?\d+)", self.sysinfo())
        return bool(m and int(m.group(1)) >= 0)

    # -- SD transfer -----------------------------------------------------
    def push_file(self, remote: str, data: bytes) -> None:
        sdbridge.push_file(self.session, remote, data)

    def push_local(self, local: str, remote: Optional[str] = None) -> None:
        sdbridge.push_local(self.session, local, remote)

    def pull_file(self, remote: str) -> bytes:
        """Download a device file, retrying once when it was just written.

        `send` reports "transfer failed" when FATFS still holds the handle the
        producer used, so a pull that immediately follows an export/extract can
        fail on a healthy device. The retry only covers that timing race; a
        genuinely missing file still fails.
        """
        try:
            return sdbridge.pull_file(self.session, remote)
        except P4Error:
            time.sleep(0.8)
            return sdbridge.pull_file(self.session, remote)

    def deploy(self, files: Iterable[Tuple[str, str]],
               appinfo_dir: str = "APPS") -> None:
        """Push ``(local_path, remote_path)`` pairs, making parent dirs.

        ``.APPINFO``/``.ASSETS`` targets default under ``appinfo_dir`` when the
        caller passes a bare name (matching the ``launch``/``pkg`` convention).
        """
        made = set()
        for local, remote in files:
            parent = os.path.dirname(remote)
            if parent and parent not in made:
                self.run("md %s" % parent.replace("/", "\\"), timeout=10)
                made.add(parent)
            self.push_local(local, remote)

    def deploy_cached(self, files, pusher, tag="P4DEPLOY.SHA"):
        """Push ``(local, remote)`` pairs only when their content changed.

        ``s14_apps`` and ``s25_apps_gallery`` deploy the same 60-file bundle;
        re-pushing it cost 2-4 minutes per board per sweep. SD payloads persist
        across the reboots between suites, so a content hash on the card is a
        safe cache key. Returns True when files were actually pushed.
        """
        import hashlib

        pairs = list(files)
        digest = hashlib.sha256(
            "\n".join("%s:%s" % (remote,
                                  hashlib.sha256(open(local, "rb").read())
                                  .hexdigest())
                       for local, remote in pairs).encode()).hexdigest()[:24]
        try:
            current = self.run("type " + tag, timeout=15).strip()
        except Exception:  # noqa: BLE001 - no marker file yet
            current = ""
        if current == digest:
            return False
        for local, remote in pairs:
            pusher(local, remote)
        self.push_file(tag, digest.encode())
        return True

    # -- destructive commands (existing firmware, driven verbatim) -------
    def factory_reset(self, timeout: float = 30.0) -> str:
        self.session.reset_input()
        self.session.write_line("config factory")
        if b"Type YES" not in self.session.read_until(b"Type YES to continue:", 12):
            raise P4Error("config factory: no confirmation prompt")
        self.session.write_line("YES")
        out = self.session.read_until(b"factory reset complete", timeout)
        if b"factory reset complete" not in out:
            raise P4Error("config factory did not report completion")
        return out.decode("utf-8", "replace")

    def format_sd(self, label: str = "P4MINISHELL", timeout: float = 600.0) -> str:
        # A full FAT32 layout of a large card is synchronous and slow (tens of
        # seconds up to a few minutes); the old 180 s wait produced false
        # "format did not report completion" failures.
        self.session.reset_input()
        self.session.write_line(("format /V:%s" % label) if label else "format")
        if b"Type YES" not in self.session.read_until(b"Type YES to continue:", 12):
            raise P4Error("format: no confirmation prompt")
        self.session.write_line("YES")
        out = self.session.read_until(b"format: complete", timeout)
        if b"format: complete" not in out:
            raise P4Error("format did not report completion after %.0fs" % timeout)
        return out.decode("utf-8", "replace")

    # -- debugger verbs (the firmware's integrated debugger) ----------
    # Thin wrappers over the existing marker-synced run(); no second serial
    # path, no parser. The schema is owned by components/shell/shell_debug.c.
    def debug_log(self, bare=False, clear=False, timeout=30.0):
        if clear:
            return self.run("debug log /clear", timeout=timeout)
        return self.run("debug log" + (" /b" if bare else ""), timeout=timeout)

    def debug_mem(self, addr, length=128, bare=True, timeout=30.0):
        return self.run("debug mem %s %d%s" % (addr, length, " /b" if bare else ""),
                        timeout=timeout)

    def debug_peek(self, addr, bare=True, timeout=20.0):
        return self.run("debug peek %s%s" % (addr, " /b" if bare else ""), timeout=timeout)

    def debug_disk(self, lba, count=1, bare=True, timeout=30.0):
        return self.run("debug disk %s %d%s" % (lba, count, " /b" if bare else ""),
                        timeout=timeout)

    def debug_tasks(self, selector=None, bare=True, timeout=30.0):
        return self.run("debug task%s%s" % ((" " + selector) if selector else "",
                                            " /b" if bare else ""), timeout=timeout)

    def debug_snapshot(self, bare=True, timeout=30.0):
        return self.run("debug snapshot" + (" /b" if bare else ""), timeout=timeout)

    def debug_trace(self, verb="/status", timeout=20.0):
        return self.run("trace " + verb, timeout=timeout)
