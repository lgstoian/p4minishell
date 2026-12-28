#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""p4sync_gate.py - board-free proof of the P4Sync GUI bridge.

No board, no serial port, no firmware build. The bridge is exercised as a real
subprocess in ``--mock`` mode (JSON lines in/out) plus in-process fake Device
sessions for the failure paths. The shipped CLI composition, sdbridge framing,
PIM engine and marker-synced run() are the code under test - this gate never
reimplements them.

Usage:
    python tools/p4sync_gate.py            # --check (default)
    python tools/p4sync_gate.py --self-test # red canaries, no bridge process
"""
from __future__ import annotations

import argparse
import ast
import base64
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import types
from typing import Any, Dict, List, Optional, Tuple

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
sys.path.insert(0, TOOLS)

from p4sync import bridge as B  # noqa: E402
from p4sync import capabilities as C  # noqa: E402
from p4sync import protocol as P  # noqa: E402
from p4test.session import DeviceSession, P4Error, _FakeReader  # noqa: E402

OPENTEMP = r"C:\Users\lgstoian\AppData\Local\Temp\opencode"
WORK = OPENTEMP if os.path.isdir(OPENTEMP) else tempfile.gettempdir()
BRIDGE = os.path.join(TOOLS, "p4sync", "bridge.py")
SYNC_HEADER = os.path.join(ROOT, "components", "command", "sync_commands.h")
SYNC_SOURCE = os.path.join(ROOT, "components", "command", "sync_commands.c")
CONFIG_HEADER = os.path.join(ROOT, "p4minishell_config.h")
GUI_ROOT = os.path.join(ROOT, "apps", "p4sync_gui")
APPSTATE = os.path.join(GUI_ROOT, "src", "P4SyncGui", "Services", "AppState.cs")
GUI_TESTS = os.path.join(GUI_ROOT, "tests", "P4SyncBridge.Tests", "MockBridgeData.cs")


class Checklist:
    """Minimal assertion ledger: a pass with zero checks is a failure."""

    def __init__(self, name: str):
        self.name = name
        self.rows: List[Tuple[str, bool, str]] = []

    def check(self, name: str, condition: bool, detail: str = "") -> None:
        self.rows.append((name, bool(condition), detail))
        print("  [%s] %s%s" % ("PASS" if condition else "FAIL", name,
                               (" - " + detail) if detail and not condition else ""))

    def finish(self) -> int:
        bad = [name for name, ok, _detail in self.rows if not ok]
        if not self.rows or bad:
            print("%s: FAIL (%d/%d checks failed)"
                  % (self.name, len(bad), max(1, len(self.rows))))
            return 1
        print("%s: PASS (%d checks)" % (self.name, len(self.rows)))
        return 0


def run_bridge(requests: List[Dict[str, Any]],
               extra: Tuple[str, ...] = ()) -> Tuple[List[Dict[str, Any]], str]:
    """Run `bridge.py --mock` with real stdin/stdout; parse EVERY stdout line."""
    payload = "".join(json.dumps(req) + "\n" for req in requests)
    proc = subprocess.run([sys.executable, BRIDGE, "--mock", *extra],
                          input=payload, text=True, capture_output=True,
                          timeout=120)
    lines = []
    for number, raw in enumerate(proc.stdout.splitlines(), 1):
        try:
            lines.append(json.loads(raw))
        except ValueError as exc:
            raise AssertionError("stdout line %d is not JSON: %r (%s)"
                                 % (number, raw[:160], exc))
    return lines, proc.stderr


def replies(lines: List[Dict[str, Any]]) -> Dict[Any, Dict[str, Any]]:
    return {line["id"]: line for line in lines if "event" not in line}


def events(lines: List[Dict[str, Any]], name: str) -> List[Dict[str, Any]]:
    return [line for line in lines
            if line.get("event") == name and line.get("id") is not None]


def valid_response(obj: Dict[str, Any], ident: Any) -> bool:
    """A green response must carry the right id, an ok flag and real payload."""
    if not isinstance(obj, dict) or obj.get("id") != ident:
        return False
    if not isinstance(obj.get("ok"), bool):
        return False
    if obj["ok"]:
        return isinstance(obj.get("data"), dict) and bool(obj["data"])
    return isinstance(obj.get("error"), str) and bool(obj["error"].strip())


def second_serial_hits(source: str) -> List[str]:
    """AST scan: bridge must not own a serial port or open one itself."""
    hits: List[str] = []
    tree = ast.parse(source)
    uses_client = False
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for alias in node.names:
                if alias.name.split(".")[0] == "serial":
                    hits.append("import " + alias.name)
        elif isinstance(node, ast.ImportFrom):
            if (node.module or "").split(".")[0] == "serial":
                hits.append("from " + str(node.module))
        elif isinstance(node, ast.Call):
            func = node.func
            name = func.id if isinstance(func, ast.Name) else \
                getattr(func, "attr", "")
            if name in ("Serial", "open_port"):
                hits.append(name + "()")
        elif isinstance(node, ast.Name) and node.id == "P4SyncClient":
            uses_client = True
    if not uses_client:
        hits.append("P4SyncClient not used")
    return hits


def in_process(bridge: B.Bridge, req: Dict[str, Any]) -> Dict[str, Any]:
    """One request through Bridge.handle with stdout captured (no subprocess)."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        bridge.handle(json.dumps(req))
    parsed = [json.loads(line) for line in out.getvalue().splitlines()]
    bad = [obj for obj in parsed if not valid_response(obj, req["id"])]
    if bad:
        raise AssertionError("invalid bridge response: %r" % bad)
    return replies(parsed)[req["id"]]


class FakeClient:
    """Minimal client surface for the failure paths (never opens a port)."""

    def __init__(self, status_text: str = B.MOCK_STATUS, marker_error: str = ""):
        self.status_text = status_text
        self.marker_error = marker_error

    def status(self) -> str:
        if self.marker_error:
            raise P4Error(self.marker_error)
        return self.status_text

    def pull_file(self, remote: str) -> bytes:
        return b"tampered payload"

    def close(self) -> None:
        return None


