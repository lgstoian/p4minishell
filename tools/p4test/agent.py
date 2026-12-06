# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Autonomous local dogfooding agent.

A seedable, stateful policy drives the firmware the way a curious user would:
it reads help, pokes status commands, creates and removes files, launches apps,
opens and answers modals, animates the TUI/canvas, and captures a screenshot
after every single action. It watches for the failure modes a human notices
but a scripted test does not: panics, wedged prompts, blue "BSOD" frames,
all-black frames, heap leaks across the session, and commands that a healthy
build should answer but reports as unknown.

Everything is journaled (JSONL + a markdown report) so a run is reproducible
from its seed and every claim is backed by a screenshot on disk.
"""
from __future__ import annotations

import json
import os
import random
import re
import time
from dataclasses import asdict, dataclass, field
from typing import Callable, Dict, List, Optional

from .asserts import Checklist
from .device import Device
from .session import P4Error, PanicError
from . import screenshot as p4shot
from . import theme_guard

# ---------------- anomaly model ----------------

@dataclass
class Anomaly:
    severity: str      # CRITICAL | HIGH | MEDIUM | LOW
    kind: str
    detail: str
    step: int
    screenshot: Optional[str] = None


REPEAT_MEDIUM_KINDS = ("static-frame", "off-screen-widget")


def repeated_medium_counts(anomalies) -> dict:
    """Count the MEDIUM anomalies whose repetition fails the dogfood verdict."""
    return {kind: sum(1 for a in anomalies
                      if a.severity == "MEDIUM" and a.kind == kind)
            for kind in REPEAT_MEDIUM_KINDS}


@dataclass
class Step:
    index: int
    action: str
    command: str
    duration_s: float
    output_tail: str
    screenshot: Optional[str] = None
    anomalies: List[Anomaly] = field(default_factory=list)


# ---------------- action library ----------------

STATUS_COMMANDS = [
    "about", "version", "mem", "ps", "tasks", "top", "sysinfo",
    "sd info", "disk list", "chkdsk", "trash info",
    "wifi status", "ipconfig", "netstat",
    "usb status", "bluetooth status", "c6ota status",
    "audio status", "volume", "rgb status", "power", "battery",
    "gpio status", "pwm status", "adc status", "i2c scan",
    "tui status", "gfx stats", "theme list", "font list",
    "cursor status", "header status", "keyboard status",
    "timer status", "alarm status", "cal next", "config /b",
]

HELP_TOPICS = [
    "help", "help /all", "help dir", "help gfx", "help draw", "help db",
    "help calc", "help for", "help if", "help call", "help wifi",
    "help format", "help disk", "help archive", "help crypt",
]

def tui_snippets(session):
    """TUI snippets sized to the LIVE grid.

    The old hard-coded 30x5 / 40x7 boxes covered ~5% of the 80x97 portrait
    panel, which the dogfood visual anomaly detector correctly flagged as a
    blank screen. Deriving the geometry keeps the same drawing verbs and
    fills the panel on both shapes.
    """
    cols, rows = 80, 25
    try:
        out = session.run("tui status", timeout=20)
        import re
        m = re.search(r"grid fit \S+ ->\s*(\d+)\s*x\s*(\d+)", out)
        if m:
            cols, rows = int(m.group(1)), int(m.group(2))
    except Exception:  # noqa: BLE001 - fall back to the classic grid
        pass
    h = max(8, rows - 4)
    mid = max(2, rows // 2)
    w = max(20, cols - 4)
    return [
        ["draw box 1 1 %d %d single \"DOG FOOD\"" % (cols, h),
         "draw text 3 %d sniffing..." % mid, "draw refresh"],
        ["draw box 1 1 %d %d double" % (cols, h),
         "draw line 2 %d %d %d" % (mid, cols - 2, mid),
         "draw bar 3 %d %d 60 219 176" % (mid + 2, w), "draw refresh"],
        ["draw clear screen", "draw text 3 %d \"dogfood tui\"" % mid,
         "draw table 3 %d 3 8 8 8 \"a,b\" \"c,d\"" % (mid + 3),
         "draw refresh"],
    ]

MODALS = [
    ("dialog \"Dogfood check\" \"Is the shell alive?\" yesno", ["y"]),
    ("list \"Pick one\" \"alpha\" \"beta\" \"gamma\"", ["2"]),
    ("ask \"Name\" /v:DFNAME", ["rover"]),
]


class DogfoodAgent:
    def __init__(self, dev: Device, out_dir: str, seed: int = 1,
                 quick: bool = False, snapshot: str = "every",
                 drain_quiet: Optional[float] = None,
                 drain_max: Optional[float] = None,
                 drain_step: Optional[float] = None):
        self.dev = dev
        self.out_dir = out_dir
        self.shots = os.path.join(out_dir, "shots")
        os.makedirs(self.shots, exist_ok=True)
        self.rng = random.Random(seed)
        self.seed = seed
        self.quick = quick
        self.snapshot_mode = str(snapshot)
        self._snapshot_counter = 0
        self.drain_quiet = (0.3 if quick else 0.6) if drain_quiet is None else drain_quiet
        self.drain_max = (4.0 if quick else 8.0) if drain_max is None else drain_max
        self.drain_step = 0.2 if drain_step is None else drain_step
        self.steps: List[Step] = []
        self.latencies: List[tuple] = []
        self.anomalies: List[Anomaly] = []
        self.prev_bmp = None
        self.static_streak = 0
        self.current_shot: Optional[str] = None
        self.captured_this_step = False
        self._surface_likely = False
        self.heap_samples: List[int] = []
        self.help_text = ""
        self.apps: List[str] = []
        self.start_heap: Optional[int] = None
        self._journal = open(os.path.join(out_dir, "journal.jsonl"), "w",
                             encoding="utf-8")

    # -- helpers ---------------------------------------------------------
    def _drain(self, quiet: Optional[float] = None,
               max_wait: Optional[float] = None,
               step: Optional[float] = None) -> None:
        """Drain pending serial input until the link is quiet for ``quiet``
        seconds (bounded by ``max_wait``).

        An app that is animating keeps the byte stream busy, so a screenshot
        issued mid-stream desynchronises the BMPX frame ("no streaming
        prelude", then a ``\\r\\n`` flood). Quiescing first lets the capture
        start on a frame boundary. The defaults come from the constructor
        (``--drain-*`` or ``--quick``).
        """
        quiet = self.drain_quiet if quiet is None else quiet
        max_wait = self.drain_max if max_wait is None else max_wait
        step = self.drain_step if step is None else step
        deadline = time.time() + max_wait
        quiet_for = 0.0
        while time.time() < deadline:
            if self.dev.session.read_for(step):
                quiet_for = 0.0
            else:
                quiet_for += step
                if quiet_for >= quiet:
                    break

    @staticmethod
    def _whole_screen_blue(bmp) -> bool:
        """True only for a whole-screen DSI-underrun "BSOD", not an app's
        legitimate blue chrome (the ``list`` modal in PALMTOP/PICS was a
        false positive of the old mean-only test).

        Ignores the top 40px header band and requires both a blue-dominant
        body mean and that most of the sampled body is blue.
        """
        mr, mg, mb = bmp.region_mean(0, 40, bmp.width, bmp.height - 40)
        if not (mb - mr > 80.0 and mb - mg > 40.0 and mb > 120.0):
            return False
        blue = 0
        total = 0
        for y in range(40, bmp.height, 8):
            for x in range(0, bmp.width, 8):
                r, g, b = bmp.px(x, y)
                if b > r + 40 and b > g + 20:
                    blue += 1
                total += 1
        return total > 0 and blue / float(total) > 0.6

    @staticmethod
    def _snapshot_due(mode: str, force: bool, counter: int):
        """Return ``(should_capture, next_counter)`` for the snapshot policy."""
        mode = str(mode).strip().lower()
        if force:
            return True, counter
        if mode == "none":
            return False, counter
        if mode.isdigit():
            counter += 1
            return (counter % int(mode) == 0), counter
        return True, counter

    def _capture(self, tag: str, force: bool = False):
        """Capture + persist a screenshot; run visual sanity checks.

        ``snapshot`` policy (``--snapshot every|N|none``): ``force`` marks a
        capture an action explicitly asked for (app/modal/TUI surfaces), which
        the policy never suppresses; the per-step fallback capture obeys it.
        """
        due, self._snapshot_counter = self._snapshot_due(
            self.snapshot_mode, force, self._snapshot_counter)
        if not due:
            return None
        self.captured_this_step = True
        # Quiesce before every capture so an animating app cannot desync the
        # streaming BMPX frame.
        self._drain()
        try:
            bmp = p4shot.capture(self.dev.session, out_dir=self.shots, name=tag)
            self.current_shot = os.path.join(self.shots, tag + ".png")
        except (P4Error, PanicError):
            raise
        except Exception as exc:  # noqa: BLE001
            self.anomaly("MEDIUM", "screenshot", "capture failed: %s" % exc)
            return None
        # visual checks
        try:
            mean = bmp.region_mean(0, 0, bmp.width, bmp.height)
            if sum(mean) < 12:
                # A dark-but-valid TUI (e.g. a mostly empty panel showing only
                # "sniffing...") has a header, a border and a footer. Mean
                # brightness alone flagged that as HIGH on COM6. Require the
                # frame to be BOTH dark and structurally empty: few lit
                # samples and few distinct colours.
                ink = 0
                colours = set()
                for yy in range(0, bmp.height, 8):
                    for xx in range(0, bmp.width, 8):
                        pix = bmp.px(xx, yy)
                        if sum(pix) > 45:
                            ink += 1
                        colours.add(pix)
                if ink < 8 or len(colours) < 6:
                    self.anomaly("HIGH", "blank-screen",
                                 "frame dark and unstructured mean=%r "
                                 "ink=%d colours=%d" % (mean, ink, len(colours)))
            top = bmp.region_mean(0, 0, bmp.width, 40)
            if sum(top) < 20:
                self.anomaly("LOW", "header-blank",
                             "top header band looks empty mean=%r" % (top,))
            # DSI underrun "BSOD": the whole screen must be blue, not just an
            # app's blue panel.
            if self._whole_screen_blue(bmp):
                self.anomaly("CRITICAL", "bsod",
                             "whole-screen blue (mean B-R=%.1f)" % (mean[2] - mean[0]))
            # An unstyled widget takes LVGL's default-theme primary, which is
            # never part of this UI. The shell input-row buttons used to leak
            # it as a blue flash on every app/modal close; a sized blob here
            # means another widget lost its theme style.
            hits = theme_guard.scan_bmp(bmp, min_pixels=48)
            if hits:
                self.anomaly("HIGH", "unstyled-widget",
                             theme_guard.describe(hits))
            # `ui targets` is a raw console write that costs ~1s and can
            # desync a modal-owning input path. Only worth it when this action
            # plausibly opened a surface.
            if self._surface_likely:
                self._check_targets(bmp)
                self._surface_likely = False
            if self.prev_bmp is not None and self.prev_bmp.width == bmp.width:
                if p4shot.diff_ratio(self.prev_bmp, bmp) == 0.0:
                    self.static_streak += 1
                    if self.static_streak >= 4:
                        self.anomaly("MEDIUM", "static-frame",
                                     "no pixel change across %d actions" % self.static_streak)
                else:
                    self.static_streak = 0
            self.prev_bmp = bmp
        except Exception as exc:  # noqa: BLE001
            self.anomaly("LOW", "visual-check", str(exc))
        return bmp

    def _check_targets(self, bmp) -> None:
        """Flag visible controls whose rect leaves the screen (read `ui targets`
        raw: a marker-synced run() would close an open modal)."""
        try:
            from . import visual
            self.dev.session.reset_input()
            self.dev.session.write_line("ui targets")
            targets = visual.parse_targets(self.dev.session.read_for(1.0))
        except Exception:  # noqa: BLE001
            return
        for t in targets:
            if t.name in ("obj", ""):
                continue
            # Clipped controls (off-view scroll-list rows etc.) are not visible
            # where reported; the firmware flags them.
            if t.clipped:
                continue
            if (t.y < 0 or t.y + t.h > bmp.height or
                    t.x < 0 or t.x + t.w > bmp.width):
                self.anomaly(
                    "MEDIUM", "off-screen-widget",
                    "%r rect=(%d,%d,%d,%d) outside %dx%d"
                    % (t.name, t.x, t.y, t.w, t.h, bmp.width, bmp.height))

    def anomaly(self, severity: str, kind: str, detail: str,
                screenshot: Optional[str] = None) -> None:
        shot = screenshot or self.current_shot
        a = Anomaly(severity, kind, detail, len(self.steps) + 1, shot)
        self.anomalies.append(a)
        if severity in ("HIGH", "CRITICAL"):
            self._auto_dump(a)

    def _auto_dump(self, a: Anomaly) -> None:
        """On a HIGH/CRITICAL anomaly, snapshot the state that explains it.

        Best-effort: `ui state` (modal/editor), `mem` and the transcript tail
        are written under ``dumps/stepN_kind/``; a busy worker or wedged shell
        must never mask the original verdict.
        """
        dump = os.path.join(self.out_dir, "dumps",
                            "step%03d_%s" % (a.step, a.kind))
        try:
            os.makedirs(dump, exist_ok=True)
        except OSError:
            return
        probes = (
            ("ui_state.txt", self._ui_state),
            ("mem.txt", lambda: self.dev.run("mem", timeout=10)),
            ("transcript.txt", lambda: self.dev.read_for(1.5)),
        )
        for filename, call in probes:
            try:
                text = call()
            except Exception:  # noqa: BLE001 - optional evidence
                continue
            try:
                with open(os.path.join(dump, filename), "w",
                          encoding="utf-8") as fh:
                    fh.write(text or "")
            except OSError:
                pass

    # -- state -----------------------------------------------------------
    def learn_state(self) -> None:
        try:
            self.help_text = self.dev.run("help /all", timeout=25)
        except Exception:
            self.help_text = self.dev.run("help", timeout=20)
        try:
            listing = self.dev.run("launch /list", timeout=20)
            self.apps = [ln.strip().split()[0] for ln in listing.splitlines()
                         if ln.strip() and " - " in ln and not ln.startswith("PS")]
        except Exception:
            self.apps = []
        try:
            mem = self.dev.run("mem", timeout=15)
            self.start_heap = self._parse_heap(mem)
        except Exception:
            self.start_heap = None

    @staticmethod
    def _parse_heap(text: str) -> Optional[int]:
        m = re.search(r"(\d[\d,]*)\s*(?:bytes)?\s*(?:free|heap)", text, re.I)
        if not m:
            m = re.search(r"free[^\d]*([\d,]+)", text, re.I)
        if not m:
            return None
        try:
            return int(m.group(1).replace(",", ""))
        except ValueError:
            return None

    # -- surface cleanup -------------------------------------------------
    def _ui_state(self) -> str:
        """Read `ui state` via the console reader (a modal blocks the worker,
        so a marker-synced run() cannot complete while one is open)."""
        try:
            self.dev.session.reset_input()
            self.dev.session.write_line("ui state")
            return self.dev.session.read_for(1.0)
        except Exception:  # noqa: BLE001
            return ""

    def _close_surfaces(self, attempts: int = 4) -> bool:
        """Best-effort return to a usable shell.

        An app can leave the `edit` editor or a modal owning the input; a
        subsequent binary `receive` then never gets its READY (H8). Close the
        editor with its serial quit, cancel other modals, and verify. A serial
        Ctrl+C is sent first: it unwinds a batch app stuck in its own prompt
        (e.g. ADVENT's `ask` loop) via the foreground break.
        """
        try:
            self.dev.session.write(b"\x03\r\n")
            time.sleep(0.6)
        except Exception:  # noqa: BLE001
            pass
        for _ in range(attempts):
            st = self._ui_state()
            em = re.search(r"editor=(\w+)", st)
            mm = re.search(r"modal=(\w+)", st)
            editor = em.group(1) if em else "closed"
            modal = mm.group(1) if mm else "none"
            if editor != "open" and modal in ("none", ""):
                return True
            if editor == "open":
                self.dev.session.write_line("\\q")
                time.sleep(0.5)
                self.dev.session.write_line("y")
                time.sleep(0.7)
            else:
                self.dev.session.write_line("q")
                time.sleep(0.4)
                self.dev.session.write_line("")
                time.sleep(0.3)
        try:
            self.dev.run("draw close", timeout=10)
        except Exception:  # noqa: BLE001
            pass
        return False

    # -- actions ---------------------------------------------------------
    def _act_run(self, cmd: str, timeout: float = 20.0) -> str:
        return self.dev.run(cmd, timeout=timeout)

    def action_status(self) -> str:
        return self.rng.choice(STATUS_COMMANDS)

    def action_help(self) -> str:
        return self.rng.choice(HELP_TOPICS)

    def action_files(self) -> str:
        name = "DF%04d.TXT" % self.rng.randint(0, 9999)
        body = "dogfood %d\n" % self.rng.randint(0, 9999)
        # A binary `receive` needs the worker: make sure an app/modal is not
        # still owning the input (H8).
        self._close_surfaces()
        try:
            self.dev.push_file(name, body.encode())
        except Exception as exc:  # noqa: BLE001
            raise P4Error("push temp failed: %s" % exc)
        steps = self.rng.choice([
            ["type %s" % name, "dir /b", "del %s" % name],
            ["copy %s %s.bak" % (name, name), "del /p %s.bak" % name,
             "del %s" % name],
            ["append %s second-line" % name, "find \"second\" %s" % name,
             "del %s" % name],
        ])
        # Ordered file operations queue as one round trip; the worker is serial.
        outs = self.dev.run_script(steps, timeout=45,
                                   labels=["a", "b", "c"])
        return "\n".join(outs.values())

    def action_tui(self) -> str:
        snippet = self.rng.choice(tui_snippets(self.dev.session))
        out = []
        for cmd in snippet:
            out.append(self.dev.run(cmd, timeout=15))
        out.append(self.dev.run("draw refresh", timeout=15))
        self._surface_likely = True
        self._capture("tui_%d" % (len(self.steps) + 1), force=True)
        out.append(self.dev.run("draw close", timeout=15))
        return "\n".join(out)

    def action_gfx(self) -> str:
        # A surface left by the previous step (an app prompt, a lingering
        # modal) would bury the `gfx init` marker behind its output and time
        # the run out, so return to a usable shell first.
        self._close_surfaces()
        out = [self.dev.run("gfx init 200 150", timeout=15)]
        frames = self.rng.randint(4, 8) if self.quick else self.rng.randint(10, 30)
        cmds = []
        for i in range(frames):
            x = 20 + (i * 7) % 160
            cmds.append("gfx clear 0")
            cmds.append("gfx circle %d 75 12 14 fill" % x)
            cmds.append("gfx show")
        try:
            # One queued batch instead of 3 round trips per frame.
            batched = self.dev.run_script(cmds, timeout=max(90.0, frames * 4.0))
            out.append("\n".join(batched.values()))
            out.append(self.dev.run("gfx stats", timeout=10))
        finally:
            out.append(self.dev.run("gfx close", timeout=10))
        return "\n".join(out)

    def action_app(self) -> str:
        if not self.apps:
            return self.action_status()
        app = self.rng.choice(self.apps)
        self.dev.session.reset_input()
        self.dev.session.write_line(app)
        out = self.dev.session.read_for(2.5)
        self._surface_likely = True
        self._capture("app_%s_%d" % (app, len(self.steps) + 1), force=True)
        # Escape whatever surface the app opened so the next action starts from
        # a usable shell (foreground break + editor/modal close).
        self._close_surfaces()
        return out

    def action_modal(self) -> str:
        cmd, answers = self.rng.choice(MODALS)
        self.dev.session.reset_input()
        self.dev.session.write_line(cmd)
        out = self.dev.session.read_for(1.5)
        self._surface_likely = True
        self._capture("modal_%d" % (len(self.steps) + 1), force=True)
        for ans in answers:
            self.dev.session.write_line(ans)
            out += self.dev.session.read_for(1.2)
        # Make sure the modal actually closed before the next step.
        self._close_surfaces()
        return out

    def action_memory(self) -> str:
        out = self.dev.run("mem", timeout=15)
        val = self._parse_heap(out)
        if val is not None:
            self.heap_samples.append(val)
            if self.start_heap and val < self.start_heap * 0.35:
                self.anomaly("HIGH", "heap-low",
                             "free heap %d < 35%% of session start %d"
                             % (val, self.start_heap))
        return out

    # -- policy ----------------------------------------------------------
    def _actions(self) -> List[Callable[[], str]]:
        return [
            self.action_status,
            self.action_help,
            self.action_files,
            self.action_tui,
            self.action_gfx,
            self.action_app,
            self.action_modal,
            self.action_memory,
        ]

    def run(self, minutes: float = 10.0) -> Checklist:
        c = Checklist("dogfood")
        deadline = time.time() + minutes * 60.0
        self.learn_state()
        c.check("apps discovered", len(self.apps) > 0, "apps=%r" % self.apps[:8])
        c.check("help loaded", len(self.help_text) > 200)
        weights = [4, 3, 3, 2, 2, 3, 2, 2]
        actions = self._actions()
        index = 0
        while time.time() < deadline:
            index += 1
            action = self.rng.choices(actions, weights=weights, k=1)[0]
            name = action.__name__.replace("action_", "")
            self.captured_this_step = False
            started = time.time()
            anomaly_start = len(self.anomalies)
            try:
                out = action()
                err = None
            except PanicError as exc:
                out, err = "", str(exc)
                self.anomaly("CRITICAL", "panic", err)
            except P4Error as exc:
                out, err = "", str(exc)
                self.anomaly("HIGH", "timeout-or-protocol", "%s: %s" % (name, exc))
            except Exception as exc:  # noqa: BLE001
                out, err = "", "%s: %s" % (type(exc).__name__, exc)
                self.anomaly("MEDIUM", "action-failed", "%s: %s" % (name, err))
            # Every action ends with a screenshot (the visual contract), even
            # the plain commands that never opened a surface themselves.
            if not self.captured_this_step:
                try:
                    self._capture("step_%d_%s" % (index, name))
                except (P4Error, PanicError) as exc:
                    self.anomaly("HIGH", "screenshot", str(exc))
            duration = time.time() - started
            self.latencies.append((index, name, duration))
            step = Step(index, name, name, duration, out[-400:],
                        screenshot=self.current_shot,
                        anomalies=list(self.anomalies[-3:]))
            self.steps.append(step)
            # Journal the anomalies raised by THIS step, not just the step's
            # output: a MEDIUM static-frame or off-screen-widget verdict must
            # stay reproducible from the seed long after the screenshots move.
            self._journal.write(json.dumps({
                "step": index, "action": name, "duration_s": round(duration, 3),
                "output": out[-400:], "error": err,
                "anomalies": [asdict(a) for a in self.anomalies[anomaly_start:]],
            }) + "\n")
            self._journal.flush()
            if index % 10 == 0:
                print("  ... step %d, %d anomalies, %.1f min left"
                      % (index, len(self.anomalies),
                         (deadline - time.time()) / 60.0))
        # verdict
        crit = sum(1 for a in self.anomalies if a.severity == "CRITICAL")
        high = sum(1 for a in self.anomalies if a.severity == "HIGH")
        medium_counts = repeated_medium_counts(self.anomalies)
        # A one-off static frame or an off-screen row is often a transient
        # animation/scroll state. A repeat is not: the app really stopped
        # repainting or kept a visible control outside the panel. Keep it
        # journaled above and make it a hard verdict, not just an observation.
        for kind, count in medium_counts.items():
            c.check("no repeated %s anomalies" % kind, count < 2,
                    "%d occurrence(s); >=2 repeats fail" % count)
        c.check("no panics", crit == 0, "%d critical anomalies" % crit)
        c.check("no high-severity anomalies", high == 0, "%d high anomalies" % high)
        c.check("actions completed", len(self.steps) > 0)
        self._journal.write(json.dumps({
            "verdict": "PASS" if c.ok else "FAIL",
            "steps": len(self.steps),
            "counts": {"CRITICAL": crit, "HIGH": high, "MEDIUM": medium_counts},
            "anomalies": [asdict(a) for a in self.anomalies],
        }) + "\n")
        self._journal.close()
        self.write_report(c)
        return c

    # -- report ----------------------------------------------------------
    def write_report(self, c: Checklist) -> None:
        path = os.path.join(self.out_dir, "report.md")
        crit = sum(1 for a in self.anomalies if a.severity == "CRITICAL")
        high = sum(1 for a in self.anomalies if a.severity == "HIGH")
        repeated = repeated_medium_counts(self.anomalies)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write("# P4MiniShell dogfooding report\n\n")
            fh.write("- seed: %d\n- steps: %d\n- anomalies: %d (CRITICAL %d, HIGH %d)\n"
                     % (self.seed, len(self.steps), len(self.anomalies), crit, high))
            fh.write("- repeated MEDIUM: static-frame %d, off-screen-widget %d "
                     "(>=2 repeats fail the verdict)\n"
                     % (repeated["static-frame"], repeated["off-screen-widget"]))
            if self.heap_samples:
                fh.write("- heap samples: first=%d last=%d min=%d\n\n"
                         % (self.heap_samples[0], self.heap_samples[-1],
                            min(self.heap_samples)))
            fh.write("## Anomalies\n\n")
            for a in self.anomalies:
                fh.write("- **%s** [%s] step %d: %s%s\n"
                         % (a.severity, a.kind, a.step, a.detail,
                            (" (`%s`)" % a.screenshot) if a.screenshot else ""))
            fh.write("\n## Steps\n\n")
            for s in self.steps:
                fh.write("- %d %s (%.2fs)\n" % (s.index, s.action, s.duration_s))
            fh.write("\n## Latency histogram\n\n")
            buckets = [("<0.5s", 0.0, 0.5), ("0.5-1s", 0.5, 1.0),
                       ("1-2s", 1.0, 2.0), ("2-5s", 2.0, 5.0),
                       ("5-10s", 5.0, 10.0), (">=10s", 10.0, float("inf"))]
            counts = {label: 0 for label, _lo, _hi in buckets}
            for _i, _name, seconds in self.latencies:
                for label, lo, hi in buckets:
                    if lo <= seconds < hi:
                        counts[label] += 1
                        break
            total = max(1, len(self.latencies))
            for label, _lo, _hi in buckets:
                fh.write("- %s: %d (%.0f%%)\n"
                         % (label, counts[label], 100.0 * counts[label] / total))
            slowest = sorted(self.latencies, key=lambda item: item[2],
                             reverse=True)[:10]
            fh.write("\n## Slowest actions\n\n")
            for index, name, seconds in slowest:
                fh.write("- step %d %s: %.2fs\n" % (index, name, seconds))
        print("  report: %s" % path)


def dogfood_self_test() -> int:
    """Host canary for the repeated-MEDIUM verdict (no board, no screenshots)."""
    def anomaly(kind, severity="MEDIUM"):
        return Anomaly(severity, kind, "canary", 1)

    cases = [
        ("one static frame does not fail",
         [anomaly("static-frame")], {"static-frame": 1, "off-screen-widget": 0}),
        ("repeated static frames are counted",
         [anomaly("static-frame"), anomaly("static-frame")],
         {"static-frame": 2, "off-screen-widget": 0}),
        ("repeated off-screen widgets are counted",
         [anomaly("off-screen-widget"), anomaly("off-screen-widget")],
         {"static-frame": 0, "off-screen-widget": 2}),
        ("other severities do not contribute",
         [anomaly("static-frame", "HIGH"), anomaly("off-screen-widget", "LOW")],
         {"static-frame": 0, "off-screen-widget": 0}),
    ]
    bad = 0
    for name, anomalies, want in cases:
        got = repeated_medium_counts(anomalies)
        ok = got == want
        print("  [%s] %s -> %r" % ("PASS" if ok else "FAIL", name, got))
        if not ok:
            bad += 1

    snap_cases = [
        ("every captures every step", "every", False, 0, True),
        ("none suppresses fallback", "none", False, 0, False),
        ("forced capture ignores none", "none", True, 0, True),
        ("numeric policy skips then fires", "3", False, 2, True),
        ("numeric policy skips non-multiples", "3", False, 1, False),
    ]
    for name, mode, force, counter, want_due in snap_cases:
        due, _next = DogfoodAgent._snapshot_due(mode, force, counter)
        ok = due == want_due
        print("  [%s] %s -> due=%s" % ("PASS" if ok else "FAIL", name, due))
        if not ok:
            bad += 1
    print("dogfood medium verdict self-test: %s" % ("PASS" if bad == 0 else "FAIL"))
    return 1 if bad else 0
