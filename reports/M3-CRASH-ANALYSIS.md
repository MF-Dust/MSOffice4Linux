# M3 — Crash Triage and Root-Cause Analysis

Every report below was captured by `libm3crash.dylib` injected into the guest
process (no Office binary modified) and symbolized by `tools/m3_symbolize.py`.
Raw reports are in `logs/m3/`, symbolized forms alongside them as `*.sym.txt`.

## Summary

| # | Failure | Where | Root cause | Fix |
|---:|---|---|---|---|
| 1 | Word never finishes launching; `DB Error: 1 "no such table: uti"` loop | launchservicesd | schema creation not idempotent/transactional; a partial DB (globals only) was left behind, and the next run failed with `table globals already exists`, leaving every other table missing | `137d1cab3` |
| 2 | Excel SIGSEGV in `objc_msgSend` on `(id)1` | libobjc / Foundation tagged pointers | compiler folded `(uintptr_t)ptr & 1` to false on an aligned `objc_object*`, so tagged pointers went down the ordinary `isa` path; `object_getClass`/`getIsa` lost the tag slot; `__NSAtom` was also unregistered | `3fc8f164e` (objc4 `e81e53a`, foundation `76c372399`) |
| 3 | trustd SIGSEGV in `CFDataGetBytePtr` | trustd anchors | `darling-hostcerts-import` used `path.PID` temp names (PID reused in a prefix → `File exists`) and wrote index/table non-atomically; a leftover stale `.18` pair left index and table mismatched | `6aa79ae34` |
| 4 | authd could never reach trustd (`Connection invalid`) | Security IPC | privileged XPC service flag fails under Darling for the trustd connection path | `596bfb68a` (security `005ab827`) |
| 5 | Excel background thread SIGSEGV in `CFArray` release | CFNetwork | `_CFHTTPMessageSetHeader` removed a header that was not present: `CFArrayGetFirstIndexOfValue` returns `kCFNotFound` (-1), passed straight to `CFArrayRemoveValueAtIndex`, so `__CFArrayReplaceValues` released bucket[-1] | `851d93324` (cfnetwork `2b1bd4b`) |

All five are fixed and each has a guest test that fails before the fix and
passes after it (see `reports/M3-PATCHES.md`).

## 1. Word: LaunchServices schema loop

Word reached `NSApplicationMain` and entered a repeating
`Error creating database: table globals already exists` →
`DB Error: 1 "no such table: uti"` loop. The new prefix's launchservicesd had
created only `globals` before being interrupted; `schema.sql` used plain
`CREATE TABLE`/`INSERT`, so every retry failed on the first statement and never
created `uti`, `bundle`, `app_doc`, etc.

Evidence: `logs/m3/02-lsd-test-runtime.txt`,
`logs/m3/launchservicesd-manual.txt`, `tests/m3/launchservices_schema_test.c`.

After the fix, Word no longer logs any DB error and reaches the GUI (see
`reports/M3-RUNTIME.md`).

## 2. Tagged pointers: Excel SIGSEGV on `(id)1`

Two consecutive Excel crashes and the calibration test had the same signature:

```
=== CRASH_SIGNAL ===
SIGNAL 11  SI_CODE 1  SI_ADDR 0x18   RDI 0x1
#0 libobjc.A.dylib+0x440dd   objc_msgSend+0x1d
#1 Microsoft Excel+0x6a2ee7  _MdCallBack12+0xfc035
...
#5 Foundation -[_NSNotificationObserver postNotification:]
#7 Foundation -[NSNotificationCenter postNotificationName:object:userInfo:]
#8 AppKit     -[NSApplication finishLaunching]+0x7b
```

and after the first barrier pass, a second one:

```
SIGNAL 11  SI_ADDR 0x1  RDI 0x1
#0 libobjc.A.dylib+0xdff3   cache_t::insert(...)+0x223
#1 libobjc.A.dylib+0x9f45   AutoreleasePoolPage::pop(void*)+0x125
#2 Microsoft Excel+0x112f342 _MdCallBack12+0xb88490
...
#7 Foundation -[_NSNotificationObserver postNotification:]
#10 AppKit    -[NSApplication finishLaunching]
```

