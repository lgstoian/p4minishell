#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""config_yaml_gate.py - keep p4minishell_config.yaml parseable and in sync.

The YAML file is the documented source of truth for the C config header. It
must parse, must not contain duplicate keys, and its version stamps must match
P4_CONFIG_VERSION_{MAJOR,MINOR,PATCH} in p4minishell_config.h. A stale
`P4MiniShell/vX.Y.Z` User-Agent or boot banner is a defect, not history.

Every leaf that names its owning ``P4_CONFIG_*`` macro in its description is
also value-checked against that macro's definition in the header: documentation
that claims a different number than the code compiles is drift, and a reader
cannot tell which one is real. A definition that is assembled from other macros
(for example ``P4_CONFIG_VERSION_STRING``) is not a literal, so it is skipped
rather than reported as a false mismatch.

Two task stacks live in ``sdkconfig.defaults``, not in the C header; they are
checked against their ``CONFIG_ESP_*`` options so the three sources cannot
silently diverge.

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
SDKCONFIG_PATH = os.path.join(ROOT, "sdkconfig.defaults")
STAMP_RE = re.compile(r"P4MiniShell\s*/?\s*v?(\d+\.\d+\.\d+)", re.IGNORECASE)
MAJOR_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_MAJOR\s+(\d+)")
MINOR_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_MINOR\s+(\d+)")
PATCH_RE = re.compile(r"#define\s+P4_CONFIG_VERSION_PATCH\s+(\d+)")
DEFINE_RE = re.compile(
    r"^\s*#\s*define\s+(P4_CONFIG_[A-Z0-9_]+)\s+(.*)$", re.MULTILINE)
MACRO_REF_RE = re.compile(r"\bP4_CONFIG_[A-Z0-9_]+\b")
SDK_OPT_RE = re.compile(r"^\s*(CONFIG_[A-Za-z0-9_]+)\s*=\s*\"?(-?\d+)\"?\s*(?:#.*)?$",
                        re.MULTILINE)

# YAML task_stacks keys whose canonical location is sdkconfig.defaults.
SDKCONFIG_STACK_MAP = (
    ("task_stacks.main_task", "CONFIG_ESP_MAIN_TASK_STACK_SIZE"),
    ("task_stacks.system_event", "CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE"),
)


def header_version(header_text: str) -> str:
    """Return MAJOR.MINOR.PATCH from the C header, or '' if unreadable."""
    parts = []
    for rx in (MAJOR_RE, MINOR_RE, PATCH_RE):
        m = rx.search(header_text)
        if not m:
            return ""
        parts.append(m.group(1))
    return ".".join(parts)


def _strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", " ", text)


_C_SUFFIX_RE = re.compile(r"(?<![\w.])(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b")
_INT_TOKEN_RE = re.compile(r"[0-9a-fA-FxX+\-*/%()<>|&~\s]+")
_STR_PART_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')


def _c_unescape(part: str) -> str:
    out = []
    i = 0
    while i < len(part):
        c = part[i]
        if c == "\\" and i + 1 < len(part):
            nxt = part[i + 1]
            out.append({"n": "\n", "t": "\t", "r": "\r", '"': '"',
                        "\\": "\\", "0": "\0"}.get(nxt, nxt))
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def resolve_int_literal(raw: str):
    """Evaluate a self-contained C integer definition, else None.

    Handles decimal/hex constants, C integer suffixes, and the arithmetic the
    header uses for byte sizes (``(4 * 1024 * 1024)``). Anything containing an
    identifier (another macro) is composite and returns None, so the caller can
    skip it instead of inventing a comparison.
    """
    expr = _strip_c_comments(raw).strip()
    expr = _C_SUFFIX_RE.sub(r"\1", expr)
    if not expr or not _INT_TOKEN_RE.fullmatch(expr):
        return None
    try:
        return int(eval(expr, {"__builtins__": {}}, {}))  # noqa: S307 - char whitelist
    except Exception:  # noqa: BLE001 - any C construct we do not model
        return None


def resolve_str_literal(raw: str):
    """Return the string a definition is made of, or None when composite.

    Only adjacent string literals are accepted (``"a" "b"``); a definition that
    references another macro (``P4_CONFIG_VERSION_STRING``) is not comparable to
    a single YAML scalar and is skipped.
    """
    expr = _strip_c_comments(raw).strip()
    parts = _STR_PART_RE.findall(expr)
    if not parts:
        return None
    residue = _STR_PART_RE.sub("", expr).strip()
    if residue:
        return None
    return "".join(_c_unescape(p) for p in parts)


def parse_header_defines(header_text: str):
    """Map every P4_CONFIG_* macro to its raw definition text."""
    return {m.group(1): m.group(2).strip() for m in DEFINE_RE.finditer(header_text)}


def parse_sdkconfig_options(text: str):
    """Map CONFIG_* options to ints from an sdkconfig file's text."""
    return {m.group(1): int(m.group(2)) for m in SDK_OPT_RE.finditer(text)}


