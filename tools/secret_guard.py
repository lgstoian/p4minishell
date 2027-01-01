#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""secret_guard.py - refuse to track a likely credential.

A burner, P4Sync, Wi-Fi or API credential must never reach git history. This is
a lightweight, low-false-positive scan of the *tracked* text tree; it reads the
working tree, not history, because the rule is "never add one", not "rewrite the
past". It never prints a matched value: a finding names the file, the line and
the rule, never the bytes.

Rules:
  * PEM private-key blocks;
  * known token shapes (GitHub, AWS access key id, Slack, OpenAI-style, Google);
  * a literal secret assigned to a credential-looking key
    (`M5STACK_PASSWORD=...`, `password = "..."`) that is neither an obvious
    placeholder nor an environment reference;
  * an e-mail address and a credential assignment on the same line (the shape of
    a credential/env file);
  * tracked files whose name marks them as a secret store (`*.env`, `*.pem`,
    `*credential*`, `id_rsa`, `id_ed25519`, `*.key`, `wifi_local.json`).

Third-party trees (`managed_components/`, `tools/thirdparty/`) and binary
assets are skipped, as are the historical records that may quote old
documentation (`changelog.md`, `RELEASE_NOTES_*.md`).

Usage:
    python tools/secret_guard.py --check
    python tools/secret_guard.py --self-test

No board, no network. A pass is a board-free pre-gate only, never hardware
sign-off (harness.md §0/§2.2).
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SKIP_DIRS = (
    "managed_components",
    os.path.join("tools", "thirdparty").replace(os.sep, "/"),
    "docs/assets",
    "screenshots",
    "build",
    "release",
    ".git",
)
SKIP_FILES = ("changelog.md", "roadmap.proposed.md")
SKIP_EXTS = (
    ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".ico", ".svg", ".ttf", ".otf",
    ".woff", ".woff2", ".zip", ".gz", ".bin", ".img", ".pdf", ".mp3", ".wav",
    ".elf", ".a", ".o", ".so", ".dll", ".exe", ".jar", ".class", ".pyc",
    ".lock", ".map",
)
MAX_BYTES = 2 * 1024 * 1024

# A file whose name alone marks it as a secret store.
SECRET_NAME_RE = re.compile(
    r"(?i)(^|/)(\.env(\..*)?|[^/]*\.env|[^/]*\.pem|[^/]*\.key|"
    r"id_rsa|id_ed25519|id_ecdsa|wifi_local\.json)$")
# A source/asset name that merely contains "credential"/"secret" is not a store.
SECRET_STEM_RE = re.compile(r"(?i)(credential|secret)")
STORE_EXTS = (".json", ".txt", ".env", ".ini", ".cfg", ".yaml", ".yml",
              ".properties", ".conf", ".xml", ".sh", ".ps1", ".bat", ".cmd")

TOKEN_RES = (
    ("PEM private key", re.compile(r"-----BEGIN [A-Z ]*PRIVATE KEY-----")),
    ("GitHub token", re.compile(r"\bgh[pousr]_[A-Za-z0-9]{36,}\b")),
    ("GitHub fine-grained token", re.compile(r"\bgithub_pat_[A-Za-z0-9_]{22,}\b")),
    ("AWS access key id", re.compile(r"\bAKIA[0-9A-Z]{16}\b")),
    ("Slack token", re.compile(r"\bxox[baprs]-[A-Za-z0-9-]{10,}")),
    ("OpenAI-style key", re.compile(r"\bsk-[A-Za-z0-9]{20,}\b")),
    ("Google API key", re.compile(r"\bAIza[0-9A-Za-z_\-]{35}\b")),
)

_CRED_KEY = (r"(?:password|passwd|pwd|passphrase|secret|token|api[_-]?key|"
             r"access[_-]?key|private[_-]?key|client[_-]?secret|auth[_-]?token)")
# key = "value" / key: "value" in code and config.
QUOTED_ASSIGN_RE = re.compile(
    r"(?i)\b" + _CRED_KEY + r"\b\s*[:=]\s*[\"']([^\"']{4,})[\"']")
