#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_usb_gate.py - board-free USB MSC descriptor / enumeration pre-gate.

The gate compiles the SHIPPED descriptor decoder (``usb_hid_layout.c``) and a
GATE-ONLY MSC slot state model in ``tools/host/fixtures/usb_msc/``. Python only
generates a harness and parses its output. Static guards reject the tree if the
shipped ``usb.c`` connect/disconnect transitions drift away from the model, so
this gate cannot silently drift into testing a different implementation.

Physical USB attach is reported as SKIP with a reason, never PASS. A gate pass
is a BOARD-FREE PRE-GATE ONLY, never hardware sign-off (harness.md section 0).

Usage:
    python tools/host_usb_gate.py              # --check (default)
    python tools/host_usb_gate.py --check
    python tools/host_usb_gate.py --self-test  # red canaries
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, List, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
FIX_DIR = ROOT / "tools" / "host" / "fixtures" / "usb_msc"
FIXTURE = FIX_DIR / "state.json"
MODEL_SRC = FIX_DIR / "usb_msc_state.c"
MODEL_HEADER = FIX_DIR / "usb_msc_state.h"
LAYOUT_SRC = ROOT / "components" / "usb" / "usb_hid_layout.c"
LAYOUT_HEADER = ROOT / "components" / "usb" / "usb_hid_layout.h"
USB_C = ROOT / "components" / "usb" / "usb.c"
CONFIG_H = ROOT / "p4minishell_config.h"
USB_LAYOUT_TEST = ROOT / "test" / "main" / "test_usb_hid_layout.c"

BEGIN = "usb.gate.begin"
END = "usb.gate.end"
SUMMARY = "usb.gate.summary"
CHECK_RE = re.compile(r"^usb\.check\s+([A-Za-z0-9_.]+)\s+(ok|FAIL)$")
SUMMARY_RE = re.compile(r"^usb\.gate\.summary\s+checks=(\d+)\s+fail=(\d+)$")
STATE_ENUM = {
    "FREE": "USB_MSC_SLOT_FREE",
    "CONNECTING": "USB_MSC_SLOT_CONNECTING",
    "CONNECTED": "USB_MSC_SLOT_CONNECTED",
    "MOUNTED": "USB_MSC_SLOT_MOUNTED",
}


class GateError(RuntimeError):
    """Any condition that must make the gate red."""


def ident(value: str) -> str:
    return re.sub(r"[^A-Za-z0-9_]", "_", str(value))


def cstr(value: str) -> str:
    return '"' + str(value).replace("\\", "\\\\").replace('"', '\\"') + '"'


def bstr(value: Any) -> str:
    return "true" if value else "false"


def load_fixture(path: Path) -> Dict[str, Any]:
    if not path.is_file():
        raise GateError("fixture is missing: %s" % path)
    try:
        data = json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, json.JSONDecodeError) as exc:
        raise GateError("fixture unreadable: %s" % exc)
    if not isinstance(data.get("tag"), str) or not data["tag"]:
        raise GateError("fixture has no tag")
    if not isinstance(data.get("descriptors"), list) or len(data["descriptors"]) < 3:
        raise GateError("fixture descriptors group is missing or vacuous")
    if not isinstance(data.get("sequences"), list) or len(data["sequences"]) < 3:
        raise GateError("fixture sequences group is missing or vacuous")
    gp = data.get("gamepad")
    if not isinstance(gp, dict) or "descriptor" not in gp or "report" not in gp:
        raise GateError("fixture gamepad group is missing or vacuous")
    for key in ("descriptor", "report", "malformed"):
        if not re.fullmatch(r"(?:[0-9A-Fa-f]{2}\s+)*[0-9A-Fa-f]{2}", gp[key].strip()):
            raise GateError("gamepad %s has invalid hex bytes" % key)
    hw = data.get("hardware_attach")
    if not isinstance(hw, dict) or hw.get("status") != "SKIP" or not hw.get("reason"):
        raise GateError("hardware_attach must be SKIP with a reason, never PASS")
    for case in data["descriptors"]:
        if "name" not in case or "bytes" not in case or "expect" not in case:
            raise GateError("descriptor case lacks a required field")
        if not re.fullmatch(r"(?:[0-9A-Fa-f]{2}\s+)*[0-9A-Fa-f]{2}", case["bytes"].strip()):
            raise GateError("descriptor %s has invalid hex bytes" % case["name"])
    for seq in data["sequences"]:
        if "name" not in seq or not isinstance(seq.get("steps"), list) or not seq["steps"]:
            raise GateError("sequence case lacks name/steps")
        for step in seq["steps"]:
            if step.get("op") not in ("claim", "abort", "enum_ok", "enum_fail",
                                      "enum_late", "mount", "unmount",
                                      "disconnect", "disconnect_absent", "count"):
                raise GateError("unknown sequence op %r" % step.get("op"))
            if "state" in step and step["state"] not in STATE_ENUM:
                raise GateError("unknown slot state %r" % step["state"])
    return data


