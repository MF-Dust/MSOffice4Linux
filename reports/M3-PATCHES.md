# M3 — Patch Inventory and Provenance

M3 is diagnostic + stabilization work: each crash root cause was fixed in
Darling with a small, self-contained commit, plus a guest test that fails before
and passes after. No Office binary is modified. No system package is installed.

## Repository commits

### Project repository (`/home/mf/MSOffice4Linux`, branch `m3`)

| Commit | Description |
|---|---|
| `4e85250` | M3: add LaunchServices schema recovery guest test |
| `3b1ebb2` | M3: add guest crash harness dylib, symbolizer and crash selftests |
| `733150c` | M3: add guest test for tagged pointer isa handling |
| `9c0f365` | M3: add guest test for removing a missing HTTP header |
| `28a39b5` | M3: add guest test for trustd anchor pair and SecTrust |
| `b7e8ec8` | M3: add full regression driver with window/sign-in screenshots |

Working tree at end of M3: clean (`upstream/` is ignored; generated artifacts
under submodules `icu` and `swift` are build outputs and are not committed).

### Darling main repository (`upstream/darling`, branch `darlingoffice/m3`)

| Commit | Description |
|---|---|
| `137d1cab3` | LaunchServices: make database schema creation transactional and idempotent |
| `851d93324` | Update cfnetwork for missing HTTP header removal fix |
| `596bfb68a` | Update security for trustd service lookup under Darling |
| `3fc8f164e` | Update objc4 and foundation for tagged pointer isa handling |
| `6aa79ae34` | hostcerts: use unique temporary files and keep anchor pair consistent |

### Submodule commits

| Submodule | Commit | Description |
|---|---|---|
| `src/external/cfnetwork` | `2b1bd4b` | CFHTTPMessage: ignore missing header when removing a header field |
| `src/external/security` | `005ab827` | trustd client: use ordinary service lookup under Darling |
| `src/external/objc4` | `e81e53a` | runtime: prevent optimizer from folding tagged-pointer tag checks |
| `src/external/foundation` | `76c372399` | Foundation: add `__NSAtom` tagged-pointer class |

## New / changed source by root cause

### 1. LaunchServices schema (`137d1cab3`)

- `src/frameworks/CoreServices/src/LaunchServices/launchservicesd/schema.sql`
  — all `CREATE TABLE`/`CREATE INDEX` became `IF NOT EXISTS`; all seeding
  `INSERT` became `INSERT OR IGNORE`.
- `src/frameworks/CoreServices/src/LaunchServices/launchservicesd/LSBundle.m`
  — `createDBSchema` wraps the schema in `BEGIN`/`COMMIT` with rollback on
  error and rejects a NULL SQL handle.

Why: a partial database left by an interrupted first run made
`createDBSchema` fail on `table globals already exists` forever, so `uti`,
`bundle`, `app_doc`, etc. were never created and Office (Word) looped on
`no such table: uti`.

Guest test: `tests/m3/launchservices_schema_test.c` — creates a globals-only
database, applies the installed schema inside a transaction, checks table
creation, the version row, and that a second application is still successful.
Result: `LAUNCHSERVICES_SCHEMA_TEST_OK fails=0` (`logs/m3/run-launchservices_schema.txt`).

### 2. Tagged pointers (`3fc8f164e`)

- `src/external/foundation/src/NSAtom.m` (new) — `__NSAtom` class registered
  for tagged pointer slot 0 from `+load` via
  `_objc_registerTaggedPointerClass(0, self)`; plus CMake source entry.
- `src/external/objc4/runtime/objc-internal.h` — asm barriers in
  `_objc_isTaggedPointer`, `_objc_isTaggedPointerOrNil`,
  `_objc_decodeTaggedPointer_noPermute`.
- `src/external/objc4/runtime/objc-object.h` — asm barrier in `getIsa()`.

Why: Clang knows `objc_object*` is aligned and folded `ptr & 1` to false; the
tagged-pointer test and Excel `(id)1` went through the non-tagged isa path and
faulted. The barriers keep the tag bit observable; `__NSAtom` supplies slot 0.

Guest test: `tests/m3/tagged_pointer_atom_test.m` (`-Wl,-sdk_version,10.13`).
Result: `TAGGED_POINTER_ATOM_TEST_OK fails=0`.

### 3. trustd anchors / hostcerts (`6aa79ae34`)

