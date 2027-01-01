# P4MiniShell — v1.8.1

## Highlights
- **Toolchain freeze:** ESP-IDF 5.5.7 and LVGL 9.6.1 pinned across the main
  firmware, the test app, the ESP32-C6 co-processor project, CI and the docs;
  a new `managed_versions_gate` (in `host_all_gates`) enforces parity, exact
  manifest-vs-lock versions, stale-token absence and `licence.md` coverage.
- **Faster release gate:** `p4test_run.py --shard INDEX/TOTAL` splits the
  sorted suite list across the two boards (roughly half the wall clock).
- **Gallery streaming-capture stall fixed:** the console task priority was
  raised above the command worker and the USJ TX drain hardened, so the
  `apps_gallery` captures no longer truncate by `13 mod 64` bytes.
- **Tab5 burner staging:** `make_release.py burner` validates/stages the merged
  Tab5 image + `M5BURNER.json`; `burner_upload.py` is credential-safe and gated
  on the published v1.8.1 GitHub release.

## Fixed
- V55 `chat` instance owns its SSID (no dangling read in `chat status`).
- V56 cross-domain `Set-Cookie: Domain=` rejected (RFC 6265 §5.3).
- V57 cookie expiry honoured (expired cookies are no longer replayed).
- V58 `str /split` unreachable switch fixed; empty delimiter rejected.
- V59 `%RANDOM(lo,hi)` overflow / zero rejection limit fixed.
- V60/V61 bounded `%RANDOM(lo,hi)%` expansion (name-like gate + outer check).
- V62 gallery streaming BMPX truncation (console priority + USJ TX drain).

## Verification
- ESP-IDF v5.5.7 builds: firmware + test for `jc1060p470c` and
  `m5stack_tab5`, and the ESP32-C6 `esp32c6_hosted_slave`; zero project
  warnings.
- On-board Unity **890 tests, 0 failures, 2 ignored** on COM3 and COM6.
- `green_guard --strict` 890/0/0; `release_cut check` PASS;
  `managed_versions` PASS; `idf_version` PASS; `config_yaml` PASS;
  `comment_index` 0 errors.
- Hardware: COM6 landscape `s25_apps_gallery` **98/98**; s26–s34 PASS; fast
  tier PASS. The full sweep hit its 3 h timeout (the long suites) with COM3
  `display`/`perf` flaky failures (COM6 passes both in isolation).
- Release gate reports 104 host gates / 50 canaries.