def _leaves(node, path="$"):
    """Yield ``(path, leaf)`` for every ``{value, description, ...}`` mapping."""
    if isinstance(node, dict):
        if "value" in node:
            yield path, node
            return
        for key, child in node.items():
            yield from _leaves(child, "%s.%s" % (path, key))
    elif isinstance(node, list):
        for i, child in enumerate(node):
            yield from _leaves(child, "%s[%d]" % (path, i))


def _as_int(value):
    """Best-effort integer view of a YAML scalar, or None."""
    if isinstance(value, bool):
        return int(value)
    if isinstance(value, int):
        return value
    if isinstance(value, float) and value.is_integer():
        return int(value)
    if isinstance(value, str):
        try:
            return int(value, 0)
        except ValueError:
            return None
    return None


def check_leaf_values(data, defines, errors):
    """Compare every leaf whose description names exactly one header macro.

    Returns ``(compared, skipped)`` for the summary line.
    """
    compared = skipped = 0
    for path, leaf in _leaves(data):
        desc = leaf.get("description") or ""
        refs = sorted(set(MACRO_REF_RE.findall(desc)))
        if len(refs) != 1:
            continue
        name = refs[0]
        raw = defines.get(name)
        if raw is None:
            errors.append("%s: description names %s but %s does not define it"
                          % (path, name, os.path.basename(HEADER_PATH)))
            continue
        value = leaf.get("value")
        want_int = resolve_int_literal(raw)
        want_str = resolve_str_literal(raw)
        got_int = _as_int(value)
        if want_int is not None and got_int is not None and not isinstance(value, str):
            compared += 1
            if got_int != want_int:
                errors.append("%s: value=%r but %s=%d in %s (header is the "
                              "source of truth)"
                              % (path, value, name, want_int,
                                 os.path.basename(HEADER_PATH)))
        elif want_str is not None and isinstance(value, str):
            compared += 1
            if value != want_str:
                errors.append("%s: value=%r but %s=%r in %s (header is the "
                              "source of truth)"
                              % (path, value, name, want_str,
                                 os.path.basename(HEADER_PATH)))
        else:
            # A definition assembled from other macros is not a scalar; a
            # direct equality claim would be a false positive.
            skipped += 1
    return compared, skipped


def check_sdkconfig_stacks(data, sdkconfig_text, errors):
    """Check the two task stacks whose canonical source is sdkconfig.defaults."""
    options = parse_sdkconfig_options(sdkconfig_text)
    for yaml_path, option in SDKCONFIG_STACK_MAP:
        node = data
        for part in yaml_path.split("."):
            if not isinstance(node, dict) or part not in node:
                node = None
                break
            node = node[part]
        if not isinstance(node, dict) or "value" not in node:
            errors.append("%s: missing from the YAML (expected to mirror %s)"
                          % (yaml_path, option))
            continue
        if option not in options:
            errors.append("%s: %s is not set in sdkconfig.defaults"
                          % (yaml_path, option))
            continue
        got = _as_int(node["value"])
        if got is None or got != options[option]:
            errors.append("%s: value=%r but sdkconfig.defaults sets %s=%d"
                          % (yaml_path, node["value"], option, options[option]))
    return len(SDKCONFIG_STACK_MAP)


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


def validate_yaml_text(text: str, version: str, header_text: str = "",
                       sdkconfig_text: str = "") -> list:
    """Return a list of defects; empty means the YAML is a clean source of truth.

    ``header_text``/``sdkconfig_text`` enable the value cross-checks; an empty
    string disables them (the historical self-test shape).
    """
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
    effective = header_version(header_text) if header_text else version
    if effective and actual != effective:
        errors.append("config_version=%r but header is %r" % (actual, effective))
    for m in STAMP_RE.finditer(text):
        if m.group(1) != effective:
            errors.append("stale version stamp %r (header is %r)"
                          % (m.group(0), effective))
    if header_text:
        check_leaf_values(data, parse_header_defines(header_text), errors)
    if sdkconfig_text:
        check_sdkconfig_stacks(data, sdkconfig_text, errors)
    return errors


def check() -> int:
    if yaml is None:
        print("config_yaml_gate: PyYAML is not installed")
        return 1
    with open(HEADER_PATH, "r", encoding="utf-8") as fh:
        header_text = fh.read()
    version = header_version(header_text)
    if not version:
        print("config_yaml_gate: cannot read P4_CONFIG_VERSION_*")
        return 1
    with open(YAML_PATH, "r", encoding="utf-8") as fh:
        yaml_text = fh.read()
    try:
        with open(SDKCONFIG_PATH, "r", encoding="utf-8") as fh:
            sdkconfig_text = fh.read()
    except OSError as exc:
        print("config_yaml_gate: cannot read sdkconfig.defaults: %s" % exc)
        return 1
    errors = validate_yaml_text(yaml_text, version, header_text, sdkconfig_text)
    for item in errors:
        print("config_yaml_gate: " + item)
    print("config_yaml_gate: %s (version %s)"
          % ("FAIL" if errors else "PASS", version))
    return 1 if errors else 0


