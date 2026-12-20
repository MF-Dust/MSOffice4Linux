# M5 — Intermittent Crash Root Causes & Fixes

Both M4.5 intermittent crashes were root-caused and fixed in Darling (`corefoundation` and `cocotron`). No Office binary was modified and no crash was masked with leaks or empty stubs.

---

## Crash 1: `mso99+0x205dfe` (`rc=132 SIGILL`, tag `0x13223cb`)

### Misleading Symbol Name
Symbolizers labeled `mso99+0x205dfe` as `MsoReleasePDFObj` only because `MsoReleasePDFObj` was the nearest preceding exported symbol. Disassembly showed `mso99+0x205df0` is actually an anonymous assert/trap helper immediately after `MsoReleasePDFObj`:
```asm
movl $0xc0d1f1ed, %eax
xorl %ecx, %ecx
ud2
```
Its caller `mso99+0x7a030` (`CacheRecord::GetStrValue`) invokes `WLMKernel _GetSystemTime` followed by `_SystemTimeToFileTime`, asserting tag `0x13223cb` if the round-trip conversion returns `0`.

### Root Cause
In `WLMKernel`, `_GetSystemTimeFromCFAbsoluteTime` (`0x16494`) and `_GetCFAbsoluteTimeFromSystemTime` (`0x171f6`) share a **single global `NSCalendar *`** (`0x8f200`) across all threads. In Darling's `src/external/corefoundation/CFCalendar.c`:
1. `UCalendar *_cal` had **zero locking**. Concurrent `ucal_clear`, `ucal_setMillis`, and `ucal_get` calls corrupted ICU calendar state across threads, returning bogus date components that failed `_SystemTimeToFileTime`.
2. `CFCalendarCreateWithIdentifier` assigned `calendar->_localeID = CFLocaleGetIdentifier(CFLocaleGetSystem())` without calling `CFRetain`, risking premature release on locale change or deallocation.

### Fix (`corefoundation` commit `4dca1d2`)
- Added `CFLock_t _lock` to `struct __CFCalendar` (`CFCalendar.c`), initialized with `CF_LOCK_INIT_FOR_STRUCTS(calendar->_lock)` in `CFCalendarCreateWithIdentifier` and destroyed with `pthread_mutex_destroy` in `__CFCalendarDeallocate`.
- Serialized all `CFCalendar*` and `_CFCalendar*V` accessors/mutators around `calendar->_cal`, `_localeID`, and `_tz` (with clean unlock on every early return and both exit paths of `__CFCalendarGetRangeOfUnit2`).
- Added `CFRetain` on `calendar->_localeID` in `CFCalendarCreateWithIdentifier` and NULL-guards in `CFCalendarSetLocale`.

### Verification
- Guest unit test: `tests/m5/cfcalendar_mt_test.m` — 8 threads hammering one shared `CFCalendarRef` and one shared `NSCalendar` (400 compose/decompose round-trips each per thread) plus locale-swap lifecycle test: **`checks=9 fails=0`**.
- Soak test: Word **10/10** and PowerPoint **10/10** zero `SIGILL` (`0/20` crashes).

---

## Crash 2: PowerPoint `si_addr=0x8` Startup `SIGSEGV` (~30% Repro)

### Captured Crash Context (`logs/m5/ppt-diag-5.log`)
Captured with `tests/m5/stack_diag.mm` (`DYLD_INSERT_LIBRARIES` + `/proc/self/maps`):
```text
=== SIG 11 si_addr=0x8 ===
RIP=0x7f85f37540ed RSP=0x7fffffdfa788 RBP=0x1 RAX=0x0 RBX=0x1
RCX=0x8 RDX=0x7f85ec010640 RSI=0xffffffffffffffff RDI=0x7f85ec010648 R8=0x3 R9=0x51a
```
Mapping `RIP` against `/proc/self/maps` placed the faults at `/usr/lib/libfontconfig.so.1.17.0` file offsets `0x260ed` (`vmovsd 0x8(%rax), %xmm0` with `RAX=0`) and `0x26313` (`vmovsd 0x8(%rax,%rcx), %xmm0` with `RAX=RCX=0`), inside the `qsort` comparator following `FcFreeTypeCharSetAndSpacing` (`0x260b0`).

### Root Cause
In Darling's `cocotron`:
1. `O2FontSharedFontConfig()` (`Onyx2D/O2Font_freetype.m`) had no lock and published the static `fontConfig` pointer **before** `FcConfigBuildFonts`, `addSystemFontDirectory`, and `addAppFont` completed.
2. Concurrent threads invoked `FcFontList`, `FcFontSort`, `FcFontMatch`, and `FcConfigSubstitute` across `O2Font_freetype.m` and `AppKit/DarlingDisplay.m` without synchronization while `O2FontRegisterFontFile` mutated `FcConfig`.

### Fix (`cocotron` commit `d9f4f0b6b`)
- Exported recursive mutex helpers `O2FontLockFontConfig(void)` and `O2FontUnlockFontConfig(void)` from `Onyx2D/include/Onyx2D/O2Font_freetype.h` / `O2Font_freetype.m` (`PTHREAD_MUTEX_RECURSIVE` initialized via `pthread_once`).
- Built `FcConfig *cfg` locally in `O2FontSharedFontConfig()` and assigned `fontConfig = cfg` only after initialization completes.
- Wrapped every fontconfig call site in `O2Font_freetype.m` and `DarlingDisplay.m` with `O2FontLockFontConfig()` / `O2FontUnlockFontConfig()`. Verified via repo-wide grep across `cocotron`, `coretext`, and `frameworks` that no unlocked call sites remain.

### Verification
- Guest unit test: `tests/m5/fontconfig_mt_test.m` — 8 threads querying `availableFontFamilies`, `availableMembersOfFontFamily:`, `CTFontCreateWithName`, and `CTFontManagerCopyAvailableFontFamilyNames` concurrently from a cold (unwarmed) `O2FontSharedFontConfig`: **`checks=8 fails=0`**.
- Soak test: PowerPoint **10/10** zero `SIGSEGV` (improved from M4.5's `6/10` wins / `3` crashes).

---

## Note on M4.5 `app_powerpoint_signin_transition` Failure
In M4.5, `tests/run_m3.sh` hit Crash #1 (`mso99+0x205dfe` `rc=132`) on PowerPoint attempt 1; its retry block skipped running `x11_click.py` for the sign-in transition screenshot. With Crash #1 fixed and the flat `tests/run_tests.sh` runner eliminating nested retries, all M0–M5 regressions pass cleanly.

## Before vs After Stability Comparison

| Metric | M4.5 (`logs/m4.5/`) | M5 (`logs/m5/soak/`) |
|---|---|---|
| Word 10× open `sample.docx` | `9/10` wins, `1` crash (`mso99+0x205dfe`) | **`10/10` wins, `0` crashes** |
| PowerPoint 10× launch | `6/10` wins, `3` crashes (`mso99+0x205dfe` / `si_addr=0x8`) | **`10/10` wins, `0` crashes** |
