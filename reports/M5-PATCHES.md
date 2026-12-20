# M5 — Patch Inventory and Provenance

All fixes target real thread-safety and ownership defects in Darling (`CoreFoundation` and `cocotron`). No Office binary was modified, no licensing/activation/DRM check was bypassed, no system package was installed, and no crash was masked with memory leaks or empty stubs.

## Repository Commits

### Darling main repository (`upstream/darling`, branch `darlingoffice/m5`)
- Baseline: `darlingoffice/m4.5` / tag `m4.5` (`a1a07d17b`)
- Commit: `0dce211f1` — `Update corefoundation and cocotron for M5 CFCalendar and fontconfig thread-safety fixes`

### Submodule commits

| Submodule | Commit | Files | Summary |
|---|---|---|---|
| `src/external/corefoundation` | `4dca1d2` | `CFCalendar.c` | Add per-instance `CFLock_t _lock` to `struct __CFCalendar`; serialize all `UCalendar *_cal`, `_localeID`, and `_tz` accesses/mutators; properly `CFRetain` `calendar->_localeID` on creation and NULL-guard release/retain in `CFCalendarSetLocale` |
| `src/external/cocotron` | `d9f4f0b6b` | `Onyx2D/include/Onyx2D/O2Font_freetype.h`, `Onyx2D/O2Font_freetype.m`, `AppKit/DarlingDisplay.m` | Export recursive mutex helpers `O2FontLockFontConfig()` / `O2FontUnlockFontConfig()`; publish `fontConfig` in `O2FontSharedFontConfig()` only after `FcConfigBuildFonts`, `addSystemFontDirectory`, and `addAppFont` complete; guard every fontconfig call site in `O2Font_freetype.m` and `DarlingDisplay.m` |

### Project repository (`/home/mf/MSOffice4Linux`, branch `m5`)
- Baseline: `m4.5` / tag `m4.5` (`206251d`)
- New / updated files:
  - `tests/run_tests.sh` — unified flat regression runner (`--fast`, `--full`, `--soak`, `--rebuild`)
  - `tests/m5/cfcalendar_mt_test.m` — 8-thread `CFCalendar` / `NSCalendar` round-trip and locale-swap lifecycle unit test
  - `tests/m5/fontconfig_mt_test.m` — 8-thread cold-start `fontconfig` / `CoreText` / `NSFontManager` query unit test
  - `tests/m5/stack_diag.mm` — diagnostic-only crash/maps collector (`DYLD_INSERT_LIBRARIES`) used to capture `libfontconfig` `si_addr=0x8` context
  - `.gitignore` — ignore `dprefix-*.workdir/` (resolving rootless overlayfs `dprefix-slim.workdir/private/work/` mode `0000` warning in `git status`) and `tests/bin-m5/`
  - `reports/M5-TEST-SPEEDUP.md`, `reports/M5-CRASH-FIXES.md`, `reports/M5-PATCHES.md`, `reports/M5-RUNTIME.md`, `reports/M5-BLOCKERS.md`

## Detailed Patch Rationale

1. **`CFCalendar` thread safety & `_localeID` retain balance (`corefoundation 4dca1d2`)**
   - Why: `WLMKernel` shares a single global `NSCalendar *` (`0x8f200`) across threads in `_GetSystemTimeFromCFAbsoluteTime` (`0x16494`) and `_GetCFAbsoluteTimeFromSystemTime` (`0x171f6`). Because Darling's `CFCalendar.c` accessed `UCalendar *_cal` without synchronization, concurrent `ucal_clear` / `ucal_setMillis` / `ucal_get` calls corrupted date state and triggered `mso99+0x7a030` → `0x205df0` (`SIGILL` assert tag `0x13223cb`). Additionally, `CFCalendarCreateWithIdentifier` assigned `calendar->_localeID` without retaining it, risking premature release on locale change or deallocation.
   - Safety: Per-instance `CFLock_t _lock` initialized with `CF_LOCK_INIT_FOR_STRUCTS` and destroyed in `__CFCalendarDeallocate`; unlocked cleanly on all early-return paths and both exit paths of `__CFCalendarGetRangeOfUnit2`.
   - Test: `tests/m5/cfcalendar_mt_test.m` (`checks=9 fails=0`).

2. **`O2FontSharedFontConfig` & fontconfig serialization (`cocotron d9f4f0b6b`)**
   - Why: PowerPoint hit intermittent startup `SIGSEGV` (`si_addr=0x8`, `RBP=0x1`) at `libfontconfig.so.1.17.0+0x260ed` and `+0x26313` inside `qsort` after `FcFreeTypeCharSetAndSpacing`. `O2FontSharedFontConfig()` published `fontConfig` before finishing `FcConfigBuildFonts` / `addSystemFontDirectory` / `addAppFont`, and concurrent threads called `FcFontList` / `FcFontSort` / `FcFontMatch` / `FcConfigSubstitute` while `O2FontRegisterFontFile` mutated `FcConfig`.
   - Safety: Recursive `pthread_mutex_t gFontConfigLock` initialized via `pthread_once`; local `FcConfig *cfg` built completely before publishing `fontConfig = cfg`; every fontconfig entry point across `O2Font_freetype.m` and `DarlingDisplay.m` (confirmed by full repo grep across `cocotron`, `coretext`, `frameworks`) holds the lock.
   - Test: `tests/m5/fontconfig_mt_test.m` (`checks=8 fails=0`).

## Build Notes
- Reused single incremental build tree `build-m2` and install prefix `opt/darling-m2` (`DARLING_ROOTLESS=1 ninja -C build-m2 -j8 install`, ~31s, log: `logs/m5/01-build-m5-fixes.txt.zst`).
- Re-synced `opt/darling-slim` via `tools/prune_runtime.py --apply` (Btrfs reflink).
- Baseline dirty submodules `src/external/icu` and `src/external/swift` in `upstream/darling` were left untouched.
