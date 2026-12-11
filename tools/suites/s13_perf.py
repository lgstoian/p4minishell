# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Performance + graphical frame-smoothness suite.

Deploys the animation/diagnostic apps (GFXTOOL, SNAKE, DIAG), then:

* drives GFXTOOL's migrated bounce demo and asserts its smoothness on the
  FIRMWARE-measured ``gfx stats:`` line the leg prints at its done marker
  (present-to-present counters, no serial bias), keeping the host-timed
  ``[M-GFXTOOL-DEMO-BOUNCE-FRAME]`` stream as a serial-bound cross-check
  (:func:`p4test.perf.measure_interactive`);
* drives a short SNAKE session and parses ``tui stats:``;
* optionally drives DIAG's menu into its benchmark section and parses the
  firmware-measured ``gfx stats:`` line
  (:func:`p4test.perf.parse_perf_report`);
* asserts a host-side screenshot differs between two animation frames.

DIAG is best-effort because it is menu-driven (a failure there is a note, not
a suite failure).
"""
from __future__ import annotations

import os
import time

from p4test import screenshot as p4shot
from p4test.asserts import Checklist
from p4test.perf import measure_interactive, parse_perf_report
from p4test.session import PanicError

NAME = "perf"
TAGS = ["perf", "slow"]
OUT_DIR = os.path.join("screenshots", "regression")

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
APPS = os.path.join(ROOT, "apps")
FILES = [
    (os.path.join(APPS, "gfxdemo", "GFXTOOL.BAT"), "GFXTOOL.BAT"),
    (os.path.join(APPS, "gfxdemo", "GFXTOOL.APPINFO"), "APPS/GFXTOOL.APPINFO"),
    (os.path.join(APPS, "diag", "DIAG.BAT"), "DIAG.BAT"),
    (os.path.join(APPS, "diag", "DIAG.APPINFO"), "APPS/DIAG.APPINFO"),
    (os.path.join(APPS, "snake", "SNAKE.BAT"), "SNAKE.BAT"),
    (os.path.join(APPS, "snake", "SNAKE.APPINFO"), "APPS/SNAKE.APPINFO"),
]


def _run(dev, c, label, cmd, timeout=30.0, settle=0.5):
    try:
        return dev.run(cmd, timeout=timeout, settle=settle)
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001
        c.check(label, False, "%r did not return: %s" % (cmd, exc))
        return ""


def _stat_line(text, prefix):
    """Last real statistics line carrying numbers, not the `reset` echo.

    `gfx stats reset` prints a line with the same prefix but no `frames=`;
    taking that line made a real assertion read a non-stat and fail (the old
    tautology had hidden the parser bug).
    """
    last = ""
    for line in text.splitlines():
        low = line.lower()
        if prefix.lower() in low and "frames=" in low:
            last = line.strip()
    return last


def _deploy(dev, c, files):
    _run(dev, c, "mkdir APPS", "md APPS", timeout=15)
    for local, remote in files:
        try:
            dev.push_local(local, remote)
            c.note("pushed %s" % remote)
        except PanicError:
            raise
        except Exception as exc:  # noqa: BLE001
            c.check("push %s" % remote, False, str(exc))


def _diag_benchmark(dev, c):
    """Best-effort drive of DIAG -> Benchmark; never fails the suite."""
    exited = False
    try:
        dev.session.reset_input()
        dev.session.write_line("launch DIAG")
        if b"[M-DIAG]" not in dev.session.read_until(b"[M-DIAG]", 35):
            c.note("DIAG benchmark skipped - app did not start")
            return
        if b"[M-DIAG-MENU]" not in dev.session.read_until(b"[M-DIAG-MENU]", 20):
            c.note("DIAG benchmark skipped - menu did not appear")
            return
        dev.session.read_for(1.5)  # let the list modal open
        dev.session.write_line("7")  # "Benchmark" is the 7th item (0-based 6)
        if b"benchmark" not in dev.session.read_until(b"benchmark", 25):
            c.note("DIAG benchmark selection was not accepted")
            return
        head = dev.session.read_until(b"frames=", 90)
        tail = dev.session.read_for(1.0)
        text = head.decode("utf-8", "replace") + tail
        line = _stat_line(text, "gfx stats:")
        stats = parse_perf_report(line)
        c.check("DIAG benchmark frames > 0",
                stats is not None and stats.frames > 0,
                stats.as_text() if stats else repr(line))
        if stats is not None:
            c.note("DIAG benchmark gfx stats: " + stats.as_text())
        if b"[M-DIAG-MENU]" in dev.session.read_until(b"[M-DIAG-MENU]", 30):
            dev.session.write_line("9")  # Exit
            exited = b"[M-DIAG-DONE]" in dev.session.read_until(b"[M-DIAG-DONE]", 30)
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001
        c.note("DIAG benchmark drive failed: %s" % exc)
    finally:
        if not exited:
            try:
                dev.session.write_line("q")  # list cancel -> menu
                time.sleep(0.3)
                dev.session.write_line("9")  # Exit
                dev.session.read_until(b"[M-DIAG-DONE]", 10)
            except Exception:  # noqa: BLE001
                pass
        try:
            dev.session.write_line("gfx close")  # DIAG may have died mid-bench
            time.sleep(0.3)
        except Exception:  # noqa: BLE001
            pass
        dev.reboot()
    c.check("resync after DIAG", "p4diagok" in dev.run("echo p4diagok", timeout=20),
            "shell did not answer after the DIAG benchmark")


def _cleanup(dev, c):
    """Remove the on-device BMP/TXT artifacts the demos wrote, and make sure
    no full-screen surface (TUI/gfx/app mode) is left owning the worker."""
    # An animation quit that did not complete can leave TUI or the gfx canvas
    # active, and the next GFXTOOL/gfx run then refuses ("TUI mode is active").
    # Closing both is harmless when neither is active.
    for cmd in ("draw close", "gfx close"):
        try:
            dev.run(cmd, timeout=15)
        except PanicError:
            raise
        except Exception:  # noqa: BLE001
            pass
    for name in ("GFXTOOL.BMP", "GFXTOOL_SCREEN.BMP", "SNAKE.BMP",
                 "DIAG_BENCH.BMP", "DIAG.TXT"):
        try:
            dev.run("del %s" % name, timeout=15)
        except PanicError:
            raise
        except Exception:  # noqa: BLE001
            pass
    try:
        dev.run("taskkill bg0", timeout=15)
    except PanicError:
        raise
    except Exception:  # noqa: BLE001
        pass
    c.note("cleanup complete; host screenshots kept under %s" % OUT_DIR)


def _screenshot_diff(dev, c):
    """Two *static* gfx canvas frames must look different to the host
    screenshot path.

    A screenshot taken mid-animation is not reliable (the bare streaming
    screenshot runs on the worker and the app's output interleaves), so this
    checks two settled, fully-formed frames instead. Each frame is shown and
    allowed to reach the panel before the capture.
    """
    # Return to a clean foreground first: the DIAG benchmark can leave TUI/app
    # mode active, in which case `gfx init` would be refused and the captures
    # would show the shell (both frames identical).
    _run(dev, c, "draw close", "draw close", timeout=15)
    _run(dev, c, "gfx close", "gfx close", timeout=15)
    init_out = _run(dev, c, "gfx init", "gfx init 320 200", timeout=20)
    if "canvas" not in init_out:
        c.note("gfx canvas could not be opened for the frame-diff check: %r"
               % init_out[-160:])
        # Best effort: close whatever owns the foreground and report.
        _run(dev, c, "draw close", "draw close", timeout=15)
        _run(dev, c, "gfx close", "gfx close", timeout=15)
        return
    # Make the two frames differ over most of the canvas so a whole-screen
    # diff is unambiguous (a thin shape vs a thin shape is within sampling
    # noise at every-4th-pixel).
    _run(dev, c, "gfx frame a",
         "gfx clear 0 & gfx circle 160 100 90 15 fill & gfx show", timeout=20)
    time.sleep(0.6)
    a = dev.screenshot(out_dir=OUT_DIR, name="perf_frame_a")
    _run(dev, c, "gfx frame b",
         "gfx clear 0 & gfx rect 0 0 319 199 15 fill & gfx show", timeout=20)
    time.sleep(0.6)
    b = dev.screenshot(out_dir=OUT_DIR, name="perf_frame_b")
    ratio = p4shot.diff_ratio(a, b)
    c.check("two settled canvas frames differ", ratio > 0.002,
            "diff_ratio=%.4f" % ratio)
    c.note("host screenshot frame diff_ratio=%.4f" % ratio)
    _run(dev, c, "gfx close", "gfx close", timeout=15)


def run(dev, ctx):
    c = Checklist(NAME)
    quick = bool(ctx.get("quick"))

    _deploy(dev, c, FILES)

    # -- GFXTOOL bounce demo: host-timed frame markers -----------------------
    # The former BOUNCE app is now a labelled leg of the GFXTOOL workbench.
    # Launch, wait for the workbench menu, select the bounce demo, then time
    # its per-frame markers on the host (the serial-bound cross-check).
    dev.session.reset_input()
    dev.session.write_line("launch GFXTOOL")
    head = dev.session.read_until(b"[M-GFXTOOL]", 60)
    c.expect("gfxtool start marker", "[M-GFXTOOL]", head)
    c.expect("gfxtool menu marker", "[M-GFXTOOL-MENU]",
             dev.session.read_until(b"[M-GFXTOOL-MENU]", 60))
    dev.session.read_for(2.0)
    dev.session.write_line("2")   # Bounce demo (the migrated BOUNCE leg)
    # One watched read covers the whole leg: the host stamps (informational
    # cross-check) and the full text (the firmware `gfx stats:` line the app
    # prints at :b_done - the gating source) both come from it. The old
    # fixed-window measure_markers consumed the demo-end bytes, so the stats
    # line and the done count were gone by the time the tail was read. The
    # wait marker includes " frames=" so the read stops after the line's
    # parsed prefix, never mid-number.
    demo, marks = measure_interactive(
        dev.session,
        wait_marker="[M-GFXTOOL-DEMO-BOUNCE-DONE] frames=",
        marker="[M-GFXTOOL-DEMO-BOUNCE-FRAME]",
        timeout=120.0, target_fps=30)
    text = demo.decode("utf-8", "replace")
    fw = parse_perf_report(_stat_line(text, "gfx stats:"))
    if fw is None:
        c.check("gfxtool bounce firmware stats parsed", False,
                "no gfx stats: frames= line in %r" % text[-400:])
    else:
        # Thresholds derived from the v1.6 hardware record (release.md
        # historical record, roadmap.md "Tear-free partial presents"): the
        # bounce loop measured 28.5-29.1 fps FIRMWARE-side with 1-3 dropped
        # frames per 240-frame run. This leg is 96 frames, so the scaled
        # expectation is <=1.2 dropped. The fps floor is 20: the v1.7 leg
        # removed the old 24 ms per-frame pacing, so a healthy present path
        # must clear ~30% below the v1.6 floor, covering sweep load and the
        # leg's larger per-tick console output. dropped <= 6 is ~5x the
        # scaled v1.6 rate. The host-side serial-timed score stays
        # informational: the v1.7 sweep measured score=27 (fps=43, max
        # interval 315 ms) on a run whose firmware counters were healthy -
        # console timing bias, not a smoothness regression.
        c.check("gfxtool bounce firmware fps >= 20", fw.fps >= 20.0,
                fw.as_text())
        c.check("gfxtool bounce firmware dropped frames <= 6", fw.dropped <= 6,
                fw.as_text())
        c.note("GFXTOOL bounce firmware stats: " + fw.as_text())
    # Host-side serial timing is the secondary, NON-GATING view: every
    # interval here includes console and link latency, so only the score is
    # reported, never gated.
    c.note("GFXTOOL bounce host marker pacing (informational): "
           + marks.as_text())
    if not quick:
        c.check("gfxtool bounce frame markers timed", marks.frames >= 2,
                marks.as_text())
        c.check("gfxtool bounce avg interval sane (<200ms)",
                0.0 < marks.interval_ms_avg < 200.0, marks.as_text())
    else:
        c.note("host marker timing skipped in quick mode")
    dev.session.write_line("5")   # Quit the workbench
    c.expect("gfxtool done marker", "[M-GFXTOOL-DONE]",
             dev.session.read_until(b"[M-GFXTOOL-DONE]", 40))

    # -- SNAKE: tui stats -----------------------------------------------------
    _run(dev, c, "tui stats reset", "tui stats reset", timeout=15)
    dev.session.reset_input()
    dev.session.write_line("launch SNAKE")
    head = dev.session.read_until(b"[M-SNAKE]", 35)
    c.check("snake start marker", b"[M-SNAKE]" in head,
            head[-200:].decode("utf-8", "replace"))
    dev.session.read_for(3.5)  # a few 1 s frames
    # `choice` is a key-wait whose queue is flushed when a new wait starts,
    # and SNAKE auto-advances every second, so a single `q` can be dropped.
    # Send it repeatedly (key + Enter) until the done marker or the deadline.
    tail = ""
    end = time.time() + 30
    while time.time() < end and "[M-SNAKE-DONE]" not in tail:
        dev.session.write_line("q")
        tail += dev.session.read_for(1.2)
    c.check("snake quit marker", "[M-SNAKE-DONE]" in tail,
            tail[-200:])
    # Release the TUI surface if the app did not get to its own `draw close`.
    _run(dev, c, "snake tui cleanup", "draw close", timeout=15)

    sout = _run(dev, c, "tui stats", "tui stats", timeout=15)
    sline = _stat_line(sout, "tui stats:")
    sstats = parse_perf_report(sline)
    if sstats is None:
        c.check("snake tui stats parsed", False, "line=%r" % sline)
    else:
        c.check("snake tui frames > 0", sstats.frames > 0, sstats.as_text())
        c.note("SNAKE tui stats: " + sstats.as_text())

    # -- DIAG benchmark (best effort) -----------------------------------------
    if not quick:
        _diag_benchmark(dev, c)
    else:
        c.note("DIAG benchmark skipped in quick mode; GFXTOOL covers the "
               "animation markers")

    # -- host screenshot of an animation frame changes ------------------------
    _screenshot_diff(dev, c)

    _cleanup(dev, c)
    return c
