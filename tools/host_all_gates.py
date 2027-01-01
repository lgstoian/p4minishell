#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_all_gates.py - ONE merged runner for every board-free gate.

This tool is a *driver*, not another implementation of a test. Every row below
invokes the shipped gate script (or, for the Unity manifest static check, its
own module) with the same arguments the individual gate documents. It adds:
  * one PASS/FAIL table with counts and a non-zero exit on any failure;
  * ``--list`` / ``--only`` so a subset can be run without editing code;
  * shared POSIX-ELF discovery and WSL routing for the host gate that
    executes an ELF directly (``host_unit_run.py --static``) and for the
    firmware TU/link gates, which need the WSL cross toolchain. No path is
    hardcoded here.

A pass is a BOARD-FREE PRE-GATE ONLY. It says nothing about on-target behaviour
and is never hardware sign-off: ``harness.md`` §0 still governs sign-off.

Usage:
    python tools/host_all_gates.py                 # every gate
    python tools/host_all_gates.py --list          # gate ids and what they run
    python tools/host_all_gates.py --only strict,tui,modal
    python tools/host_all_gates.py --only selftests   # every red canary
"""
from __future__ import annotations

import argparse
import contextlib
import importlib.util
from concurrent.futures import ThreadPoolExecutor, as_completed
import io
import os
import re
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
PY = sys.executable
# The heavy gates (lufa ~6 min, harness/verify ~8 min, the codegen TU sweep
# ~13 min) run in parallel; under contention a gate can take several times its
# standalone wall time, so the ceiling is an hour, not minutes.
RUN_TIMEOUT = 3600


# ---------------------------------------------------------------------------
# Shared POSIX-ELF discovery / WSL routing (no hardcoded drive or build path).
# ---------------------------------------------------------------------------
def discover_elf(name: str) -> Optional[Path]:
    """Find one host ELF under the repo's build dirs, preferring build-wsl."""
    found = set()
    for pattern in ("test/host/build*/" + name,
                    "tools/host/build*/" + name,
                    "build*/" + name):
        found.update(p for p in ROOT.glob(pattern) if p.is_file())
    if not found:
        return None

    def preference(path: Path) -> Tuple[int, str]:
        parts = {part.lower() for part in path.parts}
        if "build-wsl" in parts:
            return (0, str(path))
        if "build-win" in parts:
            return (1, str(path))
        return (2, str(path))

    return min(found, key=preference).resolve()


def is_posix_elf(path: Path) -> bool:
    try:
        with path.open("rb") as handle:
            return handle.read(4) == b"\x7fELF"
    except OSError:
        return False


def to_wsl_path(path: Path) -> str:
    """Map a Windows drive path onto its WSL mount (no hardcoded drive letter)."""
    text = str(path.resolve()).replace("\\", "/")
    match = re.match(r"^([A-Za-z]):/(.*)$", text)
    if match:
        return "/mnt/%s/%s" % (match.group(1).lower(), match.group(2))
    return text


def run_command(argv: Sequence[str], *, cwd: Optional[Path] = None,
                timeout: int = RUN_TIMEOUT) -> subprocess.CompletedProcess:
    """Run a native command, routing a POSIX ELF through WSL on Windows."""
    exe = Path(argv[0])
    if os.name == "nt" and exe.is_file() and is_posix_elf(exe):
        wsl = shutil.which("wsl.exe") or shutil.which("wsl")
        if wsl is None:
            raise RuntimeError("POSIX ELF %s needs WSL, but wsl.exe is absent" % exe)
        argv = [wsl, "--exec", to_wsl_path(exe)] + [to_wsl_path(Path(a)) if
                Path(a).exists() else a for a in argv[1:]]
        cwd = None
    return subprocess.run(list(argv), cwd=str(cwd) if cwd else None,
                          capture_output=True, text=True, timeout=timeout)


