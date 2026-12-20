# M5 — Runtime Validation, Slim Sync & `sample.pptx` Results

## Environment
- Project branch: `m5` (baseline tag `m4.5` / `206251d`)
- Darling branch: `darlingoffice/m5` @ `0dce211f1` (baseline tag `m4.5` / `a1a07d17b`)
- Build tree / install prefix: reused `build-m2` → `opt/darling-m2` (`DARLING_ROOTLESS=1 ninja -C build-m2 -j8 install`, ~31s)
- Runtime prefix: `dprefix-m5` (Btrfs reflink copy of `dprefix-m4.5`)
- Slim prefix: `opt/darling-slim` + `dprefix-slim`
- `dprefix-slim.workdir` permission warning: silenced cleanly by adding `dprefix-*.workdir/` to `.gitignore`.

## `opt/darling-slim` Re-Sync (`logs/m5/prune-sync.txt`)
After rebuilding `opt/darling-m2` with the M5 `CoreFoundation` and `cocotron` fixes, `tools/prune_runtime.py --apply` re-synced `opt/darling-slim` via Btrfs reflink:

| Category | Keep? | Files | Links | Apparent Size (MiB) | Share |
|---|---|---:|---:|---:|---:|
| `office_runtime` | KEEP | 404 | 118 | 132.60 | 25.1% |
| `container_boot` | KEEP | 257 | 8 | 39.15 | 7.4% |
| `system_resources` | KEEP | 618 | 971 | 37.25 | 7.0% |
| `host_launcher` | KEEP | 25 | 0 | 20.98 | 4.0% |
| `prunable_cli_docs` | PRUNE | 9,002 | 99 | 159.76 | 30.2% |
| `prunable_unused_libs` | PRUNE | 390 | 309 | 79.70 | 15.1% |
| `prunable_dev` | PRUNE | 45 | 1 | 30.18 | 5.7% |
| `prunable_apps` | PRUNE | 389 | 0 | 20.91 | 4.0% |
| `prunable_other` | PRUNE | 436 | 9 | 8.00 | 1.5% |
| **Before (`opt/darling-m2`)** | — | **11,566** | **1,515** | **528.53** | **100.0%** |
| **After (`opt/darling-slim`)** | KEEP | **1,304** | **1,097** | **229.97** | **43.5%** |
| **Saved** | PRUNE | **10,262** | **418** | **298.56** | **56.5%** |

Disk usage (`du -sh`): `opt/darling-m2` **566M** → `opt/darling-slim` **240M** (**57.6%** reduction).
Slim smoke check in `--full`: **`PASS` (`tests_rc=0 word_win=1 word_crash=0`)**, running `constant_color_uaf_test`, `gstate_copy_test`, `cfcalendar_mt_test`, `fontconfig_mt_test`, and Word opening `sample.docx` (`logs/m5/full/slim-word.png`).

## Standards-Compliant `samples/m5/sample.pptx`
- Generated with `python-pptx` inside the isolated project `.venv` (no system packages installed): `samples/m5/sample.pptx` (28,420 bytes; `zipfile.testzip()` = `None`, single title/content slide).
- **Result vs M4.5 hand-crafted sample**:
  - The M4.5 `Repair` dialog (`"PowerPoint found a problem with content in sample.pptx"`) is **gone**.
  - However, PowerPoint still shows `"Sorry, PowerPoint can't read /Volumes/SystemRoot/home/mf/MSOffice4Linux/samples/m5/sample.pptx."` with **zero crash** (`logs/m5/fast/smoke-powerpoint.png`).
  - Diagnostic check confirmed the alert persists for `/tmp/`, `/Users/mf/sample.pptx`, a version stripped of `thumbnail.jpeg`/`printerSettings1.bin`, and Office's own `Office Theme.thmx`. An I/O interpose trace showed PowerPoint opens `sample.pptx` and reads every ZIP entry through `ppt/slides/slide1.xml` (452 bytes) with no read failure, then closes the fd and displays the alert. Recorded as an open non-crashing item in `reports/M5-BLOCKERS.md`.

## Three-Application Screenshots & Regression Summary
All `--fast` screenshots are un-occluded single-app captures after fixing `stop_guest_app` teardown:
- `logs/m5/fast/smoke-word.png` — Word window (`sample [Compatibility Mode]`) with `"Activate Office to Create and Edit"` banner behind `"What's New in Word"` modal, zero crash (`6.3s`).
- `logs/m5/fast/smoke-excel.png` — `"What's New in Excel"` crisp green sheet, zero crash (`4.0s`).
- `logs/m5/fast/smoke-powerpoint.png` — full macOS menu bar + `"Sorry, PowerPoint can't read ...sample.pptx."` alert, zero Repair dialog, zero crash (`4.5s`).

| Mode | Checks | Failures | Wall Clock | Result |
|---|---:|---:|---:|---|
| `tests/run_tests.sh --fast` | 40 | 0 | **33.8s** | **PASS** |
| `tests/run_tests.sh --full` | 48 | 0 | **118.8s** | **PASS** |
| `tests/run_tests.sh --soak` | 20 cold launches (Word 10×, PowerPoint 10×) | 0 | **125.5s** | **PASS** |