and the standalone probe before the fix
(`logs/m3/tagged-test-crash.log`, `tagged-test-crash.sym.txt`):

```
SIGNAL 11  SI_ADDR 0x1  RDI 0x1
#0 libobjc.A.dylib+0xdff3   cache_t::insert(...)+0x223
#1 tagged_pointer_atom_test+0xadb  main+0x9b
```

Diagnosis: `RDI = 0x1` is a tagged pointer (`_OBJC_TAG_MASK = 1`); the crash
addresses `0x18`/`0x1` are the `isa`/cache-slot reads taken when the tag bit was
treated as zero. Disassembly of the patched-in-progress `object_getClass`
confirmed the compiler had constant-folded the tag tests, because the parameter
is an `objc_object*` whose alignment rules imply the low bits are zero. In
addition slot 0 (`(id)1`) had no registered class, so even the correct path
resolved to an empty slot.

Fix (two parts, `3fc8f164e`):
- Foundation `src/NSAtom.m`: `__NSAtom` implemented and registered for tagged
  slot 0 from `+load` via `_objc_registerTaggedPointerClass(0, self)`.
- objc4 `runtime/objc-internal.h`, `runtime/objc-object.h`: empty
  `__asm__ __volatile__("" : "+r"(value))` barriers in `_objc_isTaggedPointer`,
  `_objc_isTaggedPointerOrNil`, `_objc_decodeTaggedPointer_noPermute` and
  `ObjcObject::getIsa()` so the tag bit survives optimization.

Guest test: `tests/m3/tagged_pointer_atom_test.m` (built with
`-Wl,-sdk_version,10.13`) — `object_getClass((id)1) == __NSAtom`,
`isKindOfClass:`, `retain`/`autorelease` identity semantics. PASS in
`logs/m3/run-tagged_pointer_atom.txt`.

## 3. trustd SIGSEGV reading the anchor table

```
=== CRASH_SIGNAL ===
SIGNAL 11  SI_CODE 1  SI_ADDR 0x0  RDI 0x0
#0 CoreFoundation+0x367e1  CFDataGetBytePtr+0x21
#1 Security+0x69699       SecCertificateCreateWithData+0xa9
#2 trustd+0x13b73         SecSystemAnchorSourceCopyParents+0xa3
#3 trustd+0x3ac41         SecPathBuilderStep+0x51
#4 trustd+0x2106          __trustd_xpc_init_block_invoke.11+0x716
...
```

`logs/m3/trustd-crash.log`, `trustd-crash.sym.txt`. trustd was started with the
harness injected through `launchctl setenv` after `launchctl start
com.apple.trustd`.

Diagnosis path:
1. `trustd` was launched and immediately died; authd reported `Trust evaluate
   failure: ...` and `Failed to talk to trustd after 4 attempts`.
2. The dprefix-m3 anchor directory contained only `certsIndex.data.18` (2712 B,
   113 records) and `certsTable.data.18` / `certsTable.data` (121240 B), while
   the shipped pair in `opt/darling-m2/.../Certificates.bundle/Contents/Resources`
   is 3528 B / 160936 B. `darling-hostcerts-import[18]` logged
   `cannot write the anchor files in ...: File exists`.
3. `darling-hostcerts-import.c` built temp names as `path.PID` with `O_EXCL`.
   launchd gives the daemon the same low PID in a prefix and a killed run had
   left `.18` behind, so every subsequent run failed; the pair could also be
   split across the two renames. `InitializeAnchorTable` then indexes the table
   with an index produced for a different table → `SecCertificateCreateWithData`
   got a zero-length/NULL `CFData` → `CFDataGetBytePtr(NULL)` → SIGSEGV.