def check(name: str, condition: str) -> str:
    return '    CHECK(%s, %s);' % (cstr(name), condition)


def _bytes_literal(hex_text: str) -> str:
    parts = hex_text.split()
    return "{ " + ", ".join("0x%02X" % int(p, 16) for p in parts) + " }"


def render_harness(data: Dict[str, Any]) -> str:
    max_devices = int(data["max_devices"])
    out: List[str] = [
        "/* GENERATED by tools/host_usb_gate.py - do not edit. */",
        '#include "usb_hid_layout.h"',
        '#include "applib_gamepad.h"',
        '#include "usb_msc_state.h"',
        "#include <stdbool.h>",
        "#include <stdint.h>",
        "#include <stdio.h>",
        "#include <string.h>",
        "",
        "static int s_checks = 0;",
        "static int s_failures = 0;",
        "#define CHECK(name, cond) do { s_checks++; if (cond) {"
        ' printf("usb.check %s ok\\n", (name)); } else { s_failures++;'
        ' printf("usb.check %s FAIL\\n", (name)); } } while (0)',
        "",
    ]
    out.extend([
        "int main(void)",
        "{",
        '    printf("%s tag=%s\\n");' % (BEGIN, data["tag"]),
        "    usb_msc_model_t model;",
        "    usb_msc_model_init(&model, %d);" % max_devices,
        check("model.slot_bound", "USB_MSC_MODEL_MAX_SLOTS >= %d" % max_devices),
        check("model.initial_empty", "usb_msc_model_connected_count(&model) == 0"),
    ])

    # Descriptor cases: the SHIPPED decoder, driven by fixture bytes.
    for idx, case in enumerate(data["descriptors"]):
        tag = "desc." + ident(case["name"])
        arr = "desc_%d" % idx
        out.append("static const uint8_t %s[] = %s;"
                   % (arr, _bytes_literal(case["bytes"])))
        if case.get("consumer"):
            out.extend([
                "    {",
                "        usb_consumer_layout_t layout;",
                "        memset(&layout, 0, sizeof(layout));",
                "        usb_consumer_parse_layout(%s, sizeof(%s), &layout);"
                % (arr, arr),
            ])
            exp = case["expect"]
            for key, cond in (
                ("consumer_valid", "layout.valid"),
                ("consumer_is_array", "layout.is_array"),
                ("consumer_has_report_id", "layout.has_report_id"),
                ("consumer_field_byte", "layout.fields[0].byte"),
                ("consumer_field_bits", "layout.fields[0].bits"),
            ):
                if key in exp:
                    out.append(check(tag + "." + key,
                                     "%s == %s" % (cond, _value(exp[key]))))
            out.append("    }")
        else:
            out.extend([
                "    {",
                "        usb_mouse_layout_t layout;",
                "        memset(&layout, 0, sizeof(layout));",
                "        usb_mouse_parse_layout(%s, sizeof(%s), &layout);"
                % (arr, arr),
            ])
            exp = case["expect"]
            for key, cond in (
                ("valid", "layout.valid"),
                ("has_report_id", "layout.has_report_id"),
                ("buttons_valid", "layout.buttons.valid"),
                ("x_valid", "layout.x.valid"),
                ("x_byte", "layout.x.byte"),
                ("x_bits", "layout.x.bits"),
                ("y_valid", "layout.y.valid"),
                ("y_byte", "layout.y.byte"),
                ("y_bits", "layout.y.bits"),
                ("wheel_valid", "layout.wheel.valid"),
                ("wheel_byte", "layout.wheel.byte"),
                ("wheel_bits", "layout.wheel.bits"),
            ):
                if key in exp:
                    out.append(check(tag + "." + key,
                                     "%s == %s" % (cond, _value(exp[key]))))
            out.append("    }")

    # MSC slot state sequences: the gate-only model, static-guarded against usb.c.
    devices = sorted({step["device"] for seq in data["sequences"]
                      for step in seq["steps"] if "device" in step})
    for device in devices:
        out.append("static const char %s_obj = 0;" % ident(device))
    for seq in data["sequences"]:
        tag = "seq." + ident(seq["name"])
        out.extend([
            "    {",
            "        int slot = -99;",
            "        bool ok;",
            "        usb_msc_model_init(&model, %d);" % max_devices,
        ])
        for i, step in enumerate(seq["steps"]):
            stem = "%s.%02d.%s" % (tag, i, step["op"])
            op = step["op"]
            if op == "claim":
                out.extend([
                    "        slot = -99;",
                    "        ok = usb_msc_model_claim(&model, &slot);",
                    check(stem + ".ok", "ok == %s" % bstr(step["ok"])),
                ])
                if step["ok"]:
                    out.extend([
                        check(stem + ".slot", "slot == %d" % int(step["slot"])),
                        check(stem + ".state",
                              "usb_msc_model_state_at(&model, slot) == %s"
                              % STATE_ENUM[step["state"]]),
                    ])
                if "refused" in step:
                    out.append(check(stem + ".refused",
                                     "usb_msc_model_refused(&model) == %d"
                                     % int(step["refused"])))
            elif op in ("abort", "mount", "unmount"):
                fn = {"abort": "usb_msc_model_abort", "mount": "usb_msc_model_mount",
                      "unmount": "usb_msc_model_unmount"}[op]
                out.extend([
                    "        ok = %s(&model, %d);" % (fn, int(step["slot"])),
                    check(stem + ".ok", "ok == true"),
                    check(stem + ".state",
                          "usb_msc_model_state_at(&model, %d) == %s"
                          % (int(step["slot"]), STATE_ENUM[step["state"]])),
                ])
            elif op in ("enum_ok", "enum_fail", "enum_late"):
                ok_expected = op == "enum_ok"
                device = "&%s_obj" % ident(step["device"]) if "device" in step else "NULL"
                out.extend([
                    "        ok = usb_msc_model_enum_done(&model, %d, %s, %s);"
                    % (int(step["slot"]), bstr(ok_expected), device),
                    check(stem + ".ok", "ok == %s" % bstr(bool(step.get("ok", ok_expected)))),
                    check(stem + ".state",
                          "usb_msc_model_state_at(&model, %d) == %s"
                          % (int(step["slot"]), STATE_ENUM[step["state"]])),
                ])
                if op == "enum_ok":
                    out.append(check(stem + ".device",
                                     "usb_msc_model_device_at(&model, %d) == %s"
                                     % (int(step["slot"]), device)))
            elif op in ("disconnect", "disconnect_absent"):
                out.extend([
                    "        slot = usb_msc_model_disconnect(&model, &%s_obj);"
                    % ident(step["device"]),
                    check(stem + ".slot", "slot == %d" % int(step["slot"])),
                ])
                if op == "disconnect":
                    out.append(check(stem + ".state",
                                     "usb_msc_model_state_at(&model, %d) == %s"
                                     % (int(step["slot"]), STATE_ENUM[step["state"]])))
            elif op == "count":
                out.append(check(stem + ".count",
                                 "usb_msc_model_connected_count(&model) == %d"
                                 % int(step["value"])))
        out.append("    }")

    # Gamepad: the same shipped decoder USB uses for controllers (BLE feeds
    # it too). Fixture bytes exercise the layout map, sign, buttons and the
    # explicit refusal of a malformed report.
    gp = data["gamepad"]
    out.extend([
        "static const uint8_t gp_desc[] = %s;" % _bytes_literal(gp["descriptor"]),
        "static const uint8_t gp_report[] = %s;" % _bytes_literal(gp["report"]),
        "static const uint8_t gp_malformed[] = %s;" % _bytes_literal(gp["malformed"]),
        "    {",
        "        usb_gamepad_layout_t gp_layout;",
        "        app_gamepad_t gp_state;",
        "        bool gp_ok;",
        "        memset(&gp_layout, 0, sizeof(gp_layout));",
        "        usb_gamepad_parse_layout(gp_desc, sizeof(gp_desc), &gp_layout);",
        check("gamepad.layout.valid", "gp_layout.valid == true"),
        check("gamepad.layout.buttons", "gp_layout.buttons.valid == true"),
        "        memset(&gp_state, 0, sizeof(gp_state));",
        "        gp_ok = usb_gamepad_decode_report(gp_report, sizeof(gp_report),"
        " &gp_layout, &gp_state);",
        check("gamepad.report.decoded", "gp_ok == true"),
        check("gamepad.report.connected", "gp_state.connected == true"),
        check("gamepad.report.axis0", "gp_state.axis[0] == %d"
              % int(gp["expect"]["axis0"])),
        check("gamepad.report.axis1", "gp_state.axis[1] == %d"
              % int(gp["expect"]["axis1"])),
        check("gamepad.report.buttons", "gp_state.buttons == %d"
              % int(gp["expect"]["buttons"])),
        "        memset(&gp_state, 0, sizeof(gp_state));",
        "        gp_ok = usb_gamepad_decode_report(gp_malformed, sizeof(gp_malformed),"
        " &gp_layout, &gp_state);",
        check("gamepad.malformed.decoded", "gp_ok == false"),
        check("gamepad.malformed.connected", "gp_state.connected == false"),
        "    }",
    ])

    out.extend([
        '    printf("' + SUMMARY + ' checks=%d fail=%d\\n", s_checks, s_failures);',
        '    printf("%s\\n");' % END,
        "    return s_failures == 0 ? 0 : 1;",
        "}",
        "",
    ])
    return "\n".join(out)


