# M6 — MATS Investigation & Real `WebKit.framework` Build

All work strictly honors project constraints: no Office binary was modified, no credentials were entered, no licensing/activation/DRM check was bypassed, and no system package was installed.

---

## 1. MATS Investigation (`before initializing MATS`)
- **Owner**: `mso30.framework/Versions/A/mso30` (`MATSMatsPrivate`, `MatsShared::MatsPrivateImpl`, `N4MATS10MatsLibletE`).
- **Role**: Microsoft Authentication **Telemetry** Service (event/scenario logger with `NoopUploader` / `MATSIUploader` protocol).
- **Finding**:
  - `MATSMATS createScenario - Call to CreateScenario before initializing MATS, ErrorType: 0, ErrorSeverity: 0` is a **non-fatal telemetry warning**, NOT what kept the Sign In window blank.
  - Even with MATS uninitialized, Word proceeded directly to creating its `WebView` (`ADAL.framework` uses legacy `WebKitLegacy` `WebView` APIs: `mainFrame`, `setResourceLoadDelegate:`, `setDownloadDelegate:`, `webView:decidePolicyForNavigationAction:...`).
  - The real blank-page blocker was Darling shipping the **stub** `WebKit.framework` (`COMPONENTS=cli,gui_stubs,jsc`) rather than the real `WebKit` (`src/external/WebKit`).

---

## 2. Real `WebKit.framework` Build (Reusing `build-m2` & Isolated Toolroot)

### Feasibility Audit
- `upstream/darling/src/external/WebKit` already contains Darling's ported `WebKit` build (`darling/CMakeLists.txt`).
- All required build tools were already present in `upstream/third-party/bin` (`ruby` + `ruby-erb`, `gperf`, `unifdef`) and host base toolchain (`perl`, `bison`, `flex`, `cmake`, `ninja`, `python3`).
- Free disk space on `/home`: **382 GiB**.
- Configured cleanly in `build-m2` by setting `COMPONENTS=cli,gui_stubs,jsc,webkit` (`CMAKE_RC=0`, 39s; inner WebKit CMake configure 32.3s; backup saved to `logs/m6/CMakeCache.pre-webkit.bak`).

### Build & Install Results
- Built `JavaScriptCore`, `WebCore`, `WebKitLegacy`, `WebKit.framework`, and all 3 XPC services (`com.apple.WebKit.WebContent.xpc`, `com.apple.WebKit.Networking.xpc`, `com.apple.WebKit.GPU.xpc`) at `-j12` (exact `nproc`, after throttling from unbounded 17 concurrent `clang++` jobs spawned by `ExternalProject_Add`).
- Result: **`INNER_WEBKIT_RC=0` (`[1261/1261]`)**, **`INSTALL_RC=0`**.
- Size impact:
  - `build-m2`: `5.8G` → **`27G`**
  - `opt/darling-m2`: `566M` → **`714M`** (`+148M`, `WebKit` binary = `53M`)
  - `opt/darling-slim`: `240M` → **`386M`** disk (`375.46 MiB` apparent, `1,338` files, still **44.5% smaller** than `opt/darling-m2`).

---

## 3. Five Real Darling Defects Fixed During WebKit Integration

1. **`AppKit/NSView.m` (`cocotron 419f40fa4`)**: `displayRootView()` called `[view opaqueAncestor]` → `[self isOpaque]` even when `view->_superview == nil`, crashing `-[WebHTMLView initWithFrame:]` before `_private` was allocated (`si_addr=0xc0`). Added `view->_superview == nil` short-circuit (mathematically identical return value).
2. **`AppKit/NSWindow.m` (`cocotron 419f40fa4`)**: Implemented `_setShouldPostEventNotifications:` / `_shouldPostEventNotifications` (associated BOOL flag) required by `-[WebView viewWillMoveToWindow:]`.
3. **`AppKit/NSWindow.m` (`cocotron 419f40fa4`)**: Implemented `_hasKeyAppearance` (`[self isKeyWindow]`), `_hasMainAppearance` (`[self isMainWindow]`), `_enableScreenUpdatesIfNeeded` (flushes if `_flushDisabled > 0`), and `_wrapsCarbonWindow` (`NO`).
4. **`AppKit/NSWindow.m` & `NSView.m` (`cocotron 419f40fa4`)**: Implemented nesting-safe `_oldFirstResponderBeforeBecoming` (tracked during `[target becomeFirstResponder]`) and `backgroundColor` / `setBackgroundColor:` (synced to `_layer.backgroundColor`).
5. **`CFNetwork/src/URL/NSURLConnection.m` & `NSURLProtocol.m` (`cfnetwork 81d787d`)**:
   - Implemented `_initWithRequest:delegate:usesCache:maxContentLength:startImmediately:connectionProperties:` delegating to `initWithRequest:delegate:startImmediately:`.
   - Implemented `_timingData` returning `nil` (honestly handled by `WebCore::copyTimingData`).
   - **Critical fix**: `NSURLConnection.m` only checked `connection:didReceiveData:` and silently dropped **100% of HTTP response body bytes** for `WebCoreResourceHandleAsOperationQueueDelegate`, which implements `connection:didReceiveData:lengthReceived:`! Added dispatch for `connection:didReceiveData:lengthReceived:`.
   - Implemented `+[NSURLProtocol _protocolClassForRequest:skipAppSSO:]` delegating to `_protocolClassForRequest:`.

---

## 4. Verification Results
- **Standalone HTML/CJK/JS smoke (`tests/m6/webkit_smoke_test.m`)**: **`checks=3 fails=0`**. Screenshot `logs/m6/webkit-smoke.png` crisply renders `"DarlingOffice M6 Real WebKit OK"` and `"中文 WebKit 渲染测试"` with working JS DOM evaluation.
- **Word `"Sign In"` live HTTPS flow (`logs/m6/word-login-live-run.txt`, no credentials entered)**:
  - Zero crash (`NO CRASH`), zero `Stub called: mainFrame in WebView`.
  - Word's `WebView` completes live HTTPS + TLS handshake to `https://odc.officeapps.live.com/odc/v2.0/hrd?...` (`HTTP/2 200`, `Cache-Control: no-store,no-cache`).
  - Standalone `WebView` test (`logs/m6/webkit-url-test3.log`) verified downloading **all 11 live Microsoft Sign-In resources**: `hrd` HTML (`<title>Sign in</title>`), `knockout-3.4.2.js`, `jquery-1.12.4.1.min.js`, `purify.min.js`, `hrd.css`, `microsoft_logo.svg`, `CommonDiagnostics.js`, `picker-account-aad.svg`, `hrd.min.js`, `jsonstrings?g=EmailHrdv2`, and `picker-account-msa.svg`.
- **Remaining open issue**: After fetching `picker-account-msa.svg`, the page still stays white / hangs before first paint (tracked in `reports/M6-BLOCKERS.md` for M7).
