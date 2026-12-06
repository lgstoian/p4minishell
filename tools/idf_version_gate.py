#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""idf_version_gate.py - keep the active firmware/IDF version stamps consistent.

The project declares its "active" version in several places. This gate reads
only those CURRENT-state sources and rejects a tree where they disagree:

  * p4minishell_config.yaml `config_version` must equal the
    P4_CONFIG_VERSION_{MAJOR,MINOR,PATCH} triple in p4minishell_config.h.
  * `CONFIG_IDF_INIT_VERSION` in sdkconfig.jc1060p470c and
    sdkconfig.m5stack_tab5 must equal the ESP-IDF version in the
    `espressif/idf:vX.Y.Z` container used by .github/workflows/build.yml.
  * Curated current-state docs must not still carry the previous release
    stamps (`v1.6.0` or `5.5.5`). Historical files (changelog.md,
    RELEASE_NOTES_v1.6.0.md) are deliberately NOT read: they are allowed to
    describe the old release.

No dependency beyond the stdlib and PyYAML (already used by
tools/config_yaml_gate.py).

Usage:
    python tools/idf_version_gate.py --check
    python tools/idf_version_gate.py --self-test
"""
from __future__ import annotations

import argparse
import os
import re
import sys

try:
    import yaml
except ImportError:  # pragma: no cover - CI installs PyYAML
    yaml = None

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

YAML_FILE = "p4minishell_config.yaml"
HEADER_FILE = "p4minishell_config.h"
CI_FILE = os.path.join(".github", "workflows", "build.yml")
SDKCONFIG_FILES = ("sdkconfig.jc1060p470c", "sdkconfig.m5stack_tab5")

# Current-state docs only. changelog.md and RELEASE_NOTES_v1.6.0.md are
# historical records and are intentionally absent from this list.
CURATED_DOCS = (
    "AGENTS.md",
    "architecture.md",
    "documentation.md",
    "harness.md",
    "readme.md",
    "command.md",
    "ABI.md",
    "API.md",
    "SDK.md",
    "SECURITY.md",
    "editor.md",
    "schematics.md",
    os.path.join("test", "README.md"),
)
STALE_TOKENS = ("v1.6.0", "5.5.5")  # "v5.5.5" contains "5.5.5"

# Legitimate historical/feature-origin mentions inside current-state docs.
# A "New in v1.6.0" heading or a proof caption explaining that an image is
# not a v1.6.0 device capture is history, not a stale build stamp.
HISTORICAL_PHRASES = (
    "not a new v1.6.0",
    "**New in v1.6.0",
    "for v1.6.0.",
    "Alongside v1.6.0",
    "v1.6.0 adds",
    "the new v1.6.0 subsystem gates",
    "v1.6.0:**",
    "As of v1.6.0",
    "v1.6.0 historical",
    "over v1.6.0",
    "over the v1.6.0",
)

MAJOR_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_MAJOR\s+(\d+)")
MINOR_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_MINOR\s+(\d+)")
PATCH_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_PATCH\s+(\d+)")
IDF_INIT_RE = re.compile(
    r'^\s*CONFIG_IDF_INIT_VERSION\s*=\s*"?(\d+\.\d+\.\d+)"?\s*(?:#.*)?$',
    re.MULTILINE,
)
CI_IDF_RE = re.compile(r"espressif/idf:v(\d+\.\d+\.\d+)")
STALE_RE = re.compile(r"v1\.6\.0|5\.5\.5")
# A `vX.Y.Z` stamp newer than the header is a future release: no historical
# exemption can apply, because history never contains a version that has not
# shipped yet. Past versions are left to STALE_RE/HISTORICAL_PHRASES so release
# notes and changelog-style references stay legitimate.
PROJECT_STAMP_RE = re.compile(r"v(\d+)\.(\d+)\.(\d+)")


def _version_tuple(text: str):
    parts = text.split(".")
    if len(parts) != 3 or not all(p.isdigit() for p in parts):
        return None
    return tuple(int(p) for p in parts)


def future_stamps(text: str, current: str):
    """Yield (line_number, stamp) for stamps newer than ``current``.

    Only stamps on the header's own major line are considered. ESP-IDF and
    third-party versions share the ``vX.Y.Z`` shape (``v5.5.6`` today), so a
    bare numeric comparison would call every IDF release a future firmware
    version; a firmware stamp carries the firmware major (``v1.7.1``).
    """
    limit = _version_tuple(current)
    if limit is None:
        return
    for lineno, line in enumerate(text.splitlines(), 1):
        for m in PROJECT_STAMP_RE.finditer(line):
            got = _version_tuple(m.group(0)[1:])
            if (got is not None and got[0] == limit[0] and got > limit):
                yield lineno, m.group(0)



def header_version(text: str) -> str:
    """Return MAJOR.MINOR.PATCH from the C header, or '' if unreadable."""
    parts = []
    for rx in (MAJOR_RE, MINOR_RE, PATCH_RE):
        m = rx.search(text)
        if not m:
            return ""
        parts.append(m.group(1))
    return ".".join(parts)


def yaml_version(text: str) -> tuple[str, str]:
    """Return (config_version, error). PyYAML is the only non-stdlib dep."""
    if yaml is None:
        return "", "PyYAML is not installed (pip install PyYAML)"
    try:
        data = yaml.safe_load(text)
    except yaml.YAMLError as exc:
        return "", "YAML parse error: %s" % exc
    if not isinstance(data, dict):
        return "", "top level of %s must be a mapping" % YAML_FILE
    return str(data.get("config_version", "")), ""


def ci_idf_version(text: str) -> tuple[str, str]:
    """Return (IDF version, error) from the espressif/idf container tag(s)."""
    found = CI_IDF_RE.findall(text)
    if not found:
        return "", "no 'espressif/idf:vX.Y.Z' container in %s" % CI_FILE
    if any(value != found[0] for value in found):
        return "", "conflicting espressif/idf container tags in %s: %s" % (
            CI_FILE, ", ".join(sorted(set(found))))
    return found[0], ""


def sdkconfig_idf_version(text: str) -> str:
    """Return CONFIG_IDF_INIT_VERSION, or '' when absent/malformed."""
    m = IDF_INIT_RE.search(text)
    return m.group(1) if m else ""


def _doc_stamps(text: str):
    """Yield (line_number, stale_token) for every stale stamp in a doc."""
    for m in STALE_RE.finditer(text):
        yield text.count("\n", 0, m.start()) + 1, m.group(0)


def curated_doc_paths():
    """Paths (relative to ROOT) of the current-state docs to inspect."""
    docs = list(CURATED_DOCS)
    tutorials = [
        os.path.basename(p) for p in sorted(
            p for p in _glob_root("tutorial_*.md") if os.path.isfile(p))
    ]
    return docs + tutorials


def _glob_root(pattern: str):
    import glob
    return glob.glob(os.path.join(ROOT, pattern))


def required_sources():
    """Logical source keys used by both --check and --self-test."""
    return [YAML_FILE, HEADER_FILE, CI_FILE] + list(SDKCONFIG_FILES) + curated_doc_paths()


def clean_sources(project_version="1.7.0", idf_version="5.6.0"):
    """A fully consistent in-memory tree, used as the --self-test green case."""
    sources = {
        YAML_FILE: 'config_version: "%s"\n' % project_version,
        HEADER_FILE:
            "#define P4_CONFIG_VERSION_MAJOR %s\n"
            "#define P4_CONFIG_VERSION_MINOR %s\n"
            "#define P4_CONFIG_VERSION_PATCH %s\n" % tuple(project_version.split(".")),
        CI_FILE: "container: espressif/idf:v%s\n" % idf_version,
    }
    for path in SDKCONFIG_FILES:
        sources[path] = 'CONFIG_IDF_INIT_VERSION="%s"\n' % idf_version
    for path in curated_doc_paths():
        sources[path] = "# Current state: firmware v%s, ESP-IDF v%s\n" % (
            project_version, idf_version)
    return sources


def validate_sources(sources) -> list:
    """Return all defects in a {source_key: text} mapping; [] means consistent."""
    errors = []

    def text_of(key):
        if key not in sources:
            errors.append("missing required source: %s" % key)
            return ""
        return sources[key]

    # 1. YAML config_version vs C header triple.
    cfg_text = text_of(YAML_FILE)
    hdr_text = text_of(HEADER_FILE)
    header = header_version(hdr_text)
    if not header:
        errors.append("cannot read P4_CONFIG_VERSION_{MAJOR,MINOR,PATCH} in %s"
                      % HEADER_FILE)
    cfg, cfg_error = yaml_version(cfg_text) if cfg_text else ("", "")
    if cfg_error:
        errors.append(cfg_error)
    if header and cfg and cfg != header:
        errors.append("%s config_version=%r but %s is v%s"
                      % (YAML_FILE, cfg, HEADER_FILE, header))
    elif header and not cfg and not cfg_error:
        errors.append("%s has no config_version (header is v%s)"
                      % (YAML_FILE, header))

    # 2. Per-board sdkconfig IDF_INIT_VERSION vs the CI container tag.
    ci_text = text_of(CI_FILE)
    ci_idf, ci_error = ci_idf_version(ci_text) if ci_text else ("", "")
    if ci_error:
        errors.append(ci_error)
    for path in SDKCONFIG_FILES:
        board_text = text_of(path)
        if not board_text:
            continue
        board_idf = sdkconfig_idf_version(board_text)
        if not board_idf:
            errors.append("%s has no readable CONFIG_IDF_INIT_VERSION" % path)
        elif ci_idf and board_idf != ci_idf:
            errors.append("%s CONFIG_IDF_INIT_VERSION=%r but %s declares "
                          "espressif/idf:v%s"
                          % (path, board_idf, CI_FILE, ci_idf))

    # 3. No previous-release stamp in any current-state doc (full file scan).
    for path in curated_doc_paths():
        doc = text_of(path)
        lines = doc.splitlines()
        for line_no, token in _doc_stamps(doc):
            line = lines[line_no - 1] if 0 <= line_no - 1 < len(lines) else ""
            if any(phrase in line for phrase in HISTORICAL_PHRASES):
                continue
            errors.append("stale doc stamp %r in %s:%d" % (token, path, line_no))
        # A stamp newer than the header cannot be history: reject it outright,
        # even on a line that also carries a historical phrase.
        for line_no, token in future_stamps(doc, header):
            errors.append("future version stamp %r in %s:%d (header is v%s)"
                          % (token, path, line_no, header))
    return errors


def read_sources():
    """Read the real tree; unreadable files are reported by validate_sources."""
    sources = {}
    for path in required_sources():
        try:
            with open(os.path.join(ROOT, path), "r", encoding="utf-8",
                      errors="replace") as fh:
                sources[path] = fh.read()
        except OSError as exc:
            print("idf_version_gate: cannot read %s: %s" % (path, exc))
    return sources


def check() -> int:
    sources = read_sources()
    errors = validate_sources(sources)
    for item in errors:
        print("idf_version_gate: " + item)
    if errors:
        print("idf_version_gate: FAIL (%d error%s)"
              % (len(errors), "" if len(errors) == 1 else "s"))
        return 1
    project = header_version(sources.get(HEADER_FILE, ""))
    idf, _ = ci_idf_version(sources.get(CI_FILE, ""))
    print("idf_version_gate: PASS (firmware v%s, ESP-IDF v%s, %d docs clean)"
          % (project, idf, len(curated_doc_paths())))
    return 0


def self_test() -> int:
    """Red canaries: each broken source must be rejected; clean tree accepted."""
    cases = []

    cases.append(("clean tree accepted", clean_sources(), [], True))
    wrong_yaml = clean_sources()
    wrong_yaml[YAML_FILE] = 'config_version: "1.6.0"\n'
    cases.append(("wrong YAML version rejected", wrong_yaml,
                  ["config_version"], False))

    stale_sdkconfig = clean_sources()
    stale_sdkconfig[SDKCONFIG_FILES[0]] = 'CONFIG_IDF_INIT_VERSION="5.5.5"\n'
    cases.append(("stale sdkconfig version rejected", stale_sdkconfig,
                  ["CONFIG_IDF_INIT_VERSION"], False))

    wrong_ci = clean_sources(idf_version="5.6.0")
    wrong_ci[CI_FILE] = "container: espressif/idf:v5.5.5\n"
    cases.append(("wrong CI container tag rejected", wrong_ci,
                  ["espressif/idf"], False))

    stale_doc = clean_sources()
    stale_doc["AGENTS.md"] = "# Version: v1.6.0 (ESP-IDF v5.5.5)\n"
    cases.append(("stale doc stamp rejected", stale_doc,
                  ["stale doc stamp", "AGENTS.md"], False))

    future_doc = clean_sources()
    future_doc["command.md"] = "#### gfx vga (v1.7.1)\n"
    cases.append(("future version stamp rejected", future_doc,
                  ["future version stamp", "v1.7.1"], False))

    idf_current_ok = clean_sources()
    idf_current_ok["harness.md"] = "# ESP-IDF v5.6.0 and firmware v1.7.0\n"
    cases.append(("current IDF + firmware stamps accepted", idf_current_ok,
                  [], True))

    historical_ok = clean_sources()
    historical_ok["readme.md"] = "It is an additive expansion over v1.6.0.\n"
    cases.append(("historical 'over v1.6.0' accepted", historical_ok,
                  [], True))

    failed = 0
    for name, sources, needles, expect_clean in cases:
        errors = validate_sources(sources)
        ok = (not errors) if expect_clean else any(
            any(needle in item for item in errors) for needle in needles)
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        if not ok:
            for item in errors:
                print("      unexpected/missing reason: " + item)
        failed += 0 if ok else 1
    print("idf_version_gate self-test: %s (%d canaries)"
          % ("PASS" if failed == 0 else "FAIL", len(cases)))
    return 1 if failed else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true", help="validate the committed tree")
    ap.add_argument("--self-test", action="store_true", help="run red canaries")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main())
