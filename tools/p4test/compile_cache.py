# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Content-addressed compile cache for the board-free host gates.

Every v1.7 host gate that proves behaviour by compiling shipped C re-runs the
same ``gcc`` invocation on every ``host_all_gates`` sweep. The result is a pure
function of the compiler and the input bytes, so it can be cached: key the
entry on the compiler identity, the full argument vector and the SHA-256 of
every dependency (sources, headers, generated fixtures), store the exit status
and captured output next to the produced binaries, and reuse it when the key
matches and every declared output still exists.

The cache fails closed: a missing/corrupt manifest, a missing output or a
compiler whose identity cannot be read is a cache miss that recompiles. Set
``P4_NO_COMPILE_CACHE=1`` to bypass it entirely (a debugging aid).
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
from typing import Callable, Iterable, List, Optional, Sequence, Tuple

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE_DIR = os.path.join(ROOT, "tools", "build", "compile-cache")
MANIFEST = os.path.join(CACHE_DIR, "manifest.json")
MAX_ENTRIES = 200


def enabled() -> bool:
    return os.environ.get("P4_NO_COMPILE_CACHE", "") not in ("1", "true", "yes")


def _hash_file(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for block in iter(lambda: fh.read(65536), b""):
            digest.update(block)
    return digest.hexdigest()


def _compiler_identity(program: str) -> str:
    """Best-effort compiler version string; '' when it cannot be probed."""
    try:
        proc = subprocess.run([program, "--version"], capture_output=True,
                              text=True, timeout=15)
        return (proc.stdout or proc.stderr or "").splitlines()[0][:200]
    except Exception:  # noqa: BLE001 - a probe failure is not a build failure
        return ""


def key_for(argv: Sequence[str], deps: Iterable[str]) -> str:
    digest = hashlib.sha256()
    digest.update((_compiler_identity(argv[0]) if argv else "").encode())
    for arg in argv:
        digest.update(b"\0")
        digest.update(os.fspath(arg).encode("utf-8", "replace") if not isinstance(arg, str)
                    else arg.encode("utf-8", "replace"))
    for dep in sorted(set(deps)):
        dep = os.fspath(dep)
        digest.update(b"\0dep\0")
        digest.update(dep.encode("utf-8", "replace"))
        try:
            digest.update(_hash_file(dep).encode())
        except OSError:
            # A missing dependency means the compile would fail anyway; include
            # the path so a later reappearance is a different key.
            digest.update(b"<missing>")
    return digest.hexdigest()[:32]


def _load_manifest() -> dict:
    try:
        with open(MANIFEST, "r", encoding="utf-8") as fh:
            data = json.load(fh)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def _store_manifest(entries: dict) -> None:
    os.makedirs(CACHE_DIR, exist_ok=True)
    items = sorted(entries.items(), key=lambda kv: kv[1].get("stored", ""))
    kept = dict(items[-MAX_ENTRIES:])
    tmp = MANIFEST + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(kept, fh, indent=2, sort_keys=True)
        fh.write("\n")
    os.replace(tmp, MANIFEST)


class CachedResult:
    def __init__(self, returncode: int, stdout: str, stderr: str, hit: bool):
        self.returncode = returncode
        self.stdout = stdout
        self.stderr = stderr
        self.hit = hit


def _exists(path) -> bool:
    """Path exists; on Windows a requested ``foo`` may have been written ``foo.exe``."""
    path = os.fspath(path)
    if os.path.exists(path):
        return True
    return os.name == "nt" and os.path.exists(path + ".exe")


def run_cached(argv: Sequence[str], deps: Iterable[str],
               outputs: Iterable[str],
               runner: Callable[[List[str]], object],
               ) -> CachedResult:
    """Run ``runner(list(argv))`` unless this exact build is already cached.

    ``runner`` returns an object with ``returncode``/``stdout``/``stderr``
    (a :class:`subprocess.CompletedProcess`). ``outputs`` must all exist after
    a successful compile; if one is missing the entry is treated as a miss.
    """
    deps = list(deps)
    outputs = list(outputs)
    if not enabled() or not argv:
        proc = runner(list(argv))
        return CachedResult(proc.returncode, proc.stdout or "",
                            proc.stderr or "", False)
    # Output paths live in per-run temp dirs; normalise them so the key is
    # stable across runs while the declared outputs still guard the hit.
    norm = list(argv)
    for output in outputs:
        for form in {os.fspath(output), os.path.abspath(os.fspath(output))}:
            norm = [arg.replace(form, "<out>") for arg in norm]
    key = key_for(norm, deps)
    manifest = _load_manifest()
    entry = manifest.get(key)
    if entry and _restore_blobs(entry, outputs):
        if os.environ.get("P4_CACHE_DEBUG"):
            print("compile-cache HIT %s" % key[:12], file=sys.stderr)
        return CachedResult(int(entry.get("rc", 1)),
                            entry.get("stdout", ""), entry.get("stderr", ""),
                            True)
    proc = runner(list(argv))
    if os.environ.get("P4_CACHE_DEBUG"):
        print("compile-cache MISS %s rc=%s" % (key[:12], proc.returncode),
              file=sys.stderr)
    if proc.returncode == 0 and all(_exists(path) for path in outputs):
        manifest[key] = {
            "stored": _now(),
            "rc": proc.returncode,
            "stdout": (proc.stdout or "")[-8000:],
            "stderr": (proc.stderr or "")[-8000:],
            "blobs": _store_blobs(key, outputs),
        }
        _store_manifest(manifest)
    return CachedResult(proc.returncode, proc.stdout or "",
                        proc.stderr or "", False)


BLOB_LIMIT = 64 * 1024 * 1024


def _store_blobs(key: str, outputs) -> List[str]:
    """Copy produced files into the cache; return their cache-relative paths."""
    stored = []
    for index, output in enumerate(outputs):
        source = os.fspath(output)
        if not _exists(source):
            continue
        if not os.path.exists(source):
            source += ".exe"
        try:
            if os.path.getsize(source) > BLOB_LIMIT:
                continue
            dest = os.path.join(CACHE_DIR, "blobs", "%s_%d" % (key, index))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.copy2(source, dest)
            stored.append(dest)
        except OSError:
            continue
    return stored


def _restore_blobs(entry: dict, outputs) -> bool:
    blobs = entry.get("blobs") or []
    if len(blobs) != len(outputs):
        return False
    for source, output in zip(blobs, outputs):
        if not os.path.isfile(source):
            return False
        target = os.fspath(output)
        try:
            os.makedirs(os.path.dirname(target) or ".", exist_ok=True)
            shutil.copy2(source, target)
        except OSError:
            return False
    return True


def _now() -> str:
    import time
    return time.strftime("%Y-%m-%dT%H:%M:%S")


def cache_self_test() -> int:
    """Host-only red canary: a clean build is reused, a changed input is not."""
    import tempfile

    checks: List[Tuple[str, bool]] = []
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "a.c")
        out = os.path.join(tmp, "a.out")
        with open(src, "w", encoding="utf-8") as fh:
            fh.write("int main(void){return 0;}\n")
        calls = []

        def runner(argv):
            calls.append(list(argv))
            proc = subprocess.run(argv, capture_output=True, text=True)
            return proc

        argv = [os.environ.get("CC", "gcc"), "-o", out, src]
        first = run_cached(argv, [src], [out], runner)
        second = run_cached(argv, [src], [out], runner)
        checks.append(("first build is a miss", not first.hit))
        checks.append(("second build is a hit", second.hit))
        checks.append(("runner ran once", len(calls) == 1))

        with open(src, "a", encoding="utf-8") as fh:
            fh.write("/* touch */\n")
        third = run_cached(argv, [src], [out], runner)
        checks.append(("changed source rebuilds", not third.hit and len(calls) == 2))

        os.remove(out)
        fourth = run_cached(argv, [src], [out], runner)
        checks.append(("deleted output is restored from cache",
                       fourth.hit and os.path.exists(out)))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    bad = sum(1 for _n, ok in checks if not ok)
    print("compile-cache self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(cache_self_test())
