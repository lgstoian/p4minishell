# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""V15 Wi-Fi probe: capture the C6's view of a failed connect over the hosted link.

Runs a fixed command sequence on a board and saves the whole console transcript:

    wifi disconnect
    wifi hwdiag                 # C6 mode/channel/country/PS/protocol/config
    wifi connect <ssid> <pass>
    (wait for the 201 disconnect + watchdog retries)
    wifi lastscan               # leftover AP list, no new scan
    wifi hwdiag

Optional: `--bssid aa:bb:.. --channel N` adds a second connect pinned to the
AP's BSSID/channel (tests scan matching vs association).

Usage:
    python tools/harness/wifi_v15_probe.py [--port COM3] [--ssid S] [--password P]
                                           [--bssid X] [--channel N] [--wait 15]
                                           [--log file.txt]

Credentials default to tools/wifi_local.json when present.
"""
import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from shell_session import open_port, default_port  # noqa: E402


def load_local_credentials():
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "wifi_local.json")
    try:
        with open(path, "r", encoding="utf-8") as handle:
            data = json.load(handle)
        return data.get("ssid", ""), data.get("password", "")
    except (OSError, ValueError):
        return "", ""


def main():
    local_ssid, local_password = load_local_credentials()

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default=None, help="serial port (default: harness default)")
    parser.add_argument("--ssid", default=local_ssid)
    parser.add_argument("--password", default=local_password)
    parser.add_argument("--bssid", default=None, help="AP BSSID for the pinned retry")
    parser.add_argument("--channel", type=int, default=None, help="AP channel for the pinned retry")
    parser.add_argument("--wait", type=int, default=15, help="seconds to wait after connect")
    parser.add_argument("--log", default=None, help="transcript file (default: stdout only)")
    args = parser.parse_args()

    if not args.ssid:
        parser.error("no SSID: pass --ssid or create tools/wifi_local.json")

    port = args.port or default_port()
    log = open(args.log, "wb") if args.log else None

    def emit(data):
        sys.stdout.buffer.write(data)
        sys.stdout.flush()
        if log is not None:
            log.write(data)
            log.flush()

    def run(ser, command, wait_s, label):
        line = f"\n=== [{label}] {command} ===\n".encode()
        emit(line)
        ser.write(command.encode() + b"\r\n")
        ser.flush()
        deadline = time.time() + wait_s
        while time.time() < deadline:
            data = ser.read(4096)
            if data:
                emit(data)
        emit(b"\n")

    connect = f"wifi connect {args.ssid} {args.password}"
    pinned = None
    if args.bssid:
        pinned = connect + f" bssid={args.bssid}"
        if args.channel:
            pinned += f" channel={args.channel}"

    print(f"Opening {port} at 115200 baud...")
    with open_port(port, 115200, timeout=1) as ser:
        ser.reset_input_buffer()
        run(ser, "wifi disconnect", 3, "settle")
        run(ser, "wifi hwdiag", 4, "before")
        run(ser, connect, args.wait, "connect")
        # Stop the retry watchdog before reading: it re-sets the STA config on
        # every retry and would overwrite the C6 diagnostic report, which the
        # diagnostic firmware writes into the config SSID ~1 s + one scan
        # after the first reason-201 disconnect.
        run(ser, "wifi disconnect", 3, "stop-retries")
        time.sleep(6)
        run(ser, "wifi lastscan", 4, "leftover-scan")
        run(ser, "wifi hwdiag", 4, "after")
        if pinned:
            run(ser, pinned, args.wait, "connect-pinned")
            run(ser, "wifi disconnect", 3, "stop-retries-pinned")
            time.sleep(6)
            run(ser, "wifi lastscan", 4, "leftover-scan-pinned")
            run(ser, "wifi hwdiag", 4, "after-pinned")
        run(ser, "wifi disconnect", 3, "cleanup")

    if log is not None:
        log.close()
    print("\n[PROBE COMPLETE]")


if __name__ == "__main__":
    main()