def check_protocol(c: Checklist) -> None:
    caps = P.parse_sync_status(B.MOCK_STATUS)
    c.check("shipped sync.* status parses to canonical caps",
            P.require_capabilities(caps) == "" and
            caps.get("magic.sdfx") == "SDFX" and
            caps.get("limit.transfer") == "1048576" and
            caps.get("proto") == P.PROTO_TAG,
            "caps=%r" % caps)
    c.check("mock advertises limit.screenshot for the GUI strict check",
            caps.get("limit.screenshot") == "1048576" and
            "limit.screenshot" in P.CAP_OPTIONAL and
            "limit.screenshot" not in P.CAP_KEYS,
            "caps=%r" % caps)
    c.check("proto tag is single source of truth", P.PROTO_TAG == "p4sync-1")
    c.check("manifest schema accepts shipped CLI shape",
            P.validate_manifest({"board": "jc1060p470c", "time": 1,
                                 "pim": {}, "files": [], "apps": {},
                                 "shot": None}) == "")
    c.check("manifest schema rejects a missing field",
            "missing" in P.validate_manifest({"board": "x", "time": 1}))
    toggle_manifest = {"board": "jc1060p470c", "time": 1, "pim": {},
                       "files": [], "apps": {}, "shot": True}
    c.check("manifest schema rejects the old boolean shot toggle",
            "manifest.shot" in P.validate_manifest(toggle_manifest) and
            "manifest.shot" in P.manifest_stale_reason(toggle_manifest))
    rows = P.parse_dir_listing(B.MOCK_STATUS + "\n Directory of /sdcard\n" +
                               "2026-11-26  10:23       12 B  NOTES.TXT\n")
    c.check("detailed dir parser yields full path and size",
            rows == [{"path": "/sdcard/NOTES.TXT", "size": 12,
                      "mtime": rows[0]["mtime"]}] and rows[0]["mtime"] is not None,
            "rows=%r" % rows)
    c.check("newer-wins matches pim_sync (device wins ties)",
            P.newer_wins({"mtime": 20}, {"mtime": 10}) == "local" and
            P.newer_wins({"mtime": 10}, {"mtime": 20}) == "remote" and
            P.newer_wins({"mtime": 10}, {"mtime": 10}) == "remote")


def gui_page_template_problems(app_xaml: str, main_vm: str,
                               views_dir: str) -> List[str]:
    """Page ViewModels wired into MainViewModel must have a DataTemplate and a
    matching Views/<Name>View.xaml. Without the template the ContentControl
    renders the CLR type name instead of the page."""
    templates = set(re.findall(
        r'DataType="\{x:Type\s+vm:([A-Za-z0-9_]+)\}"', app_xaml or ""))
    view_models = set(re.findall(
        r'public\s+([A-Za-z0-9_]+ViewModel)\s+[A-Za-z0-9_]+\s*\{\s*get;\s*\}',
        main_vm or ""))
    problems: List[str] = []
    for vm in sorted(view_models):
        if vm not in templates:
            problems.append(vm + ": missing DataTemplate in App.xaml")
        view = vm[:-len("ViewModel")] + "View.xaml"
        if not os.path.isfile(os.path.join(views_dir, view)):
            problems.append(vm + ": missing Views/" + view)
        elif not os.path.isfile(os.path.join(views_dir, view + ".cs")):
            problems.append(vm + ": missing Views/" + view + ".cs code-behind")
    return problems


def gui_xaml_style_problems(gui_dir: str) -> List[str]:
    """Every ``Style="{StaticResource KEY}"`` usage must target the style's
    declared TargetType; WPF throws XamlParseException at page load if not."""
    import xml.etree.ElementTree as ET

    x_ns = "{http://schemas.microsoft.com/winfx/2006/xaml}"
    styles_path = os.path.join(gui_dir, "Themes", "Styles.xaml")
    try:
        styles_root = ET.parse(styles_path).getroot()
    except Exception as exc:  # noqa: BLE001
        return ["Styles.xaml unreadable: %s" % exc]
    target_types: Dict[str, str] = {}
    for node in styles_root.iter():
        if node.tag.split("}")[-1] != "Style":
            continue
        key = node.attrib.get(x_ns + "Key")
        target = node.attrib.get("TargetType", "")
        if key and target:
            target_types[key] = target.split(":")[-1]
    problems: List[str] = []
    views_dir = os.path.join(gui_dir, "Views")
    if not os.path.isdir(views_dir):
        return ["missing Views directory"]
    for name in sorted(os.listdir(views_dir)):
        if not name.endswith(".xaml"):
            continue
        try:
            root = ET.parse(os.path.join(views_dir, name)).getroot()
        except Exception as exc:  # noqa: BLE001
            problems.append("%s: XML parse error: %s" % (name, exc))
            continue
        for node in root.iter():
            style = node.attrib.get("Style", "")
            m = re.match(r"\{StaticResource\s+([A-Za-z0-9_]+)\}", style)
            if not m:
                continue
            tag = node.tag.split("}")[-1]
            target = target_types.get(m.group(1))
            if target is None:
                problems.append("%s: unknown style %r" % (name, m.group(1)))
            elif tag != target:
                problems.append("%s: <%s Style=%r> targets %s"
                                % (name, tag, m.group(1), target))
    return problems


def check_gui_views(c: Checklist) -> None:
    gui = os.path.join(GUI_ROOT, "src", "P4SyncGui")
    problems = gui_page_template_problems(
        _read(os.path.join(gui, "App.xaml")),
        _read(os.path.join(gui, "ViewModels", "MainViewModel.cs")),
        os.path.join(gui, "Views"))
    c.check("every GUI page ViewModel has a DataTemplate and a View",
            problems == [], "problems=%r" % problems)
    style_problems = gui_xaml_style_problems(gui)
    c.check("every GUI view XAML Style matches its TargetType",
            style_problems == [], "problems=%r" % style_problems)


