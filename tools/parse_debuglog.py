#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""parse_debuglog.py - host-side parser for `debug save` exports.

Reads a debug-log export (txt, csv, or json -- format auto-detected from the
file extension, overridable with --format) as produced by the firmware
`debug save [file] [txt|csv|json]` / `debug log /save` commands (default
sd:/DEBUG.LOG; pull it with tools/pull.py), and prints a severity summary plus
a chronological table.

Two schemas are accepted:

* the current structured schema - csv ``index,severity,task,tag,message`` and
  json objects with ``seq``/``ts``/``level``/``task``/``tag``/``msg``;
* the legacy 5-line text form (``[i] tag: message``) and the legacy
  ``index,entry`` csv / string-array json, where the severity is inferred from
  the message text (ERROR -> error, WARN -> warning, else info).

Usage: python tools/parse_debuglog.py DEBUG.LOG [--format txt|csv|json]
"""
import argparse
import csv
import json
import os
import sys


def severity_from_text(text):
    """The legacy tint rule, kept for the text form and old exports."""
    if "ERROR" in text:
        return "error"
    if "WARN" in text:
        return "warning"
    return "info"


def split_tag(entry):
    tag, sep, message = entry.partition(": ")
    if sep:
        return tag.strip(), message.strip()
    return "-", entry


def normalize(index, severity, task, tag, message):
    return {
        "index": index,
        "severity": severity,
        "task": task or "-",
        "tag": tag or "-",
        "message": message,
    }


def load_txt(path):
    rows = []
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for line in fh:
            line = line.rstrip("\n")
            if not line or line.startswith("#"):
                continue
            if line.startswith("["):
                end = line.find("]")
                if end > 1 and line[1:end].strip().isdigit():
                    rows.append((int(line[1:end]), line[end + 1:].strip()))
                    continue
            rows.append((len(rows), line))
    out = []
    for index, entry in rows:
        tag, message = split_tag(entry)
        out.append(normalize(index, severity_from_text(message), "-", tag, message))
    return out


def load_csv(path):
    rows = []
    with open(path, "r", encoding="utf-8", newline="", errors="replace") as fh:
        reader = csv.reader(fh)
        header = next(reader, None)
        if header is None:
            return rows
        header = [field.strip() for field in header]
        structured = header[:5] == ["index", "severity", "task", "tag", "message"]
        for line in reader:
            if not line:
                continue
            if structured:
                if len(line) < 5 or not line[0].strip().isdigit():
                    continue
                rows.append(normalize(int(line[0]), line[1].strip() or "info",
                                      line[2].strip(), line[3].strip(),
                                      line[4].strip()))
            else:
                if len(line) < 2 or not line[0].strip().isdigit():
                    continue
                tag, message = split_tag(line[1])
                rows.append(normalize(int(line[0]), severity_from_text(message),
                                      "-", tag, message))
    return rows


def load_json(path):
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        doc = json.load(fh)
    entries = doc.get("log", [])
    rows = []
    for index, entry in enumerate(entries):
        if isinstance(entry, dict):
            level = str(entry.get("level", "info")).lower()
            severity = level if level in ("error", "warning", "info", "trace") else "info"
            rows.append(normalize(index, severity,
                                  str(entry.get("task", "-")),
                                  str(entry.get("tag", "-")),
                                  str(entry.get("msg", ""))))
        else:
            text = str(entry)
            tag, message = split_tag(text)
            rows.append(normalize(index, severity_from_text(message), "-", tag, message))
    return rows


LOADERS = {"txt": load_txt, "csv": load_csv, "json": load_json}


def main():
    ap = argparse.ArgumentParser(description="Parse a `debug save` export")
    ap.add_argument("file", help="exported log (see `debug save`)")
    ap.add_argument("--format", choices=("txt", "csv", "json"), default=None)
    args = ap.parse_args()

    fmt = args.format
    if fmt is None:
        ext = os.path.splitext(args.file)[1].lower().lstrip(".")
        fmt = ext if ext in LOADERS else "txt"
    try:
        rows = LOADERS[fmt](args.file)
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        print("parse_debuglog: cannot read %s (%s)" % (args.file, exc))
        return 1

    counts = {"error": 0, "warning": 0, "info": 0, "trace": 0}
    for row in rows:
        counts[row["severity"]] = counts.get(row["severity"], 0) + 1

    print("debuglog: %d entries (%d error, %d warning, %d info, %d trace)" % (
        len(rows), counts["error"], counts["warning"], counts["info"],
        counts["trace"]))
    print("%5s  %-7s  %-12s  %-12s  %s" % ("idx", "level", "task", "tag", "message"))
    for row in rows:
        print("%5d  %-7s  %-12.12s  %-12.12s  %s" % (
            row["index"], row["severity"], row["task"], row["tag"],
            row["message"][:100]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