def load_module(name: str, path: Path):
    """Import a shipped gate as a library (dataclasses need sys.modules)."""
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load %s" % path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def unity_static() -> Tuple[int, str]:
    """Run host_unit_run.py --static with a WSL-routed runner for its ELF.

    host_unit_run.py executes ``test/host/build/.../*.elf`` directly; on Windows
    that is a POSIX binary. Rather than fork a second manifest checker, reuse
    the shipped module and only replace its ELF launcher with the shared
    routing helper above.
    """
    module = load_module("p4_all_gates_host_unit_run", TOOLS / "host_unit_run.py")
    elf = discover_elf("p4minishell_host_tests.elf")
    if elf is not None:
        module.ELF = str(elf)

        def routed(verbose: bool = False):
            try:
                proc = run_command([str(elf)], timeout=180)
            except (OSError, subprocess.TimeoutExpired, RuntimeError):
                return None
            text = module.ANSI.sub("", (proc.stdout + proc.stderr).decode(
                "utf-8", errors="replace") if isinstance(proc.stdout, bytes)
                else proc.stdout + proc.stderr)
            if verbose:
                print(text)
            return proc.returncode, text

        module.run_elf = routed
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        rc = module.static_checks()
    return rc, buf.getvalue()


# ---------------------------------------------------------------------------
# Gate registry. One row per shipped capability; self-tests are first-class.
# ---------------------------------------------------------------------------
@dataclass(frozen=True)
class Gate:
    gid: str
    title: str
    argv: Tuple[str, ...] = field(default_factory=tuple)
    group: str = "gate"
    note: str = ""
    # The firmware TU/link gates replay the ESP-IDF cross toolchain, which only
    # exists inside WSL; on Windows they must be routed through wsl.exe.
    wsl: bool = False


