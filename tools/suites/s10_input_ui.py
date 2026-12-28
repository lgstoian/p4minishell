# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Input/UI suite: on-screen keyboard, synthetic touch, and UI inspection.

Covers the ``keyboard`` page registry and visibility, the ``ui`` verbs
(``state``/``targets``/``hit``/``tap``/``key``/``target``), the modal
activation path, and text selection. Semantic ``ui target <id>`` is used for
modal panels (a coordinate tap into the auto-scrolling transcript is racy),
while ``ui tap`` is exercised against a stable header target. Screenshots
bracket the keyboard show/hide transition.

Text selection is driven through the shared core (components/selection) on the
two surfaces that added it: the ``view`` pager (character range) and the
transcript scrollback (row range). Both checks long-press, drag, release, then
read the one shell clipboard with ``clip``; the pager also uses the
``ui selection copy`` claimed verb and a tap inside the selection.
"""
import os
import re
import time

from p4test import screenshot as shot
from p4test.asserts import Checklist
from p4test.session import PanicError

NAME = "input-ui"
# harness.md §4: UI/heap state from preceding suites contaminates this area; start from a fresh boot.
NEEDS_CLEAN_BOOT = True
TAGS = ["ui", "slow"]
OUT_DIR = os.path.join("screenshots", "regression")

TARGET_RE = re.compile(r"^\s*(\d+)\s+(-?\d+)\s+(-?\d+)\s+(\d+)\s+(\d+)\s+(.*\S)\s*$")

# The inline ghost is hidden when the typed text already fills (and therefore
# scrolls) the input line - shell_input_line_ghost_refresh() compares the
# rendered text width with the textarea's content box. "PS /sdcard> co" is
# 224 px and the content box is the textarea width minus 24 px padding, so a
# textarea narrower than 248 px suppresses the hint by design. The portrait
# JC1060P470C layout is 172 px; the Tab5 landscape layout is 292 px.
GHOST_TEXTAREA_MIN_PX = 248

PAGES = {
    "text_lower": "text_lower",
    "text_upper": "text_upper",
    "number": "number",
    "symbols": "symbols",
    "nav": "nav",
    "nav2": "nav2",
}
ALIASES = {
    "letters": "text_lower",
    "caps": "text_upper",
    "num": "number",
    "special": "symbols",
    "edit": "nav2",
}


def parse_targets(text):
    out = []
    for ln in text.splitlines():
        m = TARGET_RE.match(ln)
        if m:
            name = m.group(6) or ""
            if name.endswith("[C]"):   # firmware clip marker (ui targets)
                name = name[:-3].rstrip()
            out.append({"id": int(m.group(1)), "x": int(m.group(2)),
                        "y": int(m.group(3)), "w": int(m.group(4)),
                        "h": int(m.group(5)), "name": name})
    return out


def _field(text, key):
    m = re.search(r"\b%s=(\S*)" % re.escape(key), text)
    return m.group(1) if m else None


def _between(text, key, nextkey):
    m = re.search(r"\b%s=(.*?)\s+%s=" % (re.escape(key), re.escape(nextkey)), text)
    return m.group(1) if m else None


def _console(dev, line, settle=1.0):
    """Send a console-reader line and return only its own reply.

    Reads until the reply is complete (``ui.state:``/``ui.target`` seen and
    traffic has gone quiet) rather than a fixed settle: Wi-Fi chatter can
    delay the reply past a short window, which made the input/ghost assertion
    flake. Falls back to the full deadline so a genuinely missing reply still
    fails the assertion with a useful tail.
    """
    dev.session.reset_input()
    dev.session.write_line(line)
    buf = bytearray()
    end = time.time() + max(settle, 3.0)
    quiet_since = None
    while time.time() < end:
        chunk = dev.session._read_serial(8192, 0.2)
        if chunk:
            buf += chunk
            quiet_since = None
        else:
            text = buf.decode("utf-8", "replace")
            has_reply = ("ui.state:" in text) or ("ui.target" in text) or \
                        ("ui.hit:" in text) or ("ui.selection:" in text)
            if has_reply and quiet_since is None:
                quiet_since = time.time()
            elif quiet_since is not None and time.time() - quiet_since > 0.25:
                break
    return bytes(buf).decode("utf-8", "replace")


def _ui_state(dev, settle=1.0):
    return _console(dev, "ui state", settle)


def _wait_modal(dev, want, timeout=8.0):
    end = time.time() + timeout
    st = None
    while time.time() < end:
        st = _field(_ui_state(dev), "modal")
        if st == want:
            return st
        time.sleep(0.25)
    return st


def _fill_transcript(dev, rows):
    """Fill the transcript with numbered rows.

    Selection checks must not depend on which echo happens to be on screen:
    the panel height differs per board and every copy/clip adds rows. Known
    content makes the drag deterministic (the clipboard must contain one of
    these markers).
    """
    body = "".join("P4SELF-%02d\n" % i for i in range(1, rows + 1))
    dev.push_file("SELFILL.TXT", body.encode())
    dev.run("cls", timeout=20)
    dev.run("type SELFILL.TXT", timeout=30)


def run(dev, ctx):
    c = Checklist(NAME)
    disp_w, disp_h = dev.display_size()

    def grab(name):
        try:
            return dev.screenshot(out_dir=OUT_DIR, name=name)
        except PanicError:
            raise
        except Exception as exc:  # noqa: BLE001
            c.note("screenshot %s failed: %s" % (name, exc))
            return None

    try:
        # =================================================================
        # 1. keyboard verb / page registry
        # =================================================================
        c.note("keyboard verbs")
        st = dev.run("keyboard status")
        c.expect("keyboard status", "keyboard:", st)
        c.expect("keyboard external field", "external=", st)
        c.expect("keyboard default page", "keyboard.page=text_lower",
                 dev.run("keyboard mode"))

        for page in PAGES:
            c.expect("keyboard page %s" % page,
                     "keyboard.page=%s" % PAGES[page],
                     dev.run("keyboard mode %s" % page))
        for alias, page in ALIASES.items():
            c.expect("keyboard alias %s" % alias,
                     "keyboard.page=%s" % page,
                     dev.run("keyboard mode %s" % alias))
        c.expect("keyboard reject unknown", "unknown page",
                 dev.run("keyboard mode s10-bogus"))
        c.expect("keyboard restore letters", "keyboard.page=text_lower",
                 dev.run("keyboard mode text_lower"))

        c.expect("keyboard nav state", "keyboard.nav=", dev.run("keyboard nav"))
        c.expect("keyboard nav on", "keyboard.nav=on", dev.run("keyboard nav on"))
        c.expect("keyboard nav off", "keyboard.nav=off", dev.run("keyboard nav off"))

        c.expect("keyboard show", "keyboard shown", dev.run("keyboard show"))
        c.expect("keyboard hide", "keyboard hidden", dev.run("keyboard hide"))
        dev.run("keyboard show")

        # =================================================================
        # 2. keyboard visibility screenshots
        # =================================================================
        c.note("keyboard visibility screenshots")
        dev.run("keyboard show")
        before = grab("s10_kbd_visible")
        dev.run("keyboard hide")
        after = grab("s10_kbd_hidden")
        if before is not None and after is not None:
            c.equals("keyboard screenshot width", before.width, disp_w)
            c.equals("keyboard screenshot height", before.height, disp_h)
            ratio = shot.diff_ratio(before, after)
            c.check("keyboard hide changes screen", ratio > 0.02, "diff=%.3f" % ratio)
            band_y = disp_h - disp_h // 4
            band_before = sum(before.region_mean(0, band_y, disp_w, disp_h - band_y)) / 3.0
            band_after = sum(after.region_mean(0, band_y, disp_w, disp_h - band_y)) / 3.0
            c.check("keyboard band differs", abs(band_before - band_after) > 1.0,
                    "before=%.1f after=%.1f" % (band_before, band_after))
        else:
            c.check("keyboard screenshots captured", False, "screenshot failed")
        dev.run("keyboard show")

        # =================================================================
        # 3. ui state / targets / hit / tap
        # =================================================================
        c.note("ui state / targets / hit / tap")
        state = dev.run("ui state")
        c.expect("ui state prefix", "ui.state:", state)
        for key in ("modal=", "keyboard=", "mode=", "editor=", "modified=",
                    "row=", "col=", "lines=", "nav=", "path=", "input=",
                    "ghost=", "search="):
            c.expect("ui state field %s" % key, key, state)
        c.expect("ui state shell modal", "modal=none", state)
        c.expect("ui state editor closed", "editor=closed", state)

        bare = dev.run("ui state /b")
        c.check("ui state bare has no prefix", "ui.state:" not in bare and "modal=" in bare,
                bare[-200:])

        dev.run("ui state /v:S10S")
        # Inspect the stored variable with `set` rather than `echo %S10S%`: the
        # state text contains `input=PS /sdcard>` and re-expanding it is parsed
        # as output redirection (DOS semantics), so echo would print nothing.
        c.expect("ui state result var", "modal=", dev.run("set S10S"))

        targets = parse_targets(dev.run("ui targets", timeout=20))
        c.check("ui targets listed", len(targets) > 0, "%d targets" % len(targets))
        kbd = [t for t in targets if t["name"].startswith("kbd:")]
        c.check("ui targets include keyboard keys", len(kbd) > 0,
                "%d kbd targets" % len(kbd))

        if targets:
            t0 = targets[0]
            hit = dev.run("ui hit %d %d" % (t0["x"] + t0["w"] // 2,
                                             t0["y"] + t0["h"] // 2))
            c.expect("ui hit reports target", "ui.hit:", hit)

        header = [t for t in targets if t["y"] < 42 and t["w"] > 0]
        if header:
            t = header[0]
            out = dev.run("ui tap %d %d 80" % (t["x"] + t["w"] // 2,
                                                t["y"] + t["h"] // 2), timeout=15)
            c.check("ui tap header no panic", "Backtrace" not in out and "Guru" not in out)
            # A header tap can open an overlay/animation that delays the state
            # reply past a single read window, so poll: the device is alive as
            # long as any reading returns the well-formed `modal=` field.
            alive = False
            deadline = time.time() + 8.0
            while time.time() < deadline:
                if _field(_ui_state(dev), "modal") is not None:
                    alive = True
                    break
            c.check("ui state alive after tap", alive)
        else:
            c.check("header target present", False, "no header target")

        # =================================================================
        # 4. ui key -> input text + ghost completion
        # =================================================================
        c.note("ui key / ghost completion")
        dev.run("keyboard show")
        dev.run("keyboard mode text_lower")
        # Start from an empty input line so a stray character left by an earlier
        # check cannot make the "co" prefix assertion flake (H6). The on-screen
        # line is only cleared by submitting it (OSK enter key \uf8a2); a serial
        # empty line does not touch OSK-typed text, so it accumulated across
        # runs. Submit, then WAIT until the line is back to the bare prompt
        # before typing, otherwise the first key races the submit.
        dev.run("ui key \uf8a2", timeout=15)
        deadline = time.time() + 8.0
        while time.time() < deadline:
            st = _ui_state(dev)
            cur = _between(st, "input", "ghost") or ""
            if cur.rstrip() in ("", "PS /sdcard>", "PS /sdcard> "):
                break
            time.sleep(0.3)
        prompt = cur.rstrip()
        dev.session.reset_input()
        time.sleep(0.3)
        # Type "co" one key at a time, confirming each key actually landed
        # before sending the next. The OSK event path can drop a key while the
        # UI is busy after a heavy preceding suite; retry each character until
        # the input line reflects it (bounded).
        def typed_line():
            st = _ui_state(dev)
            return (_between(st, "input", "ghost") or "").rstrip(), st

        def type_prefix(prefix):
            """Type `prefix` one verified character at a time."""
            for idx in range(len(prefix)):
                want = prefix[:idx + 1]
                deadline = time.time() + 10.0
                while time.time() < deadline:
                    before, _ = typed_line()
                    dev.run("ui key %s" % want[-1], timeout=15)
                    # Confirm the line actually GREW before sending anything else.
                    # The old endswith() test also accepted a duplicated character
                    # ("cc" ends with "c"), and a repaint-lagged read could break the
                    # loop after the first of two identical keys - the second then
                    # landed afterwards and corrupted the prefix to "coo", which has no
                    # ghost completion.
                    grew = False
                    until = time.time() + 2.0
                    while time.time() < until:
                        time.sleep(0.2)
                        cur, _ = typed_line()
                        if len(cur) > len(before):
                            grew = True
                            break
                    if grew:
                        break

        def clear_and_retype():
            """Submit the OSK line to clear it, then type `prefix` again.

            The OSK line is only cleared by submitting it (the enter key); Ctrl+C
            clears the shell line, not OSK-typed text, so it must not be used here.
            """
            dev.run("ui key \uf8a2", timeout=15)
            deadline = time.time() + 8.0
            while time.time() < deadline:
                cur, _ = typed_line()
                if cur in ("", "PS /sdcard>", "PS /sdcard> "):
                    break
                time.sleep(0.3)
            type_prefix("co")

        type_prefix("co")
        typed_input, typed = typed_line()
        if typed_input != prompt + "co":
            # A key event delivered late made the resend duplicate a character
            # ("coo") or dropped one. Retype once from a clean line; the ghost hint
            # must still appear for an exact "co".
            clear_and_retype()
            typed_input, typed = typed_line()
        c.expect("ui key typed prefix", "co", typed_input)
        # The ghost hint is computed asynchronously after the input line
        # repaints; poll briefly instead of sampling the same instant.
        def ghost_now():
            st = _ui_state(dev)
            return (_between(st, "ghost", "search") or ""), st

        # Measure the input line first: on a narrow layout the firmware hides
        # the ghost by design, so the check must assert that suppression
        # instead of the wide-board completion.
        textarea_w = 0
        for target in parse_targets(dev.run("ui targets", timeout=20)):
            if target["name"] == "textarea":
                textarea_w = target["w"]
                break

        if textarea_w and textarea_w < GHOST_TEXTAREA_MIN_PX:
            c.note("ghost suppressed: textarea %dpx < %dpx (by design)"
                   % (textarea_w, GHOST_TEXTAREA_MIN_PX))
            ghost, typed = ghost_now()
            c.check("ghost hidden when the input line is full", ghost == "",
                    "ghost=%r state=%s" % (ghost, typed[-200:]))
        else:
            ghost, typed = ghost_now()
            deadline = time.time() + 3.0
            while not ghost and time.time() < deadline:
                time.sleep(0.3)
                ghost, typed = ghost_now()
            if not ghost:
                # The completion cache can be cold after the editor suite. Clear
                # the line and retype once (still a real assertion: the hint must
                # appear). Uses the OSK enter key, not Ctrl+C - Ctrl+C clears the
                # shell line, not OSK-typed text, which is how the prefix used to
                # get corrupted.
                clear_and_retype()
                ghost, typed = ghost_now()
                deadline = time.time() + 3.0
                while not ghost and time.time() < deadline:
                    time.sleep(0.3)
                    ghost, typed = ghost_now()
            if not ghost:
                # Still cold: warm the completion cache from the console, then
                # type the prefix once more (the hint itself remains the check).
                dev.run("help", timeout=20)
                clear_and_retype()
                deadline = time.time() + 5.0
                while not ghost and time.time() < deadline:
                    time.sleep(0.3)
                    ghost, typed = ghost_now()
            c.check("ghost completion shown", len(ghost) > 0,
                    "ghost=%r state=%s" % (ghost, typed[-200:]))
        # Submit the pending input line (OSK enter) so the shell starts clean.
        dev.run("ui key \uf8a2", timeout=15)
        # Poll the published input line back to the bare prompt instead of a
        # blind 0.8 s; the same 8 s cap as the clearing loops above.
        deadline = time.time() + 8.0
        while time.time() < deadline:
            st = _ui_state(dev)
            cur = (_between(st, "input", "ghost") or "").rstrip()
            if cur in ("", "PS /sdcard>", "PS /sdcard> "):
                break
            time.sleep(0.25)
        dev.read_for(0.5)

        # =================================================================
        # 5. Modal semantic activation (ui target)
        # =================================================================
        c.note("modal semantic activation")
        modal_before = grab("s10_modal_before")
        # /t:30 is a safety net: if semantic activation fails the dialog still
        # clears itself rather than blocking the following suites.
        dev.session.write_line('dialog /t:30 "S10" "hello" "OK" "Cancel"')
        st = _wait_modal(dev, "dialog", timeout=8)
        c.check("dialog opened", st == "dialog", "modal=%r" % st)
        modal_after = grab("s10_modal_open")
        if modal_before is not None and modal_after is not None:
            ratio = shot.diff_ratio(modal_before, modal_after)
            c.check("dialog changes screen", ratio > 0.01, "diff=%.3f" % ratio)

        if st == "dialog":
            dt = parse_targets(_console(dev, "ui targets", 3.0))
            btn = None
            for want in ("OK", "kbd:OK", "button"):
                for t in dt:
                    if t["name"] == want:
                        btn = t
                        break
                if btn is not None:
                    break
            if btn is not None:
                dev.send("ui target %d" % btn["id"], 1.5)
                c.check("dialog dismissed by target",
                        _wait_modal(dev, "none", timeout=6) == "none",
                        "modal=%r" % _ui_state(dev)[-160:])
            else:
                c.check("dialog action target found", False,
                        "targets=%r" % [t["name"] for t in dt][:20])
        else:
            c.check("dialog dismissed by target", False, "dialog did not open")

        # =================================================================
        # 6. HID mouse cursor/click (shared display pointer, default off)
        # =================================================================
        c.note("mouse cursor/click toggles")
        c.expect("mouse cursor enables", "mouse cursor on",
                 dev.run("usb mouse cursor on", timeout=20))
        c.expect("mouse click enables", "mouse click on",
                 dev.run("usb mouse click on", timeout=20))
        ptr = dev.run("usb status", timeout=20)
        c.expect("status reports cursor", "cursor=on", ptr)
        c.expect("status reports click", "click=on", ptr)
        c.expect("status reports position", "usb.hid.mouse.ptr", ptr)
        c.expect("mouse cursor disables", "mouse cursor off",
                 dev.run("usb mouse cursor off", timeout=20))
        c.expect("mouse click disables", "mouse click off",
                 dev.run("usb mouse click off", timeout=20))
        ptr = dev.run("usb status", timeout=20)
        c.expect("status reports cursor off", "cursor=off", ptr)
        c.expect("status reports click off", "click=off", ptr)
        # Toggle storm: the pointer lifecycle must survive rapid cycling
        # with the board alive afterwards (no watchdog).
        for _ in range(3):
            dev.run("usb mouse cursor on", timeout=20)
            dev.run("usb mouse click on", timeout=20)
            dev.run("usb mouse cursor off", timeout=20)
            dev.run("usb mouse click off", timeout=20)
        c.expect("board alive after toggle storm", "P10ALIVE",
                 dev.run("echo P10ALIVE", timeout=20))
        c.expect("bluetooth mouse cursor toggles", "mouse cursor on",
                 dev.run("bluetooth mouse cursor on", timeout=20))
        c.expect("bluetooth mouse click toggles", "mouse click on",
                 dev.run("bluetooth mouse click on", timeout=20))
        dev.run("bluetooth mouse cursor off", timeout=20)
        dev.run("bluetooth mouse click off", timeout=20)

        # =================================================================
        # 7. Hyperlinks: SH_LINK style, tap-confirm, cursor simulation
        # =================================================================
        c.note("hyperlinks + cursor simulation")
        # Drop click/link regions left by earlier suites. `cls` normally does
        # this, but a pending on-screen input line can prevent the command
        # from running, so clear explicitly as well.
        dev.run("ui links /clear", timeout=20)
        dev.run("cls", timeout=20)
        out = dev.run("link P10LINK echo P10LINK-OK", timeout=20)
        c.expect("link emits label", "P10LINK", out)
        c.check("link leaks no escapes", "\x1b" not in out,
                "tail=%r" % out[-160:])
        links = dev.run("ui links", timeout=20)
        c.expect("ui links lists the link", "P10LINK", links)
        # First activation previews (no execution), second runs.
        prev = dev.run("ui link 0", timeout=20)
        c.expect("first activation previews", "ui.link: preview", prev)
        # The preview message quotes the target command ("... -> echo
        # P10LINK-OK (tap again to run)"), so a substring test is wrong; the
        # actual execution prints P10LINK-OK on its own line.
        preview_executed = any(line.strip() == "P10LINK-OK"
                               for line in prev.splitlines())
        c.check("no execution on preview", not preview_executed,
                "tail=%r" % prev[-160:])
        ran = dev.run("ui link 0", timeout=20)
        c.expect("second activation runs", "P10LINK-OK", ran)
        st = _ui_state(dev)
        c.expect("ui state reports cursor", "cursor=", st)
        c.expect("ui state reports link", "link=", st)
        # Serial cursor simulation over the shared pointer indev. `usb mouse
        # move` takes NATIVE panel pixels (like the HID parsers); the suite
        # reads them from sysinfo, never from the logical display size.
        m = re.search(r"native\s+(\d+)\s*x\s*(\d+)", dev.sysinfo())
        nw, nh = (int(m.group(1)), int(m.group(2))) if m else dev.display_size()
        dev.run("usb mouse cursor on", timeout=20)
        dev.run("usb mouse click on", timeout=20)
        c.expect("cursor move reports", "usb: mouse move",
                 dev.cursor_move(nw // 2, nh // 2))
        ptr = dev.run("usb status", timeout=20)
        c.expect("status reports moved cursor",
                 "x=%d y=%d" % (nw // 2, nh // 2), ptr)
        c.expect("cursor click pulses", "usb: mouse click",
                 dev.cursor_click())
        c.expect("board alive after click", "P10ALIVE2",
                 dev.run("echo P10ALIVE2", timeout=20))
        c.check("no modal after click", _field(_ui_state(dev), "modal") in
                ("none", None), "state=%r" % _ui_state(dev)[-160:])
        dev.run("usb mouse cursor off", timeout=20)
        dev.run("usb mouse click off", timeout=20)
        c.expect("cursor move refuses while off", "refused",
                 dev.cursor_move(10, 10))

        # =================================================================
        # 8. Text selection: modal pager (`view`) and the transcript
        # =================================================================
        # The same shared core (components/selection) serves both surfaces, so
        # both checks drive the real gesture (long press, drag, release) and
        # then read the ONE shell clipboard with `clip`.
        c.note("text selection: view pager")
        sel_file = "s10_sel.txt"
        dev.run("echo P4SELM-HEAD > %s" % sel_file, timeout=20)
        dev.run("echo P4SELM-ALPHA >> %s" % sel_file, timeout=20)
        dev.run("echo P4SELM-BETA >> %s" % sel_file, timeout=20)

        def drag(x0, y0, x1, y1):
            """Long-press at (x0,y0), drag to (x1,y1), release.

            Sent without a marker sync on purpose: the `ui` verbs are claimed
            by the console reader while a blocking modal owns the worker, so a
            `dev.run` echo would never be executed and every call would time
            out. The press must outlast LVGL's long-press time (400 ms) with no
            movement, otherwise the drag pages/scans instead of selecting.
            """
            dev.session.write_line("ui press %d %d" % (x0, y0))
            time.sleep(1.0)
            dev.session.write_line("ui move %d %d" % (x1, y1))
            time.sleep(0.25)
            dev.session.write_line("ui move %d %d" % (x1, y1 + 6))
            time.sleep(0.25)
            dev.session.write_line("ui release")
            time.sleep(0.5)

        def textarea_target():
            # The full target dump is ~58 lines with the keyboard open.
            targets = parse_targets(_console(dev, "ui targets", 3.0))
            for t in targets:
                if t["name"] == "textarea":
                    return t
            return None

        dev.session.write_line("view %s" % sel_file)
        st = _wait_modal(dev, "viewer", timeout=10)
        c.check("viewer opened for selection", st == "viewer", "modal=%r" % st)
        # Let the panel finish its open transition: poll its published target
        # list instead of a blind 1 s. The assertion below is unchanged.
        ta = None
        if st == "viewer":
            deadline = time.time() + 1.0
            while time.time() < deadline:
                ta = textarea_target()
                if ta is not None:
                    break
                time.sleep(0.25)
        c.check("viewer textarea target found", ta is not None)
        if ta is not None:
            x_left = ta["x"] + 6
            y_top = ta["y"] + 6
            y_past = ta["y"] + ta["h"] // 2   # below the last of three lines
            # Character-accurate, not row-based: start the drag a few glyphs
            # into line 1, so the copied range must begin with a suffix of that
            # line (a row copy would start at the line's first glyph).
            x_in = ta["x"] + 32
            drag(x_in, y_top, x_left, y_past)
            out = _console(dev, "ui selection copy", 1.0)
            c.expect("view selection copied", "ui.selection: copied", out)
            dev.send("q", 1.0)
            c.check("viewer closed after selection",
                    _wait_modal(dev, "none", timeout=8) == "none")
            clip_txt = dev.run("clip", timeout=20)
            c.expect("view selection starts mid-line", "SELM-HEAD", clip_txt)
            c.check("view selection excludes the skipped glyphs",
                    "P4SELM-HEAD" not in clip_txt, clip_txt[-160:])
            c.expect("view selection keeps line 2", "P4SELM-ALPHA", clip_txt)
            c.expect("view selection keeps line 3", "P4SELM-BETA", clip_txt)

            # A tap INSIDE the persisted selection copies it (the pointer path,
            # not the serial verb). The selection covers from the document start
            # to past line 2, so a point near the top-left is inside it.
            dev.session.write_line("view %s" % sel_file)
            st = _wait_modal(dev, "viewer", timeout=10)
            ta = None
            if st == "viewer":
                deadline = time.time() + 1.0
                while time.time() < deadline:
                    ta = textarea_target()
                    if ta is not None:
                        break
                    time.sleep(0.25)
            if ta is not None:
                drag(ta["x"] + 6, ta["y"] + 6,
                     ta["x"] + 6, ta["y"] + ta["h"] // 2)
                dev.session.write_line("ui tap %d %d 90"
                                       % (ta["x"] + 20, ta["y"] + 12))
                time.sleep(1.2)
                dev.send("q", 1.0)
                _wait_modal(dev, "none", timeout=8)
                clip_txt = dev.run("clip", timeout=20)
                c.expect("tap inside the selection copies it", "P4SELM-BETA",
                         clip_txt)
                c.expect("tap copy keeps line 2", "P4SELM-ALPHA", clip_txt)
            else:
                c.check("viewer reopened for the tap copy", False)

        c.note("text selection: transcript scrollback")
        dev.run("ui selection clear", timeout=20)
        dev.run("cls", timeout=20)
        dev.run("echo P4SELT-ALPHA", timeout=20)
        dev.run("echo P4SELT-BETA", timeout=20)
        tt = None
        for t in parse_targets(dev.run("ui targets", timeout=20)):
            if t["name"] == "transcript":
                tt = t
                break
        c.check("transcript target found", tt is not None)
        if tt is not None:
            x = tt["x"] + 24
            y_bottom = tt["y"] + tt["h"] - 6
            # Every `ui` line is echoed into the transcript before it runs, so
            # the anchor row of this drag is the `ui press` echo itself (the
            # echoes are the newest rows). A drag that stays inside that row
            # copies it and nothing older; a drag to the top of the viewport
            # adds the rows above it. Both are asserted from the clipboard
            # contents, not from text that the dump may have scrolled away.
            drag(x, y_bottom, x, y_bottom - 2)
            out = dev.run("ui selection copy", timeout=20)
            c.expect("transcript selection copied", "ui.selection: copied", out)
            clip_txt = dev.run("clip", timeout=20)
            # The anchor row is whichever `ui` echo was newest when the
            # long-press fired (the echo of the press or of the first move);
            # either way the drag's own rows are what got selected.
            c.check("transcript selection holds a drag row",
                    any(tok in clip_txt for tok in
                        ("ui press", "ui move", "ui release")), clip_txt[-160:])
            c.check("transcript selection is row-scoped",
                    "P4SELT-ALPHA" not in clip_txt, clip_txt[-160:])
            single_lines = [ln for ln in clip_txt.splitlines()
                            if ln.strip() and "clipboard:" not in ln]

            # A drag across the visible area adds the rows above the anchor.
            # The transcript scrolled while the first selection was copied and
            # read back, so a token that was on screen then may be gone now;
            # fill it with numbered rows and require one of those instead of a
            # particular echo (COM6's taller panel kept the echo off screen).
            _fill_transcript(dev, 40)
            drag(x, y_bottom, x, tt["y"] + 4)
            dev.run("ui selection copy", timeout=20)
            clip_txt = dev.run("clip", timeout=20)
            multi_lines = [ln for ln in clip_txt.splitlines()
                           if ln.strip() and "clipboard:" not in ln]
            c.check("multi-row selection spans rows",
                    len(multi_lines) >= 3,
                    "single=%d multi=%d" % (len(single_lines),
                                            len(multi_lines)))
            c.check("multi-row selection includes transcript rows",
                    re.search(r"P4SELF-\d\d", clip_txt) is not None,
                    clip_txt[-160:])
            dev.run("ui selection clear", timeout=20)

    finally:
        # Make sure no modal is left owning the screen, then restore the
        # baseline keyboard page/visibility.
        try:
            for _ in range(4):
                modal = _field(_ui_state(dev), "modal")
                if modal in (None, "none"):
                    break
                if modal == "edit":
                    dev.send("\\q", 0.9)
                    dev.send("y", 0.7)
                else:
                    dev.send("q", 0.7)
                    dev.session.write_line("")
                    time.sleep(0.3)
        except PanicError:
            raise
        except Exception:  # noqa: BLE001
            pass
        for cmd in ("keyboard show", "keyboard mode text_lower", "keyboard nav off"):
            try:
                dev.run(cmd, timeout=10)
            except PanicError:
                raise
            except Exception:  # noqa: BLE001
                pass

    return c
