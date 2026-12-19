# M3 — Blockers and Remaining Gaps

## Resolved blockers (all with guest tests)

| # | Blocker | Resolution | Commit(s) | Test / evidence |
|---:|---|---|---|---|
| 1 | Word stuck in `DB Error: 1 "no such table: uti"` | LaunchServices schema is idempotent and applied in a transaction; partial DB recovers | darling `137d1cab3` | `tests/m3/launchservices_schema_test.c` PASS; Word reaches window |
| 2 | Tagged pointer `(id)1` crashes Excel (`objc_msgSend`, `cache_t::insert`) | asm barriers in objc4 tag checks/`getIsa`; Foundation `__NSAtom` registered at slot 0 | darling `3fc8f164e` (objc4 `e81e53a`, foundation `76c372399`) | `tests/m3/tagged_pointer_atom_test.m` PASS; Excel reaches window |
| 3 | trustd SIGSEGV in `CFDataGetBytePtr` (anchor pair mismatch) | hostcerts uses unique `mkstemp` temp files, writes both temp files before renaming and rolls back the table if index rename fails | darling `6aa79ae34` | `tests/m3/cert_anchor_trust_test.c` PASS (113/113 certs, `SecTrustEvaluate` status 0); `SecTrustEvaluate` works; hostcerts CLI PASS with 400 stale PID temp files |
| 4 | authd ↔ trustd `Connection invalid` | Security client uses ordinary XPC lookup under Darling | darling `596bfb68a` (security `005ab827`) | no more `Failed to talk to trustd`; authd evaluates rights |
| 5 | Excel background-thread SIGSEGV in `__CFArrayReplaceValues` | CFNetwork removes header only when `idx != kCFNotFound` | darling `851d93324` (cfnetwork `2b1bd4b`) | `tests/m3/cfhttp_remove_test.c` PASS; Excel reaches sign-in |

No unresolved crash remains in the observed startup path of Word, Excel or
PowerPoint.

## First unresolved issue (authorization, not a crash)

All three apps reach the Office **"Sign In to Activate Office"** window and stop
there because no Microsoft account is signed in. This is the expected licensing
gate and is not bypassed.

Underneath it, authd fails to evaluate the keychain-creation right:

```
authd: Process /Applications/Microsoft <App>.app (PID N) evaluates 1 rights
       with flags 3: ( system.keychain.create.loginkc )
authd: failed to lookup service with name "com.apple.security.agent.login"
authd: Error creating mechanism agent (engine …)
authd: Evaluate returned 4294907288, returning errAuthorizationInternal
authd: copy_rights: authorization failed
authd: MacOS error: -25293
```

The corresponding blocked stack (captured by deliberately aborting the hung
process; `logs/m3/excel-hang-crash.sym.txt`, `word-hang-crash.sym.txt`) is:

```
#0  libsystem_kernel   linux_syscall
#6  libdispatch        _dispatch_mach_send_and_wait_for_reply
#8  libxpc             -[OS_xpc_connection sendMessageWithSynchronousReply:]
#9  Security           __get_authorization_connection_block_invoke
#12 Security           AuthorizationCreate
#13 Security           StorageManager::makeLoginAuthUI(...)
#15 Security           SecKeychainItemCreateFromContent
#16 Security           SecItemAdd_osx
```

Cause: Darling has no `com.apple.security.agent.login` / SecurityAgent
mechanism, and the guest keychain has no login keychain. This is an
authorization/UI gap, not a memory error. It did not stop Word/Excel/PowerPoint
from reaching the sign-in screen; it will matter for any signed-in flow that
needs to create a keychain login item.

## Remaining runtime gaps / warnings

| Area | Observation | Impact |
|---|---|---|
| Licensing / sign-in | Sign-in window requires a real Microsoft account and network; not attempted per constraints | Post-sign-in UI (ribbon, document editing, activation state) is untested |
| SecurityAgent / authdb | `loginKC:queryCreate` / `loginKC:showPasswordUI` mechanisms not on disk (`authd.log`); `com.apple.security.agent.login` lookup fails | Keychain login/authorization UI unavailable |
| trustd OTA assets | trustd logs `SecPinningDb: … valid.sqlite3 not found`, `CertificatePinning.plist in (null) not found`, `could not get valid snapshot`, `OTATrust … OTAContext.plist missing version` | Non-fatal warnings; anchor evaluation still works (`SecTrustEvaluate` status 0), OTA pinning/update not available |
| Fonts | `Cannot find font Fonts/ in resources`; emoji FreeType faces (`Fluent Emoji *`, `Noto Color Emoji`) not scalable; Word `convertFont:toHaveTrait: failed, San Francisco 2` | Text rendered with fallbacks; glyph coverage/typography fidelity not validated |
| Input | `Failed to open XIM, falling back to im=none`; only mouse clicks via XTEST were used | Keyboard/text input (especially IME, editing) not validated |
| Graphics | Xvfb has no DRI3; Mesa software path; no GPU acceleration | Rendering correctness under hardware GL not validated |
| Documents | No document was opened, created, saved or printed | Office file format paths untested |
| Build tree | Submodules `src/external/icu` (`icudt78l.dat.xz`, `tmp/`) and `src/external/swift` (`libswift*.dylib`) contain generated build artifacts; left uncommitted | Not part of M3 fixes; do not commit |

## What M3 proves and does not prove

Proven:
- All three Office 2016 apps launch, map a real 580×695 main window, render
  their localised first-run onboarding UI, and advance to the Office activation
  sign-in window without crashing or hanging when the harness is injected.
- Five distinct Darling defects that blocked this path were root-caused with
  symbolized crash reports and fixed, each with a passing guest regression test.

Not proven / out of scope:
- Anything behind the Office sign-in/activation gate.
- Editing, saving, clipboard, printing, automation, networking after sign-in.
- Hardware GPU rendering and input methods.
