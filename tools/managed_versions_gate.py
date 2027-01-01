#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""managed_versions_gate.py - keep the managed-component set frozen and honest.

The firmware build is only reproducible when the managed components agree
across every surface that can resolve them. This gate reads the shipped
manifests and lock files (never a build directory) and rejects a tree where:

  * the ESP-IDF version is not the frozen 5.5.7 (CI container, root sdkconfigs,
    coprocessor lock);
  * LVGL is not the frozen 9.6.1 (main/test manifests, vendored LVGL tree);
  * `esp_hosted` differs between the host and the ESP32-C6 co-processor;
  * a manifest pins an exact version the matching `dependencies.lock` does not
    resolve (or vice versa);
  * a current-state source still carries a stale toolchain/component token
    (`5.5.5`, `5.5.6`, `9.5.0`, `esp_lvgl_port 2.9.0`);
  * a vendored `managed_components/` directory is missing from `licence.md`.

Historical files (`changelog.md`, `RELEASE_NOTES_*.md`, the archived
`roadmap.proposed.md`, `docs/AUDIT_*.md`) are deliberately not scanned: they
are allowed to describe old builds.

Usage:
    python tools/managed_versions_gate.py --check
    python tools/managed_versions_gate.py --self-test

No board, no network, no build directory. A pass is a board-free pre-gate only,
never hardware sign-off (harness.md §0/§2.2).
"""
from __future__ import annotations

import argparse
import glob
import os
import re
import sys

try:
    import yaml
except ImportError:  # pragma: no cover - CI installs PyYAML
    yaml = None

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# The frozen toolchain. A bump is one edit here plus the manifests/locks.
IDF_VERSION = "5.5.7"
LVGL_VERSION = "9.6.1"
HOSTED_VERSION = "3.1.0"

MAIN_MANIFEST = os.path.join("main", "idf_component.yml")
TEST_MANIFEST = os.path.join("test", "main", "idf_component.yml")
TAB5_BSP_MANIFEST = os.path.join("boards", "m5stack_tab5", "board_bsp",
                                 "idf_component.yml")
JC_BSP_MANIFEST = os.path.join("managed_components",
                               "espressif__esp32_p4_function_ev_board",
                               "idf_component.yml")
C6_MANIFEST = os.path.join("coprocessor", "esp32c6_slave", "main",
                           "idf_component.yml")

ROOT_LOCK = "dependencies.lock"
TEST_LOCK = os.path.join("test", "dependencies.lock")
C6_LOCK = os.path.join("coprocessor", "esp32c6_slave", "dependencies.lock")

VENDORED_LVGL = os.path.join("managed_components", "lvgl__lvgl",
                             "idf_component.yml")
VENDORED_LVGL_PORT = os.path.join("managed_components", "espressif__esp_lvgl_port",
                                  "idf_component.yml")

CI_FILES = (os.path.join(".github", "workflows", "build.yml"),
            os.path.join(".github", "workflows", "release.yml"))
ROOT_SDKCONFIGS = ("sdkconfig.jc1060p470c", "sdkconfig.m5stack_tab5")

# Current-state files only. Historical records are allowed to carry old tokens.
CURRENT_DOCS = (
    "readme.md", "ai-context.md", "AGENTS.md", "harness.md", "PORTING.md",
    "SDK.md", "documentation.md", "schematics.md", "SECURITY.md", "command.md",
    "batch.md", "architecture.md", "API.md", "ABI.md", "editor.md",
    os.path.join("test", "README.md"),
)

STALE_TOKENS = ("5.5.5", "5.5.6", "9.5.0", "9.6.0~1")

# Historical notes in current-state docs that legitimately name an old
# toolchain. They are scrubbed before the stale-token scan.
HISTORICAL_PHRASES = (
    "C:/esp/v5.5.5",
    "IDF 5.5.5 entirely",
    "esp_lvgl_port 2.9.0 unchanged",
    "LVGL 9.6.0~1 upgrade",
    "9.6.0~1 registry",
)


def _read(path):
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        return handle.read()


def _yaml_map(text):
    """Return the manifest's `dependencies` map (name -> version or None)."""
    if yaml is None:
        raise RuntimeError("PyYAML is required (python -m pip install PyYAML)")
    data = yaml.safe_load(text) or {}
    deps = data.get("dependencies") or {}
    out = {}
    for name, spec in deps.items():
        if isinstance(spec, dict):
            version = spec.get("version")
        else:
            version = spec
        out[str(name)] = "" if version is None else str(version)
    return out


def _lock_map(text):
    """Return the lock's `dependencies` map (name -> resolved version)."""
    if yaml is None:
        raise RuntimeError("PyYAML is required (python -m pip install PyYAML)")
    data = yaml.safe_load(text) or {}
    deps = data.get("dependencies") or {}
    return {str(name): str((spec or {}).get("version", ""))
            for name, spec in deps.items()}


