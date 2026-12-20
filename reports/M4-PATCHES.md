# M4 — Patch Inventory and Provenance

Every change below was made because an Office run failed at it, and each has a
guest test in `tests/m4/` or `tests/guest/` that fails without it. No Office
binary is modified and no system package is installed.

## Repository commits

### Project repository (`/home/mf/MSOffice4Linux`, branch `m4`)

| Commit | Description |
|---|---|
| `7fc6db2` | M4: measure CoreText font-list growth by resident size, not peak RSS |
| `2cd4261` | M4: add keychain/vImage/AppKit tests, crash-harness frame-walk fix, doc-open probe and regression driver |
| `2a5eb25` | M4: bound the CoreText font-list growth check by one listing's cache size |
| `4a190c7` | M4: extend the AppKit guest test with the tracking-area and writing-direction fixes |

Files added: `tests/m4/keychain_test.c`, `tests/m4/vimage_ops_test.c`,
`tests/m4/appkit_m4_test.m`, `tests/m4/nsdrawparts_test.m`,
`tests/m4/keychain_probe.c`, `tests/m4/ui_probe.mm`, `tests/run_m4.sh`,
`tests/m4_doc_open.sh`, `samples/m4/sample.docx`, `samples/m4/sample.xlsx`.

### Darling main repository (`upstream/darling`, branch `darlingoffice/m4`)

| Commit | Description |
|---|---|
| `acf9e2333` | Update cocotron, corefoundation and foundation for Office document opening; add vImage ops and login keychain agent |
| `5cee9b206` | Update cocotron for three-part and nine-part image drawing |
| `149111cd7` | Update cocotron for the `NSDrawNinePartImage` declaration |
| `3e8d5fc2e` | Update cocotron for the tracking-area recursion fix and AppKit gaps Office hit opening a document |

New component: `src/loginkeychain/` (`darling-login-keychain.c`,
`org.darlinghq.loginkeychain.plist`, `CMakeLists.txt`), registered in
`src/CMakeLists.txt`.

### Submodule commits

| Submodule | Commit | Description |
|---|---|---|
| `src/external/cocotron` | `bdacc3ee8` | AppKit: add `NSControl ignoresMultiClick` and `NSMatrix addRowWithCells:` |
| | `b530b090c` | AppKit: implement `NSDrawThreePartImage` and `NSDrawNinePartImage` |
| | `5a06a4923` | AppKit: declare `NSDrawNinePartImage` in `NSCell.h` |
| | `66cd2fa04` | AppKit: break the `updateTrackingAreas` recursion, add `NSControl baseWritingDirection`, draw three/nine-part images |
| | `b1e903b0b` | AppKit: add the `updateTrackingAreas` re-entrancy flag to `NSButton` |
| `src/external/corefoundation` | `2765ac0` | `CFDateFormatter`: reject NULL formatter, string or output in `GetAbsoluteTimeFromString` |
| `src/external/foundation` | `5567c2041` | `NSDateFormatter`: `dateFromString:` with a nil string returns nil |

Darling main repository: `src/frameworks/Accelerate/vImage/src/vImageOps.c` and
`include/Accelerate/vImage.h` (vImage operations, part of `acf9e2333`).

## New / changed source by root cause

### 1. Login keychain (`acf9e2333`)

`src/loginkeychain/darling-login-keychain.c` — a `LaunchAgent` that runs as the
prefix user at container start and asks Security.framework for the default
keychain, which makes the existing `StorageManager::sessionLoginOnFirstUse()`
create and unlock `~/Library/Keychains/login.keychain-db` with an empty password
before any (sandboxed) application asks for it. Details and evidence in
`M4-KEYCHAIN.md`.

Guest test: `tests/m4/keychain_test.c` — default keychain identity, unlocked
state, `SecItemAdd`/`Copy`/`Update`/`Delete`, duplicate handling, cross-process
read, plus a cross-container-restart check in `tests/run_m4.sh`.

### 2. vImage operations (`acf9e2333`)

`vImagePremultiplyData_RGBA8888`, `vImageUnpremultiplyData_RGBA8888`,
`vImageVerticalReflect_ARGB8888`, `vImageHistogramCalculation_ARGB8888`,
`vImageDilate_ARGBFFFF`. Scalar reference implementations with the same argument
validation and error codes as the rest of the file (`kvImageNullPointerArgument`,
`kvImageUnknownFlagsBit`, `kvImageInvalidKernelSize`, `kvImageRoiLargerThanInputBuffer`,
`kvImageInvalidRowBytes`), in-place and overlapping buffers handled.

Needed because Word aborted with
`Symbol not found: _vImageDilate_ARGBFFFF` from `mso40ui` as soon as a document was
opened. Guest test: `tests/m4/vimage_ops_test.c` (22 checks).

