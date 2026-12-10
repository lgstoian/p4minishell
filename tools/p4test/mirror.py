# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""mirror.py - screen model for the firmware TUI serial mirror.

The firmware's ``tui_flush`` mirrors each presented frame to the UART console
as ANSI (``tui mirror on``). Each mirrored row is written in place:

    ESC[<row>;1H  <SGR runs and cell text>  ESC[0m ESC[K

This module turns that stream back into an 80-column text screen so a suite
can assert what the TUI actually showed without a screenshot. It is a test
helper, not a second terminal: only the cursor-position / erase / SGR subset
the mirror emits is understood, and anything outside a mirrored row (the
ordinary transcript echo) is ignored.

Usage::

    m = MirrorScreen()
    m.feed(serial_text)
    assert "SNAKE" in m.row(2)
    assert m.contains("Score")
"""
from __future__ import annotations

import codecs
import re
from typing import List, Optional

# CSI: ESC [ params final-byte (0x40..0x7E). The mirror emits H, K and m.
_CSI_RE = re.compile(r"\x1b\[([0-9;?]*)([@-~])")

DEFAULT_ROWS = 25
DEFAULT_COLS = 80


class MirrorScreen:
    """One text screen assembled from mirrored TUI rows.

    ``feed()`` may be called many times with stream fragments; a row is
    committed when the next cursor-position or erase-to-end sequence arrives
    (the mirror always ends a row with ``ESC[K``). Rows are 0-based in
    ``rows`` and 1-based through ``row(n)``, matching the TUI grid.
    """

    def __init__(self, rows: int = DEFAULT_ROWS, cols: int = DEFAULT_COLS):
        self.rows_count = rows
        self.cols = cols
        self.rows: List[str] = [""] * rows
        self._row: Optional[int] = None
        self._buf: List[str] = []
        self._pending = ""
        self.frames = 0
        # Last non-empty text seen per row: a later clear must not erase the
        # evidence that the app did render something.
        self.history: List[str] = [""] * rows

    # -- internals ---------------------------------------------------------
    def _flush(self) -> None:
        if self._row is not None:
            text = "".join(self._buf).rstrip()
            self.rows[self._row] = text
            if text:
                self.history[self._row] = text
            self.frames += 1
        self._row = None
        self._buf = []

    # -- public ------------------------------------------------------------
    def feed(self, text: str) -> None:
        """Consume a stream fragment (already decoded text)."""
        text = self._pending + text
        self._pending = ""
        i = 0
        n = len(text)
        while i < n:
            ch = text[i]
            if ch == "\x1b":
                m = _CSI_RE.match(text, i)
                if m is None:
                    # A serial read can split an escape sequence: keep an
                    # incomplete CSI tail for the next feed instead of
                    # dropping it.
                    if re.match(r"\x1b(\[[0-9;?]*)?$", text[i:]):
                        self._pending = text[i:]
                        break
                    i += 1
                    continue
                params, final = m.group(1), m.group(2)
                i = m.end()
                if final == "H":
                    self._flush()
                    parts = params.split(";") if params else []
                    row = int(parts[0]) if parts and parts[0].isdigit() else 1
                    if 1 <= row <= self.rows_count:
                        self._row = row - 1
                elif final == "K":
                    self._flush()
                # SGR (m) and any other CSI are ignored for the text model.
                continue
            if self._row is not None and ch not in "\r\n":
                self._buf.append(ch)
            i += 1

    def row(self, n: int) -> str:
        """1-based row text, '' out of range."""
        if 1 <= n <= self.rows_count:
            return self.rows[n - 1]
        return ""

    def text(self) -> str:
        """The whole screen as newline-joined rows."""
        return "\n".join(self.rows)

    def ever_lit(self) -> int:
        """Rows that carried text at any point (surviving later clears)."""
        return sum(1 for r in self.history if r.strip())

    def contains(self, needle: str) -> bool:
        return any(needle in r for r in self.rows)

    def find(self, needle: str) -> Optional[int]:
        """1-based row containing @p needle, or None."""
        for i, r in enumerate(self.rows, 1):
            if needle in r:
                return i
        return None

    def reset(self) -> None:
        self._flush()
        self._pending = ""
        self.rows = [""] * self.rows_count
        self.frames = 0


class MirrorFeeder(MirrorScreen):
    """MirrorScreen fed with raw serial bytes.

    Wraps an incremental UTF-8 decoder so a multi-byte glyph split across two
    reads is never mangled into replacement characters.
    """

    def __init__(self, rows: int = DEFAULT_ROWS, cols: int = DEFAULT_COLS):
        super().__init__(rows, cols)
        self._decoder = codecs.getincrementaldecoder("utf-8")("replace")

    def feed_bytes(self, data: bytes) -> None:
        self.feed(self._decoder.decode(data))

    def reset(self) -> None:
        super().reset()
        self.history = [""] * self.rows_count
        self._decoder = codecs.getincrementaldecoder("utf-8")("replace")


def _selftest() -> int:
    """Prove the model: cursor addressing, erase, SGR, transcript noise."""
    failures = 0
    m = MirrorScreen(rows=5, cols=20)
    stream = (
        "PS /sdcard> draw box\n"                    # transcript noise
        "\x1b[2;1H\x1b[0m\x1b[38;2;255;0;0mHELLO\x1b[0m\x1b[K"
        "\x1b[4;1H\x1b[0mWORLD\x1b[K"
        "PS /sdcard> \n"                            # trailing transcript noise
    )
    m.feed(stream)
    if m.row(2) != "HELLO":
        print("FAIL row 2: %r" % m.row(2))
        failures += 1
    if m.row(4) != "WORLD":
        print("FAIL row 4: %r" % m.row(4))
        failures += 1
    if m.row(1) != "" or m.row(3) != "":
        print("FAIL: noise leaked into untouched rows")
        failures += 1
    if not m.contains("WORLD") or m.find("HELLO") != 2:
        print("FAIL: contains/find")
        failures += 1
    # Fragmented feed must produce the same screen.
    m2 = MirrorScreen(rows=5, cols=20)
    for chunk in (stream[:17], stream[17:40], stream[40:]):
        m2.feed(chunk)
    if m2.text() != m.text():
        print("FAIL: fragmented feed differs")
        failures += 1
    print("mirror selftest: %s" % ("PASS" if failures == 0 else "FAIL"))
    return failures


if __name__ == "__main__":
    raise SystemExit(1 if _selftest() else 0)
