# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Bidirectional chat hardware test (COM6 hosts, COM3 joins).

Verifies the full loop after the chat service/AP split:
  host on -> peer join (DHCP) -> peer send -> host sees it ->
  host send (auto-learned peer IP) -> peer sees it -> clean teardown
  with the host's file-sharing httpd restored (the peer disconnects).

Usage: python tools/harness/chat_hw_test.py [--host-port COM6] [--peer-port COM3]
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from shell_session import open_port  # noqa: E402

ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")


def strip(data):
    return ANSI_RE.sub("", data.decode("utf-8", "replace"))


class Board:
    def __init__(self, port):
        self.port = port
        self.ser = open_port(port, 115200, timeout=0.2)
        self.ser.reset_input_buffer()

    def run(self, command, wait_s):
        self.ser.write(command.encode() + b"\r\n")
        self.ser.flush()
        end = time.time() + wait_s
        buf = b""
        while time.time() < end:
            chunk = self.ser.read(4096)
            if chunk:
                buf += chunk
        text = strip(buf)
        print(f"\n--- {self.port} $ {command} ---\n{text[-1200:]}")
        return text

    def close(self):
        self.ser.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host-port", default="COM6")
    parser.add_argument("--peer-port", default="COM3")
    args = parser.parse_args()

    checks = []

    def check(name, ok):
        checks.append((name, bool(ok)))
        print(f"[{'PASS' if ok else 'FAIL'}] {name}")

    host = Board(args.host_port)
    peer = Board(args.peer_port)
    try:
        peer.run("wifi disconnect", 3)
        host.run("chat host off", 5)
        peer.run("chat peer off", 5)

        host_on = host.run("chat host on", 8)
        check("host AP active", "host active" in host_on)

        join = peer.run("chat peer 192.168.4.1", 18)
        check("peer joined AP with IP", "got IP 192.168.4." in join)

        peer.run("chat send hello-from-peer", 8)
        host_log = host.run("chat log", 5)
        check("host received peer message", "hello-from-peer" in host_log)

        host.run("chat send reply-from-host", 8)
        peer_log = peer.run("chat log", 5)
        check("peer received host reply", "reply-from-host" in peer_log)

        peer_poll = peer.run("chat poll", 5)
        check("peer poll does not fail", "poll failed" not in peer_poll)
        host_poll = host.run("chat poll", 5)
        check("host poll does not fail", "poll failed" not in host_poll)

        peer_off = peer.run("chat peer off", 6)
        check("peer left cleanly", "peer" in peer_off.lower())
        host_off = host.run("chat host off", 6)
        check("host stopped", "host stopped" in host_off)

        host_status = host.run("httpd status", 4)
        check("host file server restored", "state: running" in host_status)
        # The peer deliberately disconnects from Wi-Fi on `chat peer off`, so
        # its file httpd stops; there is nothing to expect there.
    finally:
        host.close()
        peer.close()

    failed = [name for name, ok in checks if not ok]
    print(f"\n{len(checks) - len(failed)}/{len(checks)} checks passed")
    if failed:
        print("FAILED:", ", ".join(failed))
        sys.exit(1)


if __name__ == "__main__":
    main()