def _value(value: Any) -> str:
    if isinstance(value, bool):
        return "true" if value else "false"
    return str(int(value))


def parse_output(raw: str, returncode: int) -> Tuple[int, int]:
    lines = [line.strip() for line in raw.replace("\r\n", "\n").replace("\r", "\n").split("\n")]
    begins = [line for line in lines if line.startswith(BEGIN + " ")]
    ends = [line for line in lines if line == END]
    summaries = [SUMMARY_RE.match(line) for line in lines if line.startswith(SUMMARY + " ")]
    summaries = [m for m in summaries if m]
    checks = [m for m in (CHECK_RE.match(line) for line in lines
                          if line.startswith("usb.check ")) if m]

    if len(begins) != 1 or len(ends) != 1 or len(summaries) != 1:
        raise GateError("expected exactly one begin/end/summary marker")
    names = [m.group(1) for m in checks]
    if len(names) != len(set(names)):
        raise GateError("duplicate usb.check name in harness output")
    count = int(summaries[0].group(1))
    fails = int(summaries[0].group(2))
    if count != len(checks):
        raise GateError("summary checks=%d but %d check lines" % (count, len(checks)))
    if fails != sum(1 for m in checks if m.group(2) == "FAIL"):
        raise GateError("summary fail=%d disagrees with FAIL lines" % fails)
    if returncode != 0 or fails:
        bad = [m.group(1) for m in checks if m.group(2) == "FAIL"]
        raise GateError("harness red: rc=%d, failing checks: %s"
                        % (returncode, ", ".join(bad[:8]) or "(summary only)"))
    return count, fails


