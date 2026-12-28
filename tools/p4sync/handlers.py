# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""P4Sync bridge command handlers (mixed into ``bridge.Bridge``).

Every handler receives the server instance (``self``) and the JSON request,
and returns the ``data`` object for the standard reply envelope. Device I/O
always goes through ``self.session_for(port, req)`` -> :class:`BoardSession`
-> ``P4SyncClient``/``p4test``; no raw serial or second framing lives here.
"""
from __future__ import annotations

import argparse
import base64
import contextlib
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import types
from typing import Any, Dict, List, Optional, Tuple

from p4sync import protocol as P
from p4sync.capabilities import (
    COMMAND_REQUIREMENTS,
    HARNESS_TOOLS,
    command_support,
    parse_features,
)
from p4sync.common import (
    BridgeError,
    DEFAULT_TIMEOUTS,
    FAILURE_WORDS,
    MAX_TIMEOUT,
    PART_SUFFIX,
    PKG_NEEDS_PACKAGE,
    PKG_VERBS,
    ROOT_DIR,
    _basename,
    _parse_crc,
    _quoted,
    artifacts_dir,
    default_shot_path,
    manifest_proof_error,
)


class HandlerMixin:
    """Command implementations; depends on Bridge for emit/session helpers."""

    # -- argument / dispatch helpers --------------------------------------
    @staticmethod
    def arg(req: Dict[str, Any], name: str) -> str:
        value = req.get(name)
        if value is None or (isinstance(value, str) and not value.strip()):
            raise BridgeError(P.ERR_IO, "missing argument: %s" % name)
        return str(value)

    @staticmethod
    def number(req: Dict[str, Any], name: str, default: float,
               minimum: float = 0.0, maximum: float = MAX_TIMEOUT) -> float:
        value = req.get(name, default)
        try:
            number = float(value)
        except (TypeError, ValueError):
            raise BridgeError(P.ERR_IO, "%s must be a number" % name)
        return max(minimum, min(maximum, number))

    def timeout_for(self, req: Dict[str, Any], cmd: str) -> float:
        default = self.timeout if self.timeout is not None \
            else DEFAULT_TIMEOUTS.get(cmd, 60.0)
        return self.number(req, "timeout", default, 0.5)

    def port_for(self, req: Dict[str, Any]) -> str:
        port = req.get("port") or os.environ.get("P4SYNC_PORT") or \
            ("MOCK1" if self.mock else "")
        if not port:
            raise BridgeError(P.ERR_IO,
                              "missing argument: port (or set P4SYNC_PORT)")
        return str(port).upper()

    def handshake(self, session: Any, req: Dict[str, Any],
                  fresh: bool = False,
                  command: Optional[str] = None) -> Dict[str, str]:
        """Prove the proto tag and the per-command requirements; never guess."""
        caps = getattr(session, "caps", None) or {}
        if fresh or not caps:
            raw = session.status()
            caps = P.parse_sync_status(raw)
            session.cache_caps(caps, raw=raw)
        error = P.require_capabilities(caps, command=command)
        if error:
            code = P.ERR_PROTO if "proto" in error else P.ERR_CAPS
            raise BridgeError(code, error)
        return caps

    @staticmethod
    def _check_output(output: str, what: str) -> None:
        low = output.lower()
        if any(word in low for word in FAILURE_WORDS):
            raise BridgeError(P.ERR_IO, "%s: %s" % (what, output.strip()[-200:]))

    def run_command(self, session: Any, command: str, timeout: float,
                    settle: float = 0.2, errorlevel: bool = True) -> Dict[str, Any]:
        """Execute ONE existing firmware verb via marker-synced Device.run."""
        output = P.strip_ansi(session.run(command, timeout=timeout,
                                          settle=settle))
        level = None
        if errorlevel:
            probe = session.run("echo P4SYNC_EL=%ERRORLEVEL%",
                                timeout=min(timeout, 30.0), settle=settle)
            match = re.search(r"P4SYNC_EL=(-?\d+)", probe)
            if match:
                level = int(match.group(1))
        return {"command": command, "output": output, "errorlevel": level}

    # -- one-file transfer helpers (existing sdbridge, no parallel framing) -
    def push_one(self, session: Any, local: str, remote: str,
                 ident: Any, timeout: float) -> Dict[str, Any]:
        self.check_cancel(ident)
        if not os.path.isfile(local):
            raise BridgeError(P.ERR_NOT_FOUND, "local file not found: %s" % local)
        with open(local, "rb") as handle:
            data = handle.read()
        st = os.stat(local)
        record = P.file_record(remote, data, st.st_mtime)
        remote = P.normalize_path(remote)
        part = remote + PART_SUFFIX
        self.progress(ident, 0, "push %s (%d bytes)" % (remote, len(data)))
        # The device's receive path already verifies the CRC trailer; we still
        # read the .part back through sdbridge and verify before the atomic
        # rename, so a partial/lost transfer can never become the final file.
        session.push_file(part, data)
        back = session.pull_file(part)
        if len(back) != len(data) or P.crc32(back) != record["crc32"]:
            raise BridgeError(P.ERR_CRC,
                              ".part CRC/size mismatch for %s" % remote)
        self._check_output(
            session.run("ren %s %s" % (_quoted(part), _quoted(_basename(remote))),
                        timeout=min(timeout, 30.0)), "rename %s" % remote)
        self.progress(ident, 100, "pushed %s" % remote)
        record["part_verified"] = True
        return record

    def pull_one(self, session: Any, remote: str, local: str, ident: Any,
                 timeout: float, expected: Optional[int] = None) -> Dict[str, Any]:
        self.check_cancel(ident)
        remote = P.normalize_path(remote)
        self.progress(ident, 0, "pull %s" % remote)
        data = session.pull_file(remote)
        actual = P.crc32(data)
        if expected is not None and actual != int(expected):
            raise BridgeError(P.ERR_CRC,
                              "CRC mismatch for %s: got %08x want %08x"
                              % (remote, actual, int(expected)))
        parent = os.path.dirname(os.path.abspath(local))
        os.makedirs(parent, exist_ok=True)
        temp_path = None
        try:
            with tempfile.NamedTemporaryFile(
                    mode="wb", prefix=".p4sync-", suffix=PART_SUFFIX,
                    dir=parent, delete=False) as handle:
                temp_path = handle.name
                handle.write(data)
                handle.flush()
                os.fsync(handle.fileno())
            # Verify what actually landed on disk, then rename atomically.
            with open(temp_path, "rb") as handle:
                saved = handle.read()
            if len(saved) != len(data) or P.crc32(saved) != actual:
                raise BridgeError(P.ERR_CRC, "local .part verification failed")
            os.replace(temp_path, local)
            temp_path = None
        finally:
            if temp_path is not None and os.path.exists(temp_path):
                try:
                    os.unlink(temp_path)
                except OSError:
                    pass
        self.progress(ident, 100, "pulled %s -> %s" % (remote, local))
        return P.file_record(local, data, os.stat(local).st_mtime)

    # -- commands ----------------------------------------------------------
    def cmd_devices(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        if self.mock:
            return {"devices": [dict(item) for item in self.MOCK_DEVICES]}
        import board_ports  # lazy: needs pyserial
        mapping = board_ports._load_map()
        usb_to_board = {usb: slug for slug, usb in mapping.items() if usb}
        devices = []
        for port in board_ports._candidate_ports():
            info = board_ports._port_info(port)
            usb = (info.serial_number if info else None) or ""
            board = usb_to_board.get(usb, "")
            state = "mapped" if board else "present"
            if req.get("probe"):
                probed = board_ports._probe_board_id(port)
                if probed:
                    board = probed
                    state = "online"
            devices.append({"port": port, "board": board, "proto": "",
                            "status": state})
        return {"devices": devices}

    def cmd_status(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        session = self.session_for(port, req)
        caps = self.handshake(session, req, fresh=True, command="status")
        width, height = session.display_size()
        features = parse_features(caps.get("features", ""))
        commands = {}
        for name in COMMAND_REQUIREMENTS:
            ok, reason = command_support(caps, name)
            commands[name] = {"supported": ok, "reason": reason}
        data = {
            "port": port, "board": caps.get("board") or session.board_id(),
            "proto": caps.get("proto", ""), "sd": caps.get("sd", ""),
            "lock": caps.get("lock", ""), "caps": caps,
            "version": caps.get("version", ""),
            "features": features,
            "commands": commands,
            "display": [width, height],
        }
        if "free_bytes" in caps:
            data["free_bytes"] = caps["free_bytes"]
        return data

    def cmd_shell(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        command = self.arg(req, "command")
        timeout = self.timeout_for(req, "shell")
        settle = self.number(req, "settle", 0.2, 0.0, 30.0)
        plain = bool(req.get("plain", False))
        session = self.session_for(port, req)
        self.handshake(session, req, command="shell")
        result = self.run_command(session, command, timeout, settle,
                                  errorlevel=not plain)
        result.update({"port": port, "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_push(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        local = self.arg(req, "local")
        remote = self.arg(req, "remote")
        timeout = self.timeout_for(req, "push")
        session = self.session_for(port, req)
        self.handshake(session, req, command="push")
        record = self.push_one(session, local, remote, ident, timeout)
        return {"port": port, "local": local, "remote": P.normalize_path(remote),
                "bytes": record["size"], "crc32": "%08x" % record["crc32"],
                "part_verified": True}

    def cmd_pull(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        remote = self.arg(req, "remote")
        local = self.arg(req, "local")
        timeout = self.timeout_for(req, "pull")
        expected = req.get("crc32")
        if expected is None:
            expected = req.get("expected_crc32")
        session = self.session_for(port, req)
        self.handshake(session, req, command="pull")
        wanted = _parse_crc(expected) if expected is not None else None
        record = self.pull_one(session, remote, local, ident, timeout, wanted)
        return {"port": port, "remote": P.normalize_path(remote),
                "local": os.path.abspath(local), "path": os.path.abspath(local),
                "bytes": record["size"], "crc32": "%08x" % record["crc32"],
                "part_verified": True}

    def cmd_verify(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        remote = self.arg(req, "remote")
        expected = req.get("crc32")
        if expected is None:
            raise BridgeError(P.ERR_IO, "missing argument: crc32")
        timeout = self.timeout_for(req, "verify")
        session = self.session_for(port, req)
        self.handshake(session, req, command="verify")
        data = session.pull_file(P.normalize_path(remote))
        actual = P.crc32(data)
        want = _parse_crc(expected)
        return {"port": port, "remote": P.normalize_path(remote),
                "ok": actual == want, "crc32": "%08x" % actual,
                "expected": "%08x" % want, "bytes": len(data)}

    def cmd_screenshot(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        timeout = self.timeout_for(req, "screenshot")
        session = self.session_for(port, req)
        self.handshake(session, req, command="screenshot")
        out = req.get("out") or req.get("path") or req.get("png")
        if not out:
            out = default_shot_path(port)
        out = os.path.abspath(out)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        self.progress(ident, 0, "capturing screen")
        # The ONE BMPX capture, through P4SyncClient -> p4test.screenshot.
        shot = session.screenshot(out)
        self.progress(ident, 100, "screen captured")
        # Read back what that capture wrote. No second capture and no invented
        # payload: a missing/non-PNG file is a hard error, never a false green.
        if not os.path.isfile(out):
            raise BridgeError(P.ERR_IO, "screenshot did not write a PNG: %s" % out)
        with open(out, "rb") as handle:
            png = handle.read()
        if not png.startswith(P.PNG_MAGIC):
            raise BridgeError(P.ERR_IO, "screenshot is not a PNG: %s" % out)
        return {"port": port, "out": out, "path": out, "png": out,
                "png_base64": base64.b64encode(png).decode("ascii"),
                "sha256": hashlib.sha256(png).hexdigest(),
                "size": len(png), "bytes": len(png),
                "width": shot.width, "height": shot.height}

    @staticmethod
    def stale_manifest_reason(manifest_path: str) -> str:
        """Why an existing image.json is stale/unusable; '' when none.

        Reuses the shared structural validator, then checks the current mirror:
        the PNG proof a manifest names must still exist and really be a PNG.
        """
        if not os.path.isfile(manifest_path):
            return ""
        try:
            with open(manifest_path, "r", encoding="utf-8") as handle:
                manifest = json.load(handle)
        except (OSError, ValueError) as exc:
            return "unreadable image.json: %s" % exc
        reason = P.manifest_stale_reason(manifest)
        return reason or manifest_proof_error(manifest)

    def cmd_full_image(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        mirror = self.arg(req, "mirror")
        db = self.arg(req, "db")
        timeout = self.timeout_for(req, "full-image")
        session = self.session_for(port, req)
        self.handshake(session, req, command="full-image")
        client = session.client
        # Imported here, not at module scope: the CLI imports Bridge, so a
        # top-level import here would create a circular import.
        from p4sync.__main__ import cmd_full_image  # noqa: E402

        # The GUI sends `files`/`shot` as booleans (feature toggles); the
        # shipped CLI expects paths. Coerce before calling it: passing True
        # would make os.walk()/open() treat it as a file descriptor (and could
        # write PNG bytes into stdout, breaking JSON framing).
        files = req.get("files")
        if isinstance(files, bool):
            files = os.path.join(mirror, "files") if files else None
        elif files is not None and not isinstance(files, str):
            raise BridgeError(P.ERR_IO, "files must be a path or a boolean")
        shot = req.get("shot")
        if isinstance(shot, bool):
            shot = os.path.join(mirror, "shot.png") if shot else None
        elif shot is not None and not isinstance(shot, str):
            raise BridgeError(P.ERR_IO, "shot must be a path or a boolean")
        args = argparse.Namespace(mirror=mirror, db=db,
                                  files=files, shot=shot)
        os.makedirs(mirror, exist_ok=True)
        manifest_path = os.path.join(mirror, "image.json")
        # A manifest left by the old boolean-toggle bug (or a half-finished
        # earlier run) must never be mistaken for this run's proof. Drop it
        # before rebuilding and record why on the log channel.
        stale_reason = self.stale_manifest_reason(manifest_path)
        if stale_reason:
            os.unlink(manifest_path)
            self.log(ident, "warn",
                     "stale image.json (%s) removed; rebuilt from current mirror"
                     % stale_reason)
        captured = io.StringIO()
        with contextlib.redirect_stdout(captured):
            if self.mock:
                # Only the PIM engine is stubbed; every other stage (handshake,
                # file provisioning, inventory, screenshot, manifest) runs the
                # shipped CLI code against deterministic fixtures.
                def fake_sync(_ser, kind, name, path):
                    os.makedirs(path, exist_ok=True)
                    ext = ".ics" if kind == "ics" else ".vcf"
                    sample = os.path.join(path, "MOCK" + ext)
                    body = (b"BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n" if ext == ".ics"
                            else b"BEGIN:VCARD\r\nEND:VCARD\r\n")
                    with open(sample, "wb") as handle:
                        handle.write(body)
                    print("SYNC ok (mock) %s" % name)
                    return 0

                # A module-level stub keeps the mock path independent of
                # shell_session/pyserial (and of any platform socket setup).
                # The real PIM engine is untouched: real mode imports it via
                # the shipped CLI function above.
                import unittest.mock as mocklib
                pim_stub = types.ModuleType("pim_sync")
                pim_stub.cmd_sync = fake_sync
                with mocklib.patch.dict(sys.modules, {"pim_sync": pim_stub}):
                    rc = cmd_full_image(client, args)
            else:
                rc = cmd_full_image(client, args)
        if not os.path.isfile(manifest_path):
            raise BridgeError(P.ERR_IO,
                              "full-image did not write a manifest: %s" % manifest_path)
        with open(manifest_path, "r", encoding="utf-8") as handle:
            try:
                manifest = json.load(handle)
            except ValueError as exc:
                raise BridgeError(P.ERR_IO, "unreadable image.json: %s" % exc)
        if self.mock:
            # The shipped CLI stamps wall-clock time; pin it for fixtures so
            # the GUI sees byte-identical manifest data on every --mock run.
            manifest["time"] = self.MOCK_TIME
            with open(manifest_path, "w", encoding="utf-8") as handle:
                json.dump(manifest, handle, indent=2)
        # Re-validate what this run actually wrote, including the PNG proof in
        # the current mirror. A stale/invalid manifest is a hard failure, never
        # a green response built on a file from an earlier run.
        error = P.manifest_stale_reason(manifest) or manifest_proof_error(manifest)
        if error:
            raise BridgeError(P.ERR_IO, "invalid image.json: %s" % error)
        manifest["version"] = P.MANIFEST_VERSION
        return {"port": port, "manifest": manifest,
                "manifest_path": manifest_path,
                "failures": int(rc != 0), "ok": rc == 0,
                "stale_manifest": bool(stale_reason),
                "rebuilt": bool(stale_reason),
                "stale_reason": stale_reason,
                "summary": P.manifest_summary(manifest),
                "output": captured.getvalue()}

    def cmd_pkg(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        verb = self.arg(req, "verb").lower()
        package = req.get("package")
        if verb not in PKG_VERBS:
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported pkg verb: %s" % verb)
        if verb in PKG_NEEDS_PACKAGE and not package:
            raise BridgeError(P.ERR_IO, "missing argument: package")
        template = PKG_VERBS[verb]
        command = template if package is None else "%s %s" % (
            template, _quoted(str(package)))
        timeout = self.timeout_for(req, "pkg")
        session = self.session_for(port, req)
        self.handshake(session, req, command="pkg")
        result = self.run_command(session, command, timeout)
        rows = []
        for raw in result["output"].splitlines():
            line = raw.strip()
            if line and "|" in line:
                rows.append(dict(zip(
                    ("app", "title", "version", "type", "files", "tag"),
                    line.split("|"))))
        result.update({"port": port, "verb": verb,
                       "package": str(package) if package else "",
                       "rows": rows,
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_plan(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        local_root = self.arg(req, "local")
        remote_root = P.normalize_path(req.get("remote") or "/sdcard")
        timeout = self.timeout_for(req, "plan")
        dry_run = bool(req.get("dry_run", True))
        apply_actions = bool(req.get("apply", False)) and not dry_run
        if not os.path.isdir(local_root):
            raise BridgeError(P.ERR_NOT_FOUND,
                              "local directory not found: %s" % local_root)
        session = self.session_for(port, req)
        self.handshake(session, req, command="plan")

        # Host inventory: the only index lives here (size/mtime/crc32).
        local: Dict[str, Dict[str, Any]] = {}
        for root, _dirs, names in os.walk(local_root):
            for name in sorted(names):
                if name.endswith(PART_SUFFIX):
                    continue
                path = os.path.join(root, name)
                with open(path, "rb") as handle:
                    data = handle.read()
                rel = os.path.relpath(path, local_root).replace(os.sep, "/")
                local[rel] = P.file_record(rel, data, os.stat(path).st_mtime)

        # Device inventory is composed live from the EXISTING verbs.
        bare = session.run("dir /b /s %s" % _quoted(remote_root),
                           timeout=timeout)
        detailed = session.run("dir /s %s" % _quoted(remote_root),
                               timeout=timeout)
        meta = {row["path"]: row
                for row in P.parse_dir_listing(detailed, root=remote_root)}
        remote: Dict[str, Dict[str, Any]] = {}
        paths = P.parse_dir_bare(bare)
        self.progress(ident, 10, "device inventory: %d path(s)" % len(paths))
        for index, path in enumerate(paths):
            self.check_cancel(ident)
            if not meta.get(path):
                stat_text = session.run("sd stat %s" % _quoted(path),
                                        timeout=min(timeout, 30.0))
                stat = P.parse_sd_stat(stat_text)
                if not stat.get("sd.type") or "not found" in stat_text.lower():
                    continue  # directory or a vanished entry: no file to sync
                size = P.parse_size(stat.get("sd.size", ""))
                if size is None:
                    continue
                meta[path] = {"path": path, "size": size, "mtime": None}
            row = meta[path]
            rel = path[len(remote_root.rstrip("/")) + 1:] \
                if path.startswith(remote_root.rstrip("/") + "/") else \
                _basename(path)
            record = {"path": rel, "device_path": path,
                      "size": int(row["size"] or 0),
                      "mtime": int(row["mtime"] or 0), "crc32": 0}
            remote[rel] = record
            if rel in local and local[rel]["size"] == record["size"]:
                # Authoritative CRC only for plausible candidates; never trust
                # the rounded size/date printed by `dir` for a skip decision.
                pulled = session.pull_file(path)
                record["crc32"] = P.crc32(pulled)
            if len(paths) > 1:
                self.progress(ident, 10 + int(50 * (index + 1) / len(paths)),
                              "device inventory %d/%d" % (index + 1, len(paths)))

        cache_path = req.get("cache")
        cached: Dict[str, Dict[str, Any]] = {}
        if cache_path and os.path.isfile(str(cache_path)):
            try:
                with open(str(cache_path), "r", encoding="utf-8") as handle:
                    cached = json.load(handle)
            except (OSError, ValueError):
                cached = {}

        actions: List[Dict[str, Any]] = []
        for rel in sorted(set(local) | set(remote)):
            tgt = "%s/%s" % (remote_root.rstrip("/"), rel)
            src = os.path.join(local_root, rel.replace("/", os.sep))
            item = local.get(rel)
            other = remote.get(rel)
            if item is None:
                actions.append({"op": "pull", "path": rel,
                                "reason": "remote-only", "remote": tgt,
                                "local": src.replace(os.sep, "/"),
                                "size": other["size"]})
                continue
            if other is None:
                actions.append({"op": "push", "path": rel,
                                "reason": "local-only", "remote": tgt,
                                "local": src.replace(os.sep, "/"),
                                "size": item["size"],
                                "crc32": "%08x" % item["crc32"]})
                continue
            same = (item["size"] == other["size"] and
                    (not other["crc32"] or item["crc32"] == other["crc32"]))
            if same:
                actions.append({"op": "skip", "path": rel,
                                "reason": "identical", "size": item["size"]})
                continue
            winner = P.newer_wins(item, other)
            old = cached.get(rel)
            both_changed = bool(old and old.get("crc32") != item["crc32"] and
                                (old.get("size") != other["size"] or
                                 old.get("mtime") != other["mtime"]))
            actions.append({
                "op": "push" if winner == "local" else "pull",
                "path": rel,
                "reason": "newer-local" if winner == "local" else "newer-remote",
                "remote": tgt, "local": src.replace(os.sep, "/"),
                "size": item["size"] if winner == "local" else other["size"],
                "conflict": both_changed,
                "crc32": "%08x" % (item["crc32"] if winner == "local"
                                   else other["crc32"]),
            })

        summary = {
            "files": len(actions),
            "push": sum(1 for a in actions if a["op"] == "push"),
            "pull": sum(1 for a in actions if a["op"] == "pull"),
            "skip": sum(1 for a in actions if a["op"] == "skip"),
            "conflicts": sum(1 for a in actions if a.get("conflict")),
            "bytes_push": sum(int(a.get("size") or 0) for a in actions
                              if a["op"] == "push"),
            "bytes_pull": sum(int(a.get("size") or 0) for a in actions
                              if a["op"] == "pull"),
            "dry_run": dry_run,
        }
        applied = 0
        if apply_actions:
            for index, action in enumerate(actions):
                self.check_cancel(ident)
                if action["op"] == "push":
                    self.push_one(session, action["local"], action["remote"],
                                  ident, timeout)
                elif action["op"] == "pull":
                    self.pull_one(session, action["remote"], action["local"],
                                  ident, timeout)
                else:
                    continue  # `skip` is not a transfer; never count it as one
                applied += 1
                self.progress(ident, 60 + int(40 * (index + 1) / max(1, len(actions))),
                              "%s %s (%d/%d)" % (action["op"], action["path"],
                                                 index + 1, len(actions)))
        elif cache_path and not dry_run:
            with open(str(cache_path), "w", encoding="utf-8") as handle:
                json.dump(local, handle, indent=2, sort_keys=True)
        summary["applied"] = applied
        return {"actions": actions, "summary": summary,
                "local_root": local_root, "remote_root": remote_root,
                "dry_run": dry_run}

    # -- capability-parity commands (batch 1) ------------------------------
    @staticmethod
    def _rows(text: str) -> List[Dict[str, str]]:
        """Parse `key: value` lines into rows (generic, no second parser)."""
        rows: List[Dict[str, str]] = []
        for raw in P.strip_ansi(text or "").splitlines():
            line = raw.strip()
            if ":" in line:
                key, _, value = line.partition(":")
                if key.strip():
                    rows.append({"key": key.strip(), "value": value.strip()})
        return rows

    def _verb(self, req: Dict[str, Any], command: str, verb: str,
              timeout_cmd: str) -> Tuple[str, Dict[str, Any]]:
        port = self.port_for(req)
        timeout = self.timeout_for(req, timeout_cmd)
        session = self.session_for(port, req)
        self.handshake(session, req, command=command)
        return port, self.run_command(session, verb, timeout)

    def cmd_sysinfo(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port, result = self._verb(req, "sysinfo", "sysinfo", "sysinfo")
        result.update({"port": port, "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_logs(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "save").lower()
        if action not in ("save", "trace"):
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported logs action: %s" % action)
        verb = "debug save" if action == "save" else "trace"
        port, result = self._verb(req, "logs", verb, "logs")
        result.update({"port": port, "action": action,
                       "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_config(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "get").lower()
        key = req.get("key")
        value = req.get("value")
        if action == "get":
            verb = "config" + (" " + str(key) if key else "")
        elif action == "set":
            if not key:
                raise BridgeError(P.ERR_IO, "missing argument: key")
            verb = "config %s=%s" % (key, "" if value is None else value)
        elif action == "save":
            verb = "config save"
        elif action == "reset":
            verb = "config reset" + (" " + str(key) if key else "")
        elif action == "factory":
            verb = "config factory"
        else:
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported config action: %s" % action)
        port, result = self._verb(req, "config", verb, "config")
        result.update({"port": port, "action": action,
                       "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_wifi(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "status").lower()
        ssid = req.get("ssid")
        password = req.get("password")
        # Consume the GUI's credential plumbing: the bridge child receives
        # P4SYNC_CRED_USER/P4SYNC_CRED_PASSWORD at launch and uses them as the
        # runtime Wi-Fi credentials. The password is never echoed or logged.
        if password is None:
            password = os.environ.get("P4SYNC_CRED_PASSWORD") or None
        if ssid is None:
            ssid = os.environ.get("P4SYNC_CRED_USER") or None
        if action == "connect":
            if not ssid:
                raise BridgeError(P.ERR_IO, "missing argument: ssid")
            verb = "wifi connect %s %s" % (_quoted(str(ssid)),
                                           _quoted(str(password or "")))
        elif action in ("status", "scan", "disconnect", "forget", "setup"):
            verb = "wifi " + action
            if req.get("target"):
                verb += " " + _quoted(str(req["target"]))
        else:
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported wifi action: %s" % action)
        port, result = self._verb(req, "wifi", verb, "wifi")
        result.update({"port": port, "action": action,
                       "credential_source": "env" if password else "request",
                       "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_batch(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "run").lower()
        port = self.port_for(req)
        timeout = self.timeout_for(req, "batch")
        session = self.session_for(port, req)
        self.handshake(session, req, command="batch")
        cleanup = None
        if action == "run":
            remote = self.arg(req, "file")
            verb = "call %s" % _quoted(str(remote))
        elif action == "exec":
            text = req.get("text")
            if text is None:
                raise BridgeError(P.ERR_IO, "missing argument: text")
            remote = "/sdcard/tmp/p4sync-batch-%d.bat" % os.getpid()
            with tempfile.NamedTemporaryFile(mode="w", suffix=".bat",
                                             delete=False) as handle:
                handle.write(str(text))
                cleanup = handle.name
            try:
                session.push_local(cleanup, remote)
            finally:
                if cleanup and os.path.exists(cleanup):
                    os.unlink(cleanup)
            verb = "call %s" % _quoted(remote)
        else:
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported batch action: %s" % action)
        result = self.run_command(session, verb, timeout)
        result.update({"port": port, "action": action, "file": remote,
                       "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_gallery(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "list").lower()
        path = P.normalize_path(req.get("path") or "/sdcard/GALLERY")
        port = self.port_for(req)
        timeout = self.timeout_for(req, "gallery")
        session = self.session_for(port, req)
        self.handshake(session, req, command="gallery")
        if action == "list":
            result = self.run_command(
                session, "dir /b /s %s" % _quoted(path), timeout)
            rows = [{"path": line} for line in
                    P.parse_dir_bare(result["output"])]
            result.update({"port": port, "action": action, "path": path,
                           "rows": rows, "ok": result["errorlevel"] in (0, None)})
            return result
        if action == "shot":
            out = req.get("out") or default_shot_path(port)
            shot = session.screenshot(os.path.abspath(out))
            result = {"port": port, "action": action, "path": os.path.abspath(out),
                      "width": shot.width, "height": shot.height, "ok": True}
            return result
        raise BridgeError(P.ERR_UNSUPPORTED, "unsupported gallery action: %s" % action)

    def cmd_tasks(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "today").lower()
        verb = "pim today" if action == "today" else "tasks"
        if action not in ("today", "list"):
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported tasks action: %s" % action)
        port, result = self._verb(req, "tasks", verb, "tasks")
        result.update({"port": port, "action": action,
                       "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def cmd_store(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "list").lower()
        port = self.port_for(req)
        timeout = self.timeout_for(req, "store")
        session = self.session_for(port, req)
        self.handshake(session, req, command="store")
        if action != "list":
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported store action: %s" % action)
        apps = self.run_command(session, "apps", timeout)
        launch = self.run_command(session, "launch /list", timeout)
        rows = self._rows(apps["output"]) + self._rows(launch["output"])
        return {"port": port, "action": action, "rows": rows,
                "ok": apps["errorlevel"] in (0, None) and
                launch["errorlevel"] in (0, None),
                "apps": apps["output"], "launch": launch["output"]}

    def cmd_browser(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        action = str(req.get("action") or "links").lower()
        if action == "open":
            url = req.get("url")
            if url is None:
                raise BridgeError(P.ERR_IO, "missing argument: url")
            verb = "browser %s" % _quoted(str(url))
        elif action in ("links", "css", "back", "forward"):
            verb = "browser " + action
        else:
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported browser action: %s" % action)
        port, result = self._verb(req, "browser", verb, "browser")
        result.update({"port": port, "action": action,
                       "rows": self._rows(result["output"]),
                       "ok": result["errorlevel"] in (0, None)})
        return result

    def _mock_pim(self, verb: str, kind: str, name: str, mirror: str) -> int:
        os.makedirs(mirror, exist_ok=True)
        ext = ".ics" if kind == "alarms" else ".vcf"
        body = (b"BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n" if ext == ".ics"
                else b"BEGIN:VCARD\r\nEND:VCARD\r\n")
        with open(os.path.join(mirror, "MOCK" + ext), "wb") as handle:
            handle.write(body)
        print("PIM %s ok (mock) %s -> %s" % (verb, name, mirror))
        return 0

    def cmd_pim(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        verb = str(req.get("verb") or "sync").lower()
        kind = str(req.get("kind") or "db").lower()
        name = req.get("name") or ("" if kind == "alarms" else "")
        mirror = self.arg(req, "mirror")
        timeout = self.timeout_for(req, "pim")
        session = self.session_for(port, req)
        self.handshake(session, req, command="pim")
        if verb not in ("pull", "push", "sync"):
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported pim verb: %s" % verb)
        if kind not in ("db", "alarms"):
            raise BridgeError(P.ERR_UNSUPPORTED, "unsupported pim kind: %s" % kind)
        if kind == "db" and not name:
            raise BridgeError(P.ERR_IO, "missing argument: name")
        captured = io.StringIO()
        with contextlib.redirect_stdout(captured):
            if self.mock:
                rc = self._mock_pim(verb, kind, name, mirror)
            else:
                import pim_sync  # lazy: existing PIMX merge engine
                ser = session.client.dev.session.ser
                if ser is None:
                    raise BridgeError(P.ERR_IO, "no live serial session")
                fn = {"pull": pim_sync.cmd_pull, "push": pim_sync.cmd_push,
                      "sync": pim_sync.cmd_sync}[verb]
                rc = fn(ser, "ics" if kind == "alarms" else "vcf", name, mirror)
        return {"port": port, "verb": verb, "kind": kind, "name": name,
                "mirror": mirror, "ok": rc == 0, "rc": rc,
                "output": captured.getvalue()}

    def cmd_provision(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        port = self.port_for(req)
        timeout = self.timeout_for(req, "provision")
        session = self.session_for(port, req)
        self.handshake(session, req, command="provision")
        stages = req.get("stages")
        if isinstance(stages, str):
            stages = [part.strip() for part in stages.split(",") if part.strip()]
        import make_release  # lazy: the ONE pusher sequence
        pushers = list(make_release.PUSHERS)
        if stages:
            wanted = set(str(stage) for stage in stages)
            pushers = [item for item in pushers
                       if any(w in item[0] or item[0].endswith(w + ".py")
                              for w in wanted)]
            if not pushers:
                raise BridgeError(P.ERR_UNSUPPORTED,
                                  "unknown provision stage(s): %s" % ", ".join(stages))
        if self.mock:
            names = [script for script, _flags in pushers]
            return {"port": port, "stages": names, "ok": True,
                    "output": "provision (mock): " + ", ".join(names)}
        results: List[Dict[str, Any]] = []
        for script, _flags in pushers:
            cmd = [sys.executable, os.path.join(ROOT_DIR, script), port]
            proc = subprocess.run(cmd, capture_output=True, text=True,
                                  timeout=timeout)
            results.append({"script": script, "rc": proc.returncode,
                            "output": proc.stdout + proc.stderr})
            if proc.returncode != 0:
                return {"port": port, "stages": [s for s, _ in pushers],
                        "ok": False, "output": results}
        return {"port": port, "stages": [s for s, _ in pushers],
                "ok": True, "output": results}

    def cmd_flash(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        """Write the current IDF build to the board with esptool.

        This is the one flashing path: it reuses ``make_release.BOARD_FLASH``
        for the chip, ``BOARD_BUILD_DIR`` for the default build directory, and
        the build's own ``flash_args`` for offsets/geometry, so it can never
        drift from what ``idf.py flash``/``make_release bins`` produce.
        """
        port = self.port_for(req)
        import make_release  # lazy: the ONE board/chip map

        board = str(req.get("board") or "").strip()
        if not board and self.mock:
            board = "jc1060p470c"
        if not board and not self.mock:
            # Prefer the machine-local USB-serial binding: the running firmware
            # can be the WRONG image (a misflash or a physical board swap), so
            # its sysinfo slug must not decide what gets written next.
            try:
                import board_ports  # lazy: needs pyserial
                info = board_ports._port_info(port)
                serial = info.serial_number if info is not None else None
                for slug, mapped in board_ports._load_map().items():
                    if serial and mapped == serial:
                        board = slug
                        break
            except Exception:  # noqa: BLE001 - mapping is best effort
                board = ""
            if not board:
                try:
                    import board_ports
                    board = board_ports._probe_board_id(port) or ""
                except Exception:  # noqa: BLE001
                    board = ""
            if not board:
                raise BridgeError(
                    P.ERR_UNSUPPORTED,
                    "cannot identify the board on %s; pass --board explicitly" % port)
        if board not in make_release.BOARD_FLASH:
            raise BridgeError(P.ERR_UNSUPPORTED,
                              "unknown board %r (expected one of %s)"
                              % (board, ", ".join(sorted(make_release.BOARD_FLASH))))
        chip = make_release.BOARD_FLASH[board]

        build_dir = str(req.get("build_dir") or "").strip()
        if not build_dir:
            build_dir = make_release.BOARD_BUILD_DIR.get(board, "build")
        build = os.path.join(ROOT_DIR, build_dir)
        flash_args = os.path.join(build, "flash_args")

        data: Dict[str, Any] = {"port": port, "board": board, "chip": chip,
                                "build_dir": build_dir}
        if self.mock:
            data.update({
                "ok": True, "rc": 0, "booted": True,
                "output": "flash (mock): esptool --chip %s -p %s write_flash "
                          "@%s" % (chip, port, os.path.join(build_dir, "flash_args")),
            })
            return data
        if not os.path.isfile(flash_args):
            raise BridgeError(
                P.ERR_NOTFOUND,
                "no %s - build first: idf.py -B %s -DP4_BOARD=%s build"
                % (flash_args, build_dir, board))

        # esptool needs exclusive access: drop any bridge-owned client first.
        self.drop_client(port)
        timeout = self.timeout_for(req, "flash")
        cmd = [sys.executable, "-m", "esptool", "--chip", chip,
               "-p", port, "-b", "460800", "--before", "default_reset",
               "--after", "hard_reset", "write_flash", "@flash_args"]
        try:
            proc = subprocess.run(cmd, cwd=build, capture_output=True,
                                  text=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            raise BridgeError(P.ERR_TIMEOUT,
                              "esptool timed out after %ss" % timeout)
        ok = proc.returncode == 0
        text = proc.stdout + proc.stderr
        # Keep the tail: esptool's per-block progress is huge, while a failure
        # (and the final "Hash of data verified") is at the end.
        data.update({"ok": ok, "rc": proc.returncode,
                     "output": text[-4000:] if len(text) > 4000 else text})
        if not ok:
            return data

        # Prove the board came back: a successful write is not a running app.
        data["booted"] = None
        if req.get("verify", True):
            data["booted"] = self._flash_boot_probe(port, data)
        return data

    @staticmethod
    def _flash_boot_probe(port: str, data: Dict[str, Any]) -> bool:
        """Read a short post-flash window and look for a shell prompt/banner."""
        try:
            from p4test.session import DeviceSession  # lazy: real board only
        except Exception as exc:  # noqa: BLE001
            data["boot_output"] = "probe unavailable: %s" % exc
            return False
        try:
            session = DeviceSession(port, 115200)
        except Exception as exc:  # noqa: BLE001
            data["boot_output"] = "probe open failed: %s" % exc
            return False
        try:
            session.reset_input()
            text = session.read_for(3.0)
        except Exception as exc:  # noqa: BLE001
            data["boot_output"] = "probe read failed: %s" % exc
            return False
        finally:
            try:
                session.close()
            except Exception:  # noqa: BLE001
                pass
        data["boot_output"] = text[-2000:]
        return any(marker in text for marker in
                   ("P4MiniShell", "PS ", "ready", "UART console ready"))

    # -- encrypted vault backup/restore (no plaintext ever leaves the board) --
    @staticmethod
    def _vault_state(dev: Any) -> Tuple[Dict[str, str], str]:
        out = dev.run("vault state", timeout=20)
        state: Dict[str, str] = {}
        for line in out.splitlines():
            # The serial console can glue the prompt to the first output line.
            line = re.sub(r"^\s*PS\s+\S+>\s*", "", line).strip()
            if ":" not in line:
                continue
            key, _, value = line.partition(":")
            key = key.strip().lower()
            if key.startswith("vault."):
                state[key[6:]] = value.strip()
        return state, out

    @staticmethod
    def _vault_files(dev: Any) -> List[str]:
        out = dev.run("dir /b sd:/VAULT", timeout=30)
        names: List[str] = []
        for line in out.splitlines():
            line = re.sub(r"^\s*PS\s+\S+>\s*", "", line).strip()
            base = line.replace("\\", "/").rsplit("/", 1)[-1]
            if base.upper().endswith((".BIN", ".VLT")) and base not in names:
                names.append(base)
        return names

    def cmd_vault(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        """Back up / restore the ENCRYPTED vault files only.

        The host mirror holds HEADER.BIN, INDEX.BIN and R*.VLT exactly as the
        device stores them: no plaintext, no DEK and no master password ever
        cross the wire. Restore is refused while the vault is open and when a
        vault already exists unless `replace` is set.
        """
        port = self.port_for(req)
        action = str(req.get("action") or "status").lower()
        mirror = str(req.get("dir") or "").strip()
        replace = bool(req.get("replace", False))
        if action not in ("status", "backup", "restore"):
            raise BridgeError(P.ERR_IO, "vault action must be status|backup|restore")
        if self.mock:
            return {"port": port, "action": action, "ok": True, "dir": mirror,
                    "state": {"name": "default", "exists": "yes", "open": "no",
                              "records": "0"},
                    "files": []}
        session = self.session_for(port, req)
        self.handshake(session, req, command="vault")
        dev = session.client.dev
        state, out = self._vault_state(dev)
        if action == "status":
            return {"port": port, "action": action, "ok": True, "state": state,
                    "files": self._vault_files(dev), "output": out}
        if not mirror:
            raise BridgeError(P.ERR_IO, "vault backup/restore needs dir")
        if action == "backup":
            if state.get("exists") != "yes":
                raise BridgeError(P.ERR_NOTFOUND, "no vault on the device")
            os.makedirs(mirror, exist_ok=True)
            files: List[Dict[str, Any]] = []
            for name in self._vault_files(dev):
                data = dev.pull_file("/sdcard/VAULT/" + name)
                path = os.path.join(mirror, name)
                with open(path, "wb") as handle:
                    handle.write(data)
                files.append({"name": name, "bytes": len(data), "path": path})
            return {"port": port, "action": action, "ok": True, "dir": mirror,
                    "state": state, "files": files}
        if state.get("open") == "yes":
            raise BridgeError(P.ERR_CONFLICT, "close the vault before restoring")
        if state.get("exists") == "yes" and not replace:
            raise BridgeError(P.ERR_CONFLICT, "vault exists; use --replace")
        files = []
        for name in sorted(os.listdir(mirror)):
            if not name.upper().endswith((".BIN", ".VLT")):
                continue
            path = os.path.join(mirror, name)
            if not os.path.isfile(path):
                continue
            with open(path, "rb") as handle:
                data = handle.read()
            dev.push_file("/sdcard/VAULT/" + name, data)
            files.append({"name": name, "bytes": len(data)})
        return {"port": port, "action": action, "ok": True, "dir": mirror,
                "state": state, "files": files}

    # -- typed diagnostics surface (lazy p4diag package) -------------------
    @staticmethod
    def _load_p4diag():
        """Import the optional p4diag package lazily; never fake success."""
        try:
            import p4diag  # lazy: optional host diagnostics package
        except Exception as exc:  # noqa: BLE001 - reported as bridge error
            raise BridgeError(
                P.ERR_UNSUPPORTED,
                "p4diag package is not available: %s" % exc)
        missing = [name for name in ("list_probes", "run_probe", "run_profile")
                   if not callable(getattr(p4diag, name, None))]
        if missing:
            raise BridgeError(
                P.ERR_UNSUPPORTED,
                "p4diag package is missing API: %s" % ", ".join(missing))
        return p4diag

    @staticmethod
    def _diag_artifacts(result: Dict[str, Any]) -> List[str]:
        """Normalize probe/profile artifact lists (top level + nested results)."""
        out: List[str] = []

        def add(values: Any) -> None:
            if not isinstance(values, (list, tuple)):
                return
            for item in values:
                if item is None:
                    continue
                if isinstance(item, str):
                    text = item
                elif isinstance(item, os.PathLike):
                    text = os.fspath(item)
                else:
                    text = str(item)
                if text and text not in out:
                    out.append(text)

        add(result.get("artifacts"))
        results = result.get("results")
        if isinstance(results, (list, tuple)):
            for item in results:
                if isinstance(item, dict):
                    add(item.get("artifacts"))
        return out

    def cmd_diag(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        """Diagnostics workbench: list/run p4diag probes or a full profile."""
        action = str(req.get("action") or "probes").lower()
        if action not in ("probes", "run", "report"):
            raise BridgeError(P.ERR_UNSUPPORTED,
                              "unsupported diag action: %s" % action)
        p4diag = self._load_p4diag()
        out_dir = req.get("out")
        if isinstance(out_dir, str):
            out_dir = out_dir.strip() or None
        elif out_dir is not None:
            out_dir = str(out_dir)
        profile = str(req.get("profile") or "full")

        if action == "probes":
            probes = list(p4diag.list_probes())
            return {"ok": True, "action": action,
                    "result": {"probes": probes},
                    "artifacts": [], "probes": probes}

        if action == "run":
            name = self.arg(req, "probe")
            port = req.get("port") or os.environ.get("P4SYNC_PORT") or \
                ("MOCK1" if self.mock else None)
            port = str(port).upper() if port else None
            device = None
            if port:
                # Reuse the bridge-owned session/Device: never open the port a
                # second time for a probe (p4diag receives the live Device).
                session = self.session_for(port, req)
                device = getattr(session.client, "dev", None)
            try:
                result = p4diag.run_probe(port=port, name=name, device=device,
                                          out_dir=out_dir)
            except BridgeError:
                raise
            except Exception as exc:  # noqa: BLE001
                raise BridgeError(P.error_code(exc),
                                  "diag probe failed: %s" % exc)
            if not isinstance(result, dict):
                raise BridgeError(P.ERR_IO,
                                  "p4diag.run_probe returned a non-object result")
            data = {"ok": bool(result.get("ok")), "action": action,
                    "result": result,
                    "artifacts": self._diag_artifacts(result)}
            if port:
                data["port"] = result.get("port") or port
            data["probe"] = result.get("name") or name
            if out_dir:
                data["out"] = out_dir
            if isinstance(result.get("artifacts_dir"), str):
                data["artifacts_dir"] = result["artifacts_dir"]
            return data

        # action == "report": run the typed profile. Release any live bridge
        # client first so p4diag.run_profile's own session is the only holder
        # of the serial port (no double-open).
        port = self.port_for(req)
        self.drop_client(port)
        try:
            result = p4diag.run_profile(port, profile=profile, out_dir=out_dir)
        except BridgeError:
            raise
        except Exception as exc:  # noqa: BLE001
            raise BridgeError(P.error_code(exc),
                              "diag profile failed: %s" % exc)
        if not isinstance(result, dict):
            raise BridgeError(P.ERR_IO,
                              "p4diag.run_profile returned a non-object result")
        data = {"ok": bool(result.get("ok")), "action": action,
                "result": result,
                "artifacts": self._diag_artifacts(result),
                "port": result.get("port") or port,
                "profile": result.get("profile") or profile}
        artifacts_dir = result.get("artifacts_dir")
        if isinstance(artifacts_dir, str) and artifacts_dir:
            data["artifacts_dir"] = artifacts_dir
        elif out_dir:
            data["artifacts_dir"] = out_dir
        return data

    def cmd_harness(self, req: Dict[str, Any], ident: Any) -> Dict[str, Any]:
        tool = str(req.get("tool") or "").lower()
        if tool not in HARNESS_TOOLS:
            raise BridgeError(P.ERR_UNSUPPORTED,
                              "unsupported harness tool: %s" % tool)
        args = req.get("args") or []
        if isinstance(args, str):
            args = [args]
        if not isinstance(args, list):
            raise BridgeError(P.ERR_IO, "args must be a list")
        port = req.get("port")
        argv = [str(port)] if port else []
        argv += [str(arg) for arg in args]
        if self.mock:
            return {"tool": tool, "args": argv, "ok": True,
                    "output": "harness (mock): %s %s" % (tool, " ".join(argv))}
        script = os.path.join(ROOT_DIR, HARNESS_TOOLS[tool])
        proc = subprocess.run([sys.executable, script] + argv,
                              capture_output=True, text=True,
                              timeout=self.timeout_for(req, "harness"))
        return {"tool": tool, "args": argv, "ok": proc.returncode == 0,
                "rc": proc.returncode, "output": proc.stdout + proc.stderr}