GATES: Tuple[Gate, ...] = (
    # Static structure / false-green guards.
    Gate("strict", "green_guard --strict", ("green_guard.py", "--strict"), "static",
         "vacuous Unity/host suites and declared-but-unrun tests"),
    Gate("guard_canary", "green_guard self-test", ("green_guard.py", "--self-test"),
         "selftest", "red canaries for each false-green guard"),
    Gate("comments", "comment tags", ("comment_index.py",), "static"),
    Gate("breadcrumbs", "breadcrumb map", ("breadcrumbs.py",), "static"),
    Gate("idf_version", "firmware/IDF version consistency",
         ("idf_version_gate.py", "--check"), "static",
         "config_version, sdkconfig IDF_INIT_VERSION, CI container and current doc stamps agree"),
    Gate("idf_version_canary", "version consistency canary",
         ("idf_version_gate.py", "--self-test"), "selftest"),
    Gate("managed_versions", "managed-component version parity",
         ("managed_versions_gate.py", "--check"), "static",
         "IDF 5.5.7 / LVGL 9.6.1 / esp_hosted 3.1.0 parity, manifest vs lock, "
         "stale toolchain tokens and licence coverage"),
    Gate("managed_versions_canary", "managed-version gate canary",
         ("managed_versions_gate.py", "--self-test"), "selftest",
         "exact-pin, stale-token, lock-parity and licence-coverage canaries"),
    Gate("secret_guard", "tracked-tree secret guard",
         ("secret_guard.py", "--check"), "static",
         "no credential-looking value (PEM, tokens, literal secrets) in the tracked tree"),
    Gate("secret_guard_canary", "secret guard canary",
         ("secret_guard.py", "--self-test"), "selftest",
         "PEM/token/literal-secret/email+password/store-filename canaries"),
    Gate("burner_canary", "burner packaging canary",
         ("make_release.py", "burner", "--self-test"), "selftest",
         "merged Tab5 image shape validator (good accepted, bad offsets/magic/size rejected)"),
    Gate("burner_upload_canary", "burner upload helper canary",
         ("burner_upload.py", "--self-test"), "selftest",
         "credential handling leaks nothing; bad image rejected"),
    Gate("config_yaml", "config YAML source of truth",
         ("config_yaml_gate.py", "--check"), "static",
         "YAML parses, no duplicate keys, config_version matches the C header, "
         "no stale P4MiniShell version stamps"),
    Gate("config_yaml_canary", "config YAML gate canary",
         ("config_yaml_gate.py", "--self-test"), "selftest",
         "broken indentation, duplicate keys, version mismatch and stale UA must fail"),
    Gate("dep_lock", "dependencies.lock is portable",
         ("dep_lock_gate.py", "--check"), "static",
         "no absolute source.path for a vendored managed component; CI and a "
         "fresh checkout must resolve the same components"),
    Gate("dep_lock_canary", "dependency lock gate canary",
         ("dep_lock_gate.py", "--self-test"), "selftest",
         "absolute path detection, project-prefix detection, normalise"),
    Gate("verify", "harness/verify", ("harness", "verify.py"), "static",
         "aggregate static gates + harness marker self-check"),
    Gate("gallery", "gallery identity", ("gallery_audit.py",), "static"),
    Gate("gallery_canary", "gallery identity canary",
         ("gallery_audit_selftest.py",), "selftest"),

    # Host unit lane.
    Gate("gen", "host runner manifest", ("host_gen_runner.py", "--check"), "unity"),
    Gate("unity_static", "Unity static (host lane)", (), "unity",
         "manifest drift + case count via the shipped host_unit_run.py"),

    # Real-code host gates.
    Gate("batch", "batch interpreter fixtures", ("host_batch_run.py", "--check"), "host"),
    Gate("batch_canary", "batch fixture canary",
         ("host_batch_run.py", "--self-test"), "selftest"),
    Gate("webapp", "webapp render fixtures", ("host_webapp_gate.py", "--check"), "host"),
    Gate("webapp_canary", "webapp render canary",
         ("host_webapp_gate.py", "--self-test"), "selftest"),
    # REAL-EXECUTION browser contract: drives the shipped host_webapp_render.elf
    # on wiki_esp32 + four showcases, asserts emitted H1/anchor/spec/image lines,
    # exact baselines and STATIC link/keyboard wiring. No board, no fake render.
    Gate("browser", "browser real-render contract",
         ("host_browser_gate.py", "--check"), "host",
         "real ELF: wiki H1/fg=11 anchor/240 MHz/infobox/image outcomes, "
         "four DOS showcases, exact baselines, static wiring only"),
    Gate("browser_canary", "browser contract canary",
         ("host_browser_gate.py", "--self-test"), "selftest",
         "wrong page, missing infobox, uncoloured link, dropped image, "
         "tofu, blank render, broken keyboard/link wiring"),
    Gate("browser_verdict", "browser.open verdict contract",
         ("host_browser_verdict_gate.py", "--check"), "host",
         "compiles the real header-only formatter; 12 exact lines for a clean "
         "open and an explicit failure with cap bits and a reason"),
    Gate("browser_verdict_canary", "browser verdict canary",
         ("host_browser_verdict_gate.py", "--self-test"), "selftest",
         "missing/duplicate lines, blank success, missing reason, cap order"),
    Gate("browser_app", "browser modal app chrome contract",
         ("host_browser_app_gate.py", "--check"), "host",
         "pure tui_frame scene (address/content/status + CP437 panel) and "
         "modal/engine wiring; no board"),
    Gate("browser_app_canary", "browser app gate canary",
         ("host_browser_app_gate.py", "--self-test"), "selftest",
         "missing panel, short bands, duplicate/colliding glyphs, no dirty rect, "
         "abort_cancels tamper, unbounded tab table"),
    Gate("js", "QuickJS script/event/timer contract",
         ("host_js_gate.py", "--check"), "host",
         "real QuickJS host ELF: inline script, click dispatch, repeating timers "
         "and canvas pixel digest"),
    Gate("js_canary", "QuickJS gate canary",
         ("host_js_gate.py", "--self-test"), "selftest",
         "missing script, wrong token, removed handler, clock not advanced, "
         "cancelled timer, wrong DOM/pixel digest"),
    Gate("json", "ONE JSON string codec round-trip",
         ("host_json_gate.py", "--check"), "host",
         "real components/json/json.c: ASCII/UTF-8/emoji/control/invalid "
         "escape -> unescape is byte-exact; valid UTF-8 passes through raw"),
    Gate("json_canary", "JSON codec guard canary",
         ("host_json_gate.py", "--self-test"), "selftest",
         "pre-fix byte-wise writer caught, forged all-pass report rejected"),
    Gate("fw_tu_syntax", "every firmware TU type-checks",
         ("fw_tu_syntax_gate.py", "--check"), "host",
         "replays the ESP-IDF compile command with -fsyntax-only for all 235 "
         "project TUs; SKIP where the cross toolchain is absent", wsl=True),
    Gate("fw_tu_syntax_canary", "firmware TU syntax guard canary",
         ("fw_tu_syntax_gate.py", "--self-test"), "selftest",
         "injected #error caught, cross compiler + include flags present", wsl=True),
    Gate("fw_link", "every firmware TU resolves at link time",
         ("fw_tu_syntax_gate.py", "--link"), "host",
         "ninja relinks the firmware ELF; catches undefined symbols a compile-only "
         "sweep cannot see (the RISC-V backtrace bug); SKIP without a build dir",
         wsl=True),
    Gate("mcp", "MCP bearer + status facade",
         ("host_mcp_gate.py", "--check"), "host",
         "real mcp.c: one Authorization bearer header, no secret in transcript"),
    Gate("mcp_canary", "MCP gate canary",
         ("host_mcp_gate.py", "--self-test"), "selftest"),
    Gate("power_ext", "power wake/clamp extensions",
         ("host_power_ext_gate.py", "--check"), "host"),
    Gate("power_ext_canary", "power extension canary",
         ("host_power_ext_gate.py", "--self-test"), "selftest"),
    Gate("usb", "USB MSC host state model",
         ("host_usb_gate.py", "--check"), "host",
         "board-free descriptor/enumeration checks; physical attach is SKIP"),
    Gate("usb_canary", "USB gate canary",
         ("host_usb_gate.py", "--self-test"), "selftest"),
    Gate("gamepad", "USB + BLE gamepad on one decoder",
         ("host_gamepad_gate.py", "--check"), "host",
         "one HID decoder, one raw event path, stable USB/BLE slots; hardware attach is SKIP"),
    Gate("gamepad_canary", "gamepad gate canary",
         ("host_gamepad_gate.py", "--self-test"), "selftest"),
    Gate("pim", "PIM records + today view",
         ("host_pim_gate.py", "--check"), "host",
         "real db/pim C core: contacts/tasks CRUD and ordered today rows"),
    Gate("pim_canary", "PIM gate canary",
         ("host_pim_gate.py", "--self-test"), "selftest"),
    Gate("spreadsheet", "Spreadsheet recalculation + apps",
         ("host_spreadsheet_gate.py", "--check"), "host",
         "real csv/calc core: A1 refs, bounded recalc, cycle/value errors, save"),
    Gate("spreadsheet_canary", "Spreadsheet gate canary",
         ("host_spreadsheet_gate.py", "--self-test"), "selftest"),
    Gate("stubs", "CAS / ZIP writer / math render stubs",
         ("host_stubs_gate.py", "--check"), "host",
         "real CAS/archive/math C: series, solve, ZIP round-trip, honest LVGL gap"),
    Gate("stubs_canary", "Stub cleanup gate canary",
         ("host_stubs_gate.py", "--self-test"), "selftest"),
    # v1.7.0 generic gaming capabilities: all delegate to existing owners.
    Gate("native_api", "native v2 capability API + launch verdicts",
         ("host_native_api_gate.py", "--check"), "host",
         "real nativeexec/native_payload: v2 table, mask parity, one chunked "
         "launch and four refusal paths"),
    Gate("native_api_canary", "native API canary",
         ("host_native_api_gate.py", "--self-test"), "selftest"),
    Gate("storage", "chunk I/O and binary save slots",
         ("host_storage_gate.py", "--check"), "host"),
    Gate("storage_canary", "storage canary",
         ("host_storage_gate.py", "--self-test"), "selftest"),
    Gate("tui", "TUI cell-frame scenes", ("host_tui_gate.py", "--check"), "host"),
    Gate("tui_canary", "TUI scene canary",
         ("host_tui_gate.py", "--self-test"), "selftest"),
    Gate("modal", "modal state machine", ("host_modal_gate.py", "--check"), "host"),
    Gate("modal_canary", "modal state canary",
         ("host_modal_gate.py", "--self-test"), "selftest"),
    Gate("gfx", "gfx toolkit wiring", ("gfx_toolkit_test.py", "--host"), "host"),
    Gate("gfx_canary", "gfx toolkit canary",
         ("gfx_toolkit_test.py", "--self-test"), "selftest"),
    Gate("mem", "p4heap alloc/free + observability",
         ("host_mem_gate.py", "--check"), "host",
         "real p4heap.c: alloc/free balance, high-water reset, cap report, "
         "tagged peaks, boot budget and readiness probes"),
    Gate("mem_canary", "p4heap gate canary",
         ("host_mem_gate.py", "--self-test"), "selftest"),
    Gate("apps", "reference apps fixtures", ("host_apps_gate.py", "--check"), "host"),
    Gate("apps_canary", "reference apps canary",
         ("host_apps_gate.py", "--self-test"), "selftest"),
    Gate("app_coverage", "every shipped app is exercised",
         ("host_app_coverage_gate.py", "--check"), "host",
         "each gated app appears in a p4test suite driver, dogfood discovers "
         "apps via launch /list, a screenshot proof or NON_HEADLESS reason "
         "exists, and docs/apps.md names it"),
    Gate("app_coverage_canary", "app coverage gate canary",
         ("host_app_coverage_gate.py", "--self-test"), "selftest"),

    # Deterministic host proofs and the native payload checker.
    Gate("gfx_proof", "gfx proof image", ("make_gfx_proof.py", "--check"), "proof"),
    Gate("gfx_proof_canary", "gfx proof canary",
         ("make_gfx_proof.py", "--self-test"), "selftest"),
    Gate("web_proof", "webapp proof images", ("make_webapp_proof.py", "--check"), "proof"),
    Gate("web_proof_canary", "webapp proof canary",
         ("make_webapp_proof.py", "--self-test"), "selftest"),
    Gate("indexed", "320x200 256-colour canvas proofs",
         ("indexed_proof_gate.py", "--check"), "proof",
         "real gfx.c/ansi.c: 64000 raw indices, 256 palette slots with CGA 0-15, "
         "distinct-index histogram and committed digest"),
    Gate("indexed_canary", "indexed canvas canaries",
         ("indexed_proof_gate.py", "--self-test"), "selftest",
         "wrong palette/pixel, flat/blank frame, out-of-range index, duplicate "
         "signature, shell dump, second VRAM/raster and stale digest"),
    Gate("visual", "DOS visual proof quality", ("visual_proof_gate.py", "--check"), "proof",
         "1024x600, DOS palette, CP437 box frames, ink bands, no blue/tofu, "
         "distinct signatures - host proofs only, never hardware sign-off"),
    Gate("visual_canary", "visual proof canary",
         ("visual_proof_gate.py", "--self-test"), "selftest"),
    # Deterministic proof images driven by the shipped real-code host gate.
    # These are board-free pre-gates only, never hardware sign-off.
    Gate("web_screens", "web screenshot proofs",
         ("make_web_screenshots.py", "--check"), "proof",
         "real HTML in the one DOS renderer: cell grid, CP437 frame, "
         "palette, feature report, distinct signatures"),
    Gate("web_screens_canary", "web screenshot proof canary",
         ("make_web_screenshots.py", "--self-test"), "selftest"),
    Gate("apps_proof", "app dashboard proofs",
         ("make_app_screenshots.py", "--check"), "proof",
         "gated APPLIB cell grids: frame, palette, identity, no shell chrome"),
    Gate("apps_proof_canary", "app dashboard proof canary",
         ("make_app_screenshots.py", "--self-test"), "selftest"),
    Gate("native_canary", "native payload tamper canary",
         ("make_native_payload.py", "selftest"), "selftest"),
    Gate("native_verify", "signed demo payload verify",
         ("make_native_payload.py", "verify", "--in",
          "tools/host/fixtures/native/demo.P4X", "--pub",
          "tools/host/fixtures/native/testkey.pub.bin"), "proof"),
    # P4Sync desktop client: wraps the existing USB harness; no firmware changes.
    Gate("p4sync", "P4Sync bridge/CLI board-free gate",
         ("p4sync_gate.py", "--check"), "proof",
         "JSON bridge + full agent CLI over the one harness; mock mode, "
         "marker/framing contract and incremental plan - no board required"),
    Gate("p4sync_canary", "P4Sync guard canary",
         ("p4sync_gate.py", "--self-test"), "selftest"),
    # P4Sync is hard-tied to the firmware: the parity gate diffs the firmware
    # capability manifest against the host registry, the GUI and the tests.
    Gate("p4sync_parity", "P4Sync firmware/host/GUI capability parity",
         ("p4sync_gate.py", "--parity"), "proof",
         "sync.version/features literal, proto tag identity, printed sync.* keys, "
         "command requirements and feature coverage across firmware, host, GUI and tests"),
    Gate("p4sync_release", "P4Sync release bundle canaries",
         ("p4sync_release_gate.py", "--self-test"), "selftest",
         "zip version, embedded bridge/GUI sha256, GUI/README contract and "
         "command-set drift canaries; the full --check runs at package time"),
    # Integrated debugger: the structured event ring + formatters are host-side
    # testable; the target verbs (mem/peek/poke/disk/task/snapshot/gdb/coredump)
    # are exercised by tools/suites/s30_debug.py on hardware.
    Gate("debug", "debug event schema contract",
         ("host_debug_gate.py", "--check"), "proof",
         "real parse_debuglog over committed goldens: structured csv/json, "
         "escaped fields, legacy 5-line text and index,entry csv backward compat"),
    Gate("debug_canary", "debug schema guard canary",
         ("host_debug_gate.py", "--self-test"), "selftest"),
    # Unified read-only OS subsystem facade (delegates to existing owners).
    Gate("os", "OS subsystem facade", ("host_os_gate.py", "--check"), "proof",
         "real pure C facade over existing accessors: pm/drv/io/fs/disk/net/"
         "mem/sec/ver; explicit unavailable, no second driver"),
    Gate("os_canary", "OS facade guard canary",
         ("host_os_gate.py", "--self-test"), "selftest"),
    # Power/idle policy compiled from shipped sources against mock board state.
    Gate("power", "Power and sleep policy", ("host_power_gate.py", "--check"),
         "proof", "real power_commands.c + header_refresh.c: clamp, wake "
         "arm/disarm balance, idle-off/clock cadence, 4 board profiles"),
    Gate("power_canary", "Power policy guard canary",
         ("host_power_gate.py", "--self-test"), "selftest"),
    # One-codec audio engine: real mixer compiled and rendered offline.
    Gate("audio", "Unified audio engine", ("host_audio_gate.py", "--check"),
         "proof", "real audio_engine.c: Q16 mixer, ADSR, sequencer, buses, "
         "ducking, byte-exact PCM, no second codec"),
    Gate("audio_canary", "Audio engine guard canary",
         ("host_audio_gate.py", "--self-test"), "selftest"),
    # Frame-sequence video / EPUB / archive: real decoder + one sampler.
    Gate("video", "Video, EPUB and archive cores", ("host_video_gate.py", "--check"),
         "proof", "one imagefile decoder + one TUI sampler, bounded fps/loop, "
         "real NCX/nav TOC, single USTAR/CRC core"),
    Gate("video_canary", "Video gate guard canary",
         ("host_video_gate.py", "--self-test"), "selftest"),
    # Fixed-point 3D engine: real gfx3d core rendered through gfx_surface.
    Gate("engine3d", "Fixed-point 3D engine", ("host_engine3d_gate.py", "--check"),
         "proof", "real gfx3d core: Q16 math, camera/projection, backface "
         "cull, depth sort, one gfx_surface raster path, one DOS palette"),
    Gate("engine3d_canary", "3D engine guard canary",
         ("host_engine3d_gate.py", "--self-test"), "selftest"),
    # v1.7.3 diagnostics: p4diag package contract + component coverage registry.
    Gate("diag", "p4diag diagnostics contract",
         ("host_diag_gate.py", "--check"), "host",
         "p4diag self-test canaries, new-file compile, suite discovery and "
         "injected mock-device roundtrip; no serial port"),
    Gate("diag_canary", "p4diag contract gate canary",
         ("host_diag_gate.py", "--self-test"), "selftest"),
    Gate("coverage", "component coverage registry",
         ("coverage_gate.py", "--check"), "host",
         "every tagged component module is referenced by a test/gate/suite/"
         "p4diag owner or has an explicit registry reason"),
    Gate("coverage_canary", "coverage registry canary",
         ("coverage_gate.py", "--self-test"), "selftest"),
    # Host-only LUFA adaptation: verbatim named constants + the canonical boot
    # descriptor IDEA re-expressed as our own pure helper. The gcc-built check
    # compiles the shipped decoder, so real generated descriptors are decoded
    # by production code. LUFA is AVR8-only: no second USB stack in firmware.
    Gate("lufa", "LUFA HID fixtures vs shipped decoder",
         ("thirdparty/lufa/lufa_hid_gate.py", "--check"), "proof",
         "generated canonical mouse/keyboard descriptors decoded by "
         "components/usb/usb_hid_layout.c; usb.c key/modifier codes and "
         "test/main/test_usb_hid_layout.c fixtures cross-checked; host-only"),
    Gate("lufa_canary", "LUFA HID guard canary",
         ("thirdparty/lufa/lufa_hid_gate.py", "--self-test"), "selftest",
         "four tamper cases (key code, item type, button count, axis width) "
         "must all go red"),
)
GATE_BY_ID: Dict[str, Gate] = {gate.gid: gate for gate in GATES}
SELFTEST_IDS = tuple(g.gid for g in GATES if g.group == "selftest")


