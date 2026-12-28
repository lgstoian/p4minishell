#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""P4Sync JSON-lines bridge for the Windows GUI (host side only).

    python tools/p4sync/bridge.py [--mock] [--timeout SECONDS] [--debug]

One JSON request per stdin line, one JSON response per line on stdout:

    {"id":N,"cmd":"devices|status|push|pull|screenshot|full-image|verify|plan|shell|pkg|diag", ...}
    {"id":N,"ok":true,"data":{...}}
    {"id":N,"ok":false,"error":"E_CODE: message"}

Events are also JSON on stdout (never prose):

    {"event":"progress","id":N,"pct":0-100,"message":"..."}
    {"event":"log","id":N,"level":"info|warn|error","message":"..."}

Human diagnostics (tracebacks in --debug) go to stderr only. All device I/O
goes through the existing P4SyncClient -> p4test Device/sdbridge stack via
``session.BoardSession``: this file contains no raw serial.Serial, no second
framing/merge implementation and no device-side index. ``--mock`` uses
deterministic fixtures, so the GUI can be tested with NO board attached.

Module layout:
    session.py   BoardSession: shared client lifecycle + health/latency cache
    handlers.py  command implementations (HandlerMixin)
    bridge.py    stdin/stdout JSON-lines server, dispatch, emit helpers, mock
