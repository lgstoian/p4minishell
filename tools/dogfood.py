#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""dogfood.py - autonomous remote-over-USB dogfooding of the firmware.

Drives the board the way a curious user would (help, status, files, apps,
modals, TUI and canvas animation), captures screenshots under a configurable
policy, and journals anomalies (panics, timeouts, blue "BSOD" frames, blank
frames, heap decline). Reproducible from --seed.

Usage:
    python tools/dogfood.py COM3 --minutes 15
    python tools/dogfood.py COM3 --minutes 3 --seed 7 --out screenshots/dogfood/run7
    python tools/dogfood.py --boards COM3,COM6 --minutes 5
    python tools/dogfood.py COM3 --snapshot every|5|none
    python tools/dogfood.py COM3 --drain-quiet 0.4 --drain-max 6
    python tools/dogfood.py --self-test
"""
import argparse
import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from p4test.agent import DogfoodAgent, dogfood_self_test  # noqa: E402
from p4test.device import Device  # noqa: E402


def _run_board(token, minutes, seed, out_root, quick, snapshot, drains,
               results, lock):
    """Run one board in its own thread; append (token, Checklist) at the end."""
    out = os.path.join(out_root, token)
    os.makedirs(out, exist_ok=True)
    print("dogfood[%s]: seed=%d minutes=%.1f out=%s"
          % (token, seed, minutes, out))
    dev = Device(token, boot=True)
    try:
        agent = DogfoodAgent(dev, out, seed=seed, quick=quick,
                             snapshot=snapshot, **drains)
        checklist = agent.run(minutes=minutes)
    finally:
        dev.close()
    with lock:
        results.append((token, checklist))


def main() -> int:
    ap = argparse.ArgumentParser(description="P4MiniShell autonomous dogfooding")
    ap.add_argument("port", nargs="?", default=None,
                    help="COMx (argv/P4_PORT/COM11); omit with --boards")
    ap.add_argument("--boards", default=None,
                    help="comma-separated COM ports/slugs to dogfood in parallel")
    ap.add_argument("--minutes", type=float, default=10.0)
    ap.add_argument("--seed", type=int, default=int(time.time()))
    ap.add_argument("--out", default=None)
    ap.add_argument("--quick", action="store_true",
                    help="shorter drains, fewer gfx frames")
    ap.add_argument("--snapshot", default="every",
                    help="every | N (every Nth step) | none (only app/modal/TUI "
                         "surfaces an action explicitly captures)")
    ap.add_argument("--drain-quiet", type=float, default=None,
                    help="seconds of silence that end a capture drain")
    ap.add_argument("--drain-max", type=float, default=None,
                    help="hard cap for one capture drain")
    ap.add_argument("--drain-step", type=float, default=None,
                    help="read slice for the capture drain")
    ap.add_argument("--self-test", action="store_true",
                    help="host-only canary (no board)")
    ap.add_argument("--media", default=None,
                    help="after the agent run, push tools/host/fixtures/media to "
                         "the card and run the media/document/web/image scenarios "
                         "(output directory)")
    args = ap.parse_args()

    if args.self_test:
        return dogfood_self_test()

    drains = {}
    if args.drain_quiet is not None:
        drains["drain_quiet"] = args.drain_quiet
    if args.drain_max is not None:
        drains["drain_max"] = args.drain_max
    if args.drain_step is not None:
        drains["drain_step"] = args.drain_step

    tokens = ([t.strip() for t in args.boards.split(",") if t.strip()]
              if args.boards else [args.port])
    if not tokens or tokens == [None]:
        print("dogfood: pass a port or --boards COM3,COM6")
        return 2

    out_root = args.out or os.path.join(
        "screenshots", "dogfood", time.strftime("run_%Y%m%d_%H%M%S"))
    os.makedirs(out_root, exist_ok=True)

    results = []
    lock = threading.Lock()
    threads = []
    for index, token in enumerate(tokens):
        th = threading.Thread(target=_run_board,
                              args=(token, args.minutes, args.seed + index,
                                    out_root, args.quick, args.snapshot, drains,
                                    results, lock),
                              name="dogfood-%s" % token, daemon=True)
        threads.append(th)
        th.start()
    for th in threads:
        th.join()

    print("\n" + "=" * 62)
    print("DOGFOOD SUMMARY")
    print("=" * 62)
    failed = 0
    for token, checklist in sorted(results):
        status = "PASS" if checklist.ok else "FAIL"
        if not checklist.ok:
            failed += 1
        print("  %-10s %s (%d/%d checks)"
              % (token, status, checklist.passed, checklist.total))
        for check in checklist.checks:
            if not check.ok:
                print("      - %s: %s" % (check.name, check.detail[:200]))
    print("RESULT %s (%d board(s))" % ("OK" if failed == 0 else "FAIL",
                                       len(results)))

    if args.media:
        import dogfood_media
        from pathlib import Path as _Path
        media_root = _Path(args.media)
        media_rc = 0
        for token in tokens:
            media_rc = dogfood_media.run_board(token, media_root, False, None) or media_rc
        print("MEDIA RESULT %s" % ("OK" if media_rc == 0 else "FAIL"))
        if media_rc:
            failed += 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