Fix (`6aa79ae34`): `write_temp_file()` uses `mkstemp("%s.XXXXXX")` + `fchmod
0644` + `fsync`; `write_anchor_pair()` prepares both temp files before renaming,
and if the index rename fails after the table rename it restores the previous
table (or unlinks the new one), so an old index is never paired with a new table.

Verified:
- `tests/m3/cert_anchor_trust_test.c`: parses the installed 113-record pair,
  `SecCertificateCreateWithData` succeeds for all 113, and `SecTrustEvaluate`
  returns `status=0` (result 4) — `logs/m3/run-cert_anchor_trust.txt`.
- `tests/run_m3.sh` hostcerts CLI test pre-creates 400 stale `certs*.data.<PID>`
  files, runs the importer with `--output`, and confirms a consistent 123-record
  pair with no stray temp files (`logs/m3/hostcerts-cli/verify.txt`:
  `records=123 index=2952 table=134896 bad=0 extras=[]`).
- trustd now stays resident: `trustd` runs with no crash report beyond
  `M3_CRASH_HARNESS_LOADED` (`logs/m3/trustd-crash-after-fix.log`), and authd no
  longer logs `Failed to talk to trustd` (latest window 21:19+ has 0 matches).

## 4. authd ↔ trustd: privileged XPC connection invalid

`trustd_connection()` in Security built its connection with
`XPC_CONNECTION_MACH_SERVICE_PRIVILEGED` when `securityd_in_system_context()`.
Under Darling the privileged lookup returns `Connection invalid` for the
trustd service. Patch (`596bfb68a`, `security/OSX/sec/ipc/client.c`): under
`#ifdef DARLING`, use plain service lookup with `flags = 0` and
`kTrustdXPCServiceName`; authd is root and reaches com.apple.trustd through the
ordinary namespace.

## 5. Excel background thread: `_CFHTTPMessageSetHeader` with missing header

After the trustd/anchor fixes Excel progressed past authorization and crashed
in a libdispatch worker thread inside mbukernel's HTTP request setup:

```
=== CRASH_SIGNAL ===
SIGNAL 11  SI_CODE 1  SI_ADDR 0x15afebef8
RDI 0x7f946e9884f0  R15 0x7f946e988470  R14 1
#0 libobjc.A.dylib+0x440dd      objc_msgSend+0x1d
#1 CoreFoundation+0x4293        __CFArrayReplaceValues+0x193
#2 CFNetwork+0x1b290            _CFHTTPMessageSetHeaderFieldValue+0x30
#3 mbukernel+0x189e4            Mbu::Http::MbuCreateHttpRequest(IRequest**)+0xe92f
#4 mbukernel+0xd182             Mbu::Http::MbuCreateHttpRequest(IRequest**)+0x30cd
#5 mbukernel+0x1229a            Mbu::Http::MbuCreateHttpRequest(IRequest**)+0x81e5
#6 mbukernel+0x12cfb            Mbu::Http::MbuCreateHttpRequest(IRequest**)+0x8c46
#7 libdispatch.dylib+0x92bc     _dispatch_call_block_and_release+0xc
...
```

`logs/m3/excel-crash8.log`, `excel-crash8.sym.txt`.

Diagnosis:
- `R14 = 1` in `__CFArrayReplaceValues` is the release-range length; frame #1 at
  `__CFArrayReplaceValues+0x193` is the return address after the call to
  `___CFArrayReleaseValues`, and `RDI` is a corrupt element pointer
  (`0x7f946e9884f0` is `R15 + 0x80`), so a bogus array element was being
  released.
- Source `CFHTTPMessage.c:_CFHTTPMessageSetHeader` (the only
  `CFArrayReplaceValues` caller on this path, reached from
  `CFHTTPMessageSetHeaderFieldValue`) has:

  ```c
  if (!value) {
      CFDictionaryRemoveValue(msg->_headers, header);
      CFArrayRemoveValueAtIndex(msg->_headerOrder,
          CFArrayGetFirstIndexOfValue(msg->_headerOrder, CFRangeMake(0, count), header));
  }
  ```

  When the header is absent, `CFArrayGetFirstIndexOfValue` returns
  `kCFNotFound` (−1), which is passed to `CFArrayRemoveValueAtIndex`; the
  resulting range `{location=-1, length=1}` makes `__CFArrayReleaseValues`
  release `buckets[-1]`, an arbitrary pointer.