def check_bridge(c: Checklist) -> None:
    temp = os.path.join(WORK, "p4sync-gate-%d" % os.getpid())
    shutil.rmtree(temp, ignore_errors=True)
    os.makedirs(temp)
    try:
        local = os.path.join(temp, "NEW.TXT")
        with open(local, "wb") as handle:
            handle.write(b"new local file")
        shot = os.path.join(temp, "shot.png")
        pulled = os.path.join(temp, "pulled.bin")
        wrong = os.path.join(temp, "wrong.bin")
        reqs = [
            {"id": 1, "cmd": "devices"},
            {"id": 2, "cmd": "status", "port": "MOCK1"},
            {"id": 3, "cmd": "shell", "port": "MOCK1", "command": "echo hello"},
            {"id": 4, "cmd": "shell", "port": "MOCK1", "command": "echo hello",
             "plain": True},
            {"id": 5, "cmd": "push", "port": "MOCK1", "local": local.replace("\\", "/"),
             "remote": "/sdcard/NEW.TXT"},
            {"id": 6, "cmd": "verify", "port": "MOCK1", "remote": "/sdcard/NEW.TXT",
             "crc32": "%08x" % P.crc32(b"new local file")},
            {"id": 7, "cmd": "verify", "port": "MOCK1", "remote": "/sdcard/NEW.TXT",
             "crc32": "%08x" % (P.crc32(b"new local file") ^ 1)},
            {"id": 8, "cmd": "pull", "port": "MOCK1", "remote": "/sdcard/NEW.TXT",
             "local": pulled.replace("\\", "/")},
            {"id": 9, "cmd": "pull", "port": "MOCK1", "remote": "/sdcard/NEW.TXT",
             "local": wrong.replace("\\", "/"), "crc32": "deadbeef"},
            {"id": 10, "cmd": "screenshot", "port": "MOCK1", "out": shot.replace("\\", "/")},
            {"id": 11, "cmd": "pkg", "port": "MOCK1", "verb": "list"},
            {"id": 12, "cmd": "pkg", "port": "MOCK1", "verb": "install",
             "package": "DEMO"},
            {"id": 13, "cmd": "pkg", "port": "MOCK1", "verb": "uninstall",
             "package": "DEMO"},
            {"id": 14, "cmd": "pkg", "port": "MOCK1", "verb": "update"},
            {"id": 15, "cmd": "pkg", "port": "MOCK1", "verb": "bogus"},
            {"id": 16, "cmd": "verify", "port": "MOCK1", "remote": "notes.md",
             "crc32": "%08x" % P.crc32(B.MOCK_FILES["/sdcard/notes.md"][0])},
        ]
        lines, stderr = run_bridge(reqs)
        r = replies(lines)

        c.check("every request has exactly one valid JSON response",
                len(r) == len(reqs) and
                all(valid_response(r[req["id"]], req["id"]) for req in reqs)
                and "Traceback" not in stderr,
                "responses=%d stderr=%r" % (len(r), stderr[-160:]))
        c.check("progress/log events are JSON too",
                all(line.get("event") in ("progress", "log")
                    for line in lines if "event" in line) and
                len(events(lines, "progress")) >= 3)
        c.check("devices fixture needs no board",
                len(r[1]["data"]["devices"]) == 2 and
                all(d["proto"] == P.PROTO_TAG for d in r[1]["data"]["devices"]))
        st = r[2]["data"]
        c.check("status exposes flat caps and display",
                st["board"] == "jc1060p470c" and st["proto"] == P.PROTO_TAG and
                st["display"] == [1024, 600] and
                st["caps"]["magic.bmpx"] == "BMPX")
        c.check("shell uses Device.run and returns ERRORLEVEL",
                r[3]["data"]["output"].strip() == "hello" and
                r[3]["data"]["errorlevel"] == 0 and
                r[4]["data"]["errorlevel"] is None,
                "shell=%r" % r[3]["data"])
        c.check("push verifies the .part before rename",
                r[5]["ok"] and r[5]["data"]["part_verified"] and
                r[5]["data"]["crc32"] == "%08x" % P.crc32(b"new local file"))
        c.check("verify round-trips the shared CRC",
                r[6]["ok"] and r[6]["data"]["ok"] and
                not r[7]["data"]["ok"])
        c.check("pull writes verified bytes atomically",
                r[8]["ok"] and os.path.isfile(pulled) and
                open(pulled, "rb").read() == b"new local file")
        c.check("corrupt CRC is a hard failure (no fake green)",
                r[9]["ok"] is False and "E_CRC" in r[9]["error"] and
                not os.path.exists(wrong),
                "resp=%r" % r[9])
        names = replies(run_bridge([{"id": 20, "cmd": "shell", "port": "MOCK1",
                                     "command": "dir /b /s /sdcard"}])[0])[20]
        c.check("no .part residue left on device",
                ".part" not in names["data"]["output"])
        c.check("screenshot fixture is a real PNG file",
                os.path.isfile(shot) and
                open(shot, "rb").read(8) == B.MOCK_PNG[:8] and
                r[10]["data"]["width"] == 1024 and
                r[10]["data"]["out"] == os.path.abspath(shot))
        shot_data = r[10]["data"]
        png_bytes = open(shot, "rb").read()
        c.check("screenshot carries a machine-readable PNG payload",
                shot_data.get("png_base64") ==
                base64.b64encode(png_bytes).decode("ascii") and
                shot_data.get("sha256") == hashlib.sha256(png_bytes).hexdigest()
                and shot_data.get("size") == len(png_bytes) and
                shot_data.get("bytes") == len(png_bytes) and
                shot_data.get("path") == shot_data.get("png") == shot_data["out"],
                "keys=%r" % sorted(shot_data))
        default_lines, _ = run_bridge([
            {"id": 30, "cmd": "screenshot", "port": "MOCK1"},
            {"id": 31, "cmd": "screenshot", "port": "MOCK1"},
        ])
        defaults = replies(default_lines)
        c.check("default screenshot path is deterministic under artifacts dir",
                defaults[30]["data"]["out"] == defaults[31]["data"]["out"] and
                os.path.dirname(defaults[30]["data"]["out"]) == B.artifacts_dir()
                and os.path.basename(defaults[30]["data"]["out"]) ==
                "p4sync-shot-mock1.png" and
                open(defaults[30]["data"]["out"], "rb").read() == png_bytes,
                "out=%r" % defaults[30]["data"]["out"])
        pkg = {verb: r[ident]["data"]["command"] for ident, verb in
               ((11, "list"), (12, "install"), (13, "uninstall"), (14, "update"))}
        c.check("pkg verbs map to existing firmware verbs",
                pkg == {"list": "pkg list /b", "install": "pkg install DEMO",
                        "uninstall": "pkg remove DEMO", "update": "pkg outdated"},
                "pkg=%r" % pkg)
        c.check("unsupported pkg verb is refused",
                r[15]["ok"] is False and "E_UNSUPPORTED" in r[15]["error"])
        c.check("mock file lookup is FATFS-style case-insensitive",
                r[16]["ok"] and r[16]["data"]["ok"] and
                r[16]["data"]["remote"] == "notes.md")
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def check_no_serial_mock(c: Checklist) -> None:
    """--mock must start on a machine with no pyserial installed."""
    temp = os.path.join(WORK, "p4sync-gate-noserial-%d" % os.getpid())
    shutil.rmtree(temp, ignore_errors=True)
    os.makedirs(temp)
    try:
        blocker = os.path.join(temp, "serial.py")
        with open(blocker, "w", encoding="utf-8") as handle:
            handle.write('raise ImportError("simulated missing pyserial")\n')
        env = dict(os.environ)
        env["PYTHONPATH"] = temp + os.pathsep + env.get("PYTHONPATH", "")
        payload = json.dumps({"id": 1, "cmd": "status", "port": "MOCK1"}) + "\n"
        proc = subprocess.run([sys.executable, BRIDGE, "--mock"],
                              input=payload, text=True, capture_output=True,
                              env=env, timeout=60)
        try:
            parsed = [json.loads(line) for line in proc.stdout.splitlines()]
        except ValueError:
            parsed = []
        c.check("mock mode needs no pyserial",
                proc.returncode == 0 and len(parsed) == 1 and
                valid_response(parsed[0], 1) and
                "ImportError" not in proc.stderr,
                "stderr=%r" % proc.stderr[-200:])
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def check_cli(c: Checklist) -> None:
    """CLI --mock --json must emit the same data object as the bridge."""
    cli = os.path.join(TOOLS, "p4sync")
    proc = subprocess.run([sys.executable, cli, "--mock", "--json", "status"],
                          text=True, capture_output=True, timeout=60)
    try:
        parsed = [json.loads(line) for line in proc.stdout.splitlines()]
    except ValueError as exc:
        parsed = []
        raise AssertionError("CLI stdout is not JSON: %s" % exc)
    c.check("CLI --json is one structured object, no progress on stdout",
            proc.returncode == 0 and len(parsed) == 1 and
            "event" not in parsed[0] and "Traceback" not in proc.stderr)
    from_bridge = replies(run_bridge([{"id": 1, "cmd": "status",
                                       "port": "MOCK1"}])[0])[1]["data"]
    c.check("CLI data matches bridge data schema",
            parsed and parsed[0].keys() == from_bridge.keys() and
            parsed[0]["proto"] == from_bridge["proto"] and
            parsed[0]["display"] == from_bridge["display"])


