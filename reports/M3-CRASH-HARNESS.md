# M3 — Guest Crash Harness and Offline Symbolizer

M3 needs symbolized crash evidence from Microsoft Office processes running under
Darling, without modifying a single byte of the Office binaries. The harness is
therefore injected, and the symbolizer runs entirely on the host against files
that are already on disk.

## Constraints and how they are met

| Constraint | Implementation |
|---|---|
| Never modify Office binaries | Nothing is patched; the collector is injected with `DYLD_INSERT_LIBRARIES`, a dyld feature that also works under Darling |
| Never mask a crash with a stub | The harness only *observes*: it captures the signal, the registers, the stack and the image list, then exits with the original signal semantics (`_exit(134)` after reporting) |
| Guest code must be real Mach-O | Compiled with `guest-cc.sh` (host clang + Darling's ld64 + source-tree SDK, ad-hoc signed); verified as `Mach-O 64-bit x86_64` |
| Evidence must survive the crash | The report is written with raw `open`/`write` from an alternate signal stack, no `stdio`, no allocation, no locks |

## Collector: `tests/m3/crash_harness.mm` → `tests/bin-m3/libm3crash.dylib`

Build (also done by `tests/run_m3.sh`):

```sh
guest-cc.sh -o tests/bin-m3/libm3crash.dylib tests/m3/crash_harness.mm -g \
    -dynamiclib -fobjc-arc -framework Foundation \
    -D_XOPEN_SOURCE=600 -lc++ -lc++abi -Wl,-sdk_version,10.15
```

`-D_XOPEN_SOURCE=600` is required for the `ucontext_t`/`mcontext_t` register
accessors on this SDK, and `-lc++ -lc++abi` for `std::set_terminate` and
`abi::__cxa_current_exception_type`.

### What it installs

| Facility | Detail |
|---|---|
| Signal handlers | `SIGSEGV`, `SIGBUS`, `SIGABRT`, `SIGILL`, `SIGFPE` with `SA_SIGINFO \| SA_ONSTACK \| SA_RESETHAND` |
| Alternate stack | 128 KiB static `sigaltstack` buffer, so a stack-overflow crash is still reportable |
| Re-entrancy guard | `volatile sig_atomic_t` flags; a second fault inside the handler falls through to `_exit(134)` instead of looping |
| Objective-C exceptions | `NSSetUncaughtExceptionHandler` |
| C++ termination | `std::set_terminate`; it first does `throw;` and routes `@catch (id)` to the Objective-C handler, so an uncaught `NSException` is reported as an Objective-C exception (matching libobjc's own `_objc_terminate` dispatch) and only a genuine C++ exception reaches the C++ report |
| Output path | `M3_CRASH_OUT`, default `/tmp/m3_crash.log`; the file starts with `M3_CRASH_HARNESS_LOADED pid=<n>` so a "no crash" run is distinguishable from a "harness never loaded" run |

### Report format `M3_CRASH_HARNESS_REPORT v1`

```
M3_CRASH_HARNESS_LOADED pid=55
M3_CRASH_HARNESS_REPORT v1
PID 55
=== CRASH_SIGNAL ===
SIGNAL 11
SI_CODE 1
SI_ADDR 0x15afebef8
RIP 0x7f94761200dd
RSP 0x7f946ead60c8
RBP 0x7f946ead6120
RAX 0x7f947612fa18
RBX 0x0
RCX 0x7f947613906c
RDX 0x0
RSI 0x7f947612fa18
RDI 0x7f946e9884f0
R8 0xffff
R9 0x7f94756fe061
R10 0x15afebee0
R11 0x7f947612fa18
R12 0x7f94757173e0
R13 0x7f947573dd30
R14 0x1
R15 0x7f946e988470
RFLAGS 0x10202
=== FRAMES ===
FRAME 0x7f94761200dd
...
=== END_FRAMES ===
=== IMAGES ===
IMAGE 0 base=0x100000000 slide=0x0 path=/Applications/Microsoft Excel.app/Contents/MacOS/Microsoft Excel
IMAGE 1 base=0x7f9482ad3000 slide=0x7f9482ad3000 path=/Volumes/SystemRoot/.../libm3crash.dylib
...
=== END_IMAGES ===
=== END_REPORT ===
```

Three report shapes share the envelope: `=== CRASH_SIGNAL ===` (fatal signal),
`=== UNCAUGHT_OBJECTIVE_C_EXCEPTION ===` (`EXCEPTION_NAME`, `EXCEPTION_REASON`,
`OBJC_CALLSTACK` from `+[NSThread callStackSymbols]`) and `=== CXX_TERMINATE ===`
(`CXX_EXCEPTION_TYPE` from `abi::__cxa_current_exception_type`).

Frames come from the frame-pointer walk starting at the captured `RIP`/`RBP`,
with `backtrace()` as fallback when fewer than two frames are recovered; the raw
`RBP`/`RSP` are always emitted so the walk can be audited. The image list is a
snapshot taken in the constructor (`_dyld_image_count` / `_dyld_get_image_header`
/ `_dyld_get_image_vmaddr_slide`), which is why it is still complete even when the
fault happens inside a dyld callback.

## Symbolizer: `tools/m3_symbolize.py`

```sh
python3 tools/m3_symbolize.py logs/m3/excel-crash.log \
    --prefix dprefix-m3 \
    --darling-root opt/darling-m2/libexec/darling \
    --build-dir build-m2
```

For every `FRAME` address it picks the image with the greatest `base <= addr`,
computes `file_addr = addr - slide`, resolves the guest path to a host file
(`/Volumes/SystemRoot/...` → host path, `/Applications|/Library|/private` →
prefix overlay, `/System|/usr|/bin|/sbin` → installed Darling root), and then:

1. `llvm-symbolizer --obj=<host file> --output-style=GNU --inlining` for DWARF
   (function + `file:line`, inlined frames included);
2. `llvm-nm --defined-only --numeric-sort` nearest-export fallback for stripped
   images — this is what makes Office frames readable at all;
3. for Office images without DWARF, the output is explicitly
   `export=<symbol>+0x<delta>` or `[no exported symbol]`, never a guessed name.

Guest test binaries are built with `-g`, so the selftests symbolize to real
source lines (`tests/m3/crash_selftest.mm:9`), which is the calibration proof for
the whole pipeline. Darling framework binaries ship stripped of DWARF, so their
frames resolve to `nearest=<symbol>+0x<delta>`; that is reported as such.

## Self-test: `tests/m3/crash_selftest.mm`

Six cases, each run under the injected harness and then symbolized:

| Case | Trigger | Expected report | Observed |
|---|---|---|---|
| `segv` | `*ptr = 42` on NULL through two frames | `SIGNAL 11`, `segv_inner`/`segv_outer` with line numbers | PASS (`crash_selftest.mm:9`, `:10`, `:19`) |
| `bus` | `raise(SIGBUS)` | `SIGNAL 10` | PASS |
| `abort` | `abort()` | `SIGNAL 6` | PASS |
| `ill` | `__builtin_trap()` | `SIGNAL 4`, `si_addr` = faulting instruction | PASS |
| `objc` | uncaught `NSException` | `UNCAUGHT_OBJECTIVE_C_EXCEPTION`, name `M3SelftestObjc` | PASS |
| `cpp` | uncaught `std::runtime_error` | `CXX_TERMINATE`, type `St13runtime_error` | PASS |

All six are part of `tests/run_m3.sh` and gate the regression (`selftest_*` rows in
`logs/m3/run-summary.tsv`).

## How the Office processes are run

```sh
export PATH=$PWD/opt/darling-m2/bin:$PATH
DARLING_ROOTLESS=1 DARLING_DISABLE_PTRAUTH=1 DPREFIX=$PWD/dprefix-m3 \
DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
timeout -s KILL 30 darling shell env \
  DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$PWD/tests/bin-m3/libm3crash.dylib \
  M3_CRASH_OUT=/Volumes/SystemRoot$PWD/logs/m3/<app>-crash.log \
  "/Applications/Microsoft <App>.app/Contents/MacOS/Microsoft <App>"
```

Injection was proven before use: a probe dylib with a `__attribute__((constructor))`
wrote `INJECTED pid=<n>` into the guest (`logs/m3/01-inject-run.txt`), and every
Office run log begins with `dyld: loaded: ... libm3crash.dylib`.

### Hang capture

A hung process produces no signal, so M3 also uses an external abort: find the
mldr PID for the app and send `SIGABRT`, which the harness turns into a full
report (`logs/m3/excel-hang-crash.log`, `logs/m3/word-hang-crash.log`). The
symbolized results showed the process parked in
`mach_msg_trap_impl ← dispatch_mach_send_and_wait_for_reply ←
-[OS_xpc_connection sendMessageWithSynchronousReply:] ←
__get_authorization_connection_block_invoke ← AuthorizationCreate ←
SecKeychainItemCreateFromContent ← SecItemAdd_osx`, i.e. a synchronous XPC wait,
not a busy loop.

Host `gdb` cannot attach: the guest process is derived by `darlingserver` and is
not a traceable child of the shell. In-guest injection plus `launchctl setenv`
(for daemons such as `trustd`) is the working channel.

## Files

| Path | Role |
|---|---|
| `tests/m3/crash_harness.mm` | collector source |
| `tests/m3/crash_selftest.mm` | six crash cases |
| `tests/bin-m3/libm3crash.dylib` | built collector (not committed) |
| `tools/m3_symbolize.py` | offline symbolizer |
| `logs/m3/selftest-*.log`, `*.sym.txt` | selftest reports and their symbolization |
| `logs/m3/*-crash.log`, `*.sym.txt` | Office crash reports and their symbolization |
