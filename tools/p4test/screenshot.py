# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Streaming-screenshot capture and pixel verification.

The firmware ``screenshot`` command (no argument) suspends the console reader
and streams ``BMPX`` + LE32 size + raw 24-bit BMP over USB-Serial-JTAG. This
module is the single host reader of that protocol (the old copy-pasted BMPX
readers in bounce/plot/gfx tests all route here now), plus a small pixel model
for asserting that what reached the panel actually looks right.
"""
from __future__ import annotations

import os
import struct
import time
from dataclasses import dataclass, field
from typing import Optional, Tuple

from .session import DeviceSession, P4Error

try:
    import numpy as np
except ImportError:  # pragma: no cover - Pillow is required, numpy is not
    np = None

DEFAULT_OUT = os.path.join(os.getcwd(), "screenshots")

# The ONE set of pixel-comparison tolerances. Suites import these instead of
# inventing a private threshold (or a private Bmp/comparator). Byte-exact
# comparisons against a saved RGB565 BMP use TOL_EXACT; sampled colours on a
# live screenshot are deliberately looser.
TOL_EXACT = 0        # saved BMP vs the exact RGB565 quantisation
TOL_RGB = 24         # Bmp.count_near default (near-colour counting)
TOL_LIVE = 40        # colour blob on a live screenshot (canvas/sprite)
TOL_TEXT = 48        # bright text sampled on a live screenshot
TOL_DIFF = 16        # diff_ratio default (frame-to-frame change)
TOL_FRAME = 16       # golden-frame parity (appdiff / host gates)


@dataclass
class Bmp:
    width: int
    height: int
    bpp: int
    top_down: bool
    data: bytes          # raw pixel bytes
    stride: int
    data_offset: int
    _array: object = field(default=None, repr=False, compare=False)

    def _build_array(self):
        """Materialise an origin-top-left ``(height, width, 3)`` uint8 view."""
        if np is None:
            raise P4Error("numpy is required for pixel assertions "
                          "(pip install numpy)")
        channels = self.bpp // 8
        if channels < 3:
            raise P4Error("unsupported BMP bpp=%d" % self.bpp)
        rows = self.height
        raw = np.frombuffer(self.data, dtype=np.uint8,
                            count=rows * self.stride,
                            offset=self.data_offset).reshape(rows, self.stride)
        block = raw[:, :self.width * channels].reshape(rows, self.width, channels)
        # BMP stores BGR(A); the public model is RGB.
        rgb = block[..., 2::-1]
        if not self.top_down:
            rgb = rgb[::-1]
        self._array = rgb
        return rgb

    @property
    def array(self):
        """Lazily built numpy pixels; one conversion per capture."""
        if self._array is None:
            return self._build_array()
        return self._array

    def px(self, x: int, y: int) -> Tuple[int, int, int]:
        """Return (r, g, b) at (x, y), origin top-left."""
        r, g, b = self.array[y, x]
        return int(r), int(g), int(b)

    def region_mean(self, x: int, y: int, w: int, h: int) -> Tuple[float, float, float]:
        x0, y0 = max(0, x), max(0, y)
        x1, y1 = min(self.width, x + w), min(self.height, y + h)
        if x1 <= x0 or y1 <= y0:
            return (0.0, 0.0, 0.0)
        block = self.array[y0:y1, x0:x1].reshape(-1, 3).astype(np.float32)
        mean = block.mean(axis=0)
        return (float(mean[0]), float(mean[1]), float(mean[2]))

    def count_near(self, x: int, y: int, w: int, h: int,
                   rgb: Tuple[int, int, int], tol: int = TOL_RGB) -> int:
        x0, y0 = max(0, x), max(0, y)
        x1, y1 = min(self.width, x + w), min(self.height, y + h)
        if x1 <= x0 or y1 <= y0:
            return 0
        block = self.array[y0:y1, x0:x1].astype(np.int16)
        delta = np.abs(block - np.array(rgb, dtype=np.int16)).max(axis=2)
        return int((delta <= tol).sum())

    def to_image(self):
        from PIL import Image
        return Image.fromarray(self.array, "RGB")

    def save_png(self, path: str) -> str:
        self.to_image().save(path)
        return path


def _parse_bmp(data: bytes) -> Bmp:
    if len(data) < 54 or data[0:2] != b"BM":
        raise P4Error("not a BMP (%r)" % data[:4])
    data_offset = struct.unpack_from("<I", data, 10)[0]
    width = struct.unpack_from("<i", data, 18)[0]
    height = struct.unpack_from("<i", data, 22)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    top_down = height < 0
    height = abs(height)
    stride = ((width * bpp // 8 + 3) // 4) * 4
    return Bmp(width, height, bpp, top_down, data, stride, data_offset)


def parse_bmp(data: bytes) -> Bmp:
    """Parse a BMP captured on the device (``screenshot <file>`` -> pull).

    The streaming path returns a :class:`Bmp` already; suites that compare an
    app-written BMP (for example TCMD's documented ``p`` snap key) parse the
    pulled bytes with this so both paths share one pixel model.
    """
    return _parse_bmp(data)


def capture(dev: DeviceSession, out_dir: Optional[str] = None,
            name: Optional[str] = None, timeout: float = 120.0,
            unwind: bool = True) -> Bmp:
    """Grab the live screen (works while a modal/editor is open).

    The device takes the LVGL port lock with a zero wait, so a frame that is
    mid-render can refuse once with "could not acquire LVGL lock". That is
    transient (not a fault), so a bounded retry absorbs it instead of failing
    a suite on a timing race. The same retry absorbs a polluted prelude: when
    a dogfooding action fires `screenshot` while an app/modal is still
    streaming, the read picks up that output before the prelude, which also
    clears once the line is drained and re-issued.

    When a foreground app owns the serial input, it swallows the screenshot
    line (a batch `ask` eats it as an answer, a `choice` key loop eats it as
    keys) and no prelude ever arrives. With ``unwind=True`` (default) the
    retry sends the documented foreground break (Ctrl-C) so a shell-owned
    modal cancels and the capture can proceed at the shell; callers that
    screenshot shell-owned modals (dogfood actions, visual sweep) rely on
    this. With ``unwind=False`` no break is sent: the capture fails with
    ``P4Error`` and the foreground app is left alive. Pass ``unwind=False``
    when the app under test must survive the screenshot: Ctrl-C aborts a
    batch at a line modal, which killed ADVENT's `ask` loop (and TCMD's key
    loop state) in every full-suite s14 run while standalone runs passed,
    because the game reached `ask` before the screenshot line arrived only
    in the prefix state. Fewer attempts are made without unwind: an app that
    owns the input never yields, so re-sending only feeds it more junk.
    """
    attempts = 4 if unwind else 2
    raw = None
    last_error = None
    for attempt in range(attempts):
        dev.reset_input()
        dev.write_line("screenshot")
        try:
            # v1.4.3 keeps the transcript clean: successful screenshots are
            # header-only, so there is no "streaming" notice to wait for. The
            # BMPX magic is the prelude; read_binary_frame scans past any
            # interleaved log text. The prelude window is 30 s because the
            # board can legitimately take ~10 s to start a capture under
            # sweep load (the console task is priority-1); the payload gets
            # the stream split (120 s wall clock, 90 s no-progress stall —
            # the stall must exceed the board's measured worst-case gap:
            # V30 sized 45 s to the >=10 s starvation gaps, and the 2026-12-
            # 12 two-board F27 sweep still measured a >=45 s no-byte window
            # mid-frame under full sweep load).
            raw = dev.read_binary_frame(b"BMPX", 30.0, timeout, stall=90.0)
            break
        except P4Error as exc:
            last_error = exc
            if attempt < attempts - 1:
                if not unwind:
                    # A foreground app owns the input and will never yield it;
                    # leave it alive and let the caller record the miss.
                    # Drain before retrying instead of a blind sleep: a frame
                    # (or app chatter) still in flight must not be racing the
                    # next attempt's reset_input/marker wait (the s25
                    # streaming shortfall made attempt 2 start mid-stream).
                    dev.quiet_for(budget=2.0, floor=0.4)
                    continue
                # A foreground app owning the input (a `key?` prompt) swallows
                # the screenshot line; send the documented foreground break so
                # it unwinds, then retry. Never use this while a batch under
                # test owns the input: the break aborts the batch (ask/choice
                # die).
                try:
                    dev.write(b"\x03\r\n")
                except Exception:  # noqa: BLE001
                    pass
                # Quiet-drain (not a blind sleep): after the break the app
                # still emits its abort tail and the console re-opens; racing
                # that stream made attempt 2 read a mid-flight frame.
                dev.quiet_for(budget=2.0, floor=0.4)
                continue
            raise
    if raw is None:
        raise P4Error("screenshot: no frame (%s)" % last_error)
    bmp = _parse_bmp(raw)
    if out_dir is not None:
        os.makedirs(out_dir, exist_ok=True)
        stamp = name or time.strftime("shot_%Y%m%d_%H%M%S")
        path = os.path.join(out_dir, stamp + ".bmp")
        with open(path, "wb") as fh:
            fh.write(raw)
        with open(os.path.join(out_dir, "latest.bmp"), "wb") as fh:
            fh.write(raw)
        try:
            bmp.save_png(path[:-4] + ".png")
        except Exception:
            pass
    return bmp


def diff_ratio(a: Bmp, b: Bmp, tol: int = TOL_DIFF) -> float:
    """Fraction of sampled pixels that differ by more than ``tol``."""
    if a.width != b.width or a.height != b.height:
        return 1.0
    if np is None:  # pragma: no cover - numpy is installed in every lane
        return 1.0
    pa = a.array[::4, ::4].astype(np.int16)
    pb = b.array[::4, ::4].astype(np.int16)
    delta = np.abs(pa - pb).max(axis=2)
    return float((delta > tol).mean())