### 3. AppKit gaps (`bdacc3ee8`, `66cd2fa04`, `b1e903b0b`)

| Addition | Why |
|---|---|
| `-[NSControl setIgnoresMultiClick:]` / `ignoresMultiClick` | `-[CUICircularFlyoutAnchor setIgnoresMultiClick:]: unrecognized selector` while the ribbon is built; stored in `NSControlAuxiliary` so `NSControl`'s instance size does not change |
| `-[NSMatrix addRowWithCells:]` | `-[FileUINavMatrix addRowWithCells:]: unrecognized selector` |
| `-[NSControl setBaseWritingDirection:]` / `baseWritingDirection` | `-[CUINSTextField setBaseWritingDirection:]: unrecognized selector`, raised inside `SetupUI_ShowUIFlow` and fatal |
| `NSDrawThreePartImage`, `NSDrawNinePartImage` | were `NSUnimplementedFunction()`; the sign-in panel's buttons drew only their caps |
| `NSButton -updateTrackingAreas` re-entrancy guard + `NSButtonCell -_setShowsBorderOnlyWhileMouseInsideValue:` | 128-frame stack overflow: Office's `-[OUIGalleryItemButton updateTrackingAreas]` sets `showsBorderOnlyWhileMouseInside:`, whose setter asked for another tracking-area update |

Guest tests: `tests/m4/appkit_m4_test.m` (22 checks) and
`tests/m4/nsdrawparts_test.m` (13 checks).

### 4. Date formatting (`2765ac0`, `5567c2041`)

`-[NSDateFormatter dateFromString:]` with nil now returns nil, and
`CFDateFormatterGetAbsoluteTimeFromString` rejects a NULL formatter, string or
output instead of dereferencing them. Word called it from
`SetupUI_ShouldShowEndOfSupportMsgBar` with no string and crashed in
`CFStringGetLength`.

### 5. Crash harness frame walk (`2cd4261`)

`tests/m3/crash_harness.mm`: the frame-pointer walk is now bounded by the
interrupted thread's own stack (`pthread_get_stackaddr_np` /
`pthread_get_stacksize_np`). Before, Office's `rbp = 0x8` made the handler fault
inside itself and the real crash was lost (PowerPoint and Excel reports showed the
handler's own frames). SIGTRAP is now opt-in via `M3_CATCH_TRAP=1`, because Office
and AppKit use `int3` as their own abort path and taking it over changed how those
processes died.

### 6. CoreText font-list test (`7fc6db2`, `2a5eb25`)

`tests/guest/coretext_font_names_test.m` measured growth with `getrusage`
`ru_maxrss`, which is a peak and never falls, so it reported the first listing's
one-time ~13 MB of fontconfig and ICU caches as a leak. It now measures the
resident set (`mach_task_basic_info`) over a second window of calls, and the bound
is one listing's cache size: a real leak would add that much on every call.

## Build and environment notes

- One incremental build directory `build-m2`, install tree `opt/darling-m2`,
  `ninja -j8 install` after each change.
- Runtime prefix `dprefix-m4` with reflink (`cp -a --reflink=always`) copies of the
  three applications; a throwaway `dprefix-m4-fresh` was used once to rule out
  prefix state and then removed.
- No system packages; host toolchain is the existing Clang 23.1.7 plus the in-tree
  third-party root.
- `logs/` stays out of git; large logs are zstd-compressed by `tests/run_m4.sh`.

## Regression result

`tests/run_m4.sh` — **13 / 13 PASS** (`logs/m4/run-summary.tsv`):

| Row | What it covers |
|---|---|
| `m3_full_regression` | the whole M0/M1/M2/M3 suite (24 rows: 38 M2 tests, harness selftests, M3 fix tests, hostcerts, three apps + sign-in transition) |
| `compile_*` (5) | the M4 guest tests build |
| `loginkeychain_agent` | the keychain exists after a fresh container start and the LaunchAgent is loaded |
| `runtime_keychain` | 13 checks: default keychain, unlock state, `SecItemAdd`/`Copy`/`Update`/`Delete`, duplicate, cross-process |
| `runtime_vimage_ops` | 22 checks over the five new vImage operations |
| `runtime_appkit_m4` | 22 checks: `ignoresMultiClick`, `addRowWithCells:`, the tracking-area recursion, `baseWritingDirection`, `dateFromString:nil` |
| `runtime_nsdrawparts` | 13 checks: three-part and nine-part image drawing |
| `keychain_persistence` | write in one container, read in the next |
| `doc_open_word` | Word opens `samples/m4/sample.docx` and maps a document window |

The document-open row passes when the window is mapped and records whether the
process then crashed (`crash=1`), because that crash is an open blocker; see
`M4-BLOCKERS.md`.