def _top_level_version(text):
    """Read the manifest's own top-level `version:` (vendored components)."""
    if yaml is None:
        raise RuntimeError("PyYAML is required (python -m pip install PyYAML)")
    data = yaml.safe_load(text) or {}
    return str(data.get("version", ""))


def is_exact_pin(pin):
    """A pin is exact when it names one release (optionally with a `~N` rev)."""
    return bool(re.fullmatch(r"v?\d+\.\d+\.\d+(~\d+)?", str(pin).strip()))


def normalise_pin(pin):
    return str(pin).strip().lstrip("v")


def lock_lookup(lock, name):
    """Resolve a manifest key to a lock entry, tolerating a missing namespace."""
    if name in lock:
        return lock[name]
    if "/" not in name:
        qualified = "espressif/" + name
        if qualified in lock:
            return lock[qualified]
    return None


def parity_errors(manifest, lock, label):
    """Exact manifest pins that the lock does not resolve to the same version."""
    errors = []
    for name, pin in manifest.items():
        if name == "idf" or not is_exact_pin(pin):
            continue
        resolved = lock_lookup(lock, name)
        if resolved is None:
            errors.append("%s: %s=%s is not in the lock" % (label, name, pin))
        elif normalise_pin(resolved) != normalise_pin(pin):
            errors.append("%s: %s pinned %s but lock resolves %s"
                          % (label, name, pin, resolved))
    return errors


def stale_tokens(text):
    scrubbed = text
    for phrase in HISTORICAL_PHRASES:
        scrubbed = scrubbed.replace(phrase, "")
    return [token for token in STALE_TOKENS if token in scrubbed]


def missing_licence(dir_names, licence_text):
    return [name for name in dir_names if name not in licence_text]


def _managed_dirs():
    pattern = os.path.join(ROOT, "managed_components", "*")
    return sorted(os.path.basename(p) for p in glob.glob(pattern)
                  if os.path.isdir(p))


def check():
    problems = []

    # -- frozen toolchain ---------------------------------------------------
    for rel in CI_FILES:
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            problems.append("missing CI file %s" % rel)
            continue
        if "espressif/idf:v" + IDF_VERSION not in _read(path):
            problems.append("%s: container is not espressif/idf:v%s"
                            % (rel, IDF_VERSION))

    for rel in ROOT_SDKCONFIGS:
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            problems.append("missing %s" % rel)
            continue
        if 'CONFIG_IDF_INIT_VERSION="%s"' % IDF_VERSION not in _read(path):
            problems.append("%s: CONFIG_IDF_INIT_VERSION is not %s"
                            % (rel, IDF_VERSION))

    c6_lock_path = os.path.join(ROOT, C6_LOCK)
    if not os.path.isfile(c6_lock_path):
        problems.append("missing %s" % C6_LOCK)
    else:
        c6_lock = _lock_map(_read(c6_lock_path))
        if c6_lock.get("idf") != IDF_VERSION:
            problems.append("%s: idf resolves %s, want %s"
                            % (C6_LOCK, c6_lock.get("idf"), IDF_VERSION))

    # -- frozen LVGL --------------------------------------------------------
    for rel in (MAIN_MANIFEST, TEST_MANIFEST):
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            problems.append("missing %s" % rel)
            continue
        pin = _yaml_map(_read(path)).get("lvgl/lvgl")
        if normalise_pin(pin or "") != LVGL_VERSION:
            problems.append("%s: lvgl/lvgl pin is %r, want %s"
                            % (rel, pin, LVGL_VERSION))

    vendored = os.path.join(ROOT, VENDORED_LVGL)
    if os.path.isfile(vendored):
        version = _top_level_version(_read(vendored))
        if normalise_pin(version) != LVGL_VERSION:
            problems.append("%s: vendored LVGL is %s, want %s"
                            % (VENDORED_LVGL, version, LVGL_VERSION))

    # The vendored esp_lvgl_port tree must match the manifest pin.
    vendored_port = os.path.join(ROOT, VENDORED_LVGL_PORT)
    if os.path.isfile(vendored_port):
        main_pin = _yaml_map(_read(os.path.join(ROOT, MAIN_MANIFEST))).get(
            "espressif/esp_lvgl_port")
        port_version = _top_level_version(_read(vendored_port))
        if normalise_pin(port_version) != normalise_pin(main_pin or ""):
            problems.append(
                "%s: vendored %s != main pin %s"
                % (VENDORED_LVGL_PORT, port_version, main_pin))

    # -- host / co-processor esp_hosted parity ------------------------------
    hosted = {}
    for rel in (MAIN_MANIFEST, TEST_MANIFEST, C6_MANIFEST):
        path = os.path.join(ROOT, rel)
        if os.path.isfile(path):
            hosted[rel] = _yaml_map(_read(path)).get("espressif/esp_hosted")
    for rel, pin in hosted.items():
        if normalise_pin(pin or "") != HOSTED_VERSION:
            problems.append("%s: esp_hosted pin is %r, want %s"
                            % (rel, pin, HOSTED_VERSION))

    # -- manifest vs lock parity -------------------------------------------
    for manifest_rel, lock_rel in ((MAIN_MANIFEST, ROOT_LOCK),
                                   (TEST_MANIFEST, TEST_LOCK)):
        mpath = os.path.join(ROOT, manifest_rel)
        lpath = os.path.join(ROOT, lock_rel)
        if not os.path.isfile(mpath) or not os.path.isfile(lpath):
            problems.append("missing %s / %s" % (manifest_rel, lock_rel))
            continue
        problems.extend(parity_errors(_yaml_map(_read(mpath)),
                                      _lock_map(_read(lpath)), manifest_rel))

    # -- stale toolchain / component tokens --------------------------------
    for rel in CURRENT_DOCS + (MAIN_MANIFEST, TEST_MANIFEST,
                               TAB5_BSP_MANIFEST, JC_BSP_MANIFEST, C6_MANIFEST,
                               ROOT_LOCK, TEST_LOCK, C6_LOCK) + ROOT_SDKCONFIGS:
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            continue
        found = stale_tokens(_read(path))
        if found:
            problems.append("%s: stale token(s) %s"
                            % (rel, ", ".join(found)))

    # -- attribution --------------------------------------------------------
    licence_path = os.path.join(ROOT, "licence.md")
    if os.path.isfile(licence_path):
        missing = missing_licence(_managed_dirs(), _read(licence_path))
        if missing:
            problems.append("licence.md does not name: " + ", ".join(missing))
    else:
        problems.append("missing licence.md")

    print("managed_versions_gate: %s"
          % ("PASS" if not problems else "FAIL (%d problem%s)"
             % (len(problems), "" if len(problems) == 1 else "s")))
    for problem in problems:
        print("  " + problem)
    return 0 if not problems else 1


