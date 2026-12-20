# M4 — WebKit Probe: what "Sign In" actually needs

M4 was asked to click "Sign In" **once**, without entering credentials, and
record what the application then depends on, so that a decision about building a
real WebKit can be made on evidence rather than on guesswork.

## What was done

```
DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
DYLD_INSERT_LIBRARIES=libui_probe.dylib:libm3crash.dylib \
M4_UI_DUMP=… M4_CRASH_OUT=… \
"/Applications/Microsoft Word.app/Contents/MacOS/Microsoft Word"
```

1. Wait for the onboarding window.
2. Click "Get started" (XTEST at 638,676) to reach the sign-in panel.
3. Click "Sign In" (XTEST at the centre of the button, 640,489).
4. Capture the screen and the log; no credentials were typed.

## What happened

The click is delivered and handled. Word's log then shows:

```
Microsoft Word: MATS createScenario - Call to CreateScenario before initializing MATS,
                ErrorType: 0, ErrorSeverity: 0
Microsoft Word: MATS startCustomInterativeAction:isBlockingUi:askForCredentials:
                correlationId:interactiveAuthContainerType:identityService: -
                Call to startCustomInteractiveAction before initializing MATS,
                ErrorType: 0, ErrorSeverity: 0
Microsoft Word: Stub called: mainFrame in WebView
Microsoft Word: Stub called: setShouldUpdateWhileOffscreen: in WebView
```

and the window is replaced by an **empty white sheet** with the close button
(`logs/m4/word-signinclick-after.png`, 6.5 KB, OCR finds no text at all; compare
`logs/m4/word-signin.png`, 27 KB with the panel). The process stays alive.

## What that tells us

| Dependency | Observed | Conclusion |
|---|---|---|
| WebKit (`WebView`) | Two `Stub called:` lines: `mainFrame` and `setShouldUpdateWhileOffscreen:` — Darling's WebKit returns stubs for these | The sign-in flow **does** build a `WebView` and asks it for its main frame; with a stub it gets nothing and has no page to show |
| MATS (Microsoft Auth Telemetry/Service) | `CreateScenario` / `startCustomInteractiveAction` are called **before** MATS is initialized | Office's own auth stack expects an initialisation step that did not happen in this container; this is independent of WebKit and would need its own investigation |
| Network / TLS | No outbound connection is attempted before the page is built, so nothing was tested; the guest's TLS side is the libcurl/`cert.pem` path that `darling-hostcerts-import` maintains (`reports/M3-CRASH-ANALYSIS.md` §3), and `SecTrustEvaluate` works (`tests/m3/cert_anchor_trust_test.c`) | Not the current blocker, but untested for the real flow |
| Extra Security APIs | No new missing symbol or unrecognized selector appears in the click's log; the process does not crash | Nothing points at a further Security gap at this step |

So the honest statement is: **the sign-in flow needs a real WebKit to show
anything.** Darling's `WebView` answers `mainFrame` and
`setShouldUpdateWhileOffscreen:` with stubs, which is why the sheet is blank. This
is the first point in M4 that genuinely requires a browser engine rather than a
few more AppKit methods.

## Recommendation

Do **not** build WebKit as part of M4. Reasons:

1. The blank sheet is one of two blockers; the other is Office's MATS
   initialisation failing before the web view is even reached. Fixing WebKit alone
   would still leave that.
2. Signing in is an authorization/activation step. M4's constraints forbid
   bypassing it, so a working browser engine would only produce a real Microsoft
   login page — useful for a user with an account, not a step towards an editable
   document in this environment.
3. Everything M4 achieved (main window, document window, keychain, the AppKit and
   vImage gaps) came from ordinary framework work, not from a browser engine.

If a later milestone does need it, the cheapest path is Darling's own WebKit
sources (already a submodule, and the JSC component is already built for Office in
M2): enable `ENABLE_WEBCORE` for the `WebKit` framework and give `WebView` real
`mainFrame`/`setShouldUpdateWhileOffscreen:` implementations. That is a large
build, so it should be its own milestone with its own disk budget.

## Evidence

| Path | Content |
|---|---|
| `logs/m4/word-signinclick-run.txt` | the full log of the sign-in click |
| `logs/m4/word-signinclick-after.png` | the blank sheet the click produces |
| `logs/m4/word-signin.png` | the panel before the click, for comparison |
| `logs/m4/word-signinclick-crash.log` | the harness report (no crash: only `M3_CRASH_HARNESS_LOADED`) |
| `logs/m4/word-tryskip-before.png`, `word-tryskip-right.png` | clicking where the hidden skip buttons are: no effect |
