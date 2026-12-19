# M3 — Runtime Launch Report

## Environment

- Host: CachyOS x86_64 (AMD Ryzen 5 1600X, 31 GiB RAM); `/home` 91 GiB used of
  477 GiB (385 GiB free) at end of M3.
- Display: `Xvfb :98 -screen 0 1280x800x24 -nolisten tcp`, backend
  `DARLING_APPKIT_BACKEND=x11`.
- Darling: `opt/darling-m2` (built from `upstream/darling`,
  branch `darlingoffice/m3`), rootless (`DARLING_ROOTLESS=1`),
  `DARLING_DISABLE_PTRAUTH=1`.
- Runtime prefix: `dprefix-m3` (reflink copies of Word/Excel/PowerPoint from
  `samples/office2016/installed/`, exclusive 0).
- Harness: `tests/bin-m3/libm3crash.dylib` injected via
  `DYLD_INSERT_LIBRARIES`; report path via `M3_CRASH_OUT`; Office binaries
  untouched.

## Three-application launch (latest, `tests/run_m3.sh`)

Launch template (per app, 30 s timeout, window poll at 1 s):

```sh
DARLING_ROOTLESS=1 DARLING_DISABLE_PTRAUTH=1 DPREFIX=$PWD/dprefix-m3 \
DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
timeout -s KILL 30 darling shell env \
  DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$PWD/tests/bin-m3/libm3crash.dylib \
  M3_CRASH_OUT=/Volumes/SystemRoot$PWD/logs/m3/regress-<app>-crash.log \
  "/Applications/Microsoft <App>.app/Contents/MacOS/Microsoft <App>"
```

| App | Loaded libraries¹ | Window (`x11_list_windows.py`) | Exit | Onboarding screenshot | After "Get started" | Crash report |
|---|---:|---|---:|---|---|---|
| Microsoft Word | 269 | `0x400004 map_state=2 geometry=350,105 580x695 title='Word 2016 for Mac'` | 137 (killed while alive) | `logs/m3/regress-word-onboarding.png` | `logs/m3/regress-word-signin.png` | none (only `M3_CRASH_HARNESS_LOADED`) |
| Microsoft Excel | 261 | `0x400004 map_state=2 geometry=350,105 580x695 title='Excel 2016 for Mac'` | 137 (killed while alive) | `logs/m3/regress-excel-onboarding.png` | `logs/m3/regress-excel-signin.png` | none |
| Microsoft PowerPoint | 256 | `0x400004 map_state=2 geometry=350,105 580x695 title='PowerPoint 2016 for Mac'` | 137 (killed while alive) | `logs/m3/regress-powerpoint-onboarding.png` | `logs/m3/regress-powerpoint-signin.png` | none |

¹ Library counts are from the M2 launch logging (`DYLD_PRINT_LIBRARIES=1`) run
inside the same `tests/run_m3.sh` regression (`logs/m2/launch-summary.tsv`); the
M3 screenshot runs omit `DYLD_PRINT_LIBRARIES` to keep logs small.

All three processes stayed alive until the harness timeout killed them
(rc=137 = 128+9, `SIGKILL`), so the exit code is the test harness, not the
application. In each run `x11_list_windows.py` showed the 1x1 hidden helper
`0x400001` plus the real 580x695 window, both `map_state=2`.

## Deepest stage reached

All three applications now reach the same two stages:

1. **First-run "What's New in …" onboarding window** — a fully rendered,
   application-specific screen (Word blue, Excel green, PowerPoint orange) with
   feature bullets and a "Get started" button. Screenshots:
   `logs/m3/regress-*-onboarding.png`, and earlier captures
   `logs/m3/word-screen.png`, `logs/m3/excel-screen.png`,
   `logs/m3/powerpoint-screen.png`.
