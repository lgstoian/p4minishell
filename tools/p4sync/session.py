# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Board session and health manager for the P4Sync bridge.

A :class:`BoardSession` wraps one live client (``P4SyncClient`` in real mode,
``MockClient`` or a test fake in ``--mock``) and is the only place the bridge
touches device bytes. It caches the board id / firmware version / capability
snapshot, records last latency and stream health, and can reopen the shared
client (whose ``Device(boot=True)`` path runs ``shell_session.ensure_booted()``)
without introducing a second serial or framing implementation.
"""
from __future__ import annotations

import time
from typing import Any, Callable, Dict, Optional

from p4sync import protocol as P
from p4sync.common import BridgeError


def open_sync_client(port: str, quick: bool = False) -> Any:
    """Lazily import and open the serial-backed client.

    Import stays inside this function so ``--mock`` and the pure protocol tests
    never require pyserial.
    """
    from p4sync.client import P4SyncClient  # lazy: needs pyserial
    return P4SyncClient(port, quick=quick)


class BoardSession:
    """One board's transport facade + cached health state.

    Exposes ``run``, ``push_file``/``push_local``, ``pull_file``, ``screenshot``
    and the small client delegation surface (``dev``, ``status``, ``board_id``,
    ``display_size``). Every operation is timed so ``health()`` can report the
    last latency, failure count and stream state to diagnostics.
    """

    def __init__(self, port: str, client: Any, mock: bool = False,
                 opener: Optional[Callable[[], Any]] = None):
        self.port = str(port).upper()
        self.client = client
        self.mock = bool(mock)
        self._opener = opener
        self.board = ""
        self.version = ""
        self.caps: Dict[str, str] = {}
        self.raw_status = ""
        self.connected_at = time.time()
        self.reconnects = 0
        self.runs = 0
        self.failures = 0
        self.last_command = ""
        self.last_operation = ""
        self.last_latency_ms: Optional[float] = None
        self.last_error = ""
        self.last_transfer: Dict[str, Any] = {}
        self.stream_ok = True

    # -- lifecycle ---------------------------------------------------------
    @property
    def dev(self) -> Any:
        return self.client.dev

    def is_connected(self) -> bool:
        """Best-effort liveness check on the wrapped client (never opens)."""
        client = self.client
        if client is None:
            return False
        dev = getattr(client, "dev", None)
        if dev is None:
            # Test fakes implement the client surface without a Device.
            return True
        session = getattr(dev, "session", None)
        if session is None:
            return True
        return getattr(session, "ser", None) is not None

    def reconnect(self) -> Any:
        """Close the old client and reopen through the shared opener.

        The real opener constructs ``P4SyncClient`` -> ``Device(boot=True)``,
        which runs ``shell_session.ensure_booted()`` before the first command.
        """
        opener = self._opener
        if opener is None:
            if self.mock:
                raise BridgeError(P.ERR_IO, "mock session cannot reconnect")
            opener = lambda: open_sync_client(self.port)  # noqa: E731
        try:
            self.client.close()
        except Exception:  # noqa: BLE001 - best effort close before reopen
            pass
        self.client = opener()
        self.reconnects += 1
        self.caps = {}
        self.raw_status = ""
        self.board = ""
        self.version = ""
        self.connected_at = time.time()
        self.stream_ok = True
        self.last_error = ""
        return self.client

    def close(self) -> None:
        client = self.client
        if client is None:
            return
        try:
            client.close()
        except Exception:  # noqa: BLE001
            pass

    # -- timing / health ---------------------------------------------------
    def _timed(self, operation: str, call: Callable[[], Any]) -> Any:
        start = time.perf_counter()
        try:
            value = call()
        except Exception as exc:
            self.failures += 1
            self.stream_ok = False
            self.last_error = str(exc)
            self.last_operation = operation
            self.last_latency_ms = round(
                (time.perf_counter() - start) * 1000.0, 1)
            raise
        self.last_operation = operation
        self.last_latency_ms = round(
            (time.perf_counter() - start) * 1000.0, 1)
        self.stream_ok = True
        self.last_error = ""
        return value

    def cache_caps(self, caps: Dict[str, str],
                   raw: Optional[str] = None) -> Dict[str, str]:
        """Store the last capability snapshot and its parsed board/version."""
        self.caps = dict(caps)
        if raw is not None:
            self.raw_status = raw
        if self.caps.get("board"):
            self.board = self.caps["board"]
        if self.caps.get("version"):
            self.version = self.caps["version"]
        try:
            self.client._caps = dict(self.caps)
        except Exception:  # noqa: BLE001 - fake client without _caps
            pass
        return self.caps

    def refresh_caps(self, raw: Optional[str] = None) -> Dict[str, str]:
        """Run `sync status` (unless raw is supplied) and parse capabilities."""
        if raw is None:
            raw = self.status()
        caps = P.parse_sync_status(raw)
        return self.cache_caps(caps, raw=raw)

    def health(self) -> Dict[str, Any]:
        """Snapshot for diagnostics/diag reports (no device I/O)."""
        return {
            "port": self.port,
            "mock": self.mock,
            "connected": self.is_connected(),
            "board": self.board,
            "version": self.version,
            "capabilities": dict(self.caps),
            "last_latency_ms": self.last_latency_ms,
            "last_operation": self.last_operation,
            "last_command": self.last_command,
            "runs": self.runs,
            "failures": self.failures,
            "reconnects": self.reconnects,
            "stream_ok": self.stream_ok,
            "last_error": self.last_error,
            "last_transfer": dict(self.last_transfer),
            "connected_at": self.connected_at,
        }

    # -- device operations -------------------------------------------------
    def status(self) -> str:
        """Raw `sync status` text through the shared client."""
        return self._timed("status", lambda: self.client.status())

    def check_status(self):
        """Delegate the client's ``(ok, text)`` handshake (full-image CLI)."""
        return self._timed("check_status", lambda: self.client.check_status())

    def board_id(self) -> str:
        value = self._timed("board_id", lambda: self.client.board_id())
        if value:
            self.board = str(value)
        return value

    def display_size(self):
        return self._timed("display_size", lambda: self.client.display_size())

    def run(self, command: str, timeout: float = 30.0,
            settle: float = 0.0) -> str:
        """One marker-synced firmware command via the shared Device.run."""
        self.runs += 1
        self.last_command = command
        return self._timed(
            "run",
            lambda: self.client.dev.run(command, timeout=timeout,
                                        settle=settle))

    def push_file(self, remote: str, data: bytes) -> None:
        self._timed("push_file", lambda: self.client.push_file(remote, data))
        self.last_transfer = {"op": "push", "path": remote,
                              "bytes": len(data)}

    def push_local(self, local: str, remote: Optional[str] = None) -> None:
        self._timed("push_local", lambda: self.client.push_local(local, remote))
        self.last_transfer = {"op": "push", "local": local,
                              "remote": remote or ""}

    def pull_file(self, remote: str) -> bytes:
        data = self._timed("pull_file", lambda: self.client.pull_file(remote))
        self.last_transfer = {"op": "pull", "path": remote,
                              "bytes": len(data) if data is not None else 0}
        return data

    def screenshot(self, out_path: Optional[str] = None):
        return self._timed("screenshot",
                           lambda: self.client.screenshot(out_path))
