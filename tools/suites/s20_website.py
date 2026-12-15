# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Browser showcase suite: render a real website entirely on the device.

The site lives in ``apps/website/`` (``INDEX.HTML`` + ``PAGE2.HTML``) and is
rendered by the ``browser`` verb from ``sd:/WEB/INDEX.HTML``. A non-http(s)
argument is a local path, so this needs no AP, cloud or httpd - the deterministic
path is the showcase. Network URLs still work and are covered by s17/s18.

This suite is also the screenshot source for the public showcase
(``docs/assets/browser-website.png``): it captures while the page is held.
"""

import os
import time

from p4test import Checklist

NAME = "website"
TAGS = ["browser", "ui", "apps"]

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
APPS = os.path.join(ROOT, "apps")
OUT_DIR = os.path.join("screenshots", "regression")


def _push(dev, subdir, name, remote):
    path = os.path.join(APPS, subdir, name) if subdir else os.path.join(APPS, name)
    with open(path, "rb") as f:
        dev.push_file(remote, f.read())


def run(dev, ctx):
    c = Checklist(NAME)

    dev.run("md WEB", timeout=20)
    _push(dev, "website", "INDEX.HTML", "WEB/INDEX.HTML")
    _push(dev, "website", "PAGE2.HTML", "WEB/PAGE2.HTML")
    _push(dev, "website", "LOGO.BMP", "WEB/LOGO.BMP")
    _push(dev, "browser", "BROWSER.BAT", "BROWSER.BAT")
    _push(dev, "", "APPLIB.BAT", "APPLIB.BAT")

    out = dev.run("dir WEB/INDEX.HTML", timeout=20)
    c.expect("website fixture deployed", "INDEX.HTML", out)

    # BROWSER is the one web front door (it replaces the retired WEB.BAT shim):
    # it opens the default /WEB/INDEX.HTML page in the browser modal app.
    dev.session.reset_input()
    dev.session.write_line("launch BROWSER")
    head = dev.session.read_until(b"[M-BROWSER]", 60)
    c.expect("BROWSER start marker", "[M-BROWSER]",
             head.decode("utf-8", "replace"))
    tail = dev.session.read_until(b"[M-BROWSER-OPEN]", 60)
    c.expect("BROWSER opened the page", "[M-BROWSER-OPEN]",
             tail.decode("utf-8", "replace"))

    # [M-BROWSER-OPEN] is echoed just before `browser app` blocks, so the modal
    # is still rendering when it arrives. Wait for the page-open verdict and
    # let the final TUI flush land; capturing immediately photographed the
    # blank pre-render surface (2026-12-15 v1.7.3 gallery refresh).
    verdict = dev.session.read_until(b"browser.open.verdict=", 30)
    c.check("BROWSER page-open verdict reported",
            b"browser.open.verdict=" in verdict,
            verdict[-200:].decode("utf-8", "replace"))
    time.sleep(1.5)
    dev.session.read_for(0.5)

    # Capture while the browser modal holds the page (the app-written
    # WEB/SHOT.BMP path belonged to the retired WEB.BAT shim).
    try:
        bmp = dev.screenshot(out_dir=OUT_DIR, name="browser-website")
        c.check("showcase screenshot captured",
                bmp is not None and bmp.width > 0 and bmp.height > 0,
                "no decoded frame")
    except Exception as exc:  # noqa: BLE001
        c.check("showcase screenshot captured", False, str(exc))

    # The browser modal's close is a TWO-step confirm by design:
    # `browser_app_request_close` arms "Close browser? (y/n)" on the first
    # close key. Over SERIAL the armed confirm is answered by a second `q`
    # (browser_app_serial routes it to request_close; y/n/Esc is the USB-key
    # contract). The confirm text arriving is itself evidence of the
    # contract, so it is checked.
    dev.session.write_line("q")
    confirm = dev.session.read_until(b"Close browser?", 15.0)
    c.check("browser close confirm armed", b"Close browser?" in confirm,
            confirm[-200:].decode("utf-8", "replace"))
    dev.session.write_line("q")
    rest = dev.session.read_until(b"[M-BROWSER-DONE]", 90)
    rest_text = rest.decode("utf-8", "replace")
    c.expect("BROWSER finished", "[M-BROWSER-DONE]", rest_text)
    c.check("page render did not fail", "[M-BROWSER-FAIL]" not in rest_text,
            rest_text[-300:])

    # Link interaction: the page registers tappable regions ("browser <href>"
    # commands); `browser links` lists them and `browser link <n>` runs one,
    # which is exactly what a touch tap does through the TUI overlay.
    dev.run("browser sd:/WEB/INDEX.HTML", timeout=90)
    links = dev.run("browser links", timeout=30)
    c.expect("page registered its links", "browser sd:/WEB/PAGE2.HTML", links)
    dev.run("browser link 0", timeout=60)
    dump = dev.run("tui dump 1 16", timeout=30)
    c.expect("following a link navigates", "DOCUMENTATION", dump)
    dev.run("browser back", timeout=60)
    dump = dev.run("tui dump 1 16", timeout=30)
    c.expect("browser back returns to the previous page", "DEVICE DASHBOARD", dump)

    # `html` is the blocking modal form of the same engine (Esc/q closes).
    # While it is up the shell is inside the modal, so the only probe is that a
    # following command runs once `q` is sent.
    dev.session.write_line("html sd:/WEB/INDEX.HTML")
    time.sleep(4)
    dev.session.write_line("q")
    try:
        out = dev.run("echo html-modal-closed", timeout=20)
        c.expect("blocking html modal closes on q", "html-modal-closed", out)
        c.check("blocking html did not print an error",
                "Unknown command" not in out and "usage:" not in out.lower(),
                out[-300:])
    except Exception as exc:  # noqa: BLE001 - a stuck modal is a failure
        c.check("blocking html modal closes on q", False, str(exc))

    return c
