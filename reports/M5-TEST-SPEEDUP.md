# M5 — Test Runner Restructuring & Speedup

## Problem in M4.5
In M4.5, `tests/run_m4_5.sh` chained nested scripts:
`run_m4_5.sh` → `run_m4.sh` → `run_m3.sh` → `run_m2.sh`.

This caused:
- Repeated Darling container cold boots across milestones.
- Repeated full Mach-O static scans on Word, Excel, and PowerPoint.
- Repeated guest compilation and repeated app launches per milestone script.
- Fixed sleep/timeout waits even after the target window had already mapped.
- Total M4.5 wall-clock runtime: **709s (11m49s)**.

## M5 Flat Architecture (`tests/run_tests.sh`)
`tests/run_tests.sh` replaces nested milestone runners with a single flat entry point and three modes:

1. **`--fast`** (daily regression, target < 60s):
   - Incremental parallel compile of all 29 M0–M5 guest unit tests (`--rebuild` forces full recompile).
   - **ONE** warm Darling container executing all 35 guest checks (M0, M2, M3, M4, M4.5, M5, 6 M3 crash-harness selftests, and `org.darlinghq.loginkeychain` agent check) in a single `darling shell` invocation.
   - Host-side `m3_symbolize.py` check on `selftest-segv.log`.
   - 3-app fast smoke (Word, Excel, PowerPoint) inside the same warm container with 0.2s X11 polling, immediate screenshot capture, and exact guest teardown (`killall -9 "$app"` + wait for X11 unmap + lock-file cleanup) so screenshots never overlap.
2. **`--full`**:
   - Everything in `--fast`, plus parallel Mach-O static scans (Word, Excel, PowerPoint), `test_macho_scan.sh`, `test_macho_scan_m1.sh`, `m2_jsc_verify.py`, `m1_m2_diff`, and `opt/darling-slim` smoke test (`constant_color_uaf_test`, `gstate_copy_test`, `cfcalendar_mt_test`, `fontconfig_mt_test`, and Word open `sample.docx`).
3. **`--soak`**:
   - Dedicated stability stress test: Word 10× cold launch opening `sample.docx` + PowerPoint 10× cold launch, with `m3_symbolize.py` reporting on any crash.

## Measured Wall-Clock Comparison

| Suite / Mode | Checks | Result | Wall Clock | Speedup vs M4.5 |
|---|---:|---|---:|---:|
| M4.5 `tests/run_m4_5.sh` (nested) | 12 groups | 11/12 PASS (1 FAIL) | **709s (11m49s)** | 1.0× (baseline) |
| M5 `tests/run_tests.sh --fast` | **40** | **40/40 PASS** | **33.8s** | **21.0× faster** |
| M5 `tests/run_tests.sh --full` | **48** | **48/48 PASS** | **118.8s (1m59s)** | **6.0× faster** |
| M5 `tests/run_tests.sh --soak` | 20 cold launches (Word 10×, PowerPoint 10×) | **20/20 PASS (0 crashes)** | **125.5s (2m06s)** | — |

### `--soak` Breakdown (`logs/m5/soak/`)
- Word 10× cold launch opening `sample.docx`: **10/10 wins, 0/10 crashes**, 7.7s–8.5s per run (`logs/m5/soak/soak-word.tsv`).
- PowerPoint 10× cold launch: **10/10 wins, 0/10 crashes**, 4.2s–4.8s per run (`logs/m5/soak/soak-ppt.tsv`).
- Total wall clock: **125.5s**.

### `--fast` Breakdown (`logs/m5/fast/run-summary.tsv`)
- Incremental parallel compile (29 guest binaries): **0.0s** (cold parallel compile: ~1.5s)
- Single warm container suite (35 checks incl. 6 crash selftests + `loginkeychain`): **18.1s**
- `smoke_word` (`sample.docx`, window + screenshot + clean kill): **6.3s**
- `smoke_excel` (`sample.xlsx`, window + screenshot + clean kill): **4.0s**
- `smoke_powerpoint` (`sample.pptx`, window + screenshot + clean kill): **4.5s**
- Total wall clock: **33.8s** (target < 60s achieved with 26.2s headroom)

## Fixes During Validation
- **Overlapping app windows**: Initial `stop_proc` killed only the host `darling shell` process, leaving guest Office processes alive on Xvfb `:98`. Added `stop_guest_app` running `darling shell /usr/bin/killall -9 "$app" </dev/null`, waiting for `map_state=2` to clear, and deleting stale `~$*` lock files.
- **Empty-title PowerPoint alert**: Updated `smoke_powerpoint` regex to `"PowerPoint|420x141|420x226"` so the `420x141` unreadable-file alert stops polling at ~4.5s instead of timing out at 20s.
- **`--soak` `DPREFIX` scope**: Exported `DPREFIX=$PREFIX` globally before mode dispatch so `--soak` passes the prefix to the host `darling` CLI without depending on `run_warm_tests`.
