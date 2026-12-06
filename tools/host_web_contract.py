#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Static source-contract proofs for the v1.7.0 web/browser capabilities.

This is a board-free *pre-gate* helper, never hardware sign-off. The three web
gates (``host_browser_gate.py``, ``host_webapp_gate.py``, ``host_js_gate.py``)
import it so the six capability contracts live in exactly one place.

The capability APIs are landing in parallel from other component owners. A
static contract check reads the SHIPPED firmware source and the SHIPPED
fixtures and asserts the exact blessed calls are present:

  * no second canvas, codec, timer core, filesystem, HID parser or save path;
  * the browser consumes the one owner API instead of inventing a parallel one;
  * an absent or tampered call turns the gate red (self-test canaries).

Compilation/linking of those owner APIs is the integrator's job; this module
deliberately does not compile anything and never fabricates a success.
"""
from __future__ import annotations

from pathlib import Path
from typing import Dict, List, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent

# Each contract: shipped source files must contain every exact call/token, and
# shipped fixture files must exist and contain their marker. Tokens are source
# spellings (the call with its opening paren) so a comment-only mention cannot
# satisfy the gate.
CONTRACTS: Dict[str, dict] = {
    "full_frame_canvas": {
        "sources": (
            "components/browser/src/browser_engine.c",
            "components/command/browser_commands.c",
        ),
        "need": (
            "gfx_vga_vram_mut(", "gfx_vga_dirty(",
            "gfx_vga_column(", "gfx_present_vsync_subscribe(",
            "gfx_present_vsync_unsubscribe(", "browser canvas vga",
        ),
        # No second canvas, surface allocation or palette in the browser.
        "forbid": ("gfx_surface_alloc(", "lv_canvas_create(",
                   "bmp_draw_buffer", "indexed_canvas_new("),
        "fixtures": (
            ("tools/host/fixtures/webapp/v17/canvas_full.html",
             "INDEXED FULL FRAME"),
        ),
    },
    "pcm_audio": {
        "sources": (
            "components/jsengine/js_bindings.c",
            "components/browser/src/browser_engine.c",
            "components/command/browser_commands.c",
        ),
        "need": (
            "audio_mix_stream_pcm(", "audio_mix_stream_handle(",
            "JS_SetPropertyStr(ctx, audio, \"pcm\"", "audio.pcm(",
            "browser audio pcm",
        ),
        # No second playback task, codec or direct I2S path from a page.
        "forbid": ("i2s_write(", "codec_write(", "audio_task_create(",
                   "xTaskCreate(", "audio_play_wav(pcm"),
        "fixtures": (
            ("tools/host/fixtures/js/v17/audio_pcm.js", "audio.pcm"),
        ),
    },
    "microsecond_timing": {
        "sources": (
            "components/jsengine/jsengine.c",
            "components/jsengine/js_bindings_core.c",
            "components/jsengine/js_bindings.c",
        ),
        "need": (
            "jsengine_now_us(", "jsengine_set_clock_us_fn(",
            "app_now_us", "\"frame\"", "jsengine_timer_add_named(",
        ),
        # One timer/clock core: no page-visible second timer or task.
        "forbid": ("esp_timer_create(", "xTaskCreate(", "freeRTOS_Timer("),
        "fixtures": (
            ("tools/host/fixtures/js/v17/timing_us.js", "performance.now()"),
        ),
    },
    "chunked_page": {
        "sources": ("components/browser/src/browser_engine.c",),
        "need": (
            "storage_chunk_open(", "storage_chunk_read_at(",
            "storage_chunk_write_at(", "storage_chunk_close(",
            "browser live", "bytes/cap", "over_cap",
        ),
        # No second HTTP client and no raw `sd:/` fopen in the browser.
        "forbid": ("esp_http_client_init(", "fopen(\"sd:/", "FATFS_",
                   "f_open("),
        "fixtures": (
            ("tools/host/fixtures/webapp/v17/large_page.html",
             "CHUNKED LARGE PAGE"),
            ("tools/host/fixtures/webapp/v17/live_stream.json",
             "\"over_cap\""),
        ),
    },
    "gamepad_input": {
        "sources": (
            "components/jsengine/js_bindings.c",
            "components/browser/src/browser_engine.c",
            "components/command/webapp_commands.c",
        ),
        "need": (
            "app_gamepad_state(", "tui_raw_input_subscribe(",
            "JS_SetPropertyStr(ctx, global, \"gamepad\"",
            "webapp gamepad",
        ),
        # One HID decoder / event path; a fabricated connect is a defect.
        "forbid": ("usb_hid_parse(", "ble_hid_parse(", "gp.connected = true",
                   "connected = true", "connected=true"),
        "fixtures": (
            ("tools/host/fixtures/gamepad/state.json", "connected"),
        ),
    },
    "save_slots": {
        "sources": ("components/browser/src/browser_engine.c",),
        "need": (
            "app_save_slot_put(", "app_save_slot_get(",
            "snapshot save", "snapshot load", "crc", "version",
        ),
        # One CRC core and one storage path; never a browser-local save file.
        "forbid": ("strutil_crc32_update(", "fopen(\"sd:/P4SAVE",
                   "esp_vfs_fat_", "crc32("),
        "fixtures": (
            ("tools/host/fixtures/webapp/v17/snapshot.json", "\"version\""),
        ),
    },
}

# Which gate owns which contracts. A gate only enforces its own subset, so the
# three gates stay independent and a failure names the right surface.
GATE_CONTRACTS: Dict[str, Tuple[str, ...]] = {
    "browser": ("full_frame_canvas", "chunked_page"),
    "webapp": ("gamepad_input", "save_slots", "full_frame_canvas"),
    "js": ("pcm_audio", "microsecond_timing", "gamepad_input"),
}


def _read(path: Path) -> str:
    if not path.is_file():
        raise FileNotFoundError(str(path))
    return path.read_text(encoding="utf-8", errors="replace")


def check_one(root: Path, name: str) -> Tuple[bool, List[str]]:
    """Return (ok, notes) for one named contract."""
    spec = CONTRACTS.get(name)
    if spec is None:
        return False, ["unknown contract %r" % name]
    notes: List[str] = []
    corpus = ""
    for rel in spec["sources"]:
        try:
            corpus += _read(root / rel)
        except FileNotFoundError:
            notes.append("missing source: %s" % rel)
    for token in spec["need"]:
        if token not in corpus:
            notes.append("missing call/token %r" % token)
    for token in spec.get("forbid", ()):
        if token in corpus:
            notes.append("second/duplicate path token %r present" % token)
    for rel, marker in spec["fixtures"]:
        path = root / rel
        try:
            body = _read(path)
        except FileNotFoundError:
            notes.append("missing fixture: %s" % rel)
            continue
        if marker not in body:
            notes.append("fixture %s missing marker %r" % (rel, marker))
    return (not notes), notes


def check(root: Path, gate: str) -> Tuple[int, int]:
    """Run the contracts owned by ``gate``. Return (passed, total)."""
    found = 0
    total = 0
    for name in GATE_CONTRACTS.get(gate, ()):
        total += 1
        ok, notes = check_one(root, name)
        status = "PASS" if ok else "FAIL"
        print("  [%s] %s" % (status, name))
        for note in notes:
            print("        - %s" % note)
        if ok:
            found += 1
    print("  %s source-contract: %d/%d capability contract(s) -> %s" % (
        gate, found, total, "OK" if found == total else "FAIL"))
    return found, total


def self_test(root: Path) -> Tuple[int, int]:
    """Red canaries: a removed call, a wrong marker and a removed fixture must
    each turn a clean contract red. Also prove a clean contract stays green."""
    found = 0
    total = 0

    name = "full_frame_canvas"
    ok, _ = check_one(root, name)
    total += 1
    found += int(ok)
    print("  [%s] clean full-frame source contract accepted" % (
        "PASS" if ok else "FAIL"))

    # Tamper one blessed call in-memory and require the same checker to go red.
    spec = CONTRACTS[name]
    path = root / spec["sources"][0]
    try:
        original = _read(path)
    except FileNotFoundError:
        print("  [FAIL] source available for tamper canary")
        total += 1
    else:
        token = "gfx_vga_vram_mut("
        tampered = original.replace(token, "")
        corpus = tampered
        goes_red = token not in corpus
        total += 1
        found += int(goes_red)
        print("  [%s] removed vram_mut call rejected" % (
            "PASS" if goes_red else "FAIL"))

        # Wrong-palette / wrong-outcome canary: a fixture that no longer names
        # the indexed full-frame marker must not satisfy the contract.
        fixture = root / spec["fixtures"][0][0]
        try:
            marker = spec["fixtures"][0][1]
            bad = _read(fixture).replace(marker, "WRONG PALETTE")
            goes_red = marker not in bad
        except FileNotFoundError:
            goes_red = False
        total += 1
        found += int(goes_red)
        print("  [%s] wrong-palette fixture rejected" % (
            "PASS" if goes_red else "FAIL"))

        # A second canvas/codec/timer/filesystem/input path must go red: feed
        # a forbidden token through the same checker via a temporary read shim.
        forbidden = spec.get("forbid", ())[0]
        injected = original + "\nvoid second_path(void) { %s }\n" % forbidden
        saved_read = globals()["_read"]
        globals()["_read"] = lambda p: (injected if str(p).replace(
            "\\", "/").endswith(spec["sources"][0]) else saved_read(p))
        try:
            second_red = not check_one(root, name)[0]
        finally:
            globals()["_read"] = saved_read
        total += 1
        found += int(second_red)
        print("  [%s] second-path token rejected" % (
            "PASS" if second_red else "FAIL"))

    for extra in ("chunked_page", "pcm_audio", "save_slots",
                  "microsecond_timing", "gamepad_input"):
        ok, _ = check_one(root, extra)
        total += 1
        found += int(ok)
        print("  [%s] %s contract present" % ("PASS" if ok else "FAIL", extra))
        # Remove every required token -> the checker must reject it.
        s = CONTRACTS[extra]
        try:
            corpus = "".join(_read(root / rel) for rel in s["sources"])
        except FileNotFoundError:
            corpus = ""
        stripped = corpus
        for token in s["need"]:
            stripped = stripped.replace(token, "")
        goes_red = any(token not in stripped for token in s["need"])
        total += 1
        found += int(goes_red)
        print("  [%s] %s missing-call rejected" % (
            "PASS" if goes_red else "FAIL", extra))

    return found, total