Standalone reproduction `tests/m3/cfhttp_remove_test.c`: set one header, then
call `CFHTTPMessageSetHeaderFieldValue(msg, CFSTR("X-Missing-Header"), NULL)`.
Before the fix the process is killed by `SIGTRAP` (`CFRelease(NULL)` inside the
out-of-bounds release); after the fix it prints
`removed missing header with non-empty array` and exits 0
(`logs/m3/run-cfhttp_remove.txt`).

Fix (`851d93324`, `cfnetwork/2b1bd4b`): only call
`CFArrayRemoveValueAtIndex` when `idx != kCFNotFound`.

## 6. Hang triage (not a crash)

`excel-hang-crash.log` / `word-hang-crash.log` are SIGABRT reports triggered
deliberately after the app had been idle in a wait. They are not app crashes;
they are how a hang was turned into evidence:

```
#0 libsystem_kernel.dylib  linux_syscall
#3 libsystem_kernel.dylib  mach_msg_overwrite_aux_trap_impl
#6 libdispatch.dylib       _dispatch_mach_send_and_wait_for_reply
#7 libdispatch.dylib       dispatch_mach_send_with_result_and_wait_for_reply
#8 libxpc.dylib            -[OS_xpc_connection sendMessageWithSynchronousReply:]
#9 Security                __get_authorization_connection_block_invoke
#12 Security               AuthorizationCreate
#13 Security               StorageManager::makeLoginAuthUI(...)
#14 Security               StorageManager::defaultKeychainUI(...)
#15 Security               SecKeychainItemCreateFromContent
#16 Security               SecItemAdd_osx
```

The app is blocked on a synchronous XPC reply from authd during keychain
creation; authd in turn was waiting on the broken trustd path. After fixes 3
and 4 the apps no longer stall there — they reach the window and proceed to the
Office sign-in screen.

## Current unresolved failure

No crash remains in the startup path of Word, Excel or PowerPoint.

The first unresolved blocker is now an **authorization right** failure, not a
crash: authd evaluates `system.keychain.create.loginkc` for each app and logs
`failed to lookup service with name "com.apple.security.agent.login"` →
`Error creating mechanism agent` → `Evaluate returned 4294907288, returning
errAuthorizationInternal` → `copy_rights: authorization failed` / `MacOS error:
-25293`. Darling ships no `com.apple.security.agent.login` (SecurityAgent) and
the keychain has no login item, so this right cannot be granted. See
`reports/M3-BLOCKERS.md`.

## Evidence index

| File | Content |
|---|---|
| `logs/m3/excel-crash.log` + `.sym.txt` | first Excel tagged-pointer crash (`objc_msgSend`, `RDI=1`) |
| `logs/m3/excel-crash2.log` + `.sym.txt` | second Excel tagged-pointer crash (`cache_t::insert`) |
| `logs/m3/tagged-test-crash.log` + `.sym.txt` | tagged-pointer probe crash (standalone reproduction) |
| `logs/m3/trustd-crash.log` + `.sym.txt` | trustd `CFDataGetBytePtr` crash |
| `logs/m3/excel-crash8.log` + `.sym.txt` | CFNetwork missing-header crash |
| `logs/m3/excel-hang-crash.log` + `.sym.txt`, `word-hang-crash.log` + `.sym.txt` | hang triage (AuthorizationCreate sync XPC) |
| `logs/m3/word-run.txt.zst`, `excel-run*.txt*`, `powerpoint-run.txt.zst` | app logs |
| `logs/m3/run-summary.tsv` | 24/24 PASS regression |

(`excel-crash.log` and `excel-crash2.log` were captured before the tag fix;
`tagged-test-crash.log` is the standalone reproduction.)
