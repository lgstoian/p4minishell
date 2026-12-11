# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""DeviceSession - the one serial session used by every P4MiniShell test.

Built on :mod:`shell_session` (the DTR-safe open) and :mod:`bg_run` (the
marker-sync idea). Prompt-tail matching alone is unsafe: deferred transcript
output legally trails the prompt, so idle commands match but a busy command
does not. Instead a unique ``echo`` marker is queued behind the command; the
worker is serial, so seeing the marker's own line proves OUR command finished.
Trailing async output is then drained to silence.

Also provides byte-exact binary framing (``BMPX`` screenshots, ``SDFX``
transfers) with a pushback buffer, because a chunked reader otherwise eats
the first bytes of the frame while looking for the "streaming" prelude.
"""
from __future__ import annotations

import os
import re
import sys
import time
from typing import Optional

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import serial  # noqa: E402

from shell_session import default_port, hard_reset, open_port  # noqa: E402

ANSI_RE = re.compile(rb"\x1b\[[0-9;?]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)")
ANSI_STR_RE = re.compile("\x1b\\[[0-9;?]*[ -/]*[@-~]|\x1b\\][^\x07\x1b]*(?:\x07|\x1b\\\\)")
PROMPT_GLUED = re.compile(r"^(?:PS \S*> *)+")
# A prompt may appear anywhere on a line when the serial-console prompt, the
# transcript echo, and the command output are glued together (see _marked).
PROMPT_ANY = re.compile(r"PS [^\s>]*> *")
# Read granularity for the drain loop. Short slices let the early-exit quiet
# detector react promptly instead of waiting out a 0.3 s read window.
READ_SLICE = 0.05
# How long the console must be quiet after a marker (with a fresh prompt)
# before the run returns without waiting the full ``silence`` budget.
QUIET_FLOOR = 0.06
# ROM boot-log reset-cause line, e.g. `rst:0x9 (TG1WDT_SYS_RST)`. The name in
# parentheses (when present) is kept verbatim, so attribution never depends on
# a local table; the raw code survives either way. This is how a silent reboot
# (no panic marker, F27 class) is distinguished from a deliberate hard reset.
RST_CAUSE_RE = re.compile(r"rst:0x([0-9a-fA-F]+)(?:\s+\(([A-Za-z0-9_]+)\))?")
PANICS = (
    b"Guru Meditation",
    b"Stack protection",
    b"Backtrace",
    b"assert failed",
    b"abort()",
    b"Task watchdog",
)

__all__ = ["DeviceSession", "P4Error", "PanicError", "read_until_self_test",
           "read_exact_self_test", "script_self_test"]


class P4Error(RuntimeError):
    """Generic device/test failure (timeouts, missing markers, bad protocol)."""


class PanicError(P4Error):
    """A panic/assert marker appeared in the device output."""


def strip_ansi_bytes(data: bytes) -> bytes:
    return ANSI_RE.sub(b"", data)


def strip_ansi(text: str) -> str:
    return ANSI_STR_RE.sub("", text)


def rst_cause_strings(text: str) -> list:
    """Extract every ``rst:0x`` boot-cause annotation from ``text``."""
    out = []
    for m in RST_CAUSE_RE.finditer(text):
        code = m.group(1).lower()
        name = m.group(2)
        out.append("rst:0x%s (%s)" % (code, name) if name else "rst:0x%s" % code)
    return out


class DeviceSession:
    """A live, DTR-safe USB-Serial-JTAG session to the board.

    Use as a context manager so the port is always released::

        with DeviceSession("COM3") as dev:
            print(dev.run("about"))
    """

    def __init__(self, port: Optional[str] = None, baud: int = 115200):
        self.port = (port or default_port()).upper()
        self.baud = baud
        self.ser: Optional[serial.Serial] = None
        self._rx = bytearray()
        self._tag = 0
        self._script_retries = 0
        self.boot_causes: list = []
        # Optional screen observer fed with every byte read (p4test.mirror).
        self.mirror = None
        self.open()

    # -- lifecycle -------------------------------------------------------
    def open(self) -> None:
        if self.ser is not None:
            return
        self.ser = open_port(self.port, self.baud, timeout=0.3)
        self._rx.clear()
        self.boot_causes = []

    def close(self) -> None:
        if self.ser is not None:
            try:
                self.ser.close()
            finally:
                self.ser = None

    def __enter__(self) -> "DeviceSession":
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    def hard_reset(self, settle: float = 0.5) -> None:
        """Power-cycle via esptool, then reopen and wait for the prompt.

        esptool's reset intermittently fails on these USB-Serial/JTAG boards
        (bugs.md F42); the failure used to be ignored, so the suite then talked
        to a board that still had the previous app running and reported a
        cascade of unrelated command timeouts. Retry, and say so when the board
        could not be reset at all.
        """
        self.close()
        ok = False
        for _ in range(3):
            ok = hard_reset(self.port)
            if ok:
                break
            time.sleep(1.0)
        if not ok:
            raise P4Error("hard_reset %s: esptool could not reset the board"
                          % self.port)
        time.sleep(settle)
        self.open()
        self.wait_prompt(timeout=25.0)

    # -- low-level byte I/O ---------------------------------------------
    def reset_input(self) -> None:
        self._rx.clear()
        if self.ser is not None:
            self.ser.reset_input_buffer()

    def _read_serial(self, n: int, timeout: float) -> bytes:
        assert self.ser is not None
        end = time.time() + timeout
        while time.time() < end:
            chunk = self.ser.read(n)
            if chunk:
                # Optional screen observer (p4test.mirror.MirrorFeeder): every
                # byte the session reads passes through here, so a suite can
                # assert what the TUI mirrored without touching the read paths.
                if self.mirror is not None:
                    self.mirror.feed_bytes(chunk)
                return chunk
        return b""

    def read_exact(self, n: int, timeout: float = 30.0,
                   stall: Optional[float] = None) -> bytes:
        """Read exactly ``n`` bytes, using the pushback buffer first.

        Two windows, because a healthy-but-slow board stream is not a dead one
        (the s25 streaming notes: under load a BMPX/SDFX stream sustains
        ~46-69 KB/s versus ~512 KB/s idle, so a wall-clock window expired
        against a payload that was still arriving structurally clean — the
        shortfall was the in-flight tail, not lost bytes):

          * ``stall`` (default: ``timeout``) is the NO-PROGRESS window. The
            read fails early only when no byte has arrived for ``stall``
            seconds; a caller's per-chunk progress keeps resetting it. Long
            byte streams get a small stall (10-20 s) so a genuinely stalled
            device fails within seconds, while the transfer keeps its full
            wall-clock budget.
          * ``timeout`` stays the absolute backstop: even a continuous
            trickle cannot outlive it.

        Policy by caller shape: a fast status/size read wants
        ``stall == timeout`` (any gap is fatal); only a long byte stream
        needs the split. Long-stream stalls must exceed the board's
        measured worst-case inter-byte gap — under sweep load the console
        task is priority-1 and gets starved for multi-second windows, so a
        healthy stream pauses mid-frame (measured >=10 s; the s25 round
        failed at a 10 s stall with every shortfall ~13 mod 64 bytes, the
        board stopping after a partial USB packet). A ``stall`` larger
        than ``timeout`` is clamped — the wall clock is always the binding
        window. Callers that do not pass ``stall`` keep the old
        single-window behaviour exactly (``stall`` defaults to
        ``timeout``), so existing callers are unchanged.
        """
        if stall is None:
            stall = timeout
        stall = min(stall, timeout)
        out = bytearray()
        if self._rx:
            take = min(n, len(self._rx))
            out += self._rx[:take]
            del self._rx[:take]
        end = time.time() + timeout
        last_byte = time.time()
        stalled = False
        while len(out) < n:
            if time.time() >= end:
                break
            chunk = self._read_serial(
                n - len(out),
                max(0.05, min(stall, end - time.time())))
            if chunk:
                out += chunk
                last_byte = time.time()
            elif time.time() - last_byte >= stall:
                stalled = True
                break
        if len(out) != n:
            if stalled:
                raise P4Error("read_exact(%d) got %d bytes: no byte for "
                              "%.1fs (stall window)" % (n, len(out), stall))
            raise P4Error("read_exact(%d) got %d bytes within %.1fs"
                          % (n, len(out), timeout))
        return bytes(out)

    def read_until(self, marker: bytes, timeout: float = 15.0,
                   required: bool = False) -> bytes:
        """Read through ``marker`` inclusive; leftover goes to the pushback.

        ``required=True`` is for callers whose next step is only meaningful if
        the marker actually arrived (app start/done markers, binary frame magic,
        confirmation prompts). On timeout it raises :class:`P4Error` instead of
        handing back a buffer that merely happens to contain the *previous*
        command's output - the stale-buffer false green recorded in
        docs/AUDIT_2026-11.md (finding 4). The bytes read are kept in the
        pushback so nothing is lost; a failed caller never receives them as a
        successful result.

        The default stays ``False`` for the deliberately optional waits (e.g.
        "is a confirmation prompt present?"). Such a return is NOT proof that
        the marker was seen: callers must check ``marker in result`` themselves,
        or pass ``required=True``.
        """
        marker = marker.encode() if isinstance(marker, str) else marker
        buf = bytearray(self._rx)
        self._rx.clear()
        end = time.time() + timeout
        while marker not in buf and time.time() < end:
            chunk = self._read_serial(4096, max(0.1, end - time.time()))
            if chunk:
                buf += chunk
        idx = buf.find(marker)
        if idx < 0:
            # Never discard bytes: a retry or a different caller can still use
            # them. But a required marker must not produce a green result.
            self._rx.extend(buf)
            if required:
                tail = bytes(buf[-160:]).decode("utf-8", "replace")
                raise P4Error("read_until(%r): marker not seen within %.1fs "
                              "(%d byte(s) read, no marker)\n%s"
                              % (marker, timeout, len(buf), tail))
            return bytes(buf)
        end_i = idx + len(marker)
        self._rx.extend(buf[end_i:])
        return bytes(buf[:end_i])

    def read_for(self, seconds: float) -> str:
        """Drain whatever arrives in the window; returns ANSI-stripped text."""
        buf = bytearray(self._rx)
        self._rx.clear()
        end = time.time() + seconds
        while time.time() < end:
            chunk = self._read_serial(4096, max(0.05, end - time.time()))
            if chunk:
                buf += chunk
        text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
        self._analyze(text)
        return text

    def quiet_for(self, budget: float, floor: float = 0.8) -> bool:
        """Consume output until the console is quiet for ``floor`` seconds.

        Used where an app owns the serial input and no marker can be awaited:
        the app's own startup chatter is drained into the pushback (so a later
        ``read_until`` still sees its markers) and the wait ends on the first
        quiet gap instead of the full ``budget``, which stays a hard cap.
        Returns True when the quiet gap was reached.
        """
        end = time.time() + budget
        last = time.time()
        buf = bytearray()
        while time.time() < end:
            remaining = max(0.02, min(0.1, end - time.time()))
            chunk = self._read_serial(4096, remaining)
            if chunk:
                buf += chunk
                last = time.time()
                self._analyze(strip_ansi(
                    strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace")))
            elif time.time() - last >= floor:
                self._rx.extend(buf)
                return True
        self._rx.extend(buf)
        return False

    def wait_prompt(self, timeout: float = 15.0) -> str:
        buf = bytearray()
        end = time.time() + timeout
        while time.time() < end:
            chunk = self._read_serial(4096, max(0.05, end - time.time()))
            if not chunk:
                continue
            buf += chunk
            text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
            if text.rstrip().endswith(">") or re.search(r"PS .*>\s*$", text):
                break
        text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
        self._analyze(text)
        return text

    def write(self, data: bytes) -> None:
        assert self.ser is not None
        self.ser.write(data)

    def write_line(self, text: str) -> None:
        self.write((text + "\r\n").encode())

    # -- marker-synchronised command execution ---------------------------
    def _next_tag(self) -> str:
        # No leading/trailing underscores: the shell `echo` treats `__x__` as
        # bold and `_x_` as italic markup, so those delimiters never survive.
        self._tag += 1
        return "P4TAG%dX%d" % (int(time.time()) % 1000000, self._tag)

    @staticmethod
    def _marked(text: str, tag: str) -> bool:
        for line in text.splitlines():
            raw = strip_ansi(line)
            # The command echo (`echo <tag>`) and the tag output can share a
            # line when a prompt, the transcript echo, and the output are glued
            # (the serial console and the UI render prompts independently).
            # Remove the echo wherever it appears, strip any prompt, then
            # require the remaining text to be exactly the tag.
            probe = raw.replace("echo %s" % tag, "")
            probe = PROMPT_ANY.sub("", probe).strip()
            if probe == tag:
                return True
        return False

    @staticmethod
    def _drop_echo(text: str, cmd: str) -> str:
        """Remove the shell's echo of ``cmd`` from ``text``.

        The interactive prompt echoes every submitted line, so a captured
        transcript contains the command itself. A negative assertion such as
        ``if exist X echo FLAG`` (want=False) would then match the echoed
        command and always fail. Dropping the one line equal to the submitted
        command makes the returned text the command's *response* only.
        """
        target = strip_ansi(cmd).strip()
        out = []
        removed = False
        for line in text.splitlines():
            probe = PROMPT_GLUED.sub("", strip_ansi(line)).strip()
            if not removed and target and probe == target:
                removed = True
                continue
            out.append(line)
        return "\n".join(out)

    def run(
        self,
        cmd: str,
        timeout: float = 30.0,
        settle: float = 0.0,
        silence: float = 0.25,
        drop_echo: bool = True,
    ) -> str:
        """Run ``cmd`` and return its ANSI-stripped output.

        Queues ``echo <unique>`` behind the command and drains until that
        marker line appears, then keeps reads until ``silence`` seconds of no
        traffic (deferred transcript output, background chatter). The echo of
        ``cmd`` is removed unless ``drop_echo`` is false.

        ``settle`` defaults to zero: the marker is queued as soon as the command
        is, so a fast command pays no fixed floor, and a slow one simply runs
        before the marker. Raise it only for a command known to open a modal
        (a modal that is already up eats the marker as input). Once the marker
        is seen, an early-exit quiet detector (``QUIET_FLOOR`` after a prompt)
        ends the drain instead of always waiting the full ``silence``.
        """
        assert self.ser is not None
        tag = self._next_tag()
        self.reset_input()
        before = len(self.boot_causes)
        self.write_line(cmd)
        if settle > 0:
            time.sleep(settle)
        self.write_line("echo " + tag)

        buf = bytearray()
        end = time.time() + timeout
        marked = False
        last_data = time.time()
        text = ""
        # The prompt is printed as soon as the line is accepted, not when the
        # worker finishes. A slow command (SD trash cleanup, network fetch) can
        # therefore swallow one queued marker. Re-send it until seen; the echo is
        # idempotent and a duplicate tag line is filtered out below.
        retries = 0
        next_marker = time.time() + 2.0
        while time.time() < end:
            chunk = self._read_serial(4096, READ_SLICE)
            if chunk:
                buf += chunk
                last_data = time.time()
                text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
                self._analyze(text)
                if self._marked(text, tag):
                    marked = True
            elif marked:
                quiet = time.time() - last_data
                if quiet > silence:
                    break
                # Early exit: the marker has printed and the console is already
                # quiet with a fresh prompt, so deferred chatter is unlikely.
                # A modal/editor holds the prompt back, so this cannot fire
                # while one is open (the caller keeps the large settle there).
                if quiet >= QUIET_FLOOR and self._marker_settled(text, tag):
                    break
            if not marked and retries < 20 and time.time() >= next_marker:
                self.write_line("echo " + tag)
                retries += 1
                next_marker = time.time() + 2.0
        text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
        if not marked:
            self._analyze(text)
            causes = self.boot_causes[before:]
            note = ("\ndevice reset cause: %s" % ", ".join(causes)) if causes else ""
            raise P4Error("run(%r): marker %s not seen within %ss%s\n%s"
                          % (cmd, tag, timeout, note, text[-800:]))
        if drop_echo:
            text = self._drop_echo(text, cmd)
        # Retried markers leave duplicate `echo <tag>` lines; they are harness
        # bookkeeping, never device output.
        text = "\n".join(line for line in text.splitlines()
                         if tag not in line)
        return text

    def run_script(self, lines, timeout: float = 90.0,
                   settle: float = 0.0, labels=None) -> dict:
        """Queue several commands, each followed by its own ``echo`` sentinel.

        Returns ``{tag: text}`` with each command's response (or
        ``{label: text}`` when ``labels`` names them). The worker is serial, so
        queuing N commands costs one round trip instead of N: the old
        per-command ``settle``/drain floor dominated read-only status suites.
        Only use this for commands that do **not** open a modal - a modal that
        is already up consumes the next queued line as input. ``settle`` exists
        for that case and is zero by default.
        """
        assert self.ser is not None
        cmds = [str(line) for line in lines]
        if labels is not None and len(labels) != len(cmds):
            raise P4Error("run_script: %d labels for %d commands"
                          % (len(labels), len(cmds)))
        tags = [self._next_tag() for _ in cmds]
        result = self._run_script_once(cmds, tags, timeout, settle)
        if any(not block.strip() for block in result.values()):
            # A burst can reorder the transcript: the console appends the queued
            # prompt+command lines faster than the worker appends their output,
            # so a sentinel can land after the next command and its block reads
            # empty. Re-run only the empty commands, one marker round trip each,
            # and keep the result when it produced output. A command that is
            # legitimately silent stays empty (and its check still fails).
            for tag, block in list(result.items()):
                if block.strip():
                    continue
                try:
                    retried = self.run(cmds[tags.index(tag)], timeout=timeout)
                except P4Error:
                    continue
                if retried.strip():
                    result[tag] = retried
        if labels is not None:
            return {label: result[tag] for label, tag in zip(labels, tags)}
        return result

    def _run_script_once(self, cmds, tags, timeout, settle) -> dict:
        """Send the batch once and split it; raise when a sentinel is missing."""
        self.reset_input()
        before = len(self.boot_causes)
        for cmd, tag in zip(cmds, tags):
            self.write_line(cmd)
            if settle > 0:
                time.sleep(settle)
            self.write_line("echo " + tag)

        buf = bytearray()
        end = time.time() + timeout
        last_data = time.time()
        text = ""
        seen = set()
        while time.time() < end and len(seen) < len(tags):
            chunk = self._read_serial(4096, READ_SLICE)
            if chunk:
                buf += chunk
                last_data = time.time()
                text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
                self._analyze(text)
                for tag in tags:
                    if tag not in seen and self._marked(text, tag):
                        seen.add(tag)
            elif len(seen) == len(tags) and time.time() - last_data > QUIET_FLOOR * 3:
                break
        text = strip_ansi(strip_ansi_bytes(bytes(buf)).decode("utf-8", "replace"))
        missing = [t for t in tags if t not in seen]
        if missing:
            self._analyze(text)
            causes = self.boot_causes[before:]
            note = ("\ndevice reset cause: %s" % ", ".join(causes)) if causes else ""
            raise P4Error("run_script(%r...): %d/%d marker(s) not seen within "
                          "%ss (%s)%s\n%s"
                          % (cmds[0], len(missing), len(tags),
                             ",".join(missing), timeout, note, text[-800:]))
        return self._split_script(text, cmds, tags)

    @staticmethod
    def _line_probe(line: str) -> str:
        return PROMPT_ANY.sub("", strip_ansi(line)).strip()

    def _split_script(self, text: str, cmds, tags) -> dict:
        """Cut the batched transcript into one response block per sentinel.

        The block for ``cmds[i]`` runs from the previous sentinel's output
        line up to THIS sentinel's output line. The console prints a queued
        line's prompt+echo as soon as the line is accepted, which can be
        while the worker is still streaming the previous command's deferred
        output (``sd info``'s fs-stats tail, a slow chkdsk pass) - so the
        console echo of ``echo <tag>`` can sit in the MIDDLE of this block,
        and ending the block at that echo mis-slices it (the v1.7.0 sweep's
        5/10 ``sd info`` mis-slices, on both boards). The worker is serial,
        so the tag's own OUTPUT line can never precede this command's
        output; ending there keeps every such tail in the right block. The
        interior sentinel bookkeeping (the early echo line, prompt re-prints)
        is dropped below, so a clean transcript splits exactly as before.
        """
        lines = text.splitlines()
        out = {}
        tag_at = {}
        for i, line in enumerate(lines):
            raw = strip_ansi(line)
            for tag in tags:
                if tag in tag_at:
                    continue
                # Mirror _marked's normalisation: the console can glue the
                # prompt and the tag output onto one line.
                probe = PROMPT_ANY.sub("", raw.replace("echo " + tag, "")).strip()
                if probe == tag:
                    tag_at[tag] = i
        for index, tag in enumerate(tags):
            start = tag_at[tags[index - 1]] + 1 if index else 0
            stop = tag_at[tag]
            seg = lines[start:max(start, stop)]
            # The submitted command's own console echo leads the block.
            if seg and self._line_probe(seg[0]) == cmds[index].strip():
                seg = seg[1:]
            # Sentinels are harness bookkeeping: an early console echo of this
            # block's own `echo <tag>` (see above) is dropped wherever it sits.
            seg = [line for line in seg
                   if self._line_probe(line) not in ("echo " + tag, tag)]
            # A trailing prompt re-print belongs to the console, not the block.
            while seg and self._line_probe(seg[-1]) == "":
                seg.pop()
            out[tag] = "\n".join(seg).strip("\n")
        return out

    @staticmethod
    def _marker_settled(text: str, tag: str) -> bool:
        """True when the tail after ``tag`` is just a fresh prompt."""
        idx = text.rfind(tag)
        if idx < 0:
            return False
        tail = text[idx + len(tag):].strip()
        if not tail:
            return True
        return bool(re.fullmatch(r"(?:PS [^\s>]*>|>)\s*", tail))

    # -- interactive helpers --------------------------------------------
    def send(self, text: str, settle: float = 0.4) -> str:
        """Send a line without waiting for a marker; return what follows."""
        self.write_line(text)
        return self.read_for(settle)

    def read_binary_frame(self, magic: bytes, size_timeout: float = 15.0,
                          data_timeout: float = 120.0,
                          stall: float = 45.0) -> bytes:
        # Scan through any interleaved log text (the board keeps emitting
        # E/W/I lines while a binary stream is framed) until the magic appears,
        # instead of assuming the very next bytes are the header. Without this,
        # a single log line between the "streaming" notice and the frame made
        # the capture fail with `bad frame magic` (the visual-sweep flake).
        # The magic is load-bearing: a missing one must raise, never fall
        # through to reading a size out of stale transcript bytes.
        prelude = self.read_until(magic, size_timeout, required=True)
        size = int.from_bytes(self.read_exact(4, size_timeout), "little")
        # The payload is a long byte stream, not a status read: the stall
        # window (no byte for `stall` seconds) is what fails early on a
        # genuinely dead device, while the wall clock only bounds the healthy
        # slow stream (the s25 streaming shortfalls). The 4-byte size read
        # above stays a fast status read (stall == timeout).
        return self.read_exact(size, data_timeout, stall)
    # -- panic detection -------------------------------------------------
    def _analyze(self, text: str) -> None:
        """Record any boot reset causes in ``text``, then raise on panics.

        The rom-boot ``rst:0x`` line is the only reliable crash class evidence
        for a silent reboot (bugs.md F27 sweep 3): the cause code/name tells a
        task-WDT reboot apart from a software restart or a brownout without any
        panic marker to catch.
        """
        for cause in rst_cause_strings(text):
            # A boot prints its cause line once; skip an immediate repeat so a
            # burst containing the same banner does not inflate the trace.
            if not self.boot_causes or self.boot_causes[-1] != cause:
                self.boot_causes.append(cause)
        self._check_panic(text)

    @staticmethod
    def _check_panic(text: str) -> None:
        for marker in PANICS:
            if marker.decode() in text:
                # Keep the surrounding output: the task-watchdog task list and
                # the backtrace are what identify the failing task; dropping
                # them left two full-sweep crashes unattributable.
                idx = text.find(marker.decode())
                start = max(0, idx - 600)
                tail = text[start:idx + 1200].replace("\r", "")
                raise PanicError("panic marker %r in output:\n%s"
                                 % (marker.decode(), tail))


class _FakeReader:
    """Minimal stand-in for the byte-I/O half of :class:`DeviceSession`."""

    def __init__(self, chunks=(), pushback=b""):
        self._rx = bytearray(pushback)
        self._chunks = list(chunks)

    def _read_serial(self, n, timeout):
        return self._chunks.pop(0) if self._chunks else b""


def read_until_self_test() -> int:
    """Host-only red canary for marker-synchronised reads (no board needed).

    Proves the three properties a suite depends on: a marker already in the
    pushback is consumed through its end, a trailing byte stays buffered, and
    ``required=True`` raises on a missing marker instead of returning stale
    output that would otherwise be mistaken for success.
    """
    checks = []

    fake = _FakeReader(pushback=b"junk[OK]tail")
    got = DeviceSession.read_until(fake, b"[OK]", 0.05)
    checks.append(("marker in pushback returned through end",
                   got == b"junk[OK]" and bytes(fake._rx) == b"tail"))

    fake = _FakeReader(chunks=[b"stale output"])
    got = DeviceSession.read_until(fake, b"[OK]", 0.05)
    checks.append(("optional wait keeps stale bytes without a marker",
                   got == b"stale output" and bytes(fake._rx) == b"stale output"
                   and b"[OK]" not in got))

    fake = _FakeReader(chunks=[b"stale output"])
    raised = False
    try:
        DeviceSession.read_until(fake, b"[OK]", 0.05, required=True)
    except P4Error:
        raised = True
    checks.append(("required marker missing raises", raised and
                   bytes(fake._rx) == b"stale output"))

    fake = _FakeReader(chunks=[b"first ", b"chunk[OK]rest"])
    got = DeviceSession.read_until(fake, b"[OK]", 0.05, required=True)
    checks.append(("required marker arriving later is accepted",
                   got == b"first chunk[OK]" and bytes(fake._rx) == b"rest"))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    bad = sum(1 for _n, ok in checks if not ok)
    print("read_until self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


def read_exact_self_test() -> int:
    """Host-only red canary for the stall-aware read_exact (no board needed).

    Proves the three properties the streaming fix depends on: (a) a quiet gap
    longer than the stall window fails early even with the wall clock left,
    (b) a continuous (here: fast) trickle completes instead of being killed by
    a total-duration stall, and (c) a caller that does not pass ``stall``
    keeps the old single-window behaviour (stall == timeout).
    """
    import time as _time

    class _TimedFake:
        """A reader whose byte source honours the read window by sleeping."""

        def __init__(self, chunks, sleep_per_call=0.0, sleep_first_call=0.0):
            self._rx = bytearray()
            self._chunks = list(chunks)
            self._sleep = sleep_per_call
            self._first_sleep = sleep_first_call
            self.calls = 0

        def _read_serial(self, n, _timeout):
            self.calls += 1
            if self.calls == 1 and self._first_sleep:
                _time.sleep(self._first_sleep)
            elif self._sleep:
                _time.sleep(self._sleep)
            chunk = self._chunks.pop(0) if self._chunks else b""
            # The real serial read returns at most n bytes per call and the
            # unread remainder stays in the OS buffer; keep it queued so the
            # pushback+serial handoff splits exactly like live I/O.
            if len(chunk) > max(0, n):
                self._chunks.insert(0, chunk[max(0, n):])
                chunk = chunk[:max(0, n)]
            return chunk

    checks = []

    # (a) A gap with no byte for longer than `stall` raises, even though the
    # wall-clock `timeout` still had plenty of budget left. The old code
    # would have burned the full 5 s window before failing.
    fake = _TimedFake(chunks=[], sleep_first_call=0.2)
    started = _time.time()
    raised = False
    stalled_msg = False
    try:
        DeviceSession.read_exact(fake, 4, timeout=5.0, stall=0.1)
    except P4Error as exc:
        raised = True
        stalled_msg = "stall window" in str(exc)
    elapsed = _time.time() - started
    checks.append(("gap > stall raises early within timeout",
                   raised and stalled_msg and elapsed < 4.9))

    # (b) A continuous trickle completes inside the wall clock: progress
    # keeps resetting the stall clock, so the transfer is never killed for
    # taking longer than the stall window in total (the slow total is the
    # point - a total-duration interpretation of `stall` would fail this).
    fake = _TimedFake(chunks=[b"1", b"2", b"3", b"4", b"5", b"6", b"7", b"8"],
                      sleep_per_call=0.02)
    got = DeviceSession.read_exact(fake, 8, timeout=3.0, stall=0.2)
    checks.append(("continuous trickle completes within timeout",
                   got == b"12345678"))

    # (c) Default behaviour is unchanged for existing callers: no `stall`
    # argument behaves as stall == timeout (one silent window, then raise).
    fake = _TimedFake(chunks=[])
    fake._rx = bytearray(b"ab")
    fake._chunks = [b"c"]
    raised = False
    started = _time.time()
    try:
        DeviceSession.read_exact(fake, 4, timeout=0.3)
    except P4Error:
        raised = True
    elapsed = _time.time() - started
    checks.append(("default (stall == timeout) unchanged",
                   raised and 0.25 <= elapsed < 1.0))

    # Pushback consumption still wins over the serial reader, and the unread
    # serial remainder stays queued (the OS buffer equivalent) for the next
    # read instead of being lost.
    fake = _TimedFake(chunks=[b"tail"])
    fake._rx = bytearray(b"head")
    got = DeviceSession.read_exact(fake, 6, timeout=1.0)
    checks.append(("pushback consumed first",
                   got == b"headta" and fake._chunks == [b"il"]))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    bad = sum(1 for _n, ok in checks if not ok)
    print("read_exact self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


class _ScriptFake(DeviceSession):
    """A DeviceSession whose tag source and byte source are scripted."""

    def __init__(self, cmds, outputs, tags):
        self.ser = True
        self._rx = bytearray()
        self._tag = 0
        self._script_retries = 0
        self.boot_causes = []
        self._tags = list(tags)
        lines = []
        for cmd, tag in zip(cmds, tags):
            lines.append(cmd)
            lines.append(outputs.get(cmd, ""))
            lines.append("echo " + tag)
            lines.append(tag)
        body = "\r\n".join(line for line in lines if line != "")
        self._chunks = [(body + "\r\nPS > ").encode()]
        self.write_line = lambda _text: None
        self.reset_input = lambda: None

    def _next_tag(self):
        # A retry (see run_script) can ask for more tags than were scripted.
        self._tag += 1
        return self._tags.pop(0) if self._tags else "P4FAKETAG%d" % self._tag

    def _read_serial(self, n, timeout):
        return self._chunks.pop(0) if self._chunks else b""


def script_self_test() -> int:
    """Host-only red canary for batched command segmentation (no board)."""
    cmds = ["alpha one", "beta two", "gamma three"]
    outputs = {"alpha one": "ALPHA-OUT\nline2", "beta two": "",
               "gamma three": "G-OUT"}
    fake = _ScriptFake(cmds, outputs, ["TAGA", "TAGB", "TAGC"])
    got = fake.run_script(cmds, timeout=2.0)
    checks = [
        ("every sentinel mapped", set(got) == {"TAGA", "TAGB", "TAGC"}),
        ("first response isolated", got.get("TAGA") == "ALPHA-OUT\nline2"),
        ("empty response preserved", got.get("TAGB") == ""),
        ("last response isolated", got.get("TAGC") == "G-OUT"),
    ]
    labelled = _ScriptFake(["cmd1", "cmd2"], {"cmd1": "out1", "cmd2": "out2"},
                           ["T1", "T2"])
    named = labelled.run_script(["cmd1", "cmd2"], timeout=2.0,
                                labels=["first", "second"])
    checks.append(("labels map to responses",
                   named == {"first": "out1", "second": "out2"}))
    missing = _ScriptFake(["a", "b"], {"a": "", "b": ""}, ["T1", "T2"])
    missing._chunks = [b"a\r\n\r\necho T1\r\nT1\r\nPS > "]
    raised = False
    try:
        missing.run_script(["a", "b"], timeout=0.3)
    except P4Error:
        raised = True
    checks.append(("missing sentinels raise", raised))
    # A deferred output tail can trail the console's early echo of the NEXT
    # queued sentinel (the console prints the prompt+echo when the line is
    # accepted, while the worker is still running the previous command). The
    # block must keep that tail instead of ending at the early echo line.
    inter = _ScriptFake(["sd info", "disk detail"], {}, ["TAGA", "TAGB"])
    inter._chunks = [(
        "sd info\r\n"
        "sd.mount_point: /sdcard\r\n"
        "sd.fs_total: 15.0 GiB\r\n"
        "PS /sdcard> echo TAGA\r\n"
        "sd.fs_used: 79.8 MiB\r\n"
        "sd.fs_free: 14.9 GiB\r\n"
        "TAGA\r\n"
        "PS /sdcard> disk detail\r\n"
        "disk.number: 0\r\n"
        "PS /sdcard> echo TAGB\r\n"
        "TAGB\r\n"
        "PS /sdcard> ").encode()]
    got = inter.run_script(["sd info", "disk detail"], timeout=2.0)
    checks.append(("deferred tail survives an early sentinel echo",
                   "sd.fs_free:" in got.get("TAGA", "") and
                   "sd.fs_used:" in got.get("TAGA", "") and
                   "disk.number: 0" in got.get("TAGB", "")))
    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    bad = sum(1 for _n, ok in checks if not ok)
    print("run_script self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0

