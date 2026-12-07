# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Lightweight PASS/FAIL assertions and suite reporting.

Every suite builds one :class:`Checklist`. A check never raises on a plain
assertion failure; it records the result and keeps going so one run reports
every problem. Only a device panic (handled in the session) aborts a suite.
"""
from __future__ import annotations

import time
from dataclasses import dataclass, field
from typing import List, Optional, Sequence


@dataclass
class Check:
    name: str
    ok: bool
    detail: str = ""
    elapsed: float = 0.0


@dataclass
class SuiteResult:
    name: str
    passed: int
    failed: int
    skipped: int = 0
    duration: float = 0.0
    error: Optional[str] = None
    slow_checks: List[tuple] = field(default_factory=list)

    @property
    def vacuous(self) -> bool:
        """True when a non-skipped suite recorded no assertions at all.

        A suite that asserts nothing is a false green, not a pass, so it is
        treated as a failure by :attr:`ok` and by the runner's summary.
        """
        return self.total == 0 and self.skipped == 0 and self.error is None

    @property
    def ok(self) -> bool:
        return self.failed == 0 and self.error is None and not self.vacuous

    @property
    def total(self) -> int:
        return self.passed + self.failed + self.skipped


class Checklist:
    """Collect named checks, print a compact table, and expose a verdict."""

    def __init__(self, name: str, verbose: bool = True):
        self.name = name
        self.verbose = verbose
        self.checks: List[Check] = []
        self.notes: List[str] = []
        self.started = time.time()
        self._last_ts = self.started

    # -- recording -------------------------------------------------------
    def check(self, name: str, ok: bool, detail: str = "") -> bool:
        if isinstance(detail, (bytes, bytearray)):
            detail = bytes(detail).decode("utf-8", "replace")
        now = time.time()
        self.checks.append(Check(name, bool(ok), detail, now - self._last_ts))
        self._last_ts = now
        if self.verbose:
            tag = "PASS" if ok else "FAIL"
            suffix = (" (%s)" % detail) if detail and not ok else ""
            print("  [%s] %s%s" % (tag, name, suffix))
            if not ok and detail:
                print("        %s" % detail.replace("\n", "\n        ")[:1200])
        return bool(ok)

    def expect(self, name: str, needle, text, want: bool = True) -> bool:
        """Assert ``needle`` is (or is not) present in ``text``.

        Serial helpers return raw ``bytes``; accept both so a bytes tail from
        ``_press``/``read_until`` can be searched directly instead of raising
        ``TypeError: a bytes-like object is required, not 'str'``.
        """
        if isinstance(text, (bytes, bytearray)):
            text = bytes(text).decode("utf-8", "replace")
        if isinstance(needle, (bytes, bytearray)):
            needle = bytes(needle).decode("utf-8", "replace")
        present = needle in text
        ok = present == want
        detail = ""
        if not ok:
            detail = "%r %s in output. Tail:\n%s" % (
                needle, "found" if present else "MISSING", text[-600:])
        return self.check(name, ok, detail)

    def equals(self, name: str, got, want) -> bool:
        return self.check(name, got == want, "got %r want %r" % (got, want))

    def note(self, text: str) -> None:
        self.notes.append(text)
        if self.verbose:
            print("  [note] %s" % text)

    # -- reporting -------------------------------------------------------
    @property
    def passed(self) -> int:
        return sum(1 for c in self.checks if c.ok)

    @property
    def failed(self) -> int:
        return sum(1 for c in self.checks if not c.ok)

    @property
    def total(self) -> int:
        return len(self.checks)

    @property
    def vacuous(self) -> bool:
        """True when the suite recorded no assertions (a false green)."""
        return self.total == 0

    @property
    def ok(self) -> bool:
        return self.failed == 0 and not self.vacuous

    def result(self, error: Optional[str] = None) -> SuiteResult:
        if error is None and self.vacuous:
            error = "no assertions recorded (vacuous green)"
        slow = sorted(((c.name, c.elapsed) for c in self.checks if c.elapsed > 2.0),
                      key=lambda item: item[1], reverse=True)[:5]
        return SuiteResult(self.name, self.passed, self.failed,
                           duration=time.time() - self.started,
                           error=error, slow_checks=slow)

    def raise_if_failed(self) -> None:
        if not self.ok:
            raise AssertionError("%s: %d check(s) failed" % (self.name, self.failed))

    def print_report(self) -> None:
        if self.vacuous:
            status = "VACUOUS"
        elif self.ok:
            status = "PASS"
        else:
            status = "FAIL"
        print("\n%s: %s (%d/%d checks, %.1fs)"
              % (self.name, status, self.passed, self.total,
                 time.time() - self.started))
        if self.vacuous:
            print("  - no assertions recorded; a green run would be a false green")
        for name, elapsed in self.result().slow_checks:
            print("  - slow check: %s took %.1fs" % (name, elapsed))
        if not self.ok:
            for c in self.checks:
                if not c.ok:
                    print("  - %s: %s" % (c.name, c.detail[:500]))
        print("RESULT %s" % ("OK" if self.ok else "FAIL"))

    def summary_text(self) -> str:
        suffix = " (VACUOUS)" if self.vacuous else ""
        return "%s: %d passed, %d failed, %d total%s" % (
            self.name, self.passed, self.failed, self.total, suffix)


def first_mismatch(got: Sequence, want: Sequence) -> Optional[str]:
    for i, (a, b) in enumerate(zip(got, want)):
        if a != b:
            return "index %d: got %r want %r" % (i, a, b)
    if len(got) != len(want):
        return "length %d != %d" % (len(got), len(want))
    return None
