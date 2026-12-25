# M6 — Remaining Blockers and Open Items

No regressions or crash blockers remain in `tests/run_tests.sh --fast` or `--full`. The items below remain open for M7+.

## Open Items

### 1. Microsoft Sign-In Page Stays White / Hangs After Asset Download (M7 Target)
- **What works**: Real `WebKit.framework` (`WebCore` + `WebKitLegacy` + `JSC`) builds, installs, renders local HTML/CJK/JS (`logs/m6/webkit-smoke.png`), opens inside Word's `"Sign In"` modal with zero crash, completes live HTTPS/TLS to `https://odc.officeapps.live.com/odc/v2.0/hrd?...`, and fetches all 11 live resources (`hrd`, `knockout`, `jquery`, `purify`, `hrd.css`, `hrd.min.js`, `jsonstrings`, and 3 `.svg` icons) (`logs/m6/webkit-url-test3.log`).
- **Remaining gap**: After caching the last SVG (`picker-account-msa.svg`), `webkit_url_test` timed out / hung before firing `didFinishLoadForFrame:`, and Word's Sign In sheet remained white (`logs/m6/word-login-live.png`).
- **Likely next checks (M7)**: Trace `hrd.min.js` execution / `XMLHttpRequest` / `CoreSVG` / `NSURLCache` locking inside Darling once all 11 resources finish downloading, and check why `WebView` is still waiting before first paint.

### 2. Word Teardown `SIGSEGV` When Closing Mandatory Activation Sheet (`rc=139`)
- Closing the `X` button on `"Word 2016 for Mac"` cancels `SetupUI_ShowUIFlow` and exits Word as expected on macOS, but teardown hits a `SIGSEGV` (`si_addr=0x18`) in `ASTiledLayer -dispose` → `ASTextureTiler -setEnabled:0` (`logs/m5/word-desktop-crash2.log`, `word-desktop-crash3.log`).
- Non-blocking for normal startup; worth fixing for clean `rc=0` exit.

### 3. PowerPoint `"Sorry, PowerPoint can't read ...sample.pptx"` (Carried Over from M5)
- Standard `python-pptx` sample eliminated the `Repair` dialog, but PowerPoint still reads through `ppt/slides/slide1.xml` (452 bytes) with no I/O error and then shows `"Sorry, PowerPoint can't read ..."` with zero crash.

### 4. Minor Rendering / Warning Gaps (Non-Crashing)
- `"Sign In"` button center fill missing (`NSDrawThreePartImage` stretch gap).
- Word background yellow `"Activate"` bar minor horizontal clipping.
- `Forward invocation was invoked with 3 arguments but claims by signature to respond to 2 arguments` warning when Word opens the WebView/gallery.
- `Stub called: setPrincipalItemIdentifier: in NSTouchBar` (harmless).
- `FreeType font face ... is not scalable` & `MESA-EGL DRI3 error` on headless `Xvfb`.

### 5. Pre-existing Unrelated Submodule Dirtiness
- `upstream/darling` submodules `src/external/icu` and `src/external/swift` remain baseline-dirty (`m`) and untouched.
