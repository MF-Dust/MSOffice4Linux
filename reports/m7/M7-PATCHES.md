# M7 — Darling Patch Summary

Baseline:
- Project tag `m6` (`69b6b74`) → branch `m7`
- Darling tag `m6` (`c61c5db21`) → branch `darlingoffice/m7` @ **`efb44cd29`**

## Submodule Commits

### 1. `src/external/cfnetwork` (`32c533f`)
Files:
- `src/URL/CFURLConnection.c`
- `src/URL/NSURLConnection.m`
- `src/URL/NSURLConnectionInternal.h`
- `src/URL/CFCachedURLResponse.c`

Changes:
1. **`CFURLConnectionScheduleWithRunLoop` (`CFURLConnection.c`)**: Store `CFRetain(runLoop ? runLoop : CFRunLoopGetCurrent())` instead of unconditionally ignoring the `runLoop` argument and storing `CFRunLoopGetCurrent()`.
2. **`-[NSURLConnectionInternal start]` (`NSURLConnection.m`)**: When `!_scheduledInRunLoop && _delegateQueue != nil`, schedule on `+[NSURLConnection resourceLoaderRunLoop]` (`com.apple.NSURLConnectionLoader`) so delegate queue callbacks never AB-BA deadlock the main thread.
3. **Per-connection FIFO delegate queue (`NSURLConnectionInternal.h`, `NSURLConnection.m`)**: Added `_pendingDelegateBlocks` / `_drainingDelegateQueue` draining inside `@autoreleasepool` so callbacks remain strictly ordered even when `_delegateQueue` is concurrent (as in `WebCore::operationQueueForAsyncClients()`).
4. **Cross-thread lifetime fixes (`NSURLConnection.m`)**:
   - `response()` retains `CFURLResponseRef` across the async block.
   - `data()` retains `NSData*` across the async block.
   - `finished()` / `failed()` retain `delegate` and `connection` and invoke `_invalidate` after the callback finishes.
   - `cache()` retains the returned `NSCachedURLResponse` inside the delegate block and autoreleases it on the caller thread before returning `_CFCachedURLResponse`.
5. **Async terminal event (`CFURLConnection.c`)**: Dispatched `kConnectionEventFinished` (`finishCaching` + `handler.finished`) off the shared `com.apple.NSURLConnectionLoader` thread via `dispatch_async_f` inside `_objc_autoreleasePoolPush`/`Pop` with `CFRetain(connection)`, eliminating the 3-way deadlock between synchronous XHR and async cached resources.
6. **`queueConnectionEvent` happens-before ordering (`CFURLConnection.c`)**: Moved `connection->response`, `contentEncoding`, `startCaching`, `cacheData`, and `connection->error` updates *before* appending to `connection->events` under `eventsLock` and calling `signalConnectionSource()`.
7. **`unmapData` callback signature (`CFCachedURLResponse.c`)**: Corrected reversed parameter order from `(void* info, void* bytes)` to `(void* bytes, void* info)` matching `CFAllocatorDeallocateCallBack`.

### 2. `src/external/cocotron` (`08e0ed562`)
Files:
- `AppKit/NSWindow.m`
- `QuartzCore/CALayer.m`

Changes:
1. **`NSWindow` drag-margin SPI (`AppKit/NSWindow.m`)**: Implemented `-_needsToResetDragMargins` and `-_setNeedsToResetDragMargins:` via associated `NSNumber` BOOL storage, required by `-[WebFrameView(WebInternal) _setDocumentView:]`.
2. **`CALayer` dirty region SPI (`QuartzCore/CALayer.m`)**: Implemented `-regionBeingDrawn` returning `NULL` (honest match for Darling's full-layer rendering), allowing `WebCore::PlatformCALayerCocoa::enumerateRectsBeingDrawn` to fall back cleanly to `context.clipBounds()`.

### 3. `upstream/darling` (`efb44cd29`)
- Updated submodule pointers for `src/external/cfnetwork` (`32c533f`) and `src/external/cocotron` (`08e0ed562`).
- Note: baseline-dirty unrelated submodules `src/external/icu` and `src/external/swift` remain untouched.

## Rebuild Scope
- Incremental `ninja -C build-m2 -j8 install` (~30–46s per pass); **zero `WebKit` rebuild required**.
