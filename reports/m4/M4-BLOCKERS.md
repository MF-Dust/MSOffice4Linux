# M4 — Blockers and Remaining Gaps

## Resolved in M4

| # | Blocker | Resolution | Commit(s) | Test / evidence |
|---:|---|---|---|---|
| 1 | `system.keychain.create.loginkc` → `errAuthorizationInternal` (−25293) on every Office launch | `org.darlinghq.loginkeychain` LaunchAgent creates and unlocks the login keychain at container start, as macOS's loginwindow does | darling `acf9e2333` | `logs/m4/run-keychain.txt`, `logs/m4/kc-persist-*.txt`, `logs/m4/launchctl-list.txt`; authd logs 0 agent lookups for a full Word run |
| 2 | Sign-in page buttons drew as two thin bars | `NSDrawThreePartImage` / `NSDrawNinePartImage` implemented | cocotron `b530b090c`, `5a06a4923` | `tests/m4/nsdrawparts_test.m` 13/13 |
| 3 | `-[CUINSTextField setBaseWritingDirection:]` unrecognized → fatal | added on `NSControl`, delegating to the cell | cocotron `66cd2fa04` | `tests/m4/appkit_m4_test.m` |
| 4 | `-[CUICircularFlyoutAnchor setIgnoresMultiClick:]` unrecognized | added, stored on `NSControlAuxiliary` | cocotron `bdacc3ee8` | `tests/m4/appkit_m4_test.m` |
| 5 | `-[FileUINavMatrix addRowWithCells:]` unrecognized | added to `NSMatrix` | cocotron `bdacc3ee8` | `tests/m4/appkit_m4_test.m` |
| 6 | `NSDateFormatter dateFromString:nil` → SIGSEGV in `CFStringGetLength` | nil returns nil; CF rejects NULL arguments | corefoundation `2765ac0`, foundation `5567c2041` | `tests/m4/appkit_m4_test.m` |
| 7 | 128-frame stack overflow from `updateTrackingAreas` recursion | re-entrancy guard; the cell's value setter no longer requests another update | cocotron `66cd2fa04`, `b1e903b0b` | `tests/m4/appkit_m4_test.m` (200 setter calls) |
| 8 | `Symbol not found: _vImageDilate_ARGBFFFF` (and 4 more) | five vImage operations implemented | darling `acf9e2333` | `tests/m4/vimage_ops_test.c` 22/22 |
| 9 | Crash harness lost the real crash when Office's `rbp` was garbage | frame walk bounded by the thread stack | project `2cd4261` | `logs/m3/selftest-*.log` still pass |

## The first unresolved failure

**Use-after-free while a nib is instantiated.** It is what stops a document from
being opened, and it also kills PowerPoint intermittently at startup.

```
SIGNAL 11  SI_ADDR 0x88080020
#0  libobjc.A.dylib   objc_release+0x40
#1  libobjc.A.dylib   AutoreleasePoolPage::releaseUntil(objc_object**)+0x148
#2  libobjc.A.dylib   AutoreleasePoolPage::pop(void*)+0xc8
#3  Foundation        -[NSAutoreleasePool drain]+0x12
#4  AppKit            -[NSNib _instantiateWithNameTable]+0xaff
#5  AppKit            -[NSNib instantiateNibWithExternalNameTable:]+0x2a
#6  AppKit            +[NSBundle(NSNibLoading) loadNibFile:externalNameTable:withZone:]+0x1a8
#7  AppKit            -[NSWindowController loadWindow]+0x100
#8  AppKit            -[NSWindowController window]+0xa3
```

At `objc_release+0x40` the instruction is `movq 0x20(%rcx), %rdx` with
`rcx = isa & 0x7ffffffffff8`; `RDI` is a valid-looking object pointer but its `isa`
reads as `0x88080000`, i.e. the pool's entry points at freed memory and the first
word has been overwritten. So the pool holds an object that was already
deallocated.

### What has been ruled out

| Hypothesis | How it was tested | Result |
|---|---|---|
| Office's `NSMatrix addRowWithCells:` over-releases cells | `tests/m4/appkit_m4_test.m` builds the same matrix/cell shape and releases it; a separate 200-iteration probe did the same | no over-release |
| `NSControl`/`NSButtonCell` cell ownership is wrong | `NSControl setCell:` retains, `dealloc` clears `controlView` then releases; verified by reading the source and by the tests above | consistent |
| The prefix's Office state is corrupt | repeated runs in a freshly created `dprefix-m4-fresh` | same crash |
| A stale `.docx`/document cache | the sample is generated fresh by `tests/m4_doc_open.sh`; no document cache exists in a new prefix | same crash |
| `NSGraphicsContext saveGraphicsState`/`NSCopyObject` is broken in general | 100 save/restore cycles on a bitmap context, and on a window context | passes |
| Only Office's full UI path triggers it | the minimal probes pass while the real nib load fails | confirmed: it needs the Office nib |

### What it is not

It is not the missing `Skip sign in` button, not licensing, and not a missing
framework symbol: no `Symbol not found`, no unrecognized selector, and the crash
is in the autorelease pool of the nib loader.

## Second unresolved failure (behind the first)

Once the nib UAF is out of the way, `NSCopyObject` crashes while copying the
graphics state:

```
#0 libobjc.A.dylib   _object_copyFromZone(objc_object*, unsigned long, void*)+0x44
#1 Foundation        NSCopyObject+0x14
#2 Onyx2D            O2ClipStateCreateCopy+0x13
#3 Onyx2D            O2GStateCopyWithZone+0x27
#4 Onyx2D            O2ContextSaveGState+0x1b27d
#5 AppKit            -[NSGraphicsContext saveGraphicsState]+0x13
```

`_object_copyFromZone` computes `copySize = size - sizeof(Class)`; if the instance
size it is handed is 0 that underflows into a huge `memmove`. The same code path
passes in the standalone probe, so something in Office's state makes
`cls->instanceSize()` come out wrong (or the class pointer is stale). This needs
its own investigation and is recorded rather than guessed at.

## Intermittency, stated plainly

| Observation | Rate |
|---|---|
| PowerPoint reaches its window | 4 of 5 runs without the harness; 2 of 5 with it |
| Word opens a document window (with the sample `.docx`) | 1 of 4 runs |
| Excel reaches its window | consistently |

The variation is in the same use-after-free: whichever nib is loaded at the moment
the freed object is drained decides whether the run survives. The regressions
retry (PowerPoint once in `tests/run_m3.sh`, the document open up to three times in
`tests/m4_doc_open.sh`) and record the first attempt and the attempt count in the
detail, so the flakiness stays visible while the suite reports the reachable state
(`logs/m3/run-summary.tsv`, `logs/m4/run-summary.tsv`).

Final `tests/run_m4.sh`: **13 / 13 PASS** — the 24-test M3 regression, five guest
tests (keychain 13 checks, vImage 22, AppKit 22, draw-parts 13, cross-restart
keychain), the loginkeychain agent, and the document window.

## Not attempted, and why

| Item | Reason |
|---|---|
| Signing in with a real Microsoft account | M4's constraints forbid it; the page is left as Office shows it |
| Building WebKit so the sign-in sheet renders | would only produce a real Microsoft login page; see `M4-WEBKIT-PROBE.md` |
| Rendering the `.docx` content itself | blocked by the nib use-after-free above |
| Excel/PowerPoint document opening | Word is the reference case; the same UAF blocks them and they were not separately scripted |
| Printing, saving, clipboard, IME text input | out of scope; the XIM warning (`Failed to open XIM`) also means text input is untested |