def self_test() -> int:
    """Red canaries: each broken source must be rejected, clean source accepted."""
    header = ('#define P4_CONFIG_VERSION_MAJOR 1\n'
              '#define P4_CONFIG_VERSION_MINOR 7\n'
              '#define P4_CONFIG_VERSION_PATCH 0\n'
              '#define P4_CONFIG_IMAGE_MAX_BYTES (4 * 1024 * 1024)\n'
              '#define P4_CONFIG_SPELL_DICT_NAME "en"\n'
              '#define P4_CONFIG_LVGL_TASK_STACK 24576\n'
              '#define P4_CONFIG_VERSION_STRING "v" STR(X) "."\n')
    sdkconfig = ("CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384\n"
                 "CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE=16384\n")
    clean = ('config_version: "1.7.0"\n'
             'shell_identity:\n'
             '  boot_message: "P4MiniShell v1.7.0 ready"\n'
             '  user_agent: "P4MiniShell/v1.7.0 httpget"\n'
             'image:\n'
             '  max_bytes:\n'
             '    value: 4194304\n'
             '    description: "cap (P4_CONFIG_IMAGE_MAX_BYTES)"\n'
             'spell:\n'
             '  dict_name:\n'
             '    value: "en"\n'
             '    description: "stem (P4_CONFIG_SPELL_DICT_NAME)"\n'
             'task_stacks:\n'
             '  lvgl:\n'
             '    value: 24576\n'
             '    description: "LVGL stack (P4_CONFIG_LVGL_TASK_STACK)"\n'
             '  main_task:\n'
             '    value: 16384\n'
             '    description: "main (CONFIG_ESP_MAIN_TASK_STACK_SIZE)"\n'
             '  system_event:\n'
             '    value: 16384\n'
             '    description: "events (CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE)"\n')

    def run(text, hdr=header, sdk=sdkconfig):
        return validate_yaml_text(text, "1.7.0", hdr, sdk)

    cases = [
        ("clean source accepted", run(clean), [], True),
        ("broken indentation rejected",
         run('config_version: "1.7.0"\nimage:\n  max_bytes: 1\nblitmany_max:\n'
             '      value: 64\n    font_extended:\n      value: 1\n'),
         ["YAML parse error"], False),
        ("duplicate key rejected",
         run('config_version: "1.7.0"\nchat:\n  host_defer_peer: 1\n'
             '  host_defer_peer: 2\n'),
         ["duplicate key"], False),
        ("version mismatch rejected",
         run('config_version: "1.6.0"\n'), ["config_version"], False),
        ("stale user agent rejected",
         run('config_version: "1.7.0"\nua: "P4MiniShell/v0.31.0 httpget"\n'),
         ["stale version stamp"], False),
        ("numeric leaf mismatch rejected",
         run('config_version: "1.7.0"\nimage:\n  max_bytes:\n'
             '    value: 2097152\n'
             '    description: "cap (P4_CONFIG_IMAGE_MAX_BYTES)"\n'),
         ["value=2097152 but P4_CONFIG_IMAGE_MAX_BYTES=4194304"], False),
        ("string leaf mismatch rejected",
         run('config_version: "1.7.0"\nspell:\n  dict_name:\n'
             '    value: "fr"\n'
             '    description: "stem (P4_CONFIG_SPELL_DICT_NAME)"\n'),
         ["value='fr' but P4_CONFIG_SPELL_DICT_NAME='en'"], False),
        ("undefined macro reference rejected",
         run('config_version: "1.7.0"\nx:\n  y:\n    value: 1\n'
             '    description: "nope (P4_CONFIG_NOPE_NOT_REAL)"\n'),
         ["does not define it"], False),
        ("composite macro reference skipped",
         run('config_version: "1.7.0"\nua:\n  value: "P4MiniShell/v1.7.0 httpget"\n'
             '  description: "agent (P4_CONFIG_VERSION_STRING)"\n'
             'task_stacks:\n  main_task:\n    value: 16384\n'
             '    description: "main (CONFIG_ESP_MAIN_TASK_STACK_SIZE)"\n'
             '  system_event:\n    value: 16384\n'
             '    description: "events (CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE)"\n'),
         [], True),
        ("sdkconfig stack mismatch rejected",
         run('config_version: "1.7.0"\ntask_stacks:\n  main_task:\n'
             '    value: 8192\n'
             '    description: "main (CONFIG_ESP_MAIN_TASK_STACK_SIZE)"\n'
             '  system_event:\n    value: 16384\n'
             '    description: "events (CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE)"\n'),
         ["main_task: value=8192 but sdkconfig.defaults sets "
          "CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384"], False),
    ]
    failed = 0
    for name, errors, needles, expect_clean in cases:
        ok = (not errors) if expect_clean else any(
            any(needle in item for item in errors) for needle in needles)
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        if not ok:
            for item in errors[:4]:
                print("      unexpected/missing reason: " + item)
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
