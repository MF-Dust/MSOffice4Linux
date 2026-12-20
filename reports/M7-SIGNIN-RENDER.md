# M7 — Microsoft Sign-In WebView Blank/Hang Root Cause & Rendering Verification

All work strictly honors project constraints: no Office binary was modified, no credentials were entered, no licensing/activation/DRM check was bypassed, and no system package was installed.

---

## 1. Root Cause Analysis

Using `tests/m7/webkit_diag_repro.m` (with `WebFrameLoadDelegate`, `WebResourceLoadDelegate`, `WebUIDelegate`, `NSHTTPCookieStorage` logging, and an all-Mach-thread watchdog stack dumper), we reproduced the exact M6 hang on `https://odc.officeapps.live.com/odc/v2.0/hrd?...` in `dprefix-m7` (`logs/m7/01-diag-repro.log`).

Note: Microsoft's HRD HTML intentionally renders `<main class="inner" style="display: none;">` until JS initialization completes (`logs/m7/hrd-inspect/hrd.html`).

### Primary Blocker: Classic AB-BA Main-Thread Deadlock (`logs/m7/01-diag-repro.log`)
- **Main thread (`THREAD[0]`)**:
  ```
  CFRunLoopRunSpecific
   -> connectionSourcePerform (CFNetwork+0xeffb)
     -> cache (CFNetwork+0x420a7)
       -> -[_NSOperationInternal waitUntilFinished] (Foundation+0x8e9bb)
  ```
- **Worker thread (`THREAD[5]`, `NSOperationQueue`)**:
  ```
  __33-[NSOperationQueue _schedulerRun]_block_invoke
   -> -[NSBlockOperation main]
     -> __cache_block_invoke (CFNetwork+0x43234)
       -> -[WebCoreResourceHandleAsOperationQueueDelegate connection:willCacheResponse:] (WebCore+0x5b83d)
         -> WTF::BinarySemaphore::waitUntil(...)
  ```

Two underlying Darling `CFNetwork` bugs combined to produce this deadlock:
1. `CFURLConnectionScheduleWithRunLoop` (`CFURLConnection.c:961`) **ignored its `runLoop` parameter** and hardcoded `CFRunLoopGetCurrent()`.
2. `-[NSURLConnectionInternal start]` (`NSURLConnection.m:612`) scheduled connections on `[NSRunLoop currentRunLoop]` even when `_delegateQueue != nil`, instead of the dedicated `com.apple.NSURLConnectionLoader` thread (`+[NSURLConnection resourceLoaderRunLoop]`).

### Secondary Issues Uncovered Immediately After Unblocking the Deadlock
3. **Concurrent delegate race (`logs/m7/02-diag-after-cfnetwork.log`)**: `WebCore`'s `operationQueueForAsyncClients()` is a concurrent `NSOperationQueue` (`maxConcurrentOperationCount = Default`). Dispatching callbacks independently allowed `didReceiveData:lengthReceived:` to overtake `didReceiveResponse:` and `didFinishLoading`! Also `response` and `data` were not retained across the async queue hop, `finished()`/`failed()` invalidated `_connection` before callbacks ran, and `cache()` returned an autoreleased `NSCachedURLResponse` created on the worker thread without retaining it.
4. **Missing `NSWindow` drag-margin SPI (`logs/m7/02-diag-after-cfnetwork.log`)**: `-[WebFrameView(WebInternal) _setDocumentView:]` unconditionally calls `-[NSWindow _needsToResetDragMargins]` and `-[NSWindow _setNeedsToResetDragMargins:]`.
5. **Missing `CALayer` SPI (`logs/m7/03-diag-after-fifo.log`)**: Once all 13 assets finished downloading and WebKit began painting the Sign-In page, `-[WebLayer drawInContext:]` → `PlatformCALayerCocoa::enumerateRectsBeingDrawn` threw unrecognized selector `-[WebLayer regionBeingDrawn]`.
6. **3-way sync XHR deadlock (caught by `tests/m7/webkit_delegate_queue_test.m`)**: While main thread blocked inside synchronous XHR (`/sync` `m_messageQueue->waitForMessage()`), the shared `com.apple.NSURLConnectionLoader` thread blocked inside `/logo.svg`'s `finishCaching` → `cache()` waiting for `/logo.svg`'s `didReceiveResponse:` on the main thread. Unloading `kConnectionEventFinished` (`finishCaching` + `handler.finished`) off the shared loader thread via `dispatch_async_f` inside `_objc_autoreleasePoolPush`/`Pop` resolved it cleanly.
7. **Caching state ordering race & `unmapData` argument swap**: `queueConnectionEvent` (`CFURLConnection.c`) signaled `loaderRunLoop` *before* updating `connection->response`/`startCaching`/`cacheData`; and `unmapData(void* info, void* bytes)` in `CFCachedURLResponse.c` had reversed parameters vs `CFAllocatorDeallocateCallBack(void* ptr, void* info)`.