def shipped_max_devices() -> int:
    text = CONFIG_H.read_text(encoding="utf-8", errors="replace")
    match = re.search(r"^#define\s+P4_CONFIG_USB_MSC_MAX_DEVICES\s+(\d+)",
                      text, re.MULTILINE)
    if match is None:
        raise GateError("P4_CONFIG_USB_MSC_MAX_DEVICES missing from config header")
    return int(match.group(1))


def audit_wiring(data: Dict[str, Any]) -> List[str]:
    """Reject a tree where the shipped MSC transitions drift from the model."""
    problems: List[str] = []
    if not USB_C.is_file() or not LAYOUT_SRC.is_file() or not USB_LAYOUT_TEST.is_file():
        return ["shipped USB source/test is missing"]
    usb = USB_C.read_text(encoding="utf-8", errors="replace")
    for marker in (
        "P4_CONFIG_USB_MSC_MAX_DEVICES", "all %d slots busy",
        "s_usb_msc[slot].connected && s_usb_msc[slot].device != NULL",
        "slot_state->connecting = true;", "if (!slot_state->connecting)",
        "slot_state->connected = true;", "slot_state->connecting = false;",
        "s_usb_msc[slot].device == event.data.msc_disconnected.handle",
        "memset(&s_usb_msc[slot], 0, sizeof(s_usb_msc[slot]))",
        "msc_host_install_device(", "usb_msc_unmount_locked(",
        "usb_mouse_parse_layout(", "usb_consumer_parse_layout(",
        "using the boot layout (wheel unavailable)",
        "usb_gamepad_parse_layout(", "usb_gamepad_decode_report(",
        "app_gamepad_attach(", "app_gamepad_update(", "app_gamepad_detach(",
        "app_raw_input_publish(",
    ):
        if marker not in usb:
            problems.append("usb.c lost %s" % marker)
    if int(data["max_devices"]) != shipped_max_devices():
        problems.append("fixture max_devices=%s disagrees with config=%d"
                        % (data["max_devices"], shipped_max_devices()))
    return problems