def run_gate(gate: Gate) -> Tuple[int, str]:
    """Execute one gate; return (returncode, captured output)."""
    if gate.gid == "unity_static":
        return unity_static()
    parts = list(gate.argv)
    if parts and parts[0] == "harness":
        script = TOOLS / "harness" / parts[1]
        parts = parts[2:]
    else:
        script = TOOLS / parts[0]
        parts = parts[1:]
    if not script.is_file():
        return 1, "missing gate script: %s\n" % script
    if gate.wsl and os.name == "nt":
        wsl = shutil.which("wsl.exe") or shutil.which("wsl")
        if wsl is None:
            return 1, "cannot run %s: wsl.exe is required for this gate\n" % gate.gid
        args = [wsl, "--exec", "python3", to_wsl_path(script), *parts]
    else:
        args = [PY, str(script), *parts]
    try:
        proc = run_command(args, cwd=ROOT)
    except subprocess.TimeoutExpired:
        return 1, "gate timed out after %ds: %s\n" % (RUN_TIMEOUT, gate.gid)
    except (OSError, RuntimeError) as exc:
        return 1, "cannot run %s: %s\n" % (gate.gid, exc)
    return proc.returncode, (proc.stdout or "") + (proc.stderr or "")


def tidy(text: str) -> str:
    return text.replace("\r\n", "\n").replace("\r", "\n").strip("\n")