---

## 2. Visual Verification

### Standalone `WebView` (`logs/m7/05-diag-render.log`, `logs/m7/webkit-hrd-full.png`)
- Result: **`RUN_RC=0`**, **`loadFinished=1`**, **`resFin=14`**, **`resFail=0`** (clean exit in `8.4s` including 3s hold; `didFinishLoad` at `5.4s`).
- DOM verified: `ready=complete title=Sign in bodyLen=7634 textLen=69 vis=block/visible`.
- Screenshot (`logs/m7/webkit-hrd-full.png`) renders the full-color 4-square Microsoft SVG logo (`microsoft_logo.svg`), `"Sign in"` heading, `"Email or phone, including Gmail and iCloud"` input box, `"No account? Create one!"` link, blue `"Next"` button, and footer text.

### Live Microsoft Word `"Sign In"` Sheet (`logs/m7/word-signin-live-full.png`, `logs/m7/word-signin-final.png`)
- Flow: Word onboarding (`"Word 2016 for Mac"`) → `"Get started >"` → `"Sign In"` (zero credentials entered).
- Result on final M7 build (`logs/m7/18-word-signin-final.log`, `logs/m7/word-signin-final.png`):
  - Zero crash, zero hang; all 13 HRD resources fetched and cached (`hrd`, `hrd.css`, `microsoft_logo.svg`, `picker-account-aad.svg`, `picker-account-msa.svg`, `purify.min.js`, `jquery-1.12.4.1.min.js`, `knockout-3.4.2.js`, `CommonDiagnostics.js`, `jsonstrings`, `hrd.min.js`, `picker-account-aad.png`, `picker-account-msa.png`).
  - Pixel-accurate layout: full-color Microsoft SVG logo, `"Sign in"` heading, email input field, `"No account? Create one!"` link, blue `"Next"` button, and `"©2026 Microsoft  Privacy statement"` footer positioned cleanly at the bottom above Word's native `< Back` toolbar.

---

## 3. Regression & Slim Runtime Results
- `opt/darling-slim` re-synced via `tools/prune_runtime.py --apply`: **`1,338` files**, **`375.46 MiB`** (saved `300.47 MiB` / `44.5%` vs `opt/darling-m2`'s `675.93 MiB`).
- `tests/m7/webkit_delegate_queue_test.m` standalone: **`checks=15 fails=0`**, **10/10** consecutive passes.
- `CFNetwork` standalone stress tests (removed after verification): `50/50` sequential + `240/240` concurrent (`3×80`) zero crash/deadlock.
- `tests/run_tests.sh --fast`: **43/43 PASS**, `0` failures, **`41.3s`**.
- `tests/run_tests.sh --full`: **51/51 PASS**, `0` failures, **`159.2s`** (including `slim_runtime_smoke: tests_rc=0 word_win=1 word_crash=0`).
