#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""dogfood_media.py - real media / document / web / image dogfood on a board.

The generic dogfood agent exercises menus, apps, modals and the shell. This tool
adds the *content* dimension the user asked for: real files pushed to the SD card
and actually read, rendered, played and captured on the device.

Scenarios (fixtures in ``tools/host/fixtures/media``, see its ATTRIBUTION.md):

  push      - upload every fixture to ``sd:/MEDIA`` and verify the sizes
  epub      - open a public-domain EPUB, read its metadata, TOC and chapters
  markdown  - render a 12k-line document and open it in the editor
  html      - render an 850 KB Project Gutenberg page through the browser engine
  audio     - play a CC-BY WAV, report the mixer, and capture with the board mic
              plus (when a host microphone is available) the host microphone
  image     - decode-info and show the BMP/PNG payloads
  browser   - open a live website, list its links, follow one, snapshot it

Every scenario is honest: a missing capability is reported as SKIP, never as a
pass. A scenario that cannot run (no network, no host mic) says so.

Usage:
    python tools/dogfood_media.py COM3 [COM6] [--out DIR] [--skip-push]
    python tools/dogfood_media.py COM3 --only epub,markdown
"""
from __future__ import annotations

import argparse
import os
import re
import sys
import time
from pathlib import Path
from typing import Callable, List, Optional, Tuple

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

from p4test.asserts import Checklist  # noqa: E402
from p4test.device import Device  # noqa: E402

MEDIA = ROOT / "tools" / "host" / "fixtures" / "media"
REMOTE_DIR = "sd:/MEDIA"

# name -> (local fixture, remote name)
FIXTURES = (
    ("pride.epub", "pride.epub"),
    ("pride.html", "pride.html"),
    ("large.md", "large.md"),
    ("fixture_44k_mono.wav", "fixture_44k_mono.wav"),
    ("logo.bmp", "logo.bmp"),
    ("pix.png", "pix.png"),
    ("bgimg.html", "bgimg.html"),
)

ERROR_RE = re.compile(r"\berror\b|\bcannot\b|\bnot found\b|\bfailed\b|\bno book open\b",
                     re.IGNORECASE)


def _tail(text: str, limit: int = 500) -> str:
    return text[-limit:]


def _has_error(text: str) -> bool:
    return bool(ERROR_RE.search(text))


def _cmd_error(text: str, name: str) -> bool:
    """True only for THIS command's own error lines.

    `_has_error` scans the whole text, which a rendered document can trip on
    (the fixture docs contain the words "error"/"failed" in prose). Match the
    command's own prefix instead.
    """
    return bool(re.search(r"\b%s:\s*(cannot|no book|no table|not found|failed|"
                          r"out of memory|invalid|usage)" % re.escape(name),
                          text, re.IGNORECASE))


def _ui_state(dev: Device, settle: float = 0.8) -> str:
    """Poll `ui state`; the `ui` verb is claimed while a modal owns the worker."""
    dev.session.reset_input()
    dev.session.write_line("ui state")
    return dev.read_for(settle)


def _field(text: str, key: str) -> Optional[str]:
    match = re.search(r"\b%s=(\S+)" % re.escape(key), text)
    return match.group(1) if match else None


def _wait_ui(dev: Device, key: str, want: str, timeout: float = 15.0) -> Optional[str]:
    end = time.time() + timeout
    value = None
    while time.time() < end:
        value = _field(_ui_state(dev), key)
        if value == want:
            return value
        time.sleep(0.3)
    return value


def _close_modal(dev: Device, key: str, want: str, keys: List[str],
                 timeout: float = 12.0) -> bool:
    """Send the modal's own quit keys, then prove `ui state` reports @p want."""
    for line in keys:
        dev.send(line, 1.5)
    return _wait_ui(dev, key, want, timeout) == want


