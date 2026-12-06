#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""app_manifest.py - single source of truth for the reference-app payloads.

The batch apps used to be listed separately in ``apps/push_apps.py``,
``apps/companion/push_sd.py`` and ``tools/suites/s14_apps.py``. Keeping three
copies in sync was a recurring source of "the app is there but the test never
deployed the new file" failures. This module is the one list; the tools import
it (``sys.path`` already includes ``apps/`` for the push scripts, and the suite
adds it explicitly).

A payload is ``(subdir, filename, target)``:

* ``subdir`` is relative to ``apps/`` (``""`` for the shared root payloads).
* ``target`` is ``"root"`` (the drive root, on PATH so ``launch``/``gosub``
  find it on SD), ``"apps"`` (``<drive>/APPS``, the ``launch`` metadata
  directory and the USB install directory), ``"web"`` (``<drive>/WEB``),
  ``"emoji"`` (``<drive>/EMOJI``) or ``"docs"`` (``<drive>/DOCS``, the local
  pages an app opens with the ``html`` verb).
"""

import os

APPS_DIR = os.path.dirname(os.path.abspath(__file__))

# (subdir, filename, target) - reference apps + shared payloads.
APP_PAYLOADS = [
    # Shared routine library every entry app gosubs into.
    ("", "APPLIB.BAT", "root"),
    # One shared alias payload (all four app dirs used to carry a byte-identical
    # copy; they all deployed to the same drive-root path, so one source remains).
    ("", "ALIASES.BAT", "root"),

    ("adventure", "ADVENT.BAT", "root"),
    ("adventure", "ADVENT.APPINFO", "apps"),

    ("chat", "CHAT.BAT", "root"),
    ("chat", "CHAT.APPINFO", "apps"),

    # Browser modal app: the ONE web front door (replaces the retired WEB.BAT
    # website shim). The static showcase site under /WEB/ is its default page.
    ("browser", "BROWSER.BAT", "root"),
    ("browser", "BROWSER.APPINFO", "apps"),
    ("website", "INDEX.HTML", "web"),
    ("website", "PAGE2.HTML", "web"),
    ("website", "canvas.html", "web"),
    ("website", "LOGO.BMP", "web"),
    ("website", "PIX.PNG", "web"),
    ("website", "BGIMG.HTML", "web"),

    # The webapp facade demo lives in SHOWCASE's "4 Webapp DOM" panel; the
    # bundled page stays a /WEB payload that SHOWCASE and BROWSER open.
    ("webapp", "RICH.HTML", "web"),

    ("notes", "NOTES.BAT", "root"),
    ("notes", "NOTES.APPINFO", "apps"),

    ("mood", "MOOD.BAT", "root"),
    ("mood", "MOOD.APPINFO", "apps"),
    # MOODSVC is an installed service, not a launch app: it is pushed as a
    # service payload (SERVICE_PAYLOADS below) and its file stays in apps/mood.

    # Gfx toolkit workbench: the ONE gfx engine also carries the former
    # BOUNCE / PLOT / RICH demo legs behind its top menu.
    ("gfxdemo", "GFXTOOL.BAT", "root"),
    ("gfxdemo", "GFXTOOL.APPINFO", "apps"),

    ("spreadsheet", "SHEET.BAT", "root"),
    ("spreadsheet", "SHEET.APPINFO", "apps"),
    ("spreadsheet", "CALC.BAT", "root"),
    ("spreadsheet", "CALC.APPINFO", "apps"),
    ("spreadsheet", "DEMO.CSV", "root"),

    ("snake", "SNAKE.BAT", "root"),
    ("snake", "SNAKE.APPINFO", "apps"),
    # TCMD is not a gated launch app (it is absent from the survivor set), but
    # FILES' "Commander" menu gosubs it, so the file stays deployed as a module.
    ("tcmd", "TCMD.BAT", "root"),
    ("tcmd", "TCMD.APPINFO", "apps"),
    ("elite", "ELITE.BAT", "root"),
    ("elite", "ELITE.APPINFO", "apps"),
    ("pics", "PICS.BAT", "root"),
    ("pics", "PICS.APPINFO", "apps"),
    ("uitest", "UITEST.BAT", "root"),
    ("uitest", "UITEST.APPINFO", "apps"),
    ("diag", "DIAG.BAT", "root"),
    ("diag", "DIAG.APPINFO", "apps"),
    ("writer", "WRITER.BAT", "root"),
    ("writer", "WRITER.APPINFO", "apps"),
    ("taskmgr", "TASKMGR.BAT", "root"),
    ("taskmgr", "TASKMGR.APPINFO", "apps"),

    # PIM hub: frames the four companion PIM modules (CONTACTS/TASKS/TODAY/
    # AGENDA), which stay standalone files deployed by COMPANION_PAYLOADS.
    ("pim", "PIM.BAT", "root"),
    ("pim", "PIM.APPINFO", "apps"),

    # Flagship DOS showcase: one CP437 dashboard for the batch, TUI, modal,
    # webapp, gfx, control-flow, hybrid and palmtop surfaces.
    ("showcase", "SHOWCASE.BAT", "root"),
    ("showcase", "SHOWCASE.APPINFO", "apps"),
    ("pkgtest", "PKGTEST.BAT", "root"),
    ("pkgtest", "PKGTEST.APPINFO", "apps"),

    # Sample emoji pack (project-authored, MIT): <drive>/EMOJI.
    ("emoji", "EMOJI.INI", "emoji"),
    ("emoji", "GRIN.BMP", "emoji"),
    ("emoji", "HEART.BMP", "emoji"),
    ("emoji", "STAR.BMP", "emoji"),
]

# Companion menu + sub-apps; ``push_sd.py`` deploys only this group. The
# sub-apps are existing batch files, reachable with `launch <NAME>`; their
# APPINFO adds the v1.4.3 alpha/scrim opt-in and a launch-list title (it does
# not add a new app). The local HTML page is opened by SYS -> View details.
COMPANION_PAYLOADS = [
    ("companion", name, "apps" if name.endswith(".APPINFO") else "root")
    for name in (
        "LIB.BAT", "COMPANION.BAT", "SYS.BAT", "FILES.BAT", "NET.BAT",
        "FUN.BAT", "SET.BAT", "AGENDA.BAT", "README.TXT", "COMPANION.APPINFO",
        "SYS.APPINFO", "FILES.APPINFO", "NET.APPINFO", "FUN.APPINFO",
        "SET.APPINFO", "AGENDA.APPINFO",
        "CONTACTS.BAT", "TASKS.BAT", "TODAY.BAT",
        "CONTACTS.APPINFO", "TASKS.APPINFO", "TODAY.APPINFO",
    )
] + [
    ("companion", "SYS.HTML", "docs"),
]

# Services are pushed as payloads but are NOT launch apps: they carry no
# APPINFO, so `launch` never lists them, and the user installs them with
# `service install <id> "<name>" /restart` (MOODSVC is the headless mood
# sampler, SVC the companion service demo, MEMLOG the memory logger).
SERVICE_PAYLOADS = [
    ("mood", "MOODSVC.BAT", "root"),
    ("companion", "SVC.BAT", "root"),
    ("companion", "MEMLOG.BAT", "root"),
]


def payload_path(subdir, filename):
    """Absolute local path for one payload."""
    return os.path.join(APPS_DIR, subdir, filename) if subdir else os.path.join(APPS_DIR, filename)


def remote_target(filename, target):
    """SD path for one payload.

    ``apps`` -> ``APPS/<name>`` (launcher metadata), ``web`` -> ``WEB/<name>``
    (the browser showcase site), ``emoji`` -> ``EMOJI/<name>`` (a pack),
    ``docs`` -> ``DOCS/<name>`` (local HTML pages for the `html` verb),
    ``root`` -> the filename at the drive root.
    """
    if target == "apps":
        return "APPS/" + filename
    if target == "web":
        return "WEB/" + filename
    if target == "emoji":
        return "EMOJI/" + filename
    if target == "docs":
        return "DOCS/" + filename
    return filename


def deploy_list(groups=("apps", "companion", "services")):
    """Yield ``(local_path, remote_path)`` for the requested groups."""
    selected = []
    if "apps" in groups:
        selected += APP_PAYLOADS
    if "companion" in groups:
        selected += COMPANION_PAYLOADS
    if "services" in groups:
        selected += SERVICE_PAYLOADS
    for subdir, filename, target in selected:
        yield payload_path(subdir, filename), remote_target(filename, target)