def compile_and_run(data: Dict[str, Any], cc: str, work: Path,
                    model_source: Path, verbose: bool) -> Tuple[int, int]:
    harness = work / "usb_harness.c"
    binary = work / ("usb_harness%s" % (".exe" if os.name == "nt" else ""))
    harness.write_text(render_harness(data), encoding="utf-8", newline="\n")
    cmd = [
        cc, "-std=gnu99", "-Wall", "-Wextra", "-Werror",
        "-I", str(FIX_DIR), "-I", str(LAYOUT_SRC.parent),
        "-I", str((ROOT / "components" / "applib")),
        str(LAYOUT_SRC), str(model_source), str(harness), "-o", str(binary),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, cwd=str(ROOT), timeout=120)
    if proc.returncode != 0 or not binary.is_file():
        raise GateError("harness compile failed (rc=%d): %s"
                        % (proc.returncode, (proc.stdout + proc.stderr)[-1600:]))
    try:
        run = subprocess.run([str(binary)], capture_output=True, text=True,
                             cwd=str(work), timeout=60)
    except subprocess.TimeoutExpired:
        raise GateError("harness run timed out")
    if verbose:
        print(run.stdout)
    count, _fails = parse_output(run.stdout + run.stderr, run.returncode)
    return count, 0


def run_gate(fixture: Path, cc: str, *, model_source: Path | None = None,
             verbose: bool = False, skip_audit: bool = False) -> Tuple[int, int]:
    data = load_fixture(fixture)
    if not skip_audit:
        problems = audit_wiring(data)
        if problems:
            raise GateError("wiring audit failed: " + "; ".join(problems))
    for src in (LAYOUT_SRC, MODEL_SRC, MODEL_HEADER):
        if not src.is_file():
            raise GateError("required source is missing: %s" % src)
    with tempfile.TemporaryDirectory(prefix="usb-gate-") as tmp:
        work = Path(tmp)
        copied = work / "usb_msc_state.c"
        copied.write_bytes((model_source or MODEL_SRC).read_bytes())
        count, _ = compile_and_run(data, cc, work, copied, verbose)
        minimum = int(data.get("min_checks", 0))
        if count < minimum:
            raise GateError("vacuous harness: %d checks, need >= %d" % (count, minimum))
        return count, 0