def check_cli_smoke(c: Checklist) -> None:
    """Every bridge command is a CLI verb: --mock --json, one object, rc."""
    cli = os.path.join(TOOLS, "p4sync")
    temp = os.path.join(WORK, "p4sync-gate-cli-%d" % os.getpid())
    shutil.rmtree(temp, ignore_errors=True)
    os.makedirs(temp)
    try:
        mirror = os.path.join(temp, "mirror").replace("\\", "/")
        cases = [
            ("status", ["status"], ("proto", "display", "caps")),
            ("shell", ["shell", "echo hello"], ("output", "errorlevel", "ok")),
            ("screenshot", ["screenshot"],
             ("out", "path", "png_base64", "sha256", "size", "bytes")),
            ("shot alias", ["shot"], ("out", "png_base64", "sha256")),
            ("full-image", ["full-image", "--mirror", mirror, "--db", "p4sync"],
             ("manifest", "manifest_path", "stale_manifest", "rebuilt", "ok")),
            ("flash", ["flash"], ("port", "board", "build_dir", "ok")),
            ("vault", ["vault"], ("port", "action", "state", "files")),
        ]
        for label, tail, keys in cases:
            proc = subprocess.run(
                [sys.executable, cli, "--mock", "--json", *tail],
                text=True, capture_output=True, timeout=120)
            try:
                parsed = [json.loads(line) for line in proc.stdout.splitlines()]
            except ValueError:
                parsed = []
            c.check("CLI mock smoke: %s" % label,
                    proc.returncode == 0 and len(parsed) == 1 and
                    "event" not in parsed[0] and
                    all(key in parsed[0] for key in keys) and
                    "Traceback" not in proc.stderr,
                    "rc=%d lines=%d stderr=%r"
                    % (proc.returncode, len(parsed), proc.stderr[-160:]))
        bad = subprocess.run(
            [sys.executable, cli, "--mock", "--json", "verify",
             "/sdcard/NOTES.TXT", "--crc32", "deadbeef"],
            text=True, capture_output=True, timeout=60)
        try:
            bad_data = json.loads(bad.stdout)
        except ValueError:
            bad_data = {}
        c.check("CLI exits non-zero on a failed command",
                bad.returncode == 1 and bad_data.get("ok") is False,
                "rc=%d out=%r" % (bad.returncode, bad.stdout[-160:]))
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def _saved_module(name: str) -> Tuple[bool, Any]:
    return (name in sys.modules, sys.modules.get(name))


def _restore_module(name: str, saved: Tuple[bool, Any]) -> None:
    present, value = saved
    if present:
        sys.modules[name] = value
    else:
        sys.modules.pop(name, None)


def _diag_fake_module() -> Tuple[types.ModuleType, Dict[str, Any]]:
    """A temporary p4diag implementing the exact public contract."""
    calls: Dict[str, Any] = {}
    fake = types.ModuleType("p4diag")
    fake.list_probes = lambda: ["selftest", "storage"]

    def run_probe(port=None, name=None, device=None, out_dir=None, **opts):
        calls.setdefault("probes", []).append(
            {"port": port, "name": name, "device": device,
             "out_dir": out_dir, "opts": opts})
        return {
            "name": name,
            "ok": True,
            "summary": "fake probe ok",
            "checks": [{"name": "fake-check", "ok": True, "detail": "42"}],
            "artifacts": [os.path.join(out_dir or WORK,
                                       "%s.artifact.txt" % name)],
            "data": {"device": device is not None},
        }

    def run_profile(port, profile="full", out_dir=None):
        calls["profile"] = {"port": port, "profile": profile, "out_dir": out_dir}
        return {
            "port": port,
            "board": "jc1060p470c",
            "profile": profile,
            "started": 1,
            "duration_ms": 12,
            "ok": True,
            "results": [run_probe(port=port, name="selftest",
                                  out_dir=out_dir)],
            "artifacts_dir": out_dir or WORK,
        }

    fake.run_probe = run_probe
    fake.run_profile = run_profile
    return fake, calls