def select_gates(args) -> List[Gate]:
    if not args.only:
        return list(GATES)
    ids = []
    for token in args.only:
        ids.extend(part.strip() for part in token.split(",") if part.strip())
    unknown = [gid for gid in ids if gid not in GATE_BY_ID]
    if "selftests" in ids:
        ids = [gid for gid in ids if gid != "selftests"] + list(SELFTEST_IDS)
        unknown = [gid for gid in ids if gid not in GATE_BY_ID]
    if unknown:
        raise ValueError("unknown gate id(s): %s (use --list)" % ", ".join(unknown))
    seen = set()
    return [GATE_BY_ID[gid] for gid in ids if not (gid in seen or seen.add(gid))]


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--list", action="store_true", help="list gate ids and exit")
    parser.add_argument("--only", nargs="+", metavar="ID",
                        help="run only these gate ids (comma or space separated; "
                             "'selftests' selects every canary)")
    parser.add_argument("--verbose", action="store_true",
                        help="echo each gate's full output")
    parser.add_argument("--jobs", type=int, default=0,
                        help="run up to N gates concurrently (default: min(4, CPU "
                             "count); 1 forces serial). Gates are independent; a "
                             "gate that writes a shared artifact must not be added.")
    args = parser.parse_args(argv)

    if args.list:
        print("%-20s %-10s %s" % ("ID", "GROUP", "WHAT IT RUNS"))
        for gate in GATES:
            cmd = " ".join(gate.argv) if gate.argv else "host_unit_run.py --static"
            print("%-20s %-10s %s" % (gate.gid, gate.group, cmd))
            if gate.note:
                print("%-20s %s" % ("", gate.note))
        print("\n%d gates (%d canaries)" % (len(GATES), len(SELFTEST_IDS)))
        return 0

    try:
        gates = select_gates(args)
    except ValueError as exc:
        print("host_all_gates: %s" % exc, file=sys.stderr)
        return 2

    print("HOST-ONLY PRE-GATES - NO BOARD - NOT HARDWARE SIGN-OFF")
    print("harness.md section 0 still governs hardware sign-off.\n")
    def report(index: int, gate: Gate, rc: int, duration: float, output: str) -> None:
        print("  [%s] %-20s %5.1fs  %s" % ("PASS" if rc == 0 else "FAIL",
                                           gate.gid, duration, gate.title))
        if rc == 0 and args.verbose:
            for line in tidy(output).splitlines():
                print("      " + line)
        if rc != 0:
            lines = tidy(output).splitlines()
            for line in lines[-18:]:
                print("      " + line, file=sys.stderr)

    jobs = max(1, args.jobs or min(len(gates), os.cpu_count() or 4))
    collected: Dict[int, Tuple[Gate, int, float, str]] = {}
    if jobs == 1:
        for index, gate in enumerate(gates):
            started = time.time()
            rc, output = run_gate(gate)
            collected[index] = (gate, rc, time.time() - started, output)
            report(index, gate, rc, collected[index][2], output)
    else:
        # Gates are independent processes; the summary order stays deterministic
        # because results are collected by index and printed from this thread.
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            future_map = {}
            start_times = {}
            for index, gate in enumerate(gates):
                start_times[index] = time.time()
                future_map[pool.submit(run_gate, gate)] = index
            for future in as_completed(future_map):
                index = future_map[future]
                gate = gates[index]
                try:
                    rc, output = future.result()
                except Exception as exc:  # noqa: BLE001
                    rc, output = 1, "gate raised: %s" % exc
                duration = time.time() - start_times[index]
                collected[index] = (gate, rc, duration, output)
                report(index, gate, rc, duration, output)

    results: List[Tuple[Gate, int, float, str]] = [collected[i] for i in range(len(gates))]

    passed = sum(1 for _g, rc, _d, _o in results if rc == 0)
    failed = len(results) - passed
    print("\n%-20s %-6s %s" % ("GATE", "RESULT", "DETAIL"))
    for gate, rc, _duration, _output in results:
        detail = gate.note or (" ".join(gate.argv) if gate.argv else
                               "host_unit_run.py --static")
        print("%-20s %-6s %s" % (gate.gid, "PASS" if rc == 0 else "FAIL", detail))
    print("\nHOST ALL GATES: %d pass, %d fail, %d total (%d canaries)"
          % (passed, failed, len(results),
             sum(1 for g, _r, _d, _o in results if g.group == "selftest")))
    print("VERDICT: %s (board-free pre-gates only; NOT hardware sign-off)"
          % ("PASS" if failed == 0 else "FAIL"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
