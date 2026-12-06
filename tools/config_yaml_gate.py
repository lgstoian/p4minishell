#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""config_yaml_gate.py - keep p4minishell_config.yaml parseable and in sync.

The YAML file is the documented source of truth for the C config header. It
must parse, must not contain duplicate keys, and its version stamps must match
P4_CONFIG_VERSION_{MAJOR,MINOR,PATCH} in p4minishell_config.h. A stale
`P4MiniShell/vX.Y.Z` User-Agent or boot banner is a defect, not history.

Usage:
    python tools/config_yaml_gate.py --check
    python tools/config_yaml_gate.py --self-test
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
YAML_PATH = os.path.join(ROOT, "p4minishell_config.yaml")
HEADER_PATH = os.path.join(ROOT, "p4minishell_config.h")
STAMP_RE = re.compile(r"P4MiniShell\s*/?\s*v?(\d+\.\d+\.\d+)", re.IGNORECASE)
MAJOR_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_MAJOR\s+(\d+)")
MINOR_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_MINOR\s+(\d+)")
PATCH_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_PATCH\s+(\d+)")


def header_version(header_text: str) -> str:
    """Return MAJOR.MINOR.PATCH from the C header, or '' if unreadable."""
    parts = []
    for rx in (MAJOR_RE, MINOR_RE, PATCH_RE):
        m = rx.search(header_text)
        if not m:
            return ""
        parts.append(m.group(1))
    return ".".join(parts)


def _check_node(node, errors, path="$"):
    """Reject duplicate mapping keys; PyYAML alone silently keeps the last."""
    if isinstance(node, yaml.MappingNode):
        seen = set()
        for key_node, value_node in node.value:
            key = getattr(key_node, "value", str(key_node))
            if key in seen:
                errors.append("duplicate key %s at %s" % (key, path))
            seen.add(key)
            _check_node(value_node, errors, "%s.%s" % (path, key))
    elif isinstance(node, yaml.SequenceNode):
        for i, child in enumerate(node.value):
            _check_node(child, errors, "%s[%d]" % (path, i))


def validate_yaml_text(text: str, version: str) -> list:
    """Return a list of defects; empty means the YAML is a clean source of truth."""
    errors = []
    if yaml is None:
        return ["PyYAML is not installed (pip install PyYAML)"]
    try:
        node = yaml.compose(text, Loader=yaml.SafeLoader)
        data = yaml.safe_load(text)
    except yaml.YAMLError as exc:
        return ["YAML parse error: %s" % exc]
    if node is not None:
        _check_node(node, errors)
    if not isinstance(data, dict):
        return errors + ["top level must be a mapping"]
    actual = str(data.get("config_version", ""))
    if version and actual != version:
        errors.append("config_version=%r but header is %r" % (actual, version))
    for m in STAMP_RE.finditer(text):
        if m.group(1) != version:
            errors.append("stale version stamp %r (header is %r)"
                          % (m.group(0), version))
    return errors


def check() -> int:
    if yaml is None:
        print("config_yaml_gate: PyYAML is not installed")
        return 1
    with open(HEADER_PATH, "r", encoding="utf-8") as fh:
        version = header_version(fh.read())
    if not version:
        print("config_yaml_gate: cannot read P4_CONFIG_VERSION_*")
        return 1
    with open(YAML_PATH, "r", encoding="utf-8") as fh:
        errors = validate_yaml_text(fh.read(), version)
    for item in errors:
        print("config_yaml_gate: " + item)
    print("config_yaml_gate: %s (version %s)"
          % ("FAIL" if errors else "PASS", version))
    return 1 if errors else 0


def self_test() -> int:
    """Red canaries: each broken source must be rejected, clean source accepted."""
    clean = ('config_version: "1.7.0"\n'
             'shell_identity:\n'
             '  boot_message: "P4MiniShell v1.7.0 ready"\n'
             '  user_agent: "P4MiniShell/v1.7.0 httpget"\n')
    cases = [
        ("clean source accepted", clean, [], True),
        ("broken indentation rejected",
         'config_version: "1.7.0"\nimage:\n  max_bytes: 1\nblitmany_max:\n'
         '      value: 64\n    font_extended:\n      value: 1\n',
         ["YAML parse error"], False),
        ("duplicate key rejected",
         'config_version: "1.7.0"\nchat:\n  host_defer_peer: 1\n'
         '  host_defer_peer: 2\n',
         ["duplicate key"], False),
        ("version mismatch rejected",
         'config_version: "1.6.0"\n', ["config_version"], False),
        ("stale user agent rejected",
         'config_version: "1.7.0"\nua: "P4MiniShell/v0.31.0 httpget"\n',
         ["stale version stamp"], False),
    ]
    failed = 0
    for name, text, needles, expect_clean in cases:
        errors = validate_yaml_text(text, "1.7.0")
        ok = (not errors) if expect_clean else any(
            any(needle in item for item in errors) for needle in needles)
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        failed += 0 if ok else 1
    print("config_yaml_gate self-test: %s (%d canaries)"
          % ("PASS" if failed == 0 else "FAIL", len(cases)))
    return 1 if failed else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true", help="validate the committed YAML")
    ap.add_argument("--self-test", action="store_true", help="run red canaries")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main())