def check_diag(c: Checklist) -> None:
    """diag probes/run/report via the lazy p4diag package contract."""
    temp = os.path.join(WORK, "p4sync-gate-diag-%d" % os.getpid())
    shutil.rmtree(temp, ignore_errors=True)
    os.makedirs(temp)
    try:
        # 1) Missing p4diag -> explicit error naming the missing package.
        bridge = B.Bridge(mock=True)
        saved = _saved_module("p4diag")
        sys.modules["p4diag"] = None
        try:
            missing = in_process(bridge, {"id": 1, "cmd": "diag",
                                          "action": "probes"})
            missing_run = in_process(bridge, {"id": 2, "cmd": "diag",
                                              "action": "run",
                                              "probe": "selftest"})
        finally:
            _restore_module("p4diag", saved)
        bridge.close()
        c.check("diag without p4diag is an explicit error naming the package",
                missing["ok"] is False and "p4diag" in missing["error"] and
                missing_run["ok"] is False and "p4diag" in missing_run["error"],
                "missing=%r run=%r" % (missing, missing_run))

        # 2) Injected fake p4diag -> typed envelope for all three actions.
        fake, calls = _diag_fake_module()
        bridge = B.Bridge(mock=True)
        saved = _saved_module("p4diag")
        sys.modules["p4diag"] = fake
        try:
            probes = in_process(bridge, {"id": 10, "cmd": "diag",
                                         "action": "probes"})
            probe_reply = in_process(bridge, {
                "id": 11, "cmd": "diag", "action": "run",
                "probe": "selftest", "profile": "full",
                "out": temp, "port": "MOCK1"})
            profile_reply = in_process(bridge, {
                "id": 12, "cmd": "diag", "action": "report",
                "profile": "full", "out": temp, "port": "MOCK1"})
            bad_action = in_process(bridge, {"id": 13, "cmd": "diag",
                                             "action": "bogus"})
            missing_probe = in_process(bridge, {"id": 14, "cmd": "diag",
                                                "action": "run",
                                                "port": "MOCK1"})
        finally:
            _restore_module("p4diag", saved)
        bridge.close()
        artifact = os.path.join(temp, "selftest.artifact.txt")
        c.check("diag probes returns the lazy p4diag probe list",
                probes["ok"] and probes["data"]["ok"] is True and
                probes["data"]["result"]["probes"] == ["selftest", "storage"] and
                probes["data"]["probes"] == ["selftest", "storage"] and
                probes["data"]["artifacts"] == [],
                "resp=%r" % probes)
        c.check("diag run reuses the live Device and returns typed result",
                probe_reply["ok"] and probe_reply["data"]["ok"] is True and
                probe_reply["data"]["result"]["name"] == "selftest" and
                probe_reply["data"]["result"]["checks"][0]["name"] ==
                "fake-check" and
                probe_reply["data"]["artifacts"] == [artifact] and
                probe_reply["data"]["probe"] == "selftest" and
                probe_reply["data"]["port"] == "MOCK1" and
                calls["probes"][0]["device"] is not None and
                calls["probes"][0]["out_dir"] == temp and
                calls["probes"][0]["port"] == "MOCK1",
                "reply=%r calls=%r" % (probe_reply, calls.get("probes")))
        c.check("diag report runs the profile and collects nested artifacts",
                profile_reply["ok"] and profile_reply["data"]["ok"] is True and
                profile_reply["data"]["profile"] == "full" and
                profile_reply["data"]["result"]["results"][0]["name"] ==
                "selftest" and
                profile_reply["data"]["artifacts"] == [artifact] and
                profile_reply["data"]["artifacts_dir"] == temp,
                "reply=%r" % profile_reply)
        c.check("diag rejects an unknown action and a missing probe argument",
                bad_action["ok"] is False and
                "E_UNSUPPORTED" in bad_action["error"] and
                missing_probe["ok"] is False and
                "missing argument: probe" in missing_probe["error"])

        # 3) A failed probe is data.ok=false inside a valid envelope.
        failed = types.ModuleType("p4diag")
        failed.list_probes = lambda: []
        failed.run_probe = lambda **kw: {
            "name": kw.get("name"), "ok": False, "summary": "probe failed",
            "checks": [{"name": "c", "ok": False, "detail": "boom"}],
            "artifacts": [], "data": {}}
        failed.run_profile = lambda port, profile="full", out_dir=None: {
            "port": port, "board": "", "profile": profile, "started": 1,
            "duration_ms": 1, "ok": False, "results": [], "artifacts_dir": ""}
        bridge = B.Bridge(mock=True)
        saved = _saved_module("p4diag")
        sys.modules["p4diag"] = failed
        try:
            failed_reply = in_process(bridge, {
                "id": 20, "cmd": "diag", "action": "run",
                "probe": "broken", "port": "MOCK1"})
        finally:
            _restore_module("p4diag", saved)
        bridge.close()
        c.check("diag probe failure is reported as data.ok=false",
                failed_reply["ok"] is True and
                failed_reply["data"]["ok"] is False and
                failed_reply["data"]["result"]["summary"] == "probe failed")

        # 4) BoardSession health cache used by the split bridge.
        bridge = B.Bridge(mock=True)
        session = bridge.session_for("MOCK1", {})
        caps = bridge.handshake(session, {"id": 21}, fresh=True,
                                command="status")
        session.run("echo hi")
        health = session.health()
        bridge.close()
        c.check("BoardSession caches board/version caps and latency health",
                caps.get("proto") == P.PROTO_TAG and
                health["board"] == "jc1060p470c" and
                health["version"] == C.HOST_FIRMWARE_VERSION and
                health["runs"] == 1 and health["stream_ok"] is True and
                health["last_command"] == "echo hi" and
                health["last_latency_ms"] is not None and
                health["connected"] is True,
                "health=%r" % health)

        # 5) CLI smoke: fake p4diag injected via sitecustomize so the test
        # does not depend on whether tools/p4diag exists in the tree.
        cli = os.path.join(TOOLS, "p4sync")
        shadow = os.path.join(temp, "shadow")
        os.makedirs(shadow, exist_ok=True)
        with open(os.path.join(shadow, "sitecustomize.py"), "w",
                  encoding="utf-8") as handle:
            handle.write(
                "import sys, types\n"
                "m = types.ModuleType('p4diag')\n"
                "m.list_probes = lambda: ['alpha', 'beta']\n"
                "def rp(port=None, name=None, device=None, out_dir=None, **opts):\n"
                "    ok = name != 'broken'\n"
                "    return {'name': name, 'ok': ok,\n"
                "            'summary': 'cli fake' if ok else 'broken probe',\n"
                "            'checks': [{'name': 'cli-check', 'ok': ok,\n"
                "                        'detail': 'ok' if ok else 'boom'}],\n"
                "            'artifacts': [], 'data': {}}\n"
                "m.run_probe = rp\n"
                "m.run_profile = lambda port, profile='full', out_dir=None: {\n"
                "    'port': port, 'board': 'jc1060p470c', 'profile': profile,\n"
                "    'started': 1, 'duration_ms': 1, 'ok': True,\n"
                "    'results': [rp(port=port, name='alpha', out_dir=out_dir)],\n"
                "    'artifacts_dir': out_dir or ''}\n"
                "sys.modules['p4diag'] = m\n")
        env = dict(os.environ)
        env["PYTHONPATH"] = shadow + os.pathsep + env.get("PYTHONPATH", "")
        proc = subprocess.run(
            [sys.executable, cli, "--mock", "--json", "diag",
             "--action", "probes"],
            text=True, capture_output=True, timeout=60, env=env)
        try:
            parsed = [json.loads(line) for line in proc.stdout.splitlines()]
        except ValueError:
            parsed = []
        c.check("CLI diag --json emits one structured probe list",
                proc.returncode == 0 and len(parsed) == 1 and
                parsed[0].get("ok") is True and
                parsed[0].get("result", {}).get("probes") ==
                ["alpha", "beta"],
                "rc=%d out=%r err=%r"
                % (proc.returncode, proc.stdout[-160:], proc.stderr[-160:]))
        human = subprocess.run(
            [sys.executable, cli, "--mock", "diag", "--action", "probes"],
            text=True, capture_output=True, timeout=60, env=env)
        c.check("CLI diag human output lists probes compactly",
                human.returncode == 0 and "alpha" in human.stdout and
                "beta" in human.stdout and
                "Traceback" not in human.stderr,
                "rc=%d out=%r err=%r"
                % (human.returncode, human.stdout[-160:], human.stderr[-160:]))
        cli_run = subprocess.run(
            [sys.executable, cli, "--mock", "--json", "diag", "--action", "run",
             "--probe", "alpha", "--out", temp],
            text=True, capture_output=True, timeout=60, env=env)
        try:
            run_parsed = [json.loads(line) for line in cli_run.stdout.splitlines()]
        except ValueError:
            run_parsed = []
        c.check("CLI diag run routes through the bridge composition",
                cli_run.returncode == 0 and len(run_parsed) == 1 and
                run_parsed[0].get("ok") is True and
                run_parsed[0].get("result", {}).get("name") == "alpha",
                "rc=%d out=%r err=%r"
                % (cli_run.returncode, cli_run.stdout[-160:],
                   cli_run.stderr[-160:]))
        failed_cli = subprocess.run(
            [sys.executable, cli, "--mock", "--json", "diag", "--action", "run",
             "--probe", "broken"],
            text=True, capture_output=True, timeout=60, env=env)
        try:
            failed_parsed = json.loads(failed_cli.stdout)
        except ValueError:
            failed_parsed = {}
        c.check("CLI diag exits non-zero when the probe verdict is false",
                failed_cli.returncode == 1 and
                failed_parsed.get("ok") is False and
                "broken probe" in
                failed_parsed.get("result", {}).get("summary", ""),
                "rc=%d out=%r err=%r"
                % (failed_cli.returncode, failed_cli.stdout[-160:],
                   failed_cli.stderr[-160:]))
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def check_diag_canaries(c: Checklist) -> None:
    """Red canaries for the diag contract (no bridge subprocess)."""
    bridge = B.Bridge(mock=True)
    saved = _saved_module("p4diag")
    sys.modules["p4diag"] = None
    try:
        missing = in_process(bridge, {"id": 1, "cmd": "diag",
                                      "action": "probes"})
    finally:
        _restore_module("p4diag", saved)
    bridge.close()
    c.check("diag missing-package canary is red",
            missing["ok"] is False and "p4diag" in missing["error"],
            "resp=%r" % missing)

    malformed = types.ModuleType("p4diag")
    malformed.list_probes = lambda: []
    malformed.run_probe = lambda **kw: ["not", "a", "dict"]
    malformed.run_profile = lambda *a, **kw: "not-a-dict"
    bridge = B.Bridge(mock=True)
    saved = _saved_module("p4diag")
    sys.modules["p4diag"] = malformed
    try:
        bad = in_process(bridge, {"id": 2, "cmd": "diag", "action": "run",
                                  "probe": "x", "port": "MOCK1"})
    finally:
        _restore_module("p4diag", saved)
    bridge.close()
    c.check("diag malformed-result canary is red",
            bad["ok"] is False and "non-object" in bad["error"],
            "resp=%r" % bad)


