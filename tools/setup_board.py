#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""setup_board.py - per-board CONFIG.SYS provisioning (byte-exact).

Detects the live board via ``dev.board_id()``, then edits ``sd:/CONFIG.SYS``
with a byte-exact pull-modify-push (no interactive editor). The rewrite
mirrors the firmware's own ``storage_ini_upsert`` semantics: remove matching
``KEY=value`` lines (case-insensitive key, comments and blank lines preserved)
and append ``KEY=value\\n``.

Profiles:
  * jc1060p470c  -> ROTATE=90 (portrait effective UI from 1024x600 native)
  * m5stack_tab5 -> ROTATE=90 (landscape effective UI from 720x1280 native)

Usage:
    python tools/setup_board.py COM3 --show
    python tools/setup_board.py COM3 --apply
    python tools/setup_board.py COM3 --check
    python tools/setup_board.py COM3 --apply --theme amber --brightness 70
    python tools/setup_board.py --self-test
"""
from __future__ import annotations

import argparse
import os
import sys
from typing import Dict, List, Optional, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

CONFIG_REMOTE = "sd:/CONFIG.SYS"

PROFILES: Dict[str, Dict[str, str]] = {
    "jc1060p470c": {"ROTATE": "90"},
    "m5stack_tab5": {"ROTATE": "90"},
}

BOARD_NOTES = {
    "jc1060p470c": "portrait effective 600x1024 (native 1024x600) at ROTATE=90",
    "m5stack_tab5": "landscape effective 1280x720 (native 720x1280) at ROTATE=90",
}

VALID_THEMES = ("default", "amber", "ice", "mono")


# ---------------------------------------------------------------------------
# Pure CONFIG.SYS byte-level INI line editing (mirrors storage_ini.c)
# ---------------------------------------------------------------------------
_WS = b" \t\r\n\v\f"


def _is_space(byte: int) -> bool:
    return byte in _WS


def _strip(line: bytes) -> bytes:
    return line.strip(_WS)


def _skip_line(line: bytes) -> bool:
    q = line.lstrip(_WS)
    if not q:
        return True
    if q[0:1] in (b";", b"#"):
        return True
    if len(q) >= 3 and q[:3].lower() == b"rem" and (
            len(q) == 3 or _is_space(q[3])):
        return True
    return False


def _key_match(line: bytes, key: str) -> bool:
    if _skip_line(line):
        return False
    eq = line.find(b"=")
    if eq < 0:
        return False
    left = line[:eq].strip(_WS)
    try:
        return left.decode("ascii", "replace").lower() == key.lower()
    except Exception:  # noqa: BLE001
        return False


def directive_get(text: bytes, key: str) -> Optional[str]:
    """Read a CONFIG.SYS directive value (trimmed), or None when absent."""
    if text is None:
        return None
    pos = 0
    n = len(text)
    while pos < n:
        nl = text.find(b"\n", pos)
        end = n if nl < 0 else nl
        line = text[pos:end]
        pos = end + 1 if nl >= 0 else end
        if _skip_line(line):
            continue
        eq = line.find(b"=")
        if eq < 0:
            continue
        left = line[:eq].strip(_WS)
        if left.decode("ascii", "replace").lower() != key.lower():
            continue
        value = line[eq + 1:].strip(_WS)
        return value.decode("utf-8", "replace")
    return None


def remove_directive(text: bytes, key: str) -> Tuple[bytes, bool]:
    """Remove every matching ``KEY=value`` line, preserving all other bytes."""
    if text is None:
        return b"", False
    out = bytearray()
    removed = False
    pos = 0
    n = len(text)
    while pos < n:
        nl = text.find(b"\n", pos)
        end = n if nl < 0 else nl
        span_end = nl + 1 if nl >= 0 else end
        line = text[pos:end]
        if _key_match(line, key):
            removed = True
        else:
            out += text[pos:span_end]
        pos = span_end
        if nl < 0:
            break
    return bytes(out), removed


def upsert_directive(text: bytes, key: str, value: str) -> bytes:
    """Remove matching lines then append ``KEY=value\\n`` (firmware semantics)."""
    base = text or b""
    stripped, _ = remove_directive(base, key)
    out = bytearray(stripped)
    if out and not out.endswith(b"\n"):
        out += b"\n"
    out += key.encode("ascii") + b"=" + str(value).encode("utf-8") + b"\n"
    return bytes(out)


def apply_profile(text: bytes, profile: Dict[str, str]) -> bytes:
    out = text or b""
    for key, value in profile.items():
        out = upsert_directive(out, key, value)
    return out


def check_profile(text: bytes, profile: Dict[str, str]) -> List[str]:
    """Return human-readable mismatch rows; [] means the file matches."""
    mismatches = []
    for key, want in profile.items():
        got = directive_get(text or b"", key)
        if got is None:
            mismatches.append("%s missing (want %s=%s)" % (key, key, want))
        elif str(got).strip().lower() != str(want).strip().lower():
            mismatches.append("%s=%s (want %s)" % (key, got, want))
    return mismatches


def build_profile(board: str, theme: Optional[str] = None,
                  brightness: Optional[object] = None) -> Dict[str, str]:
    if board not in PROFILES:
        raise ValueError("unknown board %r (known: %s)" % (
            board, ", ".join(sorted(PROFILES))))
    profile = dict(PROFILES[board])
    if theme is not None:
        name = str(theme).strip().lower()
        if name not in VALID_THEMES:
            raise ValueError("unknown theme %r (known: %s)" % (
                theme, ", ".join(VALID_THEMES)))
        profile["THEME"] = name
    if brightness is not None:
        try:
            pct = int(str(brightness).strip())
        except ValueError as exc:
            raise ValueError("brightness must be 0..100: %r" % brightness) from exc
        if pct < 0 or pct > 100:
            raise ValueError("brightness must be 0..100: %r" % brightness)
        profile["BRIGHTNESS"] = str(pct)
    return profile


# ---------------------------------------------------------------------------
# Device I/O (sanctioned harness only)
# ---------------------------------------------------------------------------
def _pull_config(device) -> Optional[bytes]:
    try:
        return device.pull_file(CONFIG_REMOTE)
    except Exception:  # noqa: BLE001 - missing file is a normal fresh-board state
        return None


def _push_config(device, data: bytes) -> None:
    device.push_file(CONFIG_REMOTE, data)


def _print_profile(board: str, profile: Dict[str, str]) -> None:
    print("board: %s" % board)
    print("orientation: %s" % BOARD_NOTES.get(board, "unknown board"))
    for key in sorted(profile):
        print("  %s=%s" % (key, profile[key]))
    print("CONFIG.SYS path: %s" % CONFIG_REMOTE)


def _self_test() -> int:
    """Pure red-canary/control checks for the profile and byte rewrite logic."""
    checks: List[Tuple[str, bool, str]] = []

    def add(name: str, ok: bool, detail: str = "") -> None:
        checks.append((name, bool(ok), str(detail)))

    add("profiles set ROTATE=90 for both boards",
        PROFILES.get("jc1060p470c") == {"ROTATE": "90"} and
        PROFILES.get("m5stack_tab5") == {"ROTATE": "90"},
        str(PROFILES))
    add("build_profile copies the base profile without mutating it",
        build_profile("jc1060p470c") == {"ROTATE": "90"} and
        PROFILES["jc1060p470c"] == {"ROTATE": "90"}, "")
    add("build_profile adds theme and brightness",
        build_profile("m5stack_tab5", "amber", "70") ==
        {"ROTATE": "90", "THEME": "amber", "BRIGHTNESS": "70"},
        str(build_profile("m5stack_tab5", "amber", "70")))
    # Check all invalid inputs individually.
    invalid_ok = True
    for thunk in (lambda: build_profile("nope"),
                  lambda: build_profile("jc1060p470c", "neon"),
                  lambda: build_profile("jc1060p470c", None, 101),
                  lambda: build_profile("jc1060p470c", None, -1),
                  lambda: build_profile("jc1060p470c", None, "abc")):
        try:
            thunk()
            invalid_ok = False
        except ValueError:
            pass
    add("all invalid profile inputs raise ValueError", invalid_ok, "")

    add("upsert on empty text appends KEY=value newline",
        upsert_directive(b"", "ROTATE", "90") == b"ROTATE=90\n",
        repr(upsert_directive(b"", "ROTATE", "90")))
    original = b"; comment\nFOO=bar\nROTATE=0\n\n# keep me\n"
    rewritten = upsert_directive(original, "ROTATE", "90")
    add("upsert preserves comments/other keys and replaces key",
        rewritten == b"; comment\nFOO=bar\n\n# keep me\nROTATE=90\n" and
        rewritten.count(b"ROTATE=") == 1,
        repr(rewritten))
    commented = b"; ROTATE=0\nREM ROTATE=0\n  rem rotate=180\nalpha=1\n"
    out = upsert_directive(commented, "ROTATE", "90")
    add("upsert leaves commented REM/;/# lines untouched",
        out == commented + b"ROTATE=90\n", repr(out))
    add("upsert handles a file without a trailing newline byte-exact",
        upsert_directive(b"FOO=bar", "ROTATE", "90") ==
        b"FOO=bar\nROTATE=90\n",
        repr(upsert_directive(b"FOO=bar", "ROTATE", "90")))
    crlf = b"foo=1\r\n rotate = 0 \r\nbar=2\r\n"
    out = upsert_directive(crlf, "ROTATE", "90")
    add("upsert matches case-insensitive keys with whitespace/CRLF",
        out == b"foo=1\r\nbar=2\r\nROTATE=90\n" and
        directive_get(crlf, "ROTATE") == "0" and
        directive_get(crlf, "rotate") == "0",
        repr(out))
    add("directive_get skips comments and reports missing keys",
        directive_get(b"; ROTATE=0\nREM FOO=1\nREAL=2\n", "ROTATE") is None
        and directive_get(b"REAL=2\n", "REAL") == "2"
        and directive_get(b"REAL=2\n", "MISSING") is None,
        "ok")
    add("remove_directive removes every duplicate and reports change",
        remove_directive(b"A=1\nB=2\nA=3\n", "A") == (b"B=2\n", True) and
        remove_directive(b"B=2\n", "A") == (b"B=2\n", False),
        repr(remove_directive(b"A=1\nB=2\nA=3\n", "A")))
    prof = build_profile("jc1060p470c", "amber", 70)
    applied = apply_profile(b"ROTATE=0\nFOO=bar\n", prof)
    add("apply_profile writes every key and preserves unrelated lines",
        applied == b"FOO=bar\nROTATE=90\nTHEME=amber\nBRIGHTNESS=70\n" and
        check_profile(applied, prof) == [],
        repr(applied))
    add("check_profile reports missing and wrong values",
        len(check_profile(b"", prof)) == 3 and
        check_profile(b"ROTATE=0\nTHEME=amber\nBRIGHTNESS=70\n", prof) ==
        ["ROTATE=0 (want 90)"],
        str(check_profile(b"ROTATE=0\nTHEME=amber\nBRIGHTNESS=70\n", prof)))
    add("check_profile compares values case-insensitively",
        check_profile(b"ROTATE=90\nTHEME=AMBER\nBRIGHTNESS=70\n", prof) == [],
        "")

    for name, ok, detail in checks:
        suffix = "" if ok else "  (%s)" % detail
        print("  [%s] %s%s" % ("PASS" if ok else "FAIL", name, suffix))
    bad = sum(1 for _n, ok, _d in checks if not ok)
    print("setup_board self-test: %s (%d canaries)" %
          ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Per-board CONFIG.SYS provisioning")
    parser.add_argument("port", nargs="?", help="serial port (e.g. COM3)")
    parser.add_argument("--port", dest="port_opt", help="serial port alias")
    parser.add_argument("--apply", action="store_true",
                        help="write the board profile into CONFIG.SYS")
    parser.add_argument("--check", action="store_true",
                        help="verify CONFIG.SYS matches the profile")
    parser.add_argument("--show", action="store_true",
                        help="print the detected board profile")
    parser.add_argument("--theme", help="optional THEME=<name> (%s)" %
                        "|".join(VALID_THEMES))
    parser.add_argument("--brightness", help="optional BRIGHTNESS=0..100")
    parser.add_argument("--self-test", action="store_true",
                        help="run pure profile/rewrite canaries and exit")
    args = parser.parse_args(argv)

    if args.self_test:
        return _self_test()

    port = args.port or args.port_opt
    from p4test.device import Device

    device = Device(port, boot=True)
    try:
        board = device.board_id()
        if not board:
            print("setup_board: could not detect board.id from sysinfo")
            return 1
        try:
            profile = build_profile(board, args.theme, args.brightness)
        except ValueError as exc:
            print("setup_board: %s" % exc)
            return 2

        do_show = args.show or not (args.apply or args.check)
        if do_show:
            _print_profile(board, profile)

        if args.apply:
            old = _pull_config(device)
            existed = old is not None
            new = apply_profile(old or b"", profile)
            _push_config(device, new)
            verify = _pull_config(device)
            if verify != new:
                print("setup_board: CONFIG.SYS verification failed after push")
                return 1
            changed = [k for k, v in profile.items()
                       if directive_get(old or b"", k) != v]
            print("setup_board: applied %s to %s (%d -> %d bytes, changed=%r)" % (
                board, CONFIG_REMOTE, len(old or b""), len(new), changed))
            if not existed:
                print("setup_board: created %s" % CONFIG_REMOTE)
            print("setup_board: reboot the board to apply the boot directives")

        if args.check:
            current = _pull_config(device)
            if current is None:
                print("setup_board: %s not present" % CONFIG_REMOTE)
                return 1
            mismatches = check_profile(current, profile)
            if mismatches:
                for item in mismatches:
                    print("setup_board: FAIL %s" % item)
                return 1
            print("setup_board: OK %s matches board %s profile" % (
                CONFIG_REMOTE, board))
    finally:
        device.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