- `src/hostcerts/darling-hostcerts-import.c`
  - new `write_temp_file()` using `mkstemp("%s.XXXXXX")`, `FD_CLOEXEC`,
    `fchmod(0644)`, full write + `fsync`; unlinks on failure.
  - `write_file_atomically()` now wraps `write_temp_file` + `rename`.
  - `write_anchor_pair()` writes both temp files first, renames table then
    index, and if the index rename fails restores the previous table (or
    removes the new one), so a new table is never left paired with an old
    index.

Why: stale `path.PID` temp files survived a killed first run; because launchd
reuses the low PID in a prefix, every later run failed with `File exists`, and
the non-atomic two-rename sequence could split the pair — the immediate trigger
of the trustd `CFDataGetBytePtr` SIGSEGV.

Guest tests:
- `tests/m3/cert_anchor_trust_test.c` — parses installed 113-record anchor pair,
  creates all 113 certificates (`SecCertificateCreateWithData`), runs
  `SecTrustEvaluate` (status 0). Result: `CERT_ANCHOR_TRUST_TEST_OK fails=0`.
- hostcerts CLI check in `tests/run_m3.sh` with 400 pre-existing stale
  `certs*.data.<PID>` files: importer writes a consistent 123-record pair and
  leaves no stray temp files (`records=123 index=2952 table=134896 bad=0
  extras=[]`).

### 4. Security trustd client (`596bfb68a`)

- `src/external/security/OSX/sec/ipc/client.c` — under `#ifdef DARLING`, build
  the trustd connection with `flags = 0` and `serviceName =
  kTrustdXPCServiceName`.

Why: `XPC_CONNECTION_MACH_SERVICE_PRIVILEGED` is rejected by Darling's launchd
namespace (`Connection invalid`), so authd could never query trustd for a
trust evaluation.

Coverage: exercised by `cert_anchor_trust_test.c` (`SecTrustEvaluate` status 0)
and the end-to-end Excel/Word/PowerPoint runs (authd no longer logs `Failed to
talk to trustd`, authd evaluates rights).

### 5. CFNetwork header removal (`851d93324`)

- `src/external/cfnetwork/src/HTTP/CFHTTPMessage.c` — in
  `_CFHTTPMessageSetHeader` with `value == NULL`, call
  `CFArrayRemoveValueAtIndex` only if the found index is not `kCFNotFound`.

Why: passing −1 produced `CFRangeMake(-1, 1)` and released an out-of-bounds
array bucket, crashing `objc_msgSend` on a garbage pointer in Excel's HTTP
setup thread.

Guest test: `tests/m3/cfhttp_remove_test.c` — sets one header, then removes a
missing header from the same message. Result: rc=0
(`logs/m3/run-cfhttp_remove.txt`).

## Test/tooling additions (project repo)

| File | Role |
|---|---|
| `tests/m3/crash_harness.mm` | guest crash collector injected via `DYLD_INSERT_LIBRARIES` |
| `tests/m3/crash_selftest.mm` | segv/bus/abort/ill/objc/cpp calibration |
| `tools/m3_symbolize.py` | offline symbolizer (DWARF + `llvm-nm` nearest export, Office `image+offset+export`) |
| `tests/m3/launchservices_schema_test.c` | schema recovery test |
| `tests/m3/tagged_pointer_atom_test.m` | tagged pointer / `__NSAtom` test |
| `tests/m3/cfhttp_remove_test.c` | CFHTTPMessage missing-header test |
| `tests/m3/cert_anchor_trust_test.c` | anchor pair consistency + `SecTrust` test |
| `tests/run_m3.sh` | full regression driver (M0/M1/M2 + harness + fixes + apps + screenshots) |
| `tools/x11_click.py` | XTEST click used to advance the onboarding screen to sign-in |
| `tools/m2_diff.py` | reads zstd-compressed M1 scan JSON so M2 diff works after log slimming |
| `.gitignore` | added `tests/bin-m3/` |

## Build / environment notes

- Reused the single incremental build directory `build-m2` and install tree
  `opt/darling-m2`; `ninja -j8 install` after each Darling change.
- Runtime prefix `dprefix-m3` contains reflink (`cp -a --reflink=always`)
  copies of the three apps; no second copy on disk (exclusive 0 for Office data).
- No system packages installed; host toolchain is the existing Clang 23.1.7
  and the in-tree third-party root.
- `launchctl setenv` was used only transiently to inject the harness into
  daemons (trustd) for diagnosis and was unset afterwards; the regression runs
  use per-invocation `darling shell env`.