# -- self-test ---------------------------------------------------------------

def self_test():
    checks = []

    def ck(name, cond):
        checks.append((name, bool(cond)))
        print("canary: managed_versions %s %s" % (name, "OK" if cond else "FAIL"))

    ck("exact pin accepts 3.1.0", is_exact_pin("3.1.0"))
    ck("exact pin accepts 1.2.0~1", is_exact_pin("1.2.0~1"))
    ck("exact pin rejects caret", not is_exact_pin("^1.0.1"))
    ck("exact pin rejects star", not is_exact_pin("*"))
    ck("exact pin rejects range", not is_exact_pin(">=0.1.1,<1.0.0"))
    ck("normalise strips v", normalise_pin("v9.6.1") == "9.6.1")

    lock = {"espressif/esp_hosted": "3.1.0", "lvgl/lvgl": "9.6.1"}
    ck("lock lookup exact", lock_lookup(lock, "espressif/esp_hosted") == "3.1.0")
    ck("lock lookup adds namespace", lock_lookup(lock, "lvgl/lvgl") == "9.6.1")
    ck("lock lookup missing", lock_lookup(lock, "espressif/nope") is None)

    good_manifest = {"espressif/esp_hosted": "3.1.0", "zlib": "^1.3.1"}
    ck("parity accepts matching exact pin",
       not parity_errors(good_manifest, lock, "main"))
    bad_manifest = {"espressif/esp_hosted": "3.0.10"}
    ck("parity rejects a drifted exact pin",
       len(parity_errors(bad_manifest, lock, "main")) == 1)
    loose_manifest = {"esp_lcd_st7123": "^1.0.2"}
    ck("parity skips a range pin",
       not parity_errors(loose_manifest, lock, "main"))

    ck("stale token found", stale_tokens("ESP-IDF 5.5.6") == ["5.5.6"])
    ck("stale token clean", not stale_tokens("ESP-IDF 5.5.7 / LVGL 9.6.1"))
    ck("stale lvgl string found",
       "9.6.0~1" in stale_tokens("uses LVGL 9.6.0~1"))
    ck("licence coverage finds a gap",
       missing_licence(["espressif__esp_hosted", "espressif__newpart"],
                       "`espressif__esp_hosted`") == ["espressif__newpart"])
    ck("licence coverage complete",
       not missing_licence(["espressif__esp_hosted"],
                           "`espressif__esp_hosted`"))

    bad = sum(1 for _, ok in checks if not ok)
    print("managed_versions self-test: %d check(s), %d failure(s)"
          % (len(checks), bad))
    return 1 if bad else 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="validate the frozen managed-component set")
    parser.add_argument("--self-test", action="store_true",
                        help="run the board-free red canaries")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main())