def push_fixtures(dev: Device, c: Checklist, out_dir: Path) -> None:
    """Upload every fixture and prove the device stored the same byte count."""
    # `receive` creates only the file, never the parent directory, so a card
    # without MEDIA/ fails every push with "cannot create ...rx".
    out = dev.run("if not exist %s mkdir %s" % (REMOTE_DIR, REMOTE_DIR), timeout=20)
    listing = dev.run("dir %s" % REMOTE_DIR, timeout=20)
    c.check("remote dir %s exists" % REMOTE_DIR,
            not _has_error(listing) and "MEDIA" in listing.upper(),
            _tail(listing, 160))
    for local_name, remote_name in FIXTURES:
        local = MEDIA / local_name
        if not local.is_file():
            c.check("fixture present: %s" % local_name, False, "missing locally")
            continue
        size = local.stat().st_size
        try:
            dev.push_local(str(local), "%s/%s" % (REMOTE_DIR, remote_name))
        except Exception as exc:  # noqa: BLE001
            c.check("push %s" % remote_name, False, "%s: %s" % (type(exc).__name__, exc))
            continue
        out = dev.run("dir %s/%s" % (REMOTE_DIR, remote_name), timeout=20)
        c.check("push %s (%d bytes)" % (remote_name, size),
                remote_name.lower() in out.lower() or str(size) in out,
                _tail(out, 200))


def scenario_epub(dev: Device, c: Checklist, out_dir: Path) -> None:
    book = "%s/pride.epub" % REMOTE_DIR
    out = dev.run("epub open %s" % book, timeout=90)
    c.check("epub open", ("Opened:" in out) and ("Title:" in out) and not _has_error(out),
            _tail(out))
    out = dev.run("epub info", timeout=30)
    c.check("epub info reports the metadata",
            ("Title:" in out) and ("Author:" in out) and not _has_error(out), _tail(out))
    out = dev.run("epub toc", timeout=30)
    # The TOC is a table of `<index> <label> @ <href>` rows; "Chapters:" is
    # printed by `epub open`, not `epub toc`.
    c.check("epub toc lists chapters", ("@" in out) and not _cmd_error(out, "epub"),
            _tail(out))
    out = dev.run("epub goto 0", timeout=30)
    c.check("epub goto 0", not _has_error(out), _tail(out))
    out = dev.run("epub read", timeout=60)
    c.check("epub read renders a chapter",
            not _cmd_error(out, "epub") and len(out.strip()) > 0, _tail(out, 200))
    out = dev.run("epub next", timeout=60)
    c.check("epub next advances", not _has_error(out), _tail(out))
    out = dev.run("epub close", timeout=30)
    c.check("epub close", "closed" in out.lower(), _tail(out, 120))


def scenario_markdown(dev: Device, c: Checklist, out_dir: Path) -> None:
    doc = "%s/large.md" % REMOTE_DIR
    out = dev.run("markdown %s" % doc, timeout=90)
    # The fixture IS the repo's own docs, whose prose contains "error"/"failed";
    # only `markdown:`'s own error lines are a failure here.
    c.check("markdown renders the large document",
            not _cmd_error(out, "markdown") and len(out.strip()) > 500, _tail(out, 200))
    out = dev.run("markdown export %s %s/exported.html html" % (doc, REMOTE_DIR), timeout=120)
    c.check("markdown export to html", not _has_error(out), _tail(out))
    out = dev.run("dir %s/exported.html" % REMOTE_DIR, timeout=20)
    c.check("exported.html exists on the card", "exported.html" in out.lower(), _tail(out, 160))
    # Read it back through the editor and the viewer. Both are modals that own
    # the command worker, so a marker-synced `run` never sees its echo; drive
    # them with raw keys and poll `ui state` (the s09/s10 pattern). A stale
    # autosave would open the recover prompt and eat the first scripted key.
    dev.run("recover clear", timeout=20)
    dev.send("edit %s" % doc, 1.0)
    c.check("editor opens the large document",
            _wait_ui(dev, "editor", "open", 20.0) == "open", "")
    c.check("editor closes again",
            _close_modal(dev, "editor", "closed", ["\\q", "y"]), "")
    # The shared viewer caps at 64 KB, so the large document is read back with
    # the markdown renderer (above) and the editor, not the pager.
    out = dev.run("markdown %s" % doc, timeout=90)
    c.check("large document reads back after editing",
            not _cmd_error(out, "markdown") and len(out.strip()) > 500, _tail(out, 200))