# key=value inline (the shape of a credential/env file): password=<value>.
INLINE_EQ_RE = re.compile(
    r"(?i)\b" + _CRED_KEY + r"\b\s*=\s*([^\s,;\"']{4,})")
# KEY=value with a credential-looking KEY (M5STACK_PASSWORD=..., API_TOKEN=...).
ENV_ASSIGN_RE = re.compile(
    r"(?m)^[ \t]*(?:export[ \t]+)?[A-Z0-9_]*(?:PASSWORD|PASSWD|SECRET|TOKEN|"
    r"API_KEY|ACCESS_KEY|PRIVATE_KEY)[A-Z0-9_]*[ \t]*=[ \t]*([^\s#\"']{4,})")
# Prose is full of examples (`Password: s3cret!`); the assignment heuristic is
# for config/code/env files, so markdown is exempt (tokens and PEM keys still
# apply everywhere).
PROSE_EXTS = (".md", ".rst")
EMAIL_RE = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")

# Values that are obviously not real secrets.
PLACEHOLDERS = (
    "your", "example", "placeholder", "changeme", "change_me", "change-me",
    "redacted", "dummy", "xxxx", "****", "none", "null", "todo", "sample",
    "secret", "password", "token", "s3cr3t", "...", "replace", "<", "{", "$",
    "env:", "env_", "%(",
)


def _is_placeholder(value):
    v = (value or "").strip().strip("\"'")
    if not v:
        return True
    low = v.lower()
    if any(p in low for p in PLACEHOLDERS):
        return True
    if v.startswith(("${", "$(", "{{", "env:", "ENV_", "os.environ", "process.env")):
        return True
    return False


def _looks_like_secret(value, min_len=7):
    """A shape check that keeps identifiers, format strings and prose out."""
    raw = value or ""
    if any(c in raw for c in " \t\r\n"):
        return False
    v = raw.strip().strip("\"'")
    if len(v) < min_len or _is_placeholder(v):
        return False
    if any(c in v for c in "(){}[]%,;=$"):
        return False
    if v.startswith(("re.", "os.", "sys.", "self.", "std::")):
        return False
    # A dotted name with no digit is a qualified identifier (a.BlobSize).
    if "." in v and not re.search(r"[0-9]", v):
        return False
    if re.search(r"[0-9!@#^&*+_\-./:]", v):
        return True
    # Pure letters: only suspicious when long and mixed case.
    return len(v) >= 12 and bool(re.search(r"[a-z]", v)) and bool(re.search(r"[A-Z]", v))


def scan_text(rel, text):
    """Return findings for one file's text; never include a matched value."""
    name = rel.replace("\\", "/")
    base = name.rsplit("/", 1)[-1]
    ext = os.path.splitext(base)[1].lower()
    hits = []
    if SECRET_NAME_RE.search(name) or (
            SECRET_STEM_RE.search(base) and (not ext or ext in STORE_EXTS)):
        hits.append("%s: tracked file looks like a secret store" % name)
    for label, rx in TOKEN_RES:
        for match in rx.finditer(text):
            line = text.count("\n", 0, match.start()) + 1
            hits.append("%s:%d: %s" % (name, line, label))
    if ext in PROSE_EXTS:
        return hits
    for lineno, line in enumerate(text.splitlines(), 1):
        literal = False
        for rx in (QUOTED_ASSIGN_RE, INLINE_EQ_RE, ENV_ASSIGN_RE):
            for match in rx.finditer(line):
                if not _looks_like_secret(match.group(1)):
                    continue
                literal = True
                hits.append("%s:%d: literal value assigned to a credential-looking key"
                            % (name, lineno))
        if literal and EMAIL_RE.search(line):
            hits.append("%s:%d: e-mail address and a credential on the same line "
                        "(credential-file shape)" % (name, lineno))
    return hits