def self_test(cc: str) -> int:
    """Red canaries: fake attach success on a full bus / on a failed enum."""
    data = load_fixture(FIXTURE)
    checks: List[Tuple[str, bool]] = []

    def report(count: int, fail: int = 0, *, names=None):
        names = names or ["c%d" % i for i in range(count)]
        lines = [BEGIN + " tag=selftest"]
        lines += ["usb.check %s %s" % (name, "FAIL" if i < fail else "ok")
                  for i, name in enumerate(names)]
        lines += [SUMMARY + " checks=%d fail=%d" % (count, fail), END]
        return "\n".join(lines) + "\n"

    def must_fail(name: str, raw: str, rc: int = 0) -> None:
        try:
            parse_output(raw, rc)
            ok = False
        except GateError:
            ok = True
        checks.append((name, ok))

    try:
        count, failures = parse_output(report(2), 0)
        checks.append(("clean report accepted", count == 2 and failures == 0))
    except GateError as exc:
        print("  clean report unexpectedly failed: %s" % exc)
        checks.append(("clean report accepted", False))
    must_fail("missing markers rejected",
              "\n".join(report(2).splitlines()[1:]) + "\n")
    must_fail("summary mismatch rejected", report(2).replace("checks=2", "checks=3"))
    must_fail("failing check rejected", report(2, fail=1))
    must_fail("nonzero exit rejected", report(2), rc=1)
    must_fail("duplicate name rejected", report(2, names=["dup", "dup"]))

    model = MODEL_SRC.read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="usb-gate-self-") as tmp:
        work = Path(tmp)
        source = work / "usb_msc_state.c"

        # Canary 1: fake attach success - a fifth device on a full bus.
        bound = "if (slot < 0 || slot >= model->count) {"
        if bound not in model:
            raise GateError("cannot stage fake-attach canary: bound marker missing")
        source.write_text(model.replace(bound, "if (false) {", 1),
                          encoding="utf-8", newline="\n")
        try:
            run_gate(FIXTURE, cc, model_source=source, skip_audit=True)
            caught = False
        except GateError:
            caught = True
        checks.append(("fake USB attach on full bus goes red", caught))

        # Canary 2: a failed enumeration must never report a connected device.
        failed = "if (!ok || device == NULL) {"
        if failed not in model:
            raise GateError("cannot stage failed-enum canary: marker missing")
        source.write_text(model.replace(failed, "if (false) {", 1),
                          encoding="utf-8", newline="\n")
        try:
            run_gate(FIXTURE, cc, model_source=source, skip_audit=True)
            caught = False
        except GateError:
            caught = True
        checks.append(("fake success on failed enum goes red", caught))

        # Canary 3: hardware attach may not be relabelled PASS in the fixture.
        bad = json.loads(json.dumps(data))
        bad["hardware_attach"]["status"] = "PASS"
        bad_fixture = work / "bad.json"
        bad_fixture.write_text(json.dumps(bad), encoding="utf-8", newline="\n")
        try:
            run_gate(bad_fixture, cc)
            caught = False
        except GateError:
            caught = True
        checks.append(("hardware attach relabelled PASS goes red", caught))

        try:
            count, failures = run_gate(FIXTURE, cc)
            clean = failures == 0 and count >= int(data.get("min_checks", 0))
        except GateError as exc:
            print("  clean fixture unexpectedly failed: %s" % exc)
            clean = False
        checks.append(("clean fixture goes green", clean))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    print("host_usb_gate self-test: %s (%d canaries)"
          % ("PASS" if all(ok for _n, ok in checks) else "FAIL", len(checks)))
    return 0 if all(ok for _n, ok in checks) else 1


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Board-free USB MSC state gate")
    parser.add_argument("--check", action="store_true", help="run the gate (default)")
    parser.add_argument("--fixture", type=Path, default=FIXTURE)
    parser.add_argument("--cc", default=os.environ.get("CC") or
                        shutil.which("gcc") or shutil.which("cc") or "gcc",
                        help="C compiler for the mock harness")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args(argv)

    if args.self_test:
        return self_test(args.cc)
    hw = load_fixture(args.fixture)["hardware_attach"]
    try:
        count, failures = run_gate(args.fixture, args.cc, verbose=args.verbose)
    except GateError as exc:
        print("HOST USB GATE FAIL: %s" % exc)
        return 1
    print("host_usb_gate: PASS (%d checks, %d failures)" % (count, failures))
    print("SKIP usb.attach.hardware: %s" % hw["reason"])
    print("HOST USB GATE OK - board-free pre-gate only, NOT hardware sign-off")
    return 0


if __name__ == "__main__":
    sys.exit(main())
