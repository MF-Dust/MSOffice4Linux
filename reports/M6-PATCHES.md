# M6 — Patch Inventory and Provenance

All fixes target real compatibility defects in Darling (`cocotron` and `cfnetwork`). No Office binary was modified, no licensing/activation/DRM check was bypassed, no credentials were entered, no system package was installed, and no failure was masked with fake success stubs.

## Repository Commits

### Darling main repository (`upstream/darling`, branch `darlingoffice/m6`)
- Baseline: `darlingoffice/m5` / tag `m5` (`0dce211f1`)
- Commits:
  - `3df93f95f` — `Update cocotron for M6 XIM UTF-8 input and modal focus fixes`
  - `c61c5db21` — `Update cocotron and cfnetwork for M6 real WebKit.framework integration`

### Submodule commits

| Submodule | Commit | Files | Summary |
|---|---|---|---|
| `src/external/cocotron` | `10b7a64ba` | `CoreGraphics/X11.backend/CGSX11InputMethod.m`, `AppKit/NSCGSInputMethod.m` | Call `setlocale(LC_CTYPE, "")` (with `"C.UTF-8"` fallback), log `XSupportsLocale()` & modifiers on fallback, honor `XIMText.length`, fix signed overflow check in `preeditReplaceCharactersFrom:`, and guard `NSCGSInputMethod` against querying non-modal windows during modal sessions |
| `src/external/cocotron` | `419f40fa4` | `AppKit/NSView.m`, `AppKit/NSWindow.m` | Short-circuit `displayRootView()` when `_superview == nil`; implement `backgroundColor`/`setBackgroundColor:`, `_setShouldPostEventNotifications:`/`_shouldPostEventNotifications`, `_hasKeyAppearance`/`_hasMainAppearance`, `_enableScreenUpdatesIfNeeded`, `_wrapsCarbonWindow`, and nesting-safe `_oldFirstResponderBeforeBecoming` |
| `src/external/cfnetwork` | `81d787d` | `src/URL/NSURLConnection.m`, `src/URL/NSURLProtocol.m` | Implement `_initWithRequest:delegate:usesCache:maxContentLength:startImmediately:connectionProperties:`, `_timingData` (`nil`), `connection:didReceiveData:lengthReceived:` dispatch, and `+[NSURLProtocol _protocolClassForRequest:skipAppSSO:]` |

### Project repository (`/home/mf/MSOffice4Linux`, branch `m6`)
- Baseline: `m5` / tag `m5` (`1c7de8c`)
- New / updated files:
  - `tests/m6/xim_text_input_test.m` — 20-check guest unit test for locale/XIM, preedit/commit/cancel, CJK/ASCII mixed input, cursor move, backspace, emoji surrogate pair, and `NSPasteboard` UTF-8 copy/paste
  - `tests/m6/webkit_smoke_test.m` — 3-check guest unit test for real `WebKit.framework` (`WebView`, UTF-8 CJK HTML render, JS DOM evaluation)
  - `tools/run_office_desktop.sh` — non-invasive KDE Plasma desktop launcher for Word / Excel / PowerPoint
  - `tests/run_tests.sh` — integrated `xim_text_input_test` and `webkit_smoke_test` into `--fast` / `--full` (and slim smoke); set `XMODIFIERS=@im=none` explicitly for headless `Xvfb :98`
  - `reports/M6-XIM-INPUT.md`, `reports/M6-SIGNIN-WEBKIT.md`, `reports/M6-DESKTOP.md`, `reports/M6-PATCHES.md`, `reports/M6-BLOCKERS.md`

## Build Notes
- Reused single incremental build tree `build-m2` (`COMPONENTS=cli,gui_stubs,jsc,webkit`) and install prefix `opt/darling-m2`.
- Real `WebKit` (`JavaScriptCore`, `WebCore`, `WebKitLegacy`, `WebKit`, 3 XPC services) compiled cleanly (`[1261/1261]`, `INNER_WEBKIT_RC=0`, `INSTALL_RC=0`).
- Re-synced `opt/darling-slim` via `tools/prune_runtime.py --apply` using `logs/m6/word-webview-crash.log` (196 runtime images) and `logs/m5/full/20..22-scan-*-libs.tsv`.
- Pre-existing dirty submodules `src/external/icu` and `src/external/swift` in `upstream/darling` were left untouched.
