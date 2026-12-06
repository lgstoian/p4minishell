# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Content-addressed cache for board-free proof-image gates.

The visual/indexed/web/app proof gates re-read the same committed PNGs on every
``host_all_gates`` sweep and recompute palette/border/ink/signature statistics
that are a pure function of the file bytes. This module caches that work under
``tools/host/.proof-cache.json``, keyed on the PNG's SHA-256 plus a gate code
version (bump the version whenever the checker's algorithm changes).

A cache entry is only reused when every declared output still exists; a missing
output, a corrupt manifest or a version mismatch is a miss. The helper fails
closed - it never turns a checker off, it just skips already-proven input.
"""
from __future__ import annotations

import hashlib
import json
import os
import sys
from typing import Iterable, Optional

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_PATH = os.path.join(ROOT, "tools", "host", ".proof-cache.json")


def content_sha256(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for block in iter(lambda: fh.read(65536), b""):
            digest.update(block)
    return digest.hexdigest()


def _load(path: str) -> dict:
    try:
        with open(path, "r", encoding="utf-8") as fh:
            data = json.load(fh)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def _save(path: str, data: dict) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(data, fh, indent=2, sort_keys=True)
        fh.write("\n")
    os.replace(tmp, path)


def signature_for_png(path: str) -> dict:
    """Numpy pixel summary used as a fast identity/signature input."""
    import numpy as np
    from PIL import Image

    with Image.open(path) as img:
        arr = np.asarray(img.convert("RGB"), dtype=np.uint8)
    flat = arr.reshape(-1, 3)
    # A coarse colour histogram plus first/second moments is stable across
    # equivalent renders and cheap to compare.
    hist = np.zeros((16, 16, 16), dtype=np.int64)
    quantized = flat >> 4
    for r, g, b in quantized[:: max(1, len(quantized) // 200000)]:
        hist[r, g, b] += 1
    return {
        "sha256": content_sha256(path),
        "size": [int(arr.shape[1]), int(arr.shape[0])],
        "mean": [round(float(flat[:, i].mean()), 3) for i in range(3)],
        "histogram": hashlib.sha256(hist.tobytes()).hexdigest()[:16],
    }


def cache_get(path: str, key: str, code_version: str,
              outputs: Optional[Iterable[str]] = None):
    """Return the cached payload for ``key`` or None (miss/fail-closed)."""
    entry = _load(path).get(key)
    if not isinstance(entry, dict) or entry.get("version") != code_version:
        return None
    for output in outputs or ():
        if not os.path.exists(output):
            return None
    return entry.get("payload")


def cache_put(path: str, key: str, code_version: str, payload,
              outputs: Optional[Iterable[str]] = None) -> None:
    data = _load(path)
    data[key] = {"version": code_version, "payload": payload,
                 "outputs": list(outputs or ())}
    try:
        _save(path, data)
    except OSError:
        pass


def png_key(path: str) -> str:
    return "png:" + content_sha256(path)


def proof_cache_self_test() -> int:
    """Host-only red canary: an entry round-trips, a changed key/version misses."""
    import tempfile

    checks = []
    with tempfile.TemporaryDirectory() as tmp:
        cache = os.path.join(tmp, "cache.json")
        png = os.path.join(tmp, "a.png")
        from PIL import Image
        Image.new("RGB", (8, 8), (10, 20, 30)).save(png)
        out = os.path.join(tmp, "out.txt")
        with open(out, "w", encoding="utf-8") as fh:
            fh.write("x")

        key = png_key(png)
        checks.append(("cold cache misses", cache_get(cache, key, "v1", [out]) is None))
        cache_put(cache, key, "v1", {"sig": 1}, [out])
        checks.append(("warm cache hits",
                       cache_get(cache, key, "v1", [out]) == {"sig": 1}))
        checks.append(("version bump misses",
                       cache_get(cache, key, "v2", [out]) is None))
        os.remove(out)
        checks.append(("missing output misses", cache_get(cache, key, "v1", [out]) is None))
        checks.append(("signature is stable",
                       signature_for_png(png) == signature_for_png(png)))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    bad = sum(1 for _n, ok in checks if not ok)
    print("proof-cache self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(proof_cache_self_test())