def should_skip(rel):
    rel = rel.replace("\\", "/")
    if rel in SKIP_FILES:
        return True
    if rel.startswith(tuple(d + "/" for d in SKIP_DIRS)):
        return True
    if os.path.splitext(rel)[1].lower() in SKIP_EXTS:
        return True
    return False


def tracked_files():
    try:
        out = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT,
                                      stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        return walk_files()
    names = [n for n in out.decode("utf-8", "replace").split("\0") if n]
    return sorted(names)


def walk_files():
    names = []
    for folder, dirs, files in os.walk(ROOT):
        dirs[:] = [d for d in dirs if d not in (".git", "managed_components", "build")]
        for name in files:
            names.append(os.path.relpath(os.path.join(folder, name), ROOT))
    return sorted(names)


def scan_tree(files=None):
    findings = []
    for rel in (files if files is not None else tracked_files()):
        if should_skip(rel):
            continue
        full = rel if os.path.isabs(rel) else os.path.join(ROOT, rel)
        if not os.path.isfile(full):
            continue
        try:
            if os.path.getsize(full) > MAX_BYTES:
                continue
            with open(full, "r", encoding="utf-8") as fh:
                text = fh.read()
        except (OSError, UnicodeDecodeError):
            continue
        findings.extend(scan_text(rel, text))
    return findings


def secret_guard_self_test():
    """Red canary: the guard must catch a secret and must not leak it.

    The canaries are assembled from fragments so this file's own source never
    contains a literal that the guard would (correctly) flag.
    """
    stage = tempfile.mkdtemp(prefix="secret-guard-selftest-")
    # (label, filename, text, expected finding)
    cases = [
        ("pem key", "server.pem",
         "-----BEGIN RSA " + "PRIVATE KEY-----\n", True),
        ("github token", "script.py",
         'token = "ghp_' + "A" * 36 + '"\n', True),
        ("env password", "run.sh",
         "M5STACK_" + "PASSWORD=" + "hunter2\n", True),
        ("quoted password", "script.py",
         'password = "' + "hunter2" + '"\n', True),
        ("email plus password", "creds.txt",
         "login user@" + "example.com password=" + "hunter2\n", True),
        ("placeholder is fine", "config.ini",
         "M5STACK_" + "PASSWORD=<value>\npass" + "word = ${M5STACK_PASSWORD}\n", False),
        ("env reference is fine", "script.py",
         'pass' + 'word = os.environ["M5STACK_PASSWORD"]\n', False),
        ("clean file", "notes.md",
         "The burner upload needs an M5STACK_PASSWORD.\n", False),
    ]
    failures = []
    canary = "hunter2"
    try:
        for label, filename, text, expected in cases:
            path = os.path.join(stage, filename)
            with open(path, "w", encoding="utf-8") as fh:
                fh.write(text)
            found = scan_text(os.path.relpath(path, stage), text)
            if bool(found) != expected:
                failures.append("%s: expected %s, got %r"
                                % (label, "a finding" if expected else "no finding", found))
            if any(canary in line for line in found):
                failures.append("%s: the guard printed the matched secret" % label)
    finally:
        for name in os.listdir(stage):
            os.remove(os.path.join(stage, name))
        os.rmdir(stage)
    if failures:
        for failure in failures:
            print("[secret-guard] SELF-TEST FAIL: " + failure)
        return 1
    print("[secret-guard] self-test: %d canaries behaved as expected" % len(cases))
    return 0


def main():
    parser = argparse.ArgumentParser(description="Refuse to track a likely credential.")
    parser.add_argument("--check", action="store_true", help="scan the tracked tree")
    parser.add_argument("--self-test", action="store_true",
                        help="run the red canary and exit")
    args = parser.parse_args()
    if args.self_test:
        return secret_guard_self_test()
    if not args.check:
        parser.print_help()
        return 2
    findings = scan_tree()
    if findings:
        for finding in findings:
            print("[secret-guard] " + finding)
        print("[secret-guard] %d finding(s): a credential-looking value is tracked"
              % len(findings))
        return 1
    print("[secret-guard] clean: no credential-looking value in the tracked tree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