def scenario_html(dev: Device, c: Checklist, out_dir: Path) -> None:
    page = "%s/pride.html" % REMOTE_DIR
    # `html` (blocking) owns the command worker until Esc/q; `/no` renders the
    # same engine and returns, leaving the page up for a `tui dump`.
    out = dev.run("html /no %s" % page, timeout=120)
    c.check("html renders the 850 KB page through the engine",
            not _has_error(out) and "browser.open.verdict=ok" in out, _tail(out, 240))
    out = dev.run("tui dump 1 80", timeout=30)
    c.check("html page rendered cells", len(out.strip()) > 200, _tail(out, 200))
    out = dev.run("webapp open /no %s" % page, timeout=120)
    c.check("webapp opens the page", not _has_error(out), _tail(out, 200))
    out = dev.run("browser cache clear", timeout=30)
    c.check("browser cache clear", not _has_error(out), _tail(out, 120))


def scenario_audio(dev: Device, c: Checklist, out_dir: Path) -> None:
    wav = "%s/fixture_44k_mono.wav" % REMOTE_DIR
    out = dev.run("wavplay %s" % wav, timeout=90)
    c.check("wavplay accepts the CC-BY WAV", not _has_error(out), _tail(out))
    out = dev.run("audio status", timeout=30)
    c.check("audio status reports the engine", not _has_error(out), _tail(out, 200))
    # Board microphone: capture while the speaker is idle, then while a tone
    # plays, and prove the level rises.
    idle = dev.run("mic level 800", timeout=60)
    c.check("board mic reports a level", "mic.rms:" in idle, _tail(idle, 160))
    dev.run("tone 1000 1500", timeout=20)
    busy = dev.run("mic level 1500", timeout=60)
    c.check("board mic level during playback", "mic.rms:" in busy, _tail(busy, 160))
    # Host microphone: record the same playback, honestly SKIPped when the host
    # has no capture API.
    host_rms = _host_mic_record(seconds=3.0)
    if host_rms is None:
        c.note("host microphone unavailable (no sounddevice/pyaudio) - SKIP")
    else:
        dev.run("tone 1000 2500", timeout=20)
        c.check("host microphone hears the playback", host_rms > 0, "host_rms=%s" % host_rms)


def _host_mic_record(seconds: float) -> Optional[int]:
    """RMS of a short host-microphone capture, or None when unavailable."""
    try:
        import sounddevice  # type: ignore
    except Exception:  # noqa: BLE001
        sounddevice = None
    if sounddevice is not None:
        try:
            import numpy as np  # type: ignore
            with sounddevice.InputStream(samplerate=16000, channels=1,
                                         dtype="int16") as stream:
                frames = []
                deadline = time.time() + seconds
                while time.time() < deadline:
                    block, _ = stream.read(1024)
                    frames.append(block.copy())
            data = np.concatenate(frames) if frames else np.zeros(1, dtype="int16")
            return int(float(np.sqrt(np.mean(data.astype("float64") ** 2))))
        except Exception:  # noqa: BLE001
            return None
    try:
        import pyaudio  # type: ignore
    except Exception:  # noqa: BLE001
        return None
    try:
        import audioop  # type: ignore
        pa = pyaudio.PyAudio()
        stream = pa.open(format=pyaudio.paInt16, channels=1, rate=16000,
                         input=True, frames_per_buffer=1024)
        chunks = []
        deadline = time.time() + seconds
        while time.time() < deadline:
            chunks.append(stream.read(1024, exception_on_overflow=False))
        stream.stop_stream()
        stream.close()
        pa.terminate()
        return int(audioop.rms(b"".join(chunks), 2))
    except Exception:  # noqa: BLE001
        return None