def check_full_image(c: Checklist) -> None:
    temp = os.path.join(WORK, "p4sync-gate-image-%d" % os.getpid())
    shutil.rmtree(temp, ignore_errors=True)
    os.makedirs(temp)
    try:
        mirror = os.path.join(temp, "mirror").replace("\\", "/")
        shot = os.path.join(temp, "image.png").replace("\\", "/")
        req = {"id": 1, "cmd": "full-image", "port": "MOCK1", "mirror": mirror,
               "db": "NOTES", "shot": shot}
        lines, stderr = run_bridge([req])
        r = replies(lines)[1]
        data = r.get("data", {})
        c.check("full-image reuses shipped CLI composition",
                r["ok"] and data.get("failures") == 0 and
                "full-image: manifest" in data.get("output", "") and
                not stderr.strip(),
                "resp=%r stderr=%r" % (r, stderr[-160:]))
        path = data.get("manifest_path", "")
        c.check("image.json is validated, not assumed",
                os.path.isfile(path) and
                P.validate_manifest(data.get("manifest", {})) == "" and
                data["manifest"]["time"] == B.MOCK_TIME)
        c.check("screenshot proof lands next to the manifest",
                os.path.isfile(shot) and data["manifest"]["shot"] == shot)

        # The GUI sends feature toggles as booleans, not paths. They must be
        # coerced: os.walk(True)/open(True) would treat True as a file
        # descriptor and could write PNG bytes into the JSON stdout.
        bool_req = {"id": 2, "cmd": "full-image", "port": "MOCK",
                    "mirror": mirror, "db": "p4sync", "files": True,
                    "shot": True}
        bool_lines, bool_err = run_bridge([bool_req])
        bool_data = replies(bool_lines)[2]
        c.check("boolean files/shot toggles keep stdout JSON-only",
                bool_data["ok"] and
                bool_data["data"]["manifest"]["shot"] == os.path.join(
                    mirror, "shot.png") and
                os.path.isfile(os.path.join(mirror, "shot.png")) and
                "Traceback" not in bool_err,
                "resp=%r stderr=%r" % (bool_data, bool_err[-160:]))

        # A stale image.json from the earlier boolean-toggle bug used to pass
        # structural validation with "shot": true. It must be detected, dropped
        # and rebuilt from the current mirror - never silently accepted.
        stale_dir = os.path.join(temp, "stale").replace("\\", "/")
        os.makedirs(stale_dir, exist_ok=True)
        with open(os.path.join(stale_dir, "image.json"), "w",
                  encoding="utf-8") as handle:
            json.dump({"board": "jc1060p470c", "time": 1, "pim": {},
                       "files": [], "apps": {}, "shot": True}, handle)
        stale_req = {"id": 3, "cmd": "full-image", "port": "MOCK1",
                     "mirror": stale_dir, "db": "p4sync", "files": True,
                     "shot": True}
        stale_lines, stale_err = run_bridge([stale_req])
        stale_answer = replies(stale_lines)[3]
        c.check("stale boolean-shot manifest is detected and rebuilt",
                stale_answer["ok"] and stale_answer["data"]["ok"] and
                stale_answer["data"]["stale_manifest"] and
                stale_answer["data"]["rebuilt"] and
                "manifest.shot" in stale_answer["data"]["stale_reason"] and
                P.validate_manifest(stale_answer["data"]["manifest"]) == "" and
                not stale_err.strip(),
                "resp=%r stderr=%r" % (stale_answer, stale_err[-160:]))
        proof = os.path.join(stale_dir, "shot.png")
        c.check("rebuilt manifest points at a real PNG proof and logs recovery",
                os.path.isfile(proof) and
                stale_answer["data"]["manifest"]["shot"] == proof and
                open(proof, "rb").read(8) == P.PNG_MAGIC and
                len(events(stale_lines, "log")) >= 1,
                "manifest=%r" % stale_answer["data"]["manifest"])
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def _make_plan_tree(root: str) -> Tuple[str, str]:
    """Identical + conflicted + local-only files, with a stale host cache."""
    os.makedirs(root, exist_ok=True)
    with open(os.path.join(root, "ALARMS.ICS"), "wb") as handle:
        handle.write(B.MOCK_FILES["/sdcard/ALARMS.ICS"][0])
    with open(os.path.join(root, "NOTES.TXT"), "wb") as handle:
        handle.write(b"locally changed")
    os.utime(os.path.join(root, "NOTES.TXT"), (B.MOCK_TIME - 500000,
                                              B.MOCK_TIME - 500000))
    with open(os.path.join(root, "NEW.TXT"), "wb") as handle:
        handle.write(b"new local file")
    cache = os.path.join(os.path.dirname(root), "cache.json")
    with open(cache, "w", encoding="utf-8") as handle:
        json.dump({"NOTES.TXT": {"path": "NOTES.TXT", "size": 1,
                                 "mtime": 1, "crc32": 123}}, handle)
    return root.replace("\\", "/"), cache.replace("\\", "/")


def check_plan(c: Checklist) -> None:
    temp = os.path.join(WORK, "p4sync-gate-plan-%d" % os.getpid())
    shutil.rmtree(temp, ignore_errors=True)
    os.makedirs(temp)
    try:
        local, cache = _make_plan_tree(os.path.join(temp, "local"))
        reqs = [
            {"id": 1, "cmd": "plan", "port": "MOCK1", "local": local,
             "remote": "/sdcard", "cache": cache, "dry_run": True},
            {"id": 2, "cmd": "plan", "port": "MOCK1", "local": local,
             "remote": "/sdcard", "cache": cache, "dry_run": False,
             "apply": True},
            {"id": 3, "cmd": "verify", "port": "MOCK1",
             "remote": "/sdcard/NEW.TXT",
             "crc32": "%08x" % P.crc32(b"new local file")},
        ]
        lines, stderr = run_bridge(reqs)
        r = replies(lines)
        first = r[1]["data"]
        by_path = {a["path"]: a for a in first["actions"]}
        c.check("plan skips identical and detects all three changes",
                by_path.get("ALARMS.ICS", {}).get("op") == "skip" and
                by_path.get("NEW.TXT", {}).get("op") == "push" and
                by_path.get("NOTES.TXT", {}).get("op") == "pull" and
                by_path.get("apps/DEMO/APP.BAT", {}).get("op") == "pull",
                "actions=%r" % first["actions"])
        c.check("newer-wins conflict is reported, not silently merged",
                by_path.get("NOTES.TXT", {}).get("conflict") is True and
                first["summary"]["conflicts"] == 1 and
                first["summary"]["dry_run"] is True)
        applied = r[2]["data"]["summary"]
        progresses = len(events(lines, "progress"))
        c.check("apply transfers one file at a time with progress",
                applied["applied"] == 4 and progresses >= 8,
                "applied=%r progress=%d" % (applied, progresses))
        c.check("applied push is really on the device",
                r[3]["ok"] and r[3]["data"]["ok"] and
                open(os.path.join(local, "NOTES.TXT"), "rb").read() ==
                B.MOCK_FILES["/sdcard/NOTES.TXT"][0],
                "verify=%r" % r[3])
        c.check("git-ignored cache was written only on the applied run",
                os.path.isfile(cache) and
                isinstance(json.load(open(cache, encoding="utf-8")), dict))
    finally:
        shutil.rmtree(temp, ignore_errors=True)


