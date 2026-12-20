# M7 — Remaining Blockers and Open Items

Microsoft Sign-In blank screen / hang is **resolved** (Word renders the live Microsoft Sign-In page cleanly, `--fast` 43/43 PASS, `--full` 51/51 PASS). The open items below are documented for M8+.

## Open Items

### 1. Intermittent Tiny-Heap Corruption When `WebView` Combines `<img>` + Cached `async` XHR (M8 Target)
- **Minimal repro**: `tests/m7/wv_cache_split.m` (`M=2`: page has `<img src="/a.svg">` with `no-store` plus an async XHR `/async` with `Cache-Control: public,max-age=3600`).
- **Controlled matrix evidence** (measured during M7):
  | Scenario | Cache Policy | Fails |
  | --- | --- | --- |
  | No `<img>`, async XHR | `public,max-age=3600` | `0/15` |
  | `<img src="/a.svg">` only (no XHR) | `public,max-age=3600` | `0/15` |
  | `svg` + `async` XHR | both `no-store` | `0/10` |
  | `svg` + `async` XHR | `svg` cached, `async` `no-store` | `0/10` |
  | `svg` + `async` XHR | `svg` `no-store`, `async` cached | **`6/10`** |
  | `svg` + `async` XHR | both cached | **`3/10`** |
  | `png` + `async` XHR | both cached | **`2/10`** |
  | `js` + `async` XHR | both cached | `0/10` |
  | `CFNetwork` standalone (50 seq + 3×80 conc) | all cached | `0/290` |
- **Observed crash signatures** (random tiny-heap corruption symptoms):
  - `tiny_free_list_remove_ptr` / `tiny_free_list_add_ptr` (`logs/m7/11-dq-crash-4.log`, `11-dq-crash-5.log`, `12-z-3.log`, `14-wvc-1.log`)
  - `objc: Hash table corrupted` (`logs/m7/12-z-4.log`)
  - `CFRetain` `SIGTRAP` in `__CFRunLoopDoTimer` & simultaneous `CFSetGetValue` / `CFRunLoopWakeUp` (`CVDisplayLink`) `SIGSEGV`
  - `objc_release` `si_addr=0x20` in `~CallableWrapper<didReceiveData:>` (`logs/m7/11-dq-crash-3.log`)
- **Ruled out by A/B toggles**:
  - `dispatch_async_f` in `kConnectionEventFinished` (`CFN_SYNC_FINISH=1` still failed `2/10`).
  - `connection->handler.cache` and `CFURLCacheAddCachedResponseForRequest` (`CFN_NO_CACHE_CB=1 CFN_NO_CACHE_ADD=1` still failed `4/10`).
  - `CACHEDIR` / `DiskCacheMonitor` mmap (`CACHEDIR` is empty in guest).
  - `queueConnectionEvent` ordering race (fixed in `32c533f`, still `7/15` on `M=2`).
- **Impact & Mitigation**: Does NOT affect `tests/m7/webkit_delegate_queue_test.m` when `/async` uses `no-store` (10/10 PASS, while `/fifo`, `/logo.svg`, and `/sync` remain cached with `public,max-age=3600`), does NOT affect Word live Sign-In rendering (`hrd` HTML is `no-store`, no XHR fires before user input). Should be investigated with ASan / malloc guard pages in M8 before users submit credentials and trigger cached XHRs on login flow pages.

### 2. Minor Standalone vs Word Layout Difference & Harmless Warning
- Standalone `tests/m7/webkit_diag_repro.m` displays the footer (`©2026 Microsoft  Privacy statement`) at the top of the frame (`logs/m7/webkit-hrd-full.png`), whereas inside Word (`logs/m7/word-signin-final.png`) the footer sits cleanly at the bottom above `< Back`. Likely initial window geometry / layout-pass timing in the standalone test.
- `*** WebKit discarding exception: <NSInvalidArgumentException> -[WebDynamicScrollBarsView _webcore_effectiveFirstResponder]` (harmless, caught and discarded by WebKit; `WebCoreView` category likely not force-loaded).

### 3. Carried Over From M5/M6 (Non-Blocking)
- Word teardown `SIGSEGV` (`rc=139`, `ASTextureTiler -setEnabled:0`) when closing the mandatory activation sheet `X`.
- PowerPoint `"Sorry, PowerPoint can't read ...sample.pptx"` (no Repair dialog).
- `"Sign In"` button center fill missing (`NSDrawThreePartImage` stretch gap).
- `FreeType font face ... is not scalable` & `MESA-EGL DRI3 error` on headless `Xvfb`.
- Baseline-dirty unrelated Darling submodules `src/external/icu` and `src/external/swift`.
