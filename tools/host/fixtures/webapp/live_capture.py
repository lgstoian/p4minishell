#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Opt-in LIVE capture helper for the P4_WIFI_LIVE browser path.

This is a developer tool, NOT a committed proof and NOT a CI step. It opens a
board over serial, drives the real `browser live` opt-in with the one HTTP
client, asks the browser for its honest image outcomes and dumps the 80x25
cell grid. Nothing here runs in CI and nothing here is a baseline: a pass is
still only a board capture, governed by harness.md §0/§2.2.

Run only when a board is attached and you have opted in to live Wi-Fi:

    python tools/host/fixtures/webapp/live_capture.py \
        --port COM3 --url https://example.org/page --out /tmp/live.txt \
        --vga on

Refuses to write into the fixture baseline directory or the proof assets so a
live capture can never masquerade as a host baseline or a published proof.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
TOOLS = ROOT / "tools"
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))


def _refuse_proof_path(out: Path) -> None:
    """A live capture is evidence for the operator, never a checked-in proof."""
    resolved = out.resolve()
    forbidden = (
        (TOOLS / "host" / "fixtures" / "webapp" / "baseline").resolve(),
        (ROOT / "docs" / "assets" / "proof").resolve(),
    )
    for root in forbidden:
        if resolved == root or root in resolved.parents:
            raise SystemExit("refusing to write a live capture into %s" % root)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", required=True, help="board serial port")
    parser.add_argument("--url", required=True, help="http(s) URL to fetch live")
    parser.add_argument("--out", required=True, type=Path,
                        help="operator-owned capture path (not a proof dir)")
    parser.add_argument("--vga", choices=("on", "off"), default="off",
                        help="opt into the 320x200 / 256-colour image canvas")
    parser.add_argument("--timeout", type=int, default=45,
                        help="seconds to wait for the live fetch")
    args = parser.parse_args(argv)

    _refuse_proof_path(args.out)
    if not args.url.startswith(("http://", "https://")):
        raise SystemExit("--url must be an absolute http(s) URL")

    from shell_session import Shell, open_port  # noqa: E402  (local host tool)

    port = open_port(args.port)
    shell = Shell(port)
    lines = ["# LIVE CAPTURE - NOT A HOST BASELINE AND NOT HARDWARE SIGN-OFF",
             "# port=%s url=%s vga=%s" % (args.port, args.url, args.vga)]
    try:
        for command in (
            "browser cache clear",
            "browser vga %s" % args.vga,
            "browser live \"%s\"" % args.url,
            "webapp images",
            "tui dump 1 25 /a",
            "browser cache",
        ):
            output = shell.run(command, timeout=args.timeout)
            lines.append("$ %s" % command)
            lines.append(output or "<no output>")
    finally:
        try:
            port.close()
        except Exception:
            pass
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("live capture written to %s (operator evidence only)" % args.out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