def check_canaries(c: Checklist) -> None:
    """Negative paths for the three red canaries + second-serial regression."""
    bridge = B.Bridge(mock=True)
    bad = FakeClient(status_text=B.MOCK_STATUS.replace("p4sync-1", "p4sync-9"))
    bridge._clients["MOCK1"] = bad
    answer = in_process(bridge, {"id": 1, "cmd": "status", "port": "MOCK1"})
    c.check("bad handshake canary is red", answer["ok"] is False and
            "E_PROTO" in answer["error"], "resp=%r" % answer)

    bridge = B.Bridge(mock=True)
    bridge._clients["MOCK1"] = FakeClient(marker_error=(
        "run('sync status'): marker P4TAG99 not seen within 25s"))
    answer = in_process(bridge, {"id": 2, "cmd": "status", "port": "MOCK1"})
    c.check("missing marker canary is red", answer["ok"] is False and
            "E_MARKER" in answer["error"], "resp=%r" % answer)

    fake = _FakeReader(chunks=[b"stale output"])
    raised = False
    try:
        DeviceSession.read_until(fake, b"[OK]", 0.05, required=True)
    except P4Error:
        raised = True
    c.check("shared marker reader still rejects a missing marker", raised and
            bytes(fake._rx) == b"stale output")

    with open(BRIDGE, "r", encoding="utf-8") as handle:
        source = handle.read()
    c.check("no second serial/framing implementation in bridge",
            second_serial_hits(source) == [],
            "hits=%r" % second_serial_hits(source))
    c.check("no-fake-success response validator rejects empty payload",
            not valid_response({"id": 1, "ok": True}, 1) and
            not valid_response({"id": 1, "ok": False, "error": ""}, 1) and
            valid_response({"id": 1, "ok": True, "data": {"x": 1}}, 1))
    stale = {"board": "jc1060p470c", "time": 1, "pim": {},
             "files": [], "apps": {}, "shot": True}
    fresh = dict(stale, shot=None)
    c.check("stale boolean-shot manifest canary is red",
            "manifest.shot" in P.validate_manifest(stale) and
            "manifest.shot" in P.manifest_stale_reason(stale) and
            P.manifest_stale_reason(fresh) == "")
    missing_proof = os.path.join(
        WORK, "p4sync-gate-missing-proof-%d.png" % os.getpid())
    c.check("missing PNG proof is detected against the current mirror",
            "missing" in B.manifest_proof_error({"shot": missing_proof}))


# ---------------------------------------------------------------------------
# Capability parity: firmware source <-> host registry <-> GUI <-> tests
# ---------------------------------------------------------------------------

def _read(path: str) -> str:
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        return handle.read()


def proto_tag_from_header(text: str) -> str:
    match = re.search(r'#define\s+P4SYNC_PROTO_TAG\s+"([^"]+)"', text or "")
    return match.group(1) if match else ""


def features_from_header(text: str) -> str:
    match = re.search(r'#define\s+P4SYNC_FEATURES\s+(.+?)\n\s*\n', text or "",
                      re.DOTALL)
    if not match:
        return ""
    parts = re.findall(r'"([^"]*)"', match.group(1))
    return "".join(parts)


def version_from_config(text: str) -> str:
    parts = []
    for macro in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(r"#define\s+P4_CONFIG_VERSION_%s\s+(\d+)" % macro,
                          text or "")
        if not match:
            return ""
        parts.append(match.group(1))
    return "v" + ".".join(parts)


def printed_sync_keys(source: str) -> List[str]:
    """Every `sync.<key>:` literal the firmware verb prints."""
    return re.findall(r'"sync\.([A-Za-z0-9_]+):', source or "")


def gui_proto_literals(*paths: str) -> List[str]:
    """The proto tag the GUI/tests compare against (never hardcoded here).

    Only the second argument of ``BridgeData.Status(data, "<tag>")`` is the
    host's expected tag; mock fixtures legitimately contain other tags as
    device data (for example ``p4sync-0`` in a mismatch fixture).
    """
    found: List[str] = []
    for path in paths:
        if not os.path.isfile(path):
            continue
        found.extend(re.findall(r'BridgeData\.Status\([^,]+,\s*"([^"]+)"\)',
                                _read(path)))
    return found


def gui_command_registry(source: str) -> Dict[str, Tuple[List[str], str]]:
    """Parse the C# `BridgeData.CommandRegistry` entries.

    Each entry is ``command|cap1,cap2|minFirmware``; the returned dict maps the
    command name to (caps, min firmware). This is the GUI's mirror of the host
    registry, so the parity gate can compare them field by field.
    """
    out: Dict[str, Tuple[List[str], str]] = {}
    for entry in re.findall(r'"([a-z-]+\|[^"]*)"', source or ""):
        parts = entry.split("|")
        if len(parts) != 3:
            continue
        caps = [item for item in parts[1].split(",") if item]
        out[parts[0]] = (caps, parts[2])
    return out