"""
from __future__ import annotations

import argparse
import importlib
import json
import os
import queue
import sys
import threading
import time
import traceback
import types
from typing import Any, Dict, List, Optional, Tuple

TOOLS_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT_DIR = os.path.dirname(TOOLS_DIR)
sys.path.insert(0, TOOLS_DIR)

from p4sync import protocol as P  # noqa: E402
from p4sync.capabilities import FIRMWARE_FEATURES  # noqa: E402
from p4sync.common import (  # noqa: E402,F401  (re-exported module surface)
    BridgeError,
    DEFAULT_TIMEOUTS,
    FAILURE_WORDS,
    MAX_TIMEOUT,
    PART_SUFFIX,
    PKG_NEEDS_PACKAGE,
    PKG_VERBS,
    _basename,
    _parse_crc,
    _quoted,
    artifacts_dir,
    default_shot_path,
    manifest_proof_error,
)
from p4sync.handlers import HandlerMixin  # noqa: E402
from p4sync.session import BoardSession  # noqa: E402

# board_ports, pim_sync and P4SyncClient are imported LAZILY: they pull in
# pyserial through the shared harness, and `--mock` must work on a machine
# with no pyserial and no board at all.


class _NoSerial:
    """Import-shape placeholder, never used for I/O in mock mode."""

    def __init__(self, *args, **kwargs):
        raise RuntimeError("mock mode never opens a serial port")


def ensure_mock_imports() -> None:
    """Let the shipped harness modules import in --mock without pyserial.

    Only the *import surface* is stubbed (`serial.Serial`,
    `serial.tools.list_ports.comports`). No byte ever flows through it: mock
    I/O stays in MockClient/MockDevice below, and real mode always imports the
    genuine pyserial.
    """
    try:
        importlib.import_module("serial")  # availability probe only
        return
    except ImportError:
        # A failed import can leave a half-initialised entry behind; replace
        # it, otherwise every later `import serial` re-raises the same error.
        sys.modules.pop("serial", None)
    else:
        return
    sys.modules.pop("serial.tools", None)
    sys.modules.pop("serial.tools.list_ports", None)
    serial_mod = types.ModuleType("serial")
    serial_mod.Serial = _NoSerial
    tools_mod = types.ModuleType("serial.tools")
    list_mod = types.ModuleType("serial.tools.list_ports")
    list_mod.comports = lambda: []
    tools_mod.list_ports = list_mod
    serial_mod.tools = tools_mod
    sys.modules["serial"] = serial_mod
    sys.modules["serial.tools"] = tools_mod
    sys.modules["serial.tools.list_ports"] = list_mod

MOCK_TIME = 1764162180  # fixed manifest clock for deterministic GUI fixtures
# Minimal valid 1x1 PNG (deterministic screenshot fixture for --mock).
MOCK_PNG = bytes.fromhex(
    "89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c489"
    "0000000d49444154789c636000020000050001a5f645400000000049454e44ae426082")
MOCK_STATUS = "\n".join([
    "sync.proto: p4sync-1",
    "sync.version: v1.8.0",
    "sync.features: " + ",".join(FIRMWARE_FEATURES),
    "sync.board: jc1060p470c",
    "sync.sd: mounted",
    "sync.lock: unlocked",
    "sync.send_magic: SDFX",
    "sync.pim_magic: PIMX",
    "sync.shot_magic: BMPX",
    # Optional on real firmware; advertised in --mock so the GUI's strict
    # capability list (which includes limit.screenshot) can go green.
    "sync.shot_max: 1048576",
    "sync.send_max: 1048576",
    "sync.rx_max: 2097152",
    "sync.pim_rx_max: 16777216",
    "sync.inventory_max: 512",
    "sync.free_bytes: 12451840",
    "sync: ready (p4sync-1)",
]) + "\n"
MOCK_STAMPS = {
    "/sdcard/NOTES.TXT": "2026-11-26  10:23",
    "/sdcard/notes.md": "2026-11-26  11:05",
    "/sdcard/ALARMS.ICS": "2026-11-25  09:07",
    "/sdcard/apps/DEMO/APP.BAT": "2026-11-24  18:40",
}
MOCK_FILES = {
    "/sdcard/NOTES.TXT": (b"mock notes\n", 1764162180),
    "/sdcard/notes.md": (b"# mock notes\n", 1764167100),
    "/sdcard/ALARMS.ICS": (b"BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n", 1764076020),
    "/sdcard/apps/DEMO/APP.BAT": (b"@echo off\r\necho mock demo\r\n", 1763990400),
}
MOCK_DEVICES = [
    {"port": "MOCK1", "board": "jc1060p470c", "proto": P.PROTO_TAG, "status": "online"},
    {"port": "MOCK2", "board": "m5stack_tab5", "proto": P.PROTO_TAG, "status": "online"},
]


class MockSession:
    """The tiny session surface the bridge itself touches (`ser`)."""

    def __init__(self):
        self.ser = object()  # proof that full-image has a live session


class MockDevice:
    """Fake command surface; implements only existing firmware verbs."""

    def __init__(self, files: Dict[str, Tuple[bytes, int]]):
        self.files = dict(files)
        self.session = MockSession()

    def resolve(self, path: str) -> str:
        """FATFS-style case-insensitive lookup for deterministic fixtures."""
        key = P.normalize_path(path)
        if key in self.files:
            return key
        low = key.lower()
        for candidate in self.files:
            if candidate.lower() == low:
                return candidate
        base = _basename(key).lower()
        for candidate in self.files:
            if _basename(candidate).lower() == base:
                return candidate
        return key

    def run(self, cmd: str, timeout: float = 30.0, settle: float = 0.2) -> str:
        parts = cmd.strip().split()
        if not parts:
            return ""
        verb = parts[0].lower()
        arg = " ".join(parts[1:]).strip('"')
        if verb == "sync":
            return MOCK_STATUS
        if verb == "sysinfo":
            return "board.id: jc1060p470c\ndisplay: 1024 x 600\n"
        if verb == "echo" and "P4SYNC_EL=" in cmd:
            return "P4SYNC_EL=0"
        if verb == "echo":
            return cmd.strip()[5:].strip() + "\n"
        if verb == "dir":
            bare = "/b" in cmd.lower()
            root = "/sdcard"
            for token in parts[1:]:
                if not token.startswith("/") and not token.lower().startswith("/b") \
                        and not token.lower().startswith("/s"):
                    root = token.rstrip("/")
            names = sorted(p for p in self.files if p.startswith(root.rstrip("/")))
            if bare:
                return "\n".join(names) + "\n"
            grouped: Dict[str, List[str]] = {}
            for path in names:
                parent = path.rsplit("/", 1)[0] if "/" in path else ""
                grouped.setdefault(parent, []).append(path)
            lines: List[str] = []
            for parent in sorted(grouped):
                lines.append(" Directory of %s\n" % (parent or root))
                for path in sorted(grouped[parent]):
                    data, _mtime = self.files[path]
                    stamp = MOCK_STAMPS.get(path, "2026-01-01  00:00")
                    lines.append("%s  %10d B  %s"
                                 % (stamp, len(data), _basename(path)))
            lines.append("%15d file(s)\n" % len(names))
            return "\n".join(lines)
        if verb == "sd" and len(parts) >= 3 and parts[1].lower() == "stat":
            path = self.resolve(parts[2].strip('"'))
            if path not in self.files:
                return "sd: path not found %s\n" % path
            data, _mtime = self.files[path]
            return ("sd.path: %s\nsd.type: file\nsd.size: %d B\nsd.mode: 0644\n"
                    % (path, len(data)))
        if verb == "attrib":
            return "A %s\n" % arg
        if verb in ("ren", "rename"):
            names = cmd.strip().split()
            if len(names) >= 3:
                old, new = names[1].strip('"'), names[2].strip('"')
                if old in self.files:
                    # Firmware `ren` replaces only the final component; the
                    # file stays in the same directory.
                    parent = old.rsplit("/", 1)[0] if "/" in old else ""
                    target = ("%s/%s" % (parent, new)) if parent else new
                    self.files[target] = self.files.pop(old)
                    return "Renamed %s -> %s\n" % (old, target)
            return "rename: not found\n"
        if verb == "pkg":
            if "list" in parts[1:2]:
                return "DEMO|Mock demo|1.0|app|3|v1\n"
            return "pkg %s ok\n" % (" ".join(parts[1:]))
        if verb == "apps":
            return "DEMO  Mock demo\n"
        if verb == "launch" and "/list" in cmd:
            return "DEMO  Mock demo\n"
        if verb == "debug":
            return "debug.log: 0 error(s), 1 warning\n"
        if verb == "trace":
            return "trace: idle\n"
        if verb == "config":
            return "config.boot: normal\nconfig.theme: dos\n"
        if verb == "wifi":
            return "wifi: disconnected\n"
        if verb == "call":
            return "batch ok\n"
        if verb == "pim":
            if "today" in parts[1:]:
                return "today: 1 task(s), 0 alarm(s)\n"
            return "pim ok\n"
        if verb == "tasks":
            return "1  Mock task  pending\n"
        if verb == "browser":
            return "browser: idle\n"
        return ""


class MockShot:
    """The p4test screenshot surface (`width`, `height`, `save_png`)."""

    width = 1024
    height = 600

    def save_png(self, out_path: str) -> None:
        with open(out_path, "wb") as handle:
            handle.write(MOCK_PNG)


class MockClient:
    """Deterministic stand-in for P4SyncClient; no serial is ever opened."""

    def __init__(self, port: str = "MOCK1"):
        self.port = port
        self.dev = MockDevice(MOCK_FILES)
        self._caps = P.parse_sync_status(MOCK_STATUS)

    def close(self) -> None:
        return None

    def status(self) -> str:
        return MOCK_STATUS

    def check_status(self) -> Tuple[bool, str]:
        return (P.PROTO_TAG in MOCK_STATUS, MOCK_STATUS)

    def board_id(self) -> str:
        return "jc1060p470c"

    def display_size(self) -> Tuple[int, int]:
        return (1024, 600)

    def push_file(self, remote: str, data: bytes) -> None:
        self.dev.files[self.dev.resolve(remote)] = (bytes(data), int(time.time()))

    def push_local(self, local: str, remote: Optional[str] = None) -> None:
        with open(local, "rb") as handle:
            self.push_file(remote or os.path.basename(local), handle.read())

    def pull_file(self, remote: str) -> bytes:
        key = self.dev.resolve(remote)
        if key not in self.dev.files:
            raise BridgeError(P.ERR_NOT_FOUND, "mock file not found: %s" % key)
        return self.dev.files[key][0]

    def screenshot(self, out_path: Optional[str] = None):
        if out_path:
            MockShot().save_png(out_path)
        return MockShot()


class Bridge(HandlerMixin):
    """One JSON-lines request dispatcher. Thread-safe stdout emission only."""

    MOCK_DEVICES = MOCK_DEVICES
    MOCK_TIME = MOCK_TIME

    def __init__(self, mock: bool = False, timeout: Optional[float] = None,
                 debug: bool = False):
        self.mock = bool(mock)
        self.timeout = timeout
        self.debug = debug
        if self.mock:
            ensure_mock_imports()
        self._emit_lock = threading.Lock()
        self._cancel = threading.Event()
        self._clients: Dict[str, Any] = {}
        self._sessions: Dict[str, BoardSession] = {}

    # -- JSON framing ------------------------------------------------------
    def emit(self, obj: Dict[str, Any]) -> None:
        line = json.dumps(obj, ensure_ascii=False, default=str)
        with self._emit_lock:
            sys.stdout.write(line + "\n")
            sys.stdout.flush()

    def progress(self, ident: Any, pct: int, message: str) -> None:
        if getattr(self, "human", False):
            # The CLI keeps stdout clean: one JSON object with --json, one
            # human summary otherwise. Progress belongs on stderr there.
            self.stderr("progress %d%%: %s" % (pct, message))
            return
        self.emit({"event": "progress", "id": ident,
                   "pct": max(0, min(100, int(pct))), "message": message})

    def log(self, ident: Any, level: str, message: str) -> None:
        if getattr(self, "human", False):
            self.stderr("[%s] %s" % (level, message))
            return
        self.emit({"event": "log", "id": ident, "level": level,
                   "message": message})

    def stderr(self, message: str) -> None:
        sys.stderr.write(message.rstrip() + "\n")
        sys.stderr.flush()

    def ok(self, ident: Any, data: Dict[str, Any]) -> None:
        self.emit({"id": ident, "ok": True, "data": data})

    def fail(self, ident: Any, error: BridgeError) -> None:
        self.emit({"id": ident, "ok": False, "error": str(error)})

    def cancel(self) -> None:
        self._cancel.set()

    def check_cancel(self, ident: Any) -> None:
        if self._cancel.is_set():
            raise BridgeError(P.ERR_CANCELLED, "operation cancelled by client")

    # -- client/session lifecycle -----------------------------------------
    def _open_client(self, port: str, req: Dict[str, Any]) -> Any:
        """Open one client (mock fixture or the shared serial-backed client)."""
        if self.mock:
            return MockClient(port)
        from p4sync.client import P4SyncClient  # lazy: needs pyserial
        return P4SyncClient(port, quick=bool(req.get("quick")))

    def client_for(self, port: str, req: Dict[str, Any]) -> Any:
        port = str(port).upper()
        client = self._clients.get(port)
        if client is not None:
            return client
        try:
            client = self._open_client(port, req)
        except Exception as exc:  # noqa: BLE001 - reported as a bridge error
            code = P.error_code(exc)
            raise BridgeError(code, "cannot open %s: %s" % (port, exc))
        self._clients[port] = client
        return client

    def session_for(self, port: str, req: Dict[str, Any]) -> BoardSession:
        """The BoardSession for one port; reuses the bridge-owned client."""
        port = str(port).upper()
        client = self.client_for(port, req)
        session = self._sessions.get(port)
        if session is not None and session.client is not client:
            session = None
        if session is None:
            opener = (lambda: self._open_client(port, req))
            session = BoardSession(port, client, mock=self.mock, opener=opener)
            self._sessions[port] = session
        elif not self.mock and not session.is_connected():
            # Reopen through P4SyncClient (whose Device(boot=True) path runs
            # shell_session.ensure_booted) before the first command.
            try:
                session.reconnect()
            except Exception as exc:  # noqa: BLE001
                code = P.error_code(exc)
                raise BridgeError(code, "cannot reopen %s: %s" % (port, exc))
            self._clients[port] = session.client
        return session

    def drop_client(self, port: str) -> None:
        key = str(port).upper()
        session = self._sessions.pop(key, None)
        client = self._clients.pop(key, None)
        target = session.client if session is not None else client
        if target is not None:
            try:
                target.close()
            except Exception:  # noqa: BLE001
                pass

    # -- dispatch ----------------------------------------------------------
    COMMANDS = {
        "devices": HandlerMixin.cmd_devices,
        "status": HandlerMixin.cmd_status,
        "shell": HandlerMixin.cmd_shell,
        "push": HandlerMixin.cmd_push,
        "pull": HandlerMixin.cmd_pull,
        "screenshot": HandlerMixin.cmd_screenshot,
        "full-image": HandlerMixin.cmd_full_image,
        "verify": HandlerMixin.cmd_verify,
        "plan": HandlerMixin.cmd_plan,
        "pkg": HandlerMixin.cmd_pkg,
        "provision": HandlerMixin.cmd_provision,
        "pim": HandlerMixin.cmd_pim,
        "sysinfo": HandlerMixin.cmd_sysinfo,
        "logs": HandlerMixin.cmd_logs,
        "config": HandlerMixin.cmd_config,
        "wifi": HandlerMixin.cmd_wifi,
        "batch": HandlerMixin.cmd_batch,
        "gallery": HandlerMixin.cmd_gallery,
        "tasks": HandlerMixin.cmd_tasks,
        "store": HandlerMixin.cmd_store,
        "browser": HandlerMixin.cmd_browser,
        "harness": HandlerMixin.cmd_harness,
        "diag": HandlerMixin.cmd_diag,
        "flash": HandlerMixin.cmd_flash,
        "vault": HandlerMixin.cmd_vault,
    }

    def handle(self, raw: str) -> None:
        ident: Any = None
        try:
            req = json.loads(raw)
            if not isinstance(req, dict):
                raise BridgeError(P.ERR_IO, "request must be a JSON object")
            ident = req.get("id")
            cmd = req.get("cmd")
            if not isinstance(cmd, str) or cmd not in self.COMMANDS:
                raise BridgeError(P.ERR_UNSUPPORTED,
                                  "unknown cmd: %s" % (cmd,))
            handler = self.COMMANDS[cmd]
            data = handler(self, req, ident)
            self.ok(ident, data)
        except BridgeError as exc:
            self.fail(ident, exc)
            self.stderr("%s" % exc)
        except Exception as exc:  # noqa: BLE001 - one bad request must not kill the bridge
            code = P.error_code(exc)
            self.fail(ident, BridgeError(code, str(exc)))
            self.stderr("%s: %s" % (code, exc))
            if self.debug:
                traceback.print_exc(file=sys.stderr)

    def close(self) -> None:
        for port in list(set(self._clients) | set(self._sessions)):
            self.drop_client(port)


def _stdin_reader(inbox: "queue.Queue[Optional[str]]", bridge: Bridge) -> None:
    """Read stdin in a thread so `cancel` can arrive during a long transfer."""
    try:
        for line in sys.stdin:
            if not line.strip():
                continue
            try:
                req = json.loads(line)
            except ValueError:
                inbox.put(line)
                continue
            if isinstance(req, dict) and req.get("cmd") == "cancel":
                bridge.cancel()
                bridge.ok(req.get("id"), {"cancelled": True})
                continue
            inbox.put(line)
    except (OSError, ValueError):
        pass
    finally:
        inbox.put(None)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mock", action="store_true",
                        help="deterministic fixtures; no board and no serial")
    parser.add_argument("--timeout", type=float, default=None,
                        help="default device timeout in seconds (per request overrides)")
    parser.add_argument("--debug", action="store_true",
                        help="print tracebacks to stderr only")
    args = parser.parse_args(argv)

    bridge = Bridge(mock=args.mock, timeout=args.timeout, debug=args.debug)
    # Preload the optional p4diag package before the stdin reader thread starts:
    # its numpy import deadlocks in CPython on Windows when a daemon thread is
    # already blocked reading a pipe (the GUI keeps stdin open for the whole
    # session, so a lazy import in cmd_diag would hang the bridge). Missing
    # p4diag is still tolerated lazily (cmd_diag reports E_UNSUPPORTED).
    try:
        import p4diag  # noqa: F401
    except Exception:  # noqa: BLE001 - optional package
        pass
    inbox: "queue.Queue[Optional[str]]" = queue.Queue()
    reader = threading.Thread(target=_stdin_reader, args=(inbox, bridge),
                              daemon=True)
    reader.start()
    try:
        while True:
            line = inbox.get()
            if line is None:
                break
            bridge._cancel.clear()
            bridge.handle(line)
    except KeyboardInterrupt:
        bridge.stderr("bridge interrupted")
    finally:
        bridge.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
