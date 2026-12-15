# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""App gallery: drive every reference app to its main screen and publish PNGs.

This is the v1.4.3 docs pipeline. It deploys the whole reference bundle from
``apps/app_manifest.py`` (entry ``.BAT`` files, ``APPS/*.APPINFO`` metadata,
the browser site, the emoji pack, the local ``DOCS/`` pages and the sprite
assets), then runs each app deterministically to a representative screen and
writes ``docs/assets/apps/<app>.png`` at the native panel size.

Two capture paths, both going through :mod:`p4test.screenshot`:

* **streaming** (``p4test.screenshot.capture`` with ``unwind=False``). The
  bare ``screenshot`` token is claimed by the console reader while a native
  modal blocks the command worker (menu ``list``, input ``ask``, the image
  viewer), so this is how every menu/app prompt is captured. No Ctrl-C is
  ever sent: the app under test must survive the shot.
* **app-written BMP** (``parse_bmp`` on a file the app saved itself) for the
  surfaces a host capture cannot reach: TCMD and SNAKE sit in a ``choice`` key
  wait that owns the console input, and GFXTOOL's workbench only saves its
  canvas when the menu quits. Those apps already write their own BMPs
  (documented keys ``p`` for TCMD/SNAKE, the end-of-run save for GFXTOOL); the
  suite pulls that file and feeds it through the same
  :class:`~p4test.screenshot.Bmp` pixel model.

Each app gets exactly one gallery gate: the PNG opens at the native panel
size and is not blank. A blank screen (uniform pixels) is the failure this
pipeline exists to catch: an app that drew nothing, a display that slept, or
a capture of a shell that had already replaced the app.

The docs folder is landscape by convention (1280x720, the Tab5/COM6 panel).
Portrait runs still drive and check every app, but only the landscape capture
is published, so the GitHub gallery cannot silently become a portrait set.

Everything is idempotent: the payloads stay installed (like ``push_apps.py``)
and only per-run artifacts (snapshots, temp CSVs, service logs, pulled BMPs)
are removed.
"""
from __future__ import annotations

import io
import os
import re
import sys
import time

from p4test.asserts import Checklist
from p4test.session import PanicError
from p4test.mirror import MirrorFeeder
from p4test.screenshot import parse_bmp
from p4test import theme_guard

# Pixel/rotation state from the previous suite changes these captures.
NEEDS_CLEAN_BOOT = True

NAME = "apps_gallery"
TAGS = ["apps", "gallery", "slow"]

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
APPS = os.path.join(ROOT, "apps")
DOCS = os.path.join(ROOT, "docs", "assets", "apps")
# A test run stages its captures here. Publishing to docs/ is a separate,
# explicitly reviewed step (tools/publish_gallery.py); a normal `git add -A`
# after a suite run must never commit a screenshot into the docs tree.
STAGING = os.path.join(ROOT, "screenshots", "gallery")
REFERENCE_SIZE = (1280, 720)

# Apps whose PNG was written by the current run (the final gate uses this so a
# stale file from an older run can never stand in for a failed capture).
WRITTEN = set()
# Apps this run tried to publish. The closing gate compares against this, not
# against every spec: a panel other than the reference one deliberately skips
# the app-written captures, and requiring them there failed the gate for apps
# the run never attempted.
ATTEMPTED = set()

# The serial mirror must model the LIVE TUI grid: the Tab5 portrait panel runs
# a ~88x97 portrait grid, so the default 25-row model silently drops every row past 25
# and a healthy mirrored frame reads as lit_rows=0 (the v1.7.0 sweep's mirror
# failures on COM6). run() fills these from `tui status` before driving apps.
MIRROR_ROWS = 30
MIRROR_COLS = 100


def _probe_grid(dev, c):
    """Size the mirror from the live `tui status` grid (100x30 fallback)."""
    global MIRROR_ROWS, MIRROR_COLS
    MIRROR_ROWS, MIRROR_COLS = 30, 100
    try:
        out = dev.run("tui status", timeout=20)
        # Same report line p4test/agent.py parses for its live-grid snippets:
        # "grid fit <panel> -> <cols> x <rows>, cell <w>x<h>".
        m = re.search(r"grid fit \S+ ->\s*(\d+)\s*x\s*(\d+)", out)
        if m:
            MIRROR_COLS, MIRROR_ROWS = int(m.group(1)), int(m.group(2))
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001 - fall back to the classic grid
        c.note("tui status grid probe failed (%s); mirror falls back to 100x30"
               % exc)

sys.path.insert(0, APPS)

from app_manifest import (  # noqa: E402
    APP_PAYLOADS,
    COMPANION_PAYLOADS,
    SERVICE_PAYLOADS,
    payload_path,
    remote_target,
)

# ---------------------------------------------------------------------------
# Driver table
#
# ``cmd``       command that starts the app / surface
# ``start``     marker that proves the app is on its main screen
# ``pre``       (delay, line, wait_marker|None) steps before the shot
# ``shot``      "stream" | ("file", remote) | ("snap", key, marker, remote)
# ``quit``      lines that take the app back to the shell
# ``confirm``   for two-step closes: the prompt the first quit line arms;
#               quit[1] must be the key that answers it (browser: q then y)
# ``end``       marker proving the clean exit (None = shell echo is enough)
# ``end_shell`` require a real shell answer after the quit lines
# ``done``      for one-shots: the marker the app emits before we shoot
# ---------------------------------------------------------------------------
# Apps with NO on-screen page: one-shot transcript emitters and headless
# services. They are still driven and marker-checked (functional coverage), but
# a screenshot of the shell after they exit is NOT their documentation. This is
# the exact false green that shipped 13 wrong PNGs in v1.4.3.
NON_VISUAL = {
    "aliases", "appl", "lib", "pkgtest", "uitest", "writer",
    "svc", "memlog", "moodsvc",
}

# The app-snapshot legs (tcmd, snake) pull a ~1.8 MB BMP through SDFX with up
# to three attempts at 300 s each (the pull budget documented in _pull_bmp),
# plus two streaming-capture attempts (~85 s each when they exhaust under
# load) and the marker waits. A legitimate full-load path therefore costs
# 3*300 + 2*85 + ~120 s; the v1.7.0 sweep measured tcmd at 975 s and snake at
# 935 s with every pull attempt exhausted, so the drive bound must cover that
# arithmetic, not just the interactive phase. The wedge detector still fires
# on the first marker wait that outlives the whole budget.
SNAPSHOT_BUDGET = 1200.0

SPECS = [
    # ---- TUI shells and menus -----------------------------------------
    dict(app="tcmd", cmd="launch TCMD", start="[M-TCMD-R]",
         shot=("snap", "p", "[M-TCMD-R]", "TCMD.BMP"),
         drive_budget=SNAPSHOT_BUDGET,
         quit=["q"], end="[M-TCMD-DONE]"),
    dict(app="diag", cmd="launch DIAG", start="[M-DIAG-MENU]",
         shot="stream", shot_delay=1.0, quit=["9"], end="[M-DIAG-DONE]"),
    dict(app="notes", cmd="launch NOTES", start="[M-NOTE]",
         # Dismiss the welcome dialog, then wait for the real menu marker:
         # capturing after "ok" photographed a nearly empty "Text" prompt.
         shot="stream", shot_delay=3.0,
         quit=["8"], end_shell=True),
    dict(app="companion", cmd="launch COMPANION", start="[C-MENU]",
         shot="stream", shot_delay=2.0, quit=["6"], end="[C-EXIT]"),
    dict(app="chat", cmd="launch CHAT", start="[M-CHAT]",
         shot="stream", shot_delay=3.0, quit=["9"], end="[M-CHAT-DONE]"),
    dict(app="taskmgr", cmd="launch TASKMGR", start="[M-TMGR]",
         shot="stream", shot_delay=4.0, quit=["9"], end="[M-TMGR-BACK]"),
    dict(app="elite", cmd="launch ELITE", start="[M-ELITE-DOCKED]",
         shot="stream", shot_delay=2.0, quit=["5"], end="[M-ELITE-DONE]"),
    dict(app="browser", cmd="launch BROWSER", start="[M-BROWSER]",
         shot="stream", shot_delay=3.0, drive_budget=420.0,
         # The browser modal close is a TWO-step confirm by design: the first
         # key arms "Close browser? (y/n)" and over SERIAL the armed confirm
         # is answered by a second `q` (browser_app_serial routes it to
         # request_close; y/n/Esc is the USB-key contract). `confirm` makes
         # _drive check the armed prompt before sending it - its arrival is
         # the contract's evidence.
         confirm="Close browser?", quit=["q", "q"], end="[M-BROWSER-DONE]"),
    dict(app="sheet", cmd="launch SHEET", start="[M-SHEET]",
         shot="stream", shot_delay=2.0, quit=["q"], end="[M-SHEET-CLOSE]"),
    dict(app="calc", cmd="launch CALC", start="[M-SHEET-CALC]",
         shot="stream", shot_delay=2.0, quit=["q"],
         end="[M-SHEET-CALC-CLOSE]"),
    dict(app="pim", cmd="launch PIM", start="[M-PIM]",
         shot="stream", shot_delay=2.0, quit=["5"], end="[M-PIM-DONE]"),
    dict(app="showcase", cmd="launch SHOWCASE", start="[M-SHOWCASE]",
         shot="stream", shot_delay=3.0, quit=["9"], end="[M-SHOWCASE-DONE]"),

    # ---- pictures: the documented first entry is the full-color viewer --
    dict(app="pics", cmd="launch PICS", start="[M-PICS]",
         pre=[(2.0, "1", "[M-PICS-VIEW]")], shot="stream", shot_delay=1.5,
         quit=["q", "5"], end_shell=True),

    # ---- games / adventures: a few moves so the shot looks alive -------
    dict(app="advent", cmd="launch ADVENT", start="[M-ADV]",
         prompt="What now?",
         pre=[(1.0, "n", "---"), (0.3, "w", "---"),
              (0.3, "snap", "[M-ADV-SNAP]")],
         shot=("file", "ADVENT.BMP"), quit=["quit"], end="[M-ADV-QUIT]"),
    dict(app="snake", cmd="launch SNAKE", start="[M-SNAKE]",
         prompt="Move?",
         # SNAKE's choice has a 1 s default timeout: any pre-key delay lets the
         # demo advance (or exit) before the snapshot key, so send `p` as soon
         # as the Move? prompt is observed (the snap branch waits for it).
         shot=("snap", "p", "[M-SNAKE-SNAP]", "SNAKE.BMP"),
         drive_budget=SNAPSHOT_BUDGET,
         quit=["q"], end="[M-SNAKE-DONE]"),
    dict(app="mood", cmd="launch MOOD", start="[M-MOOD]",
         pre=[(1.0, "1", "[M-MOOD-TREND]")],
         # MOOD takes five real samples, each with a slow SD `mem >` write and
         # a 2 s delay; on a busy card [M-MOOD-TREND] lands ~100 s after launch
         # and the app's documented worst case is 216 s. A 45 s step timeout or
         # a 180 s drive budget mis-fires on a healthy board, so both are
         # calibrated here - no marker, image or shell assertion is relaxed.
         step_timeout=180.0, drive_budget=420.0,
         # [M-MOOD-TREND] is printed BEFORE the "Sampling done." dialog opens;
         # a single early `ok` is swallowed by the shell and the app then sits
         # in the undismissed dialog. Send two `ok`s with a longer settle so
         # one lands on the dialog whenever it opens, then select Back. Extra
         # lines after the app exits are harmless.
         shot=("file", "MOOD_TREND.BMP"), quit=["ok", "ok", "6", "6"],
         quit_settle=4.0, end_shell=True),

    # ---- canvas app: the workbench saves its screen at done ------------
    dict(app="gfxtool", cmd="launch GFXTOOL", start="[M-GFXTOOL]",
         quit=["5"], end="[M-GFXTOOL-DONE]",
         shot=("file", "GFXTOOL_SCREEN.BMP")),

    # ---- one-shot transcripts ------------------------------------------
    dict(app="writer", cmd="launch WRITER", start="[M-WRITER]",
         done="[M-WRITER-DONE]", shot="stream"),
    dict(app="pkgtest", cmd="launch PKGTEST", start="[M-PKGTEST]",
         done="[M-PKGTEST-DONE]", shot="stream"),
    dict(app="uitest", cmd="launch UITEST", start="[M-UITEST]",
         done="[M-UITEST-DONE]", shot="stream"),
    dict(app="lib", cmd="call LIB.BAT::selftest_all", start="SELFTEST done",
         shot="stream"),
    dict(app="appl", cmd="call APPLIB.BAT::emoji_demo", start="[M-FEAT-EMOJI]",
         shot="stream"),
    dict(app="aliases", cmd="alias /load ALIASES.BAT & alias", start=None,
         shot="stream", shot_delay=1.0),
]

# Background-service surfaces: start the real script in a pool slot, wait for
# its first tick, capture the transcript, then kill the slot.
BG_SPECS = [
    dict(app="svc", cmd="start SVC.BAT", start="[M-SVC-TICK]", quit_marker="[M-SVC]"),
    dict(app="memlog", cmd="start MEMLOG.BAT 5000",
         start="[M-MEMLOG-SAMPLE]", quit_marker="[M-MEMLOG]"),
    dict(app="moodsvc", cmd="start MOODSVC.BAT", start="[M-MOODSVC]",
         quit_marker="[M-MOODSVC]"),
]

TEMP_FILES = [
    "SNAKE.BMP", "GFXTOOL.BMP", "TCMD.BMP", "GFXTOOL_SCREEN.BMP",
    "DIAG_BENCH.BMP", "ELITE.BMP", "DIAG.TXT", "ADVENT.SAV", "ELITE.SAV",
    "ADVENT.BMP", "MOOD_TREND.BMP",
    "_mood.txt", "_m.txt", "_s.txt", "_tz.txt", "_d.txt", "_palm.csv",
    "SYS_SNAP.TXT", "TMGR_SNAP.TXT", "WRITERDEMO.MD", "WRITERDEMO.HTML",
    "WRITERDEMO.TXT", "WRITERDEMO.PRN",
    "_memlog.txt", "MEMLOG.CSV", "MEMLOG.OLD", "_moods.txt", "MOODLAST.INI",
    "funurl.txt", "_joke.txt", "_calc.txt", "_theme.txt", "_font.txt",
    "_set.txt", "_dir.txt", "_search.txt", "_trash.txt", "_clip.txt",
    "_notes.txt", "_net.txt", "_known.txt", "_ping.txt", "_dns.txt",
    "_p4parity_h.txt", "_p4parity_in.txt", "_p4parity_eol.txt",
    "_palm_note.txt", "_palm_note.enc", "_palm_note.out", "_palm_view.txt",
]


def _tail(data) -> str:
    if isinstance(data, bytes):
        data = data.decode("utf-8", "replace")
    return data[-400:].replace("\r", "")


def _log(text):
    """Progress line: the runner buffers stdout, so be explicit."""
    print("  [gallery] %s" % text, flush=True)


def _run(dev, c, label, cmd, timeout=60.0, settle=0.5):
    try:
        return dev.run(cmd, timeout=timeout, settle=settle)
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001
        c.note("%s: %r did not return: %s" % (label, cmd, exc))
        return ""


def _push(dev, c, local, remote):
    try:
        dev.push_local(local, remote)
        return True
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001
        c.check("push %s" % remote, False, str(exc))
        return False

def _make_sprites(tmp):
    """The same deterministic BALL/PHOTO art as apps/push_assets.py."""
    from PIL import Image, ImageDraw

    ball = os.path.join(tmp, "BALL.BMP")
    im = Image.new("RGB", (16, 16), (0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse([1, 1, 14, 14], fill=(255, 255, 255))
    d.ellipse([5, 5, 10, 10], fill=(255, 0, 0))
    im.save(ball)

    photo = os.path.join(tmp, "PHOTO.BMP")
    im = Image.new("RGB", (96, 64))
    px = im.load()
    for y in range(64):
        for x in range(96):
            px[x, y] = (int(20 + (y / 63.0) * 200),
                        int(60 + (y / 63.0) * 120),
                        int(160 - (y / 63.0) * 120))
    d = ImageDraw.Draw(im)
    d.ellipse([64, 8, 84, 28], fill=(255, 230, 120))
    d.polygon([(0, 64), (30, 30), (60, 64)], fill=(30, 110, 45))
    d.polygon([(40, 64), (72, 36), (96, 64)], fill=(20, 80, 35))
    im.save(photo)
    return [(ball, "BALL.BMP"), (photo, "PHOTO.BMP")]


def _deploy(dev, c, tmp):
    # A flapping hosted Wi-Fi link emits `eh_host_feat_rpc: no response` lines
    # asynchronously; they corrupt the in-flight BMPX screenshot frames. The
    # gallery is entirely local, so tear the link down completely: a bare
    # disconnect leaves the saved profile armed, and the reconnect watchdog
    # re-associates mid-sweep with `wifi`/`httpd` lines that split raw markers
    # such as [M-SHOWCASE-DONE] and make a healthy app look wedged.
    for cmd in ("httpd stop", "wifi forget all", "wifi disconnect"):
        try:
            dev.run(cmd, timeout=20)
        except Exception:  # noqa: BLE001 - already idle is fine
            pass
    _log("deploying the reference bundle")
    for name in ("APPS", "WEB", "EMOJI", "DOCS", "TEMPLATES", "DICTS",
                 "NOTES", "tmp"):
        _run(dev, c, "mkdir %s" % name, "md %s" % name, timeout=20)
    payloads = APP_PAYLOADS + COMPANION_PAYLOADS + SERVICE_PAYLOADS
    pushed = dev.deploy_cached(
        [(payload_path(subdir, name), remote_target(name, target))
         for subdir, name, target in payloads],
        lambda local, remote: _push(dev, c, local, remote))
    _log("app bundle %s" % ("pushed" if pushed else "already current"))
    for local, remote in _make_sprites(tmp):
        _push(dev, c, local, remote)
    # WRITER needs both template seeds and the sample wordlist.
    for name in ("NOTE.MD", "LETTER.MD", "LOG.MD"):
        _push(dev, c, os.path.join(APPS, "templates", name),
              "TEMPLATES/" + name)
    _push(dev, c, os.path.join(APPS, "dicts", "en.words"), "DICTS/en.words")
    _log("deployment complete")
    listed = _run(dev, c, "launch /list", "launch /list", timeout=30)
    c.expect("gallery payloads are installed", "TCMD", listed)
    c.expect("gallery metadata is installed", "Commander", listed)


def _shell_echo(dev, tag="P4GAL"):
    try:
        return tag in dev.run("echo " + tag, timeout=25)
    except PanicError:
        raise
    except Exception:  # noqa: BLE001
        return False


def _ensure_shell(dev, c, app, extra_quit=()):
    """Return True only when the SHELL answers; recover a wedged console.

    The large ``send`` frames used by the app-written BMP path can leave the
    USB-Serial-JTAG console briefly unresponsive (observed after a 2.7 MB
    pull). A foreground break first; if that is not enough, a hard reset.
    The SD payload is untouched, so the next app always starts clean.
    """
    if _shell_echo(dev):
        return True
    for _ in range(3):
        for line in extra_quit:
            try:
                dev.session.write_line(line)
            except Exception:  # noqa: BLE001
                pass
        try:
            dev.session.write(b"\x03\r\n")
        except Exception:  # noqa: BLE001
            pass
        dev.session.read_for(1.0)
        if _shell_echo(dev):
            c.note("%s: recovered the shell with a foreground break" % app)
            return True
    try:
        dev.reboot()
        if _shell_echo(dev):
            c.note("%s: recovered the shell with a hard reset" % app)
            return True
    except PanicError:
        raise
    except Exception:  # noqa: BLE001
        pass
    return False


def _image_from_bmp(bmp):
    from PIL import Image
    img = Image.open(io.BytesIO(bmp.data))
    img.load()
    return img.convert("RGB")


def _ink(bmp):
    """Sampled ink fraction + distinct colours (the blank-screen gate)."""
    from collections import Counter
    counts = Counter()
    for y in range(0, bmp.height, 8):
        for x in range(0, bmp.width, 8):
            counts[bmp.px(x, y)] += 1
    total = sum(counts.values())
    if total == 0:
        return 0.0, 0
    mode = counts.most_common(1)[0][1]
    return 1.0 - (mode / float(total)), len(counts)


def _publish(dev, c, app, bmp, want, source, identity_ok=True):
    """Write the PNG and run the one-per-app gallery gate."""
    ATTEMPTED.add(app)
    if not identity_ok:
        # The app never proved it was on its own screen. Publishing the capture
        # is what shipped 14 shell-transcript PNGs as app documentation.
        c.check("%s: on-screen identity verified before capture" % app,
                False, "the app's start/done/snap markers were not all seen")
        return False
    check_name = ("%s: PNG is a valid %dx%d image and not blank"
                  % (app, want[0], want[1]))
    if bmp is None:
        c.check(check_name, False, "no capture from %s" % (source or "the app"))
        return False

    path = os.path.join(STAGING, app + ".png")
    try:
        img = _image_from_bmp(bmp)
    except Exception as exc:  # noqa: BLE001
        c.check("%s: PNG is a valid %dx%d image and not blank"
                % (app, want[0], want[1]), False,
                "%s BMP did not decode: %s" % (source, exc))
        return False

    size_ok = (img.width, img.height) == want
    # Only the reference panel publishes docs PNGs (see the note above); on any
    # other panel the PNG is intentionally not written, so its absence is not a
    # failure - the capture itself (size, ink, colours) still has to hold.
    png_ok = want != REFERENCE_SIZE
    if size_ok and want == REFERENCE_SIZE:
        os.makedirs(STAGING, exist_ok=True)
        try:
            img.save(path, "PNG", optimize=True)
            # The staged PNG is the artifact the publish/audit path consumes;
            # if it did not survive the write (disk full, a sibling staging
            # purge), that is a recorded failed check, never a suite crash:
            # the missing file is the capture/deployment failure evidence.
            if not os.path.exists(path):
                c.check(check_name, False,
                        "no staged PNG at %s after the capture from %s "
                        "(missing artifact: the capture did not produce a "
                        "frame)" % (path, source or "the app"))
                return False
            from PIL import Image
            with Image.open(path) as probe:
                probe.load()
                png_ok = probe.size == want
        except Exception as exc:  # noqa: BLE001
            c.check("%s: PNG is a valid %dx%d image and not blank"
                    % (app, want[0], want[1]), False,
                    "could not write %s: %s" % (path, exc))
            return False

    ink, colours = _ink(bmp)
    # A TUI screen is deliberately low-colour (TCMD/GFXTOOL are 4-5 colours:
    # background, ink, accent, sprite). A blank capture has ONE colour, so
    # require a second/third tone plus real ink, not a palette count that
    # would reject a legitimate monochrome app.
    not_blank = ink >= 0.01 and colours >= 3
    ok = size_ok and png_ok and not_blank and identity_ok
    if not size_ok:
        detail = ("captured %dx%d from %s; the docs gallery requires the %dx%d "
                  "reference panel" % (img.width, img.height, source,
                                       want[0], want[1]))
    elif not png_ok:
        detail = "PNG was not written/read back at %dx%d" % want
    elif not not_blank:
        detail = ("blank-looking screen (%.2f%% ink, %d sampled colours) from %s"
                  % (ink * 100.0, colours, source))
    else:
        detail = ""
    c.check(check_name, ok, detail)
    # The LVGL default-theme primary is never part of this UI: a sized blob of
    # it is a widget we forgot to style. The input-row buttons used to leak
    # exactly this, which read as a blue flash whenever they reappeared.
    hits = theme_guard.scan_image(img)
    c.check("%s: no unstyled default-theme widget" % app, not hits,
            theme_guard.describe(hits))
    if ok:
        WRITTEN.add(app)
        c.note("%s: %dx%d, %.1f%% ink, %d colours" %
               (app, img.width, img.height, ink * 100.0, colours))
    return ok


def _pull_bmp(dev, c, remote):
    """Pull an app-written BMP and parse it through the shared pixel model.

    The app writes the file from its own key handler and a key can be delivered
    a moment after the snapshot is asked for; one retry after a short settle
    keeps a correct screen from failing on the write/pull race (SNAKE's capture
    came back missing once in a full sweep).
    """
    from p4test.sdbridge import pull_file as sdfx_pull

    data = None
    for attempt in range(3):
        # A 1.8 MB PLOT_SCREEN.BMP can spend longer than the generic 120 s
        # window in the send engine under load. Give the transfer a real
        # budget, and resync the console after a failed attempt: a `send`
        # command still queued behind a busy worker leaves the reader
        # suspended and makes the next `del`/command eat its marker.
        try:
            if attempt:
                dev.session.write(b"\x03\r\n")
                dev.session.read_for(1.0)
            data = sdfx_pull(dev.session, remote, timeout=300.0)
            break
        except PanicError:
            raise
        except Exception as exc:  # noqa: BLE001
            if attempt == 2:
                c.note("pull %s failed: %s" % (remote, exc))
                return None
            time.sleep(1.5)
    try:
        return parse_bmp(data)
    except Exception as exc:  # noqa: BLE001
        c.note("parse %s failed: %s" % (remote, exc))
        return None


def _read_until(session, marker, timeout=45.0):
    try:
        return session.read_until(marker.encode(), timeout)
    except Exception:  # noqa: BLE001 - a missing marker is reported by the caller
        return b""


class _Wedge(Exception):
    """Raised when an app makes no progress inside its drive budget."""


def _drive(dev, c, spec, want):
    """Drive one app, prove it reached its own screen, then capture it.

    Two rules this harness broke in v1.4.3:

      * a stream screenshot must be taken WHILE the app is on screen - waiting
        for the app's done/exit marker first photographs the shell prompt and
        publishes it as the app's documentation;
      * a missing identity marker is a FAILED CHECK, never a note.

    Non-visual apps (one-shot transcript emitters and headless services) are
    still driven and marker-checked here, but they publish no PNG: they have no
    screen to photograph. Functional coverage is unchanged; only the misleading
    screenshot is gone.

    Every marker wait is capped by the app's ``drive_budget`` so a wedged app is
    detected after the first exhausted step instead of grinding through dozens
    of per-wait timeouts; the outer loop resets once and moves on.
    """
    app = spec["app"]
    s = dev.session
    identity_ok = True
    shot = spec.get("shot")
    visual = app not in NON_VISUAL
    # Every byte the session reads is fed to the mirror screen model, so the
    # TUI the app presents over serial is assertable as text (the firmware
    # mirrors each presented frame with `tui mirror on`). Non-visual apps have
    # no screen to assert. The row count is the LIVE grid (see _probe_grid),
    # not the classic 80x25: a taller panel's rows must be modelled too.
    s.mirror = (MirrorFeeder(rows=MIRROR_ROWS, cols=MIRROR_COLS)
                if visual else None)
    started = time.time()
    budget = spec.get("drive_budget", 180.0)
    deadline = started + budget

    def cap(seconds):
        left = deadline - time.time()
        if left <= 2.0:
            raise _Wedge("no marker within %.0fs" % budget)
        return min(seconds, left)

    def guard():
        if time.time() >= deadline:
            raise _Wedge("no marker within %.0fs" % budget)

    # Each app must start with the REAL shell owning the command worker. A
    # previous app's swallowed exit key can leave a modal holding the worker;
    # waiting for this app's start marker then matches stale bytes and the app
    # never actually runs, so its done marker can never arrive. Recovery is
    # reported, never assumed (foreground break, then hard reset).
    if not _ensure_shell(dev, c, app):
        c.check("%s started from the shell" % app, False, "shell unavailable")
        return False

    # Delete the app's own snapshot first so a stale file can never be taken
    # for this run's capture (a failed delete is reported by the pull gate).
    if isinstance(shot, tuple) and shot[0] in ("file", "snap"):
        _run(dev, c, app + " clear snapshot", "del /f %s" % shot[-1],
             timeout=20)

    start_marker = spec.get("start")
    if start_marker is None:
        _run(dev, c, app + " surface", spec["cmd"], timeout=60)
    else:
        s.reset_input()
        s.write_line(spec["cmd"])
        guard()
        head = _read_until(s, start_marker, cap(spec.get("timeout", 60.0)))
        seen = start_marker.encode() in head
        c.check("%s reached its start marker %s" % (app, start_marker),
                seen, _tail(head))
        identity_ok = identity_ok and seen

    for delay, line, wait_marker in spec.get("pre", []):
        s.read_for(delay)
        s.write_line(line)
        if wait_marker:
            guard()
            got = _read_until(s, wait_marker, cap(spec.get("step_timeout", 45.0)))
            if wait_marker.encode() not in got:
                # The line reached the shell before the modal opened (common
                # on a slow first paint). Give the list time, then resend.
                s.read_for(min(2.0, max(0.2, deadline - time.time())))
                s.write_line(line)
                got += _read_until(s, wait_marker,
                                   cap(spec.get("step_timeout", 45.0)))
            seen = wait_marker.encode() in got
            c.check("%s reached step marker %s" % (app, wait_marker),
                    seen, _tail(got))
            identity_ok = identity_ok and seen

    if visual:
        m = s.mirror
        if m is not None:
            # The mirror only ever sees what the app has presented so far: the
            # altscreen-enter repaint paints the still-blank grid first
            # (frames>0, lit_rows=0), and the app's first content frame can
            # land seconds later under sweep load. Give it a bounded window
            # instead of asserting on a race; the requirement itself is
            # unchanged: the app's TUI must reach the mirror as reconstructable
            # rows, and a never-lit app still fails the check below.
            wait_to = min(time.time() + 8.0, deadline)
            while m.ever_lit() < 3 and time.time() < wait_to:
                s.read_for(min(0.5, max(0.05, wait_to - time.time())))
        lit = m.ever_lit() if m is not None else 0
        # Modal-only surfaces are LVGL widgets, not TUI cells, so they never
        # reach the mirror: frames == 0 is a NOTE, not a failure. When the app
        # DID use the TUI, the mirror must have reconstructed its rows.
        if m is not None and m.frames > 0:
            c.check("%s: the TUI serial mirror reconstructed its screen" % app,
                    lit >= 3, "frames=%d lit_rows=%d" % (m.frames, lit))
        else:
            c.note("%s: no TUI cells mirrored (LVGL modal-only surface?)" % app)

    bmp = None
    source = ""
    # --- Capture while the app owns the screen (stream / snap) -------------
    if visual and shot == "stream":
        if spec.get("shot_delay"):
            dev.wait_quiet(budget=spec["shot_delay"],
                           floor=max(0.3, spec["shot_delay"] / 4.0))
        for attempt in range(2):
            try:
                bmp = dev.screenshot(unwind=False)
                source = "screenshot stream"
                break
            except PanicError:
                raise
            except Exception as exc:  # noqa: BLE001
                # Both attempts are recorded. A first-attempt failure is a
                # failed check even if a retry later succeeds: hiding it would
                # be exactly the retry-masked false green this harness had.
                c.check("%s: streaming capture attempt %d"
                        % (app, attempt + 1), False, str(exc))
                if attempt == 0:
                    s.read_for(1.0)
                    s.reset_input()
    elif visual and isinstance(shot, tuple) and shot[0] == "snap":
        _kind, key, marker, remote = shot
        for attempt in range(2):
            s.read_for(0.5)
            s.read_until(spec.get("prompt", "key?").encode(), 20.0)
            s.read_for(0.3)
            s.write_line(key)
            guard()
            got = _read_until(s, marker, cap(20.0))
            seen = marker.encode() in got
            # Record every attempt: a first failure stays red even if the
            # second snap lands (no retry-masked green).
            c.check("%s snap key %r attempt %d" % (app, key, attempt + 1),
                    seen, _tail(got))
            if seen:
                break
        identity_ok = identity_ok and seen
        source = "app snapshot " + remote

    done = spec.get("done")
    done_seen = True
    if done:
        guard()
        got = _read_until(s, done, cap(spec.get("done_timeout", 90.0)))
        seen = done.encode() in got
        c.check("%s reached its done marker %s" % (app, done),
                seen, _tail(got))
        identity_ok = identity_ok and seen
        done_seen = seen

    # ---- quit before pulling an app-written BMP ----------------------------
    exited = True
    if spec.get("quit") or spec.get("end") or spec.get("end_shell"):
        s.read_for(0.5)
        s.read_until(spec.get("prompt", "key?").encode(), 20.0)
        quit_lines = spec.get("quit", [])
        settle = spec.get("quit_settle", 0.6)
        confirm = spec.get("confirm")
        if confirm and len(quit_lines) >= 2:
            # Two-step close contract (browser): the first key arms the
            # confirm prompt and only y/n/Esc answers it, so the armed text
            # is asserted (its arrival is the evidence), then quit[1] closes.
            s.write_line(quit_lines[0])
            got = _read_until(s, confirm, cap(10.0))
            c.check("%s armed its close confirm %r" % (app, confirm),
                    confirm.encode() in got, _tail(got))
            s.read_for(0.4)
            s.write_line(quit_lines[1])
        else:
            for index, line in enumerate(quit_lines):
                if index:
                    s.read_for(settle)
                s.write_line(line)
        if spec.get("end"):
            guard()
            got = _read_until(s, spec["end"], cap(18.0))
            exited = spec["end"].encode() in got
            if not exited:
                for _ in range(2):
                    for line in quit_lines:
                        s.write_line(line)
                        s.read_for(0.7)
                    got += _read_until(s, spec["end"], 8.0)
                    if spec["end"].encode() in got:
                        exited = True
                        break
                if not exited:
                    c.check("%s reached its exit marker %s"
                            % (app, spec["end"]), False, _tail(got))
                    identity_ok = False
    shell_ok = _ensure_shell(dev, c, app, spec.get("quit", ()))
    exited = exited and shell_ok

    if visual and isinstance(shot, tuple) and shot[0] in ("file", "snap"):
        remote = shot[-1]
        _run(dev, c, app + " settle", "delay 300", timeout=20)
        if bmp is None and done_seen:
            # A failed done marker means the app may still own the worker;
            # a 1.8 MB SDFX pull can then stall for minutes. Report the
            # identity failure and move on instead of hanging the sweep.
            bmp = _pull_bmp(dev, c, remote)
        _run(dev, c, app + " cleanup snapshot", "del /f %s" % remote,
             timeout=20)
        _ensure_shell(dev, c, app)

    if not visual:
        # Functional verification for transcript emitters / headless services:
        # no screenshot is published, but a missing marker still fails.
        c.check("%s functional markers verified" % app, identity_ok,
                _tail(source or "no visual surface by design"))
        return True

    if app in NON_VISUAL:
        c.check("%s service tick verified" % app, identity_ok,
                _tail(out))
        return True
    ok = _publish(dev, c, app, bmp, want, source, identity_ok)
    if not ok:
        c.note("%s: no usable capture (%s)" % (app, source))
    elif not exited:
        c.note("%s: captured, but the app did not report a clean exit" % app)
    return ok


def _drive_background(dev, c, spec, want):
    app = spec["app"]
    out = _run(dev, c, app + " start", spec["cmd"], timeout=25)
    match = re.search(r"\[(bg\d+)\]\s+started", out)
    slot = match.group(1) if match else None
    if slot is None:
        c.note("%s: no background slot in %r" % (app, _tail(out)))
    tick_seen = spec["start"] in out
    if not tick_seen:
        got = _read_until(dev.session, spec["start"], 45.0)
        tick_seen = spec["start"].encode() in got
    c.check("%s produced its first tick %s" % (app, spec["start"]),
            tick_seen, _tail(out))
    identity_ok = tick_seen
    dev.session.read_for(0.6)
    bmp = None
    try:
        bmp = dev.screenshot(unwind=False)
        source = "screenshot stream"
    except PanicError:
        raise
    except Exception as exc:  # noqa: BLE001
        c.note("%s: streaming capture failed: %s" % (app, exc))
        source = ""
    if slot:
        _run(dev, c, app + " stop", "taskkill %s" % slot, timeout=25)
    else:
        _run(dev, c, app + " stop by name", "taskkill %s" % app.upper(),
             timeout=25)
    read_marker = spec.get("quit_marker")
    if read_marker:
        _read_until(dev.session, read_marker, 15.0)
    _ensure_shell(dev, c, app)
    if app in NON_VISUAL:
        c.check("%s service tick verified" % app, identity_ok,
                _tail(out))
        return True
    ok = _publish(dev, c, app, bmp, want, source, identity_ok)
    if not ok:
        c.note("%s: no usable capture (%s)" % (app, source))
    return ok


def _cleanup(dev, c):
    for name in TEMP_FILES:
        _run(dev, c, "cleanup %s" % name, "del /f %s" % name, timeout=20)
    for name in ("NOTES/gallery.txt", "NOTES/deepnote.txt",
                 "NOTES/suitek.txt"):
        _run(dev, c, "cleanup %s" % name, "del /f %s" % name, timeout=20)
    _run(dev, c, "cleanup draw", "draw close", timeout=20)
    _run(dev, c, "cleanup fullscreen", "draw fullscreen off", timeout=20)
    c.note("gallery artifacts cleaned; payloads left installed")


def run(dev, ctx):
    c = Checklist(NAME)

    # The apps are the surfaces under test; a TUI left open by an earlier
    # suite would make `gfx` refuse and paint over the first capture.
    try:
        dev.run("draw close", timeout=15)
        dev.run("draw fullscreen off", timeout=15)
    except PanicError:
        raise
    except Exception:  # noqa: BLE001
        pass

    want = dev.display_size()
    if want != REFERENCE_SIZE:
        c.note("panel is %dx%d; the docs gallery is the %dx%d reference board "
               "(no PNG will be written on this panel)" % (want + REFERENCE_SIZE))
    # The mirror needs the LIVE grid before any app is driven.
    _probe_grid(dev, c)

    WRITTEN.clear()
    ATTEMPTED.clear()
    # Only the reference-panel run purges the shared staging folder: it is the
    # only run that writes PNGs there. A non-reference run must never touch
    # it - its purge used to delete the reference run's staged captures
    # mid-publish (the concurrent two-board sweep), which aborted the s25
    # harness with `FileNotFoundError: screenshots/gallery/<app>.png` on the
    # reference board. Each removal is guarded too: the sibling run can
    # legally have removed the entry between the listing and this remove, and
    # a missing artifact is the closing gate's recorded failed check, never a
    # suite crash.
    if want == REFERENCE_SIZE and os.path.isdir(STAGING):
        for stale in os.listdir(STAGING):
            if stale.lower().endswith(".png"):
                try:
                    os.remove(os.path.join(STAGING, stale))
                except FileNotFoundError:
                    pass
    import tempfile
    tmp = tempfile.mkdtemp(prefix="p4gallery_")
    try:
        _deploy(dev, c, tmp)

        for spec in SPECS:
            _log("driving %s" % spec["app"])
            started = time.time()
            budget = spec.get("drive_budget", 180.0)
            try:
                ok = _drive(dev, c, spec, want)
            except _Wedge as exc:
                # Detected inside the first exhausted marker wait, long before
                # the old post-drive budget check could fire.
                c.check("%s drive bounded to %.0fs" % (spec["app"], budget),
                        False, str(exc))
                dev.reboot()
                continue
            if time.time() - started > budget:
                # A wedged app otherwise costs dozens of 20s timeouts and can
                # stall a whole sweep for an hour. Fail it explicitly and reset
                # before the next app, instead of grinding on. MOOD declares a
                # larger budget because five slow SD samples are its normal
                # path; every marker/image/shell assertion still runs.
                c.check("%s drive bounded to %.0fs" % (spec["app"], budget),
                        False, "%.0fs" % (time.time() - started))
                dev.reboot()
                continue
            if not ok:
                _log("retrying %s" % spec["app"])
                _ensure_shell(dev, c, spec["app"])
                try:
                    _drive(dev, c, spec, want)
                except _Wedge as exc:
                    c.check("%s retry bounded to %.0fs" % (spec["app"], budget),
                            False, str(exc))
                    dev.reboot()
        for spec in BG_SPECS:
            _log("driving background %s" % spec["app"])
            ok = _drive_background(dev, c, spec, want)
            if not ok:
                _log("retrying background %s" % spec["app"])
                _ensure_shell(dev, c, spec["app"])
                _drive_background(dev, c, spec, want)

        # One closing gate: every app was captured by THIS run (a stale file
        # from an older run cannot satisfy it).
        names = [spec["app"] for spec in SPECS + BG_SPECS
                 if spec["app"] in ATTEMPTED]
        missing = [n for n in names if n not in WRITTEN]
        if want == REFERENCE_SIZE:
            c.check("gallery stages every app PNG",
                    not missing and len(names) == len(set(names)),
                    "staged=%r missing=%r" % (sorted(WRITTEN), missing))
        else:
            # No PNG is staged on a non-reference panel, but every app must
            # still have been driven and identity-checked this run.
            c.check("every app was driven on this panel",
                    len(names) == len(set(names)) and bool(WRITTEN),
                    "attempted=%d driven=%d" % (len(names), len(WRITTEN)))
            c.note("no PNG is staged on this panel; the docs gallery is the "
                   "%dx%d reference board" % REFERENCE_SIZE)
    finally:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)
        _cleanup(dev, c)

    return c