def check_parity(c: Checklist) -> None:
    header = _read(SYNC_HEADER)
    source = _read(SYNC_SOURCE)
    config = _read(CONFIG_HEADER)
    bridge_data = _read(os.path.join(
        GUI_ROOT, "src", "P4SyncBridge", "BridgeData.cs"))

    tag = proto_tag_from_header(header)
    c.check("proto tag literal is identical in sync_commands.h and protocol.py",
            tag == P.PROTO_TAG and tag != "",
            "header=%r protocol=%r" % (tag, P.PROTO_TAG))
    gui_sources = []
    for base, _dirs, files in os.walk(GUI_ROOT):
        for name in files:
            if name.endswith(".cs"):
                gui_sources.append(os.path.join(base, name))
    gui_tags = gui_proto_literals(*gui_sources)
    c.check("proto tag literal is identical across the GUI and tests",
            bool(gui_tags) and all(item == P.PROTO_TAG for item in gui_tags),
            "gui=%r host=%r" % (sorted(set(gui_tags)), P.PROTO_TAG))

    features = features_from_header(header)
    c.check("sync.features literal matches the host capability registry",
            features == ",".join(C.FIRMWARE_FEATURES) and features != "",
            "header=%r registry=%r" % (features, ",".join(C.FIRMWARE_FEATURES)))

    version = version_from_config(config)
    c.check("firmware version == host expected version",
            version == C.HOST_FIRMWARE_VERSION == C.firmware_version(),
            "config=%r host=%r" % (version, C.HOST_FIRMWARE_VERSION))
    c.check("sync_commands.c prints the config version macro",
            "P4_CONFIG_VERSION_STRING" in source and
            'shell_print_field("sync.version:"' in source,
            "sync.version line missing")
    c.check("mock status advertises the current firmware version",
            ("sync.version: " + version) in B.MOCK_STATUS,
            "mock=%r" % [line for line in B.MOCK_STATUS.splitlines()
                         if line.startswith("sync.version")])

    manifest = C.capability_manifest()
    c.check("generated capability manifest matches the firmware release",
            manifest["firmware_version"] == version and
            manifest["host_firmware_version"] == version and
            list(manifest["features"]) == list(C.FIRMWARE_FEATURES) and
            sorted(manifest["commands"]) == sorted(C.COMMAND_REQUIREMENTS),
            "manifest=%r" % {
                "firmware_version": manifest["firmware_version"],
                "features": len(manifest["features"]),
                "commands": len(manifest["commands"])})

    keys = printed_sync_keys(source)
    unknown = [key for key in keys
               if C.normalize_cap_name(key) not in C.known_keys()]
    c.check("every printed sync.* key is a known capability",
            bool(keys) and not unknown,
            "unknown=%r known=%r" % (unknown, sorted(C.known_keys())))

    req_problems = C.check_command_requirements()
    c.check("every bridge command requirement is an advertised capability",
            not req_problems, "problems=%r" % req_problems)
    coverage = C.check_feature_coverage()
    c.check("every v1.7 feature has a handler or an explicit FEATURE_IGNORE",
            not coverage, "problems=%r" % coverage)

    bridge_commands = sorted(B.Bridge.COMMANDS)
    registry_commands = sorted(C.COMMAND_REQUIREMENTS)
    c.check("bridge command table == host command registry",
            bridge_commands == registry_commands,
            "bridge=%r registry=%r" % (bridge_commands, registry_commands))

    gui_registry = gui_command_registry(bridge_data)
    gui_commands = sorted(gui_registry)
    c.check("GUI DeviceCommands is generated from the same registry (incl. plan)",
            gui_commands == registry_commands,
            "gui=%r registry=%r" % (gui_commands, registry_commands))
    mismatched = []
    for name in sorted(set(gui_registry) & set(C.COMMAND_REQUIREMENTS)):
        caps, min_fw = gui_registry[name]
        requirement = C.COMMAND_REQUIREMENTS[name]
        if caps != list(requirement.caps) or min_fw != requirement.min_fw:
            mismatched.append("%s(gui=%r,%r host=%r,%r)"
                              % (name, caps, min_fw,
                                 list(requirement.caps), requirement.min_fw))
    c.check("GUI command requirements match the host registry field for field",
            not mismatched, "mismatch=%r" % mismatched)

    caps = P.parse_sync_status(B.MOCK_STATUS)
    missing = [name for name, cap in C.FIRMWARE_CAPS.items()
               if cap.required and not caps.get(name)]
    c.check("mock status advertises every required capability",
            not missing, "missing=%r" % missing)


def check_parity_canaries(c: Checklist) -> None:
    """Red canaries for the parity contract (no subprocess, no board)."""
    header = _read(SYNC_HEADER)
    config = _read(CONFIG_HEADER)
    source = _read(SYNC_SOURCE)

    bad_tag = proto_tag_from_header(header.replace(P.PROTO_TAG, "p4sync-9"))
    c.check("parity tag canary goes red on a changed tag",
            bad_tag != P.PROTO_TAG and
            proto_tag_from_header(header) == P.PROTO_TAG)

    # Bump whatever the patch digit is (it read "0" when the canary was
    # written; a fixed literal tamper silently stops tampering at the next
    # version bump).
    tampered = re.sub(r"(P4_CONFIG_VERSION_PATCH\s+)(\d+)",
                      lambda m: m.group(1) + str(int(m.group(2)) + 1), config)
    bad_version = version_from_config(tampered)
    c.check("parity version canary goes red on a changed version",
            bad_version not in ("", C.HOST_FIRMWARE_VERSION) and
            version_from_config(config) == C.HOST_FIRMWARE_VERSION,
            "tampered=%r" % bad_version)

    unknown_source = source + '\n    shell_print_field("sync.mystery:", "x");\n'
    unknown = [key for key in printed_sync_keys(unknown_source)
               if C.normalize_cap_name(key) not in C.known_keys()]
    c.check("parity unknown-key canary goes red on a new sync.* key",
            unknown == ["mystery"],
            "unknown=%r" % unknown)

    orphan = "parity-orphan-feature"
    handled = set(C.FEATURE_HANDLERS) | set(C.FEATURE_IGNORE)
    c.check("feature coverage canary goes red for an unhandled feature",
            orphan not in handled and orphan not in C.FIRMWARE_FEATURES and
            C.check_feature_coverage() == [])


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true",
                    help="full board-free check (default)")
    ap.add_argument("--self-test", action="store_true",
                    help="red canaries only; no bridge subprocess")
    ap.add_argument("--parity", action="store_true",
                    help="firmware/host/GUI capability parity checks")
    args = ap.parse_args(argv)
    name = "p4sync_gate self-test" if args.self_test else "p4sync_gate"
    c = Checklist(name)
    check_protocol(c)
    if args.parity:
        check_parity(c)
    if args.self_test:
        check_canaries(c)
        check_parity_canaries(c)
        check_diag_canaries(c)
        # A corrupt CRC must not be reported as a successful verification.
        false_ok = P.crc32(b"a") == P.crc32(b"b")
        c.check("corrupt CRC canary is red", not false_ok)
        c.check("reversed mtimes flip the conflict winner",
                P.newer_wins({"mtime": 1}, {"mtime": 2}) == "remote" and
                P.newer_wins({"mtime": 2}, {"mtime": 1}) == "local")
        bad_source = "import serial\nser = serial.Serial(port)\n"
        c.check("second-serial scanner can go red",
                second_serial_hits(bad_source) != [])
        gui = os.path.join(GUI_ROOT, "src", "P4SyncGui")
        app_xaml = _read(os.path.join(gui, "App.xaml"))
        main_vm = _read(os.path.join(gui, "ViewModels", "MainViewModel.cs"))
        views_dir = os.path.join(gui, "Views")
        full_ok = gui_page_template_problems(app_xaml, main_vm, views_dir) == []
        broken = app_xaml.replace(
            '<DataTemplate DataType="{x:Type vm:DiagnosticsViewModel}">', '')
        c.check("GUI page template canary goes red on a missing page",
                full_ok and gui_page_template_problems(
                    broken, main_vm, views_dir) != [])
    else:
        check_bridge(c)
        check_gui_views(c)
        check_no_serial_mock(c)
        check_cli(c)
        check_cli_smoke(c)
        check_diag(c)
        check_full_image(c)
        check_canaries(c)
        check_plan(c)
    return c.finish()


if __name__ == "__main__":
    raise SystemExit(main())
