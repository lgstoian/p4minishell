# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Smoke suite: identity, help, memory, and a screenshot geometry check.

This is the first suite in every run: it proves the session, the marker-sync
runner, and the streaming screenshot path all work before the deeper suites.
"""
import os
import re

from p4test.asserts import Checklist
from p4test.session import PROMPT_ANY

NAME = "smoke"
TAGS = ["core", "fast"]
OUT_DIR = os.path.join("screenshots", "regression")


def run(dev, ctx):
    c = Checklist(NAME)

    # The board line reports the active profile's requested/detected names; match
    # the detected name the firmware itself advertises rather than a fixed
    # reference-board string so the suite runs on the Tab5 too.
    detected = ""
    for line in dev.sysinfo().splitlines():
        if line.strip().startswith("board.detected_name:"):
            detected = line.split(":", 1)[1].strip()
            break

    about_out = dev.run("about")
    c.expect("about banner", "P4MiniShell", about_out)
    # Firmware version floats with releases (1.2.0 -> 1.2.1 ...); match the
    # label the firmware itself prints rather than a hardcoded version.
    c.expect("about version", "about.version:", about_out)
    out = about_out
    if detected:
        c.expect("about board", detected, out)
    else:
        c.expect("about board", "about.board:", out)
    c.expect("about idf", "v5.5.6", out)

    out = dev.run("help")
    c.expect("help lists dir", "dir", out)
    c.expect("help lists config", "config", out)

    out = dev.run("mem")
    c.expect("mem reports heap", "heap", out)

    out = dev.run("help /all")
    c.expect("help /all header", "Command Reference", out)
    # Check each entry through the single-command form: `help /all` is a long
    # burst and the serial mirror can drop lines under backpressure, which
    # made this a false failure. `help <verb>` also covers the hyperlink
    # formatter (it used to fault on every single-entry lookup).
    # A prompt repaint can interleave into the output and merge with the
    # usage line's indent (the 2026-12-12 sweep: "PS /sdcard> P4MiniShell:
    # himem" then " himem [info]"), so strip the ONE shared prompt pattern
    # and require the usage line (the verb as the first token), not a fixed
    # two-space indent.
    for verb in ("himem", "service", "lock", "unlock", "signal", "wait",
                 "menu", "form", "hostname", "uptime", "df"):
        entry = dev.run("help %s" % verb)
        cleaned = PROMPT_ANY.sub("", entry)
        listed = re.search(r"(?m)^\s*%s\s" % re.escape(verb), cleaned) is not None
        c.check("help lists %s" % verb, listed, entry[-200:])

    out = dev.run("uptime")
    c.expect("uptime reports", "uptime", out)

    out = dev.run("hostname")
    c.expect("hostname shows a name", "hostname", out)
    out = dev.run("hostname P4T-HOST")
    c.expect("hostname sets", "P4T-HOST", out)
    out = dev.run("hostname")
    c.expect("hostname persists in env", "P4T-HOST", out)
    out = dev.run("hostname \"bad name\"")
    c.expect("hostname rejects spaces", "Usage", out)
    dev.run("config reset HOSTNAME")
    out = dev.run("hostname")
    c.expect("hostname reset restores default", "P4T-HOST", out, want=False)

    out = dev.run("df")
    c.expect("df lists volumes", "Mounted volumes", out)
    c.expect("df shows the SD card", "sd:", out)

    out = dev.run("env")
    c.expect("env lists PATH", "PATH=", out)
    out = dev.run("printenv")
    c.expect("printenv matches env", "PATH=", out)

    out = dev.run("version")
    # Expect the same version string `about` reported, not a hardcoded value.
    import re as _re
    _m = _re.search(r"about\.version:\s*(\S+)", about_out)
    _want = _m.group(1) if _m else "1."
    c.expect("version banner", _want, out)

    # The on-screen keyboard's visibility is persisted UI state, so pin it
    # visible before sampling; otherwise a prior `keyboard hide` (e.g. the
    # appdiff gate) makes this geometry check fail for unrelated reasons.
    dev.run("keyboard show", timeout=15)
    disp_w, disp_h = dev.display_size()
    try:
        bmp = dev.screenshot(out_dir=OUT_DIR, name="smoke")
    except Exception:  # noqa: BLE001 - PSRAM may be fragmented at boot
        dev.run("screenshot /panel SMOKE.BMP", timeout=90)
        from p4test.screenshot import parse_bmp
        bmp = parse_bmp(dev.pull_file("SMOKE.BMP"))
        dev.run("del /f SMOKE.BMP", timeout=20)
    c.equals("screenshot width", bmp.width, disp_w)
    c.equals("screenshot height", bmp.height, disp_h)
    c.equals("screenshot bpp", bmp.bpp, 24)
    # The shell chrome is dark; the on-screen keyboard is light. Sample the
    # keyboard band (bottom quarter) and require some bright pixels.
    band_y = disp_h - disp_h // 4
    mean = bmp.region_mean(0, band_y, disp_w, disp_h - band_y)
    c.check("keyboard band is visible", sum(mean) > 90,
            "mean=%r" % (mean,))

    return c