2. **"Sign In to Activate Office" window** — after clicking "Get started" with
   an XTEST click at the button (root coordinates 638,676; `tools/x11_click.py`),
   the onboarding window gives way to a white Office activation panel:
   Microsoft Office logo, heading **"Sign In to Activate Office"**, and the
   instruction "Sign in with the Microsoft account that you used to purchase
   Office or with the account assigned to you by your work or school."
   Screenshots: `logs/m3/regress-*-signin.png` and earlier
   `logs/m3/*-after-click.png`.

This is the expected Office licensing gate. Per project constraints the sign-in
was **not** bypassed, no credentials were entered and no license/DRM check was
circumvented; the run stops here by design. Therefore it is an **authorization
screen**, not a crash and not a usable editing UI. No document was opened or
created, and behavior after a successful sign-in was not exercised.

The onboarding→sign-in transition was asserted in the regression by requiring
the post-click screenshot to differ from the onboarding screenshot
(`app_*_signin_transition` rows in `logs/m3/run-summary.tsv`).

## Non-fatal messages observed in app logs

- `MESA-EGL: warning: DRI3 error: Could not get DRI3 device` and advice to
  enable DRI3 — Xvfb has no DRI3; rendering still succeeds.
- `Cannot find font Fonts/ in resources`, `FreeType font face Fluent Emoji
  Color/Flat/High Contrast is not scalable`, `FreeType font face Noto Color
  Emoji is not scalable` — emoji fonts skipped; not fatal.
- Word: `convertFont:toHaveTrait: failed, San Francisco 2` (repeated).
- `Failed to open XIM, falling back to im=none` — no XIM server, input method
  disabled for the process; mouse clicks via XTEST still worked.

None of these produced a crash report; the last line of each run log is the
non-fatal XIM fallback, followed by the timeout kill.

## authd / trustd state after M3

- `trustd` starts and stays resident when launched with the harness
  (`logs/m3/trustd-crash-after-fix.log` has only `M3_CRASH_HARNESS_LOADED`).
- `SecTrustEvaluate` in `tests/m3/cert_anchor_trust_test.c` returns
  `status=0` (result type 4) against the installed anchor table.
- authd evaluates each app's rights and no longer logs `Failed to talk to
  trustd after 4 attempts` or `Trust evaluate failure` in the 21:19+ window.
- authd still fails to grant `system.keychain.create.loginkc` because
  `com.apple.security.agent.login` (SecurityAgent) does not exist in Darling:
  `failed to lookup service with name "com.apple.security.agent.login"` →
  `errAuthorizationInternal` (−25293). This is the current authorization gap;
  it does not prevent reaching the sign-in window.

## Regression results (`tests/run_m3.sh`)

`logs/m3/run-summary.tsv`: **24 / 24 PASS, 0 FAIL**.

| Group | Rows | Result |
|---|---|---|
| M0/M1/M2 full regression (`tests/run_m2.sh`) | 1 (38 tests inside) | PASS, 0 fails |
| Build M3 harness/tests (`libm3crash`, 5 guest tests) | 6 | PASS |
| Harness selftests (segv, bus, abort, ill, objc, cpp) | 6 | PASS, `segv` symbolized to `crash_selftest.mm:9` |
| M3 fix guest tests (`tagged_pointer_atom`, `launchservices_schema`, `cfhttp_remove`, `cert_anchor_trust`) | 4 | PASS |
| hostcerts CLI atomic write with 400 stale PID temp files | 1 | PASS (`bad=0 extras=[]`) |
| App window mapped (Word/Excel/PowerPoint) | 3 | PASS |
| App sign-in transition (Word/Excel/PowerPoint) | 3 | PASS |

M2 regression inside M3: `logs/m3/m2-regression.txt`, 38/38 PASS, including M0
runtime tests, JSC, CoreText, all M2 framework API tests, M1/M2 diff, and
three-app static scans.

Logs are compressed: `logs/m2` 15 MiB, `logs/m3` 3.6 MiB; every `.zst` passes
`zstd -t`.