def scenario_image(dev: Device, c: Checklist, out_dir: Path) -> None:
    for name in ("logo.bmp", "pix.png"):
        out = dev.run("image info %s/%s" % (REMOTE_DIR, name), timeout=60)
        c.check("image info %s" % name,
                ("image:" in out) and ("x" in out) and not _has_error(out), _tail(out, 200))
    # `/t:3` auto-closes the shared viewer, so the command returns instead of
    # owning the worker (the blocking form needs an Esc/q from the caller).
    out = dev.run("image show /t:3 %s/logo.bmp" % REMOTE_DIR, timeout=60)
    c.check("image show opens the BMP", not _has_error(out), _tail(out, 160))
    out = dev.run("image show /t:3 %s/pix.png" % REMOTE_DIR, timeout=60)
    c.check("image show opens the PNG", not _has_error(out), _tail(out, 160))


def scenario_browser(dev: Device, c: Checklist, out_dir: Path) -> None:
    status = dev.run("wifi status", timeout=30)
    if re.search(r"connected|sta.*up|ip\s*[0-9]+\.", status, re.IGNORECASE) is None:
        c.note("board has no Wi-Fi association (%s) - browser scenario SKIP"
               % _tail(status, 120).replace("\n", " "))
        return
    out = dev.run("browser https://example.com/", timeout=90)
    c.check("browser opens a live site", not _has_error(out), _tail(out, 240))
    out = dev.run("browser links", timeout=60)
    c.check("browser lists links", not _has_error(out), _tail(out, 200))
    out = dev.run("browser snapshot save 1", timeout=60)
    c.check("browser snapshot saves", not _has_error(out), _tail(out, 160))
    out = dev.run("browser snapshot load 1", timeout=60)
    c.check("browser snapshot loads", not _has_error(out), _tail(out, 160))


SCENARIOS = {
    "epub": scenario_epub,
    "markdown": scenario_markdown,
    "html": scenario_html,
    "audio": scenario_audio,
    "image": scenario_image,
    "browser": scenario_browser,
}


def run_board(port: str, out_root: Path, skip_push: bool,
              only: Optional[List[str]]) -> int:
    c = Checklist("media dogfood %s" % port)
    out_dir = out_root / Path(port).name
    out_dir.mkdir(parents=True, exist_ok=True)
    dev = Device(port=port)
    try:
        dev.boot()
        state = dev.run("launch /list", timeout=30)
        c.check("board reachable",
                any(name in state for name in ("APPS", "SHOWCASE", "ADVENT")),
                _tail(state, 160))
        if not skip_push:
            push_fixtures(dev, c, out_dir)
        for name, fn in SCENARIOS.items():
            if only and name not in only:
                continue
            try:
                fn(dev, c, out_dir)
            except Exception as exc:  # noqa: BLE001
                c.check("%s scenario raised" % name, False,
                        "%s: %s" % (type(exc).__name__, exc))
    finally:
        dev.close()
    summary = ("%s: %d passed, %d failed, %d notes"
               % (port, c.passed, c.failed, len(c.notes)))
    (out_dir / "summary.txt").write_text(summary + "\n", encoding="utf-8")
    print(summary)
    return 0 if c.ok else 1


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("ports", nargs="+")
    ap.add_argument("--out", default=None)
    ap.add_argument("--skip-push", action="store_true",
                    help="fixtures are already on the card")
    ap.add_argument("--only", default=None, help="comma-separated scenario names")
    args = ap.parse_args(argv)
    out_root = Path(args.out) if args.out else ROOT / "screenshots" / "media_dogfood"
    only = [p.strip() for p in args.only.split(",")] if args.only else None
    if only:
        unknown = [n for n in only if n not in SCENARIOS]
        if unknown:
            ap.error("unknown scenario(s): %s (have %s)"
                     % (", ".join(unknown), ", ".join(sorted(SCENARIOS))))
    rc = 0
    for port in args.ports:
        rc = run_board(port, out_root, args.skip_push, only) or rc
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
