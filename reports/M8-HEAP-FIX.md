# M8 — WebKit `img + cached async XHR` 堆损坏根治报告

## 结论

**已根治**。`tests/m7/wv_cache_split.m`（模式 `2`）的偶发 tiny 堆损坏、随机 `SIGSEGV` / `SIGBUS` / `SIGFPE`（`_dispatch_event_loop_drain_timers` 除零）以及 `NSOperation dealloc` KVO 异常，全部源于同一个 Darling 内核模拟层语义缺陷：

- **缺陷文件**：`upstream/darling/src/external/xnu/darling/src/libsystem_kernel/emulation/src/xnu_syscall/bsd/impl/mman/madvise.c`
- **根因**：`sys_madvise()` 将 macOS **非破坏性** 的 `MADV_DONTNEED (4)`（XNU 中映射为 `VM_BEHAVIOR_DONTNEED`，仅降低页面换出优先级，绝不清零或丢弃内存）在 `round_to_pages()` 扩整为 4 KiB 页后**直接透传给 Linux `MADV_DONTNEED (4)`**。Linux 对私有匿名页执行 `MADV_DONTNEED` 会**立即丢弃并整页清零**，导致同页上所有无关的 `libsystem_malloc` tiny 分配、空闲链表指针、`libdispatch` 定时器与 AppKit/Foundation 对象瞬间损坏。
- **修复**：在 `sys_madvise()` 中拦截 `advice == MADV_DONTNEED`，映射为 Linux 非破坏性提示 **`MADV_COLD (20)`**（对 `len == 0` 直接返回 `0`；对 `-LINUX_EINVAL` 兼容返回 `0`）。未禁用缓存，未泄漏内存，未修改 WebKit 或 Office 二进制。

## 定位与二分过程

| 测试条件 | 结果 | 结论 |
|---|---|---|
| `wv_cache_split 0`（`svg` `no-store`，`async` `no-store`） | `0/20` | 不可缓存响应不触发 |
| `wv_cache_split 2`（`svg` `no-store`，`async` `public,max-age=3600`） | `6–11/20` | 稳定复现 |
| `CFN_SKIP_START=1`（完全跳过 `CFURLConnection.c` 缓存流程） | `7/20` | 排除 `CFURLCache` / `CFCachedURLResponse` |
| `ZERO_CACHE=1`（`NSURLCache(0,0,nil)`） | `7/20` | 排除 `NSURLCache` 磁盘/内存存储 |
| `MEM_ONLY_CACHE=1` / `NO_WEBCACHE=1` | `6/20` / `9/20` | 排除磁盘缓存与缓存模型 |
| `Cache-Control: no-store` + `X-Pad` / `no-store, no-cache` / `public` / 无头 | `0/10` | 排除头长度、逗号解析 |
| `Cache-Control: max-age=0` | `0/20` | 仅 `freshnessLifetime > 0` 触发 |
| `Cache-Control: max-age=1` / `10` / `3600` | `12/20` / `8/20` / `9/20` | 与具体数值无关 |
| `Expires: Wed, 21 Oct 2035 07:28:00 GMT`（无 `Cache-Control`） | `7/20` | 由响应可缓存性判定触发 |
| `[WebCache setDisabled:YES]` | **`0/20`** | 定位到 `WebCore::MemoryCache` / `CachedResource` |
| `Malloc=1`（禁用 bmalloc） / `MallocNanoZone=0` | `8/20` / `7/20` | 排除 bmalloc 与 nano zone |
| 无 `<img>` / 仅 `<img>` / `<img>` 缓存 + XHR `no-store` / 同步 XHR | `0/20` | 影响 `tiny` 堆页布局与 GC 触发时机 |
| `<img>` PNG `no-store` + 缓存异步 XHR | `2/20` | 非 SVG 专属问题 |

### 决定性证据

1. **`MallocDebugReport=stderr MallocScribble=1 MallocCheckHeapEach=1`**：连续 5 次捕获到完全一致的「最后一次校验通过的释放操作」：
   `CachedResourceLoader::garbageCollectDocumentResources()` → `CachedResource::deleteIfPossible()` → `parseCacheControlDirectives()` → `malloc_zone_free`。
2. **`malloc_logger` 环形缓冲与内存转储**（`mp-3.txt`）：损坏的 `slot=1` 空闲块 `0x7f4ff3a75400` 周围 12 个 qword **全部为 `0x0000000000000000`**；`tiny_free_list_remove_ptr` 报错 `prev_next=0x0`。
3. **`madvise` 调用栈拦截**（精确命中 `"ASYNC_OK"` 8 字节堆块）：
   ```text
   HIT madvise(0x7f92f440a260, 8, 4) content='ASYNC_OK'
   #1 JavaScriptCore: WTF::OSAllocator::hintMemoryNotNeededSoon(void*, unsigned long)
   #2 WebCore:        WebCore::FragmentedSharedBuffer::hintMemoryNotNeededSoon() const
   #3 WebCore:        WebCore::CachedResource::deleteIfPossible()
   #4 WebCore:        WebCore::CachedResource::unregisterHandle(...)
   #7 WebCore:        WebCore::CachedResourceLoader::garbageCollectDocumentResources()
   ```
   `CachedResource.cpp:671` 在响应可缓存（`shouldRemoveFromCache == false`）时调用 `data->hintMemoryNotNeededSoon()`，对 8 字节堆内 `"ASYNC_OK"` 缓冲区发出 `madvise(addr, 8, MADV_DONTNEED)`。Darling 的 `sys_madvise()` 将其扩整到 4 KiB 页并透传 Linux `MADV_DONTNEED`，瞬间将整个 `tiny` 堆页清零。

### 伴生症状解释

- `04-wh-1.log` / `tfr-10.log` `SIGFPE`（`_dispatch_event_loop_drain_timers+0x1b1`）：`dt->dt_timer.interval` 位于被清零的 4 KiB tiny 堆页上，变为 `0` 触发除零。
- `01-scribble-2.log` `SIGBUS`（`tiny_free_list_add_ptr`）与 `03-mchk-2.log` `SIGSEGV`（`-[NSWindow _layoutAndDisplayIfNeeded]`）：同页空闲链表与 AppKit 对象被清零。
- `caf2-3.log` `NSOperation dealloc` KVO 异常：同页对象字段被破坏（另 noted：`NSOperation.m:500` 中 `dispatch_after(6ms, ...)` 未额外 retain `self`，建议后续里程碑跟进）。

## 验证结果

仅增量重编并安装 `libsystem_kernel.dylib`（耗时 ~2s，未触发 WebKit 重编）：

- `tests/m8/madvise_dontneed_test.c`（校验堆块 8B 与整页 4 KiB `MADV_DONTNEED` 均保留目标及相邻数据，零长度返回 `0`）：**PASS**
- `tests/m8/wv_cache_heap_test.m`（`<img>` SVG + `Cache-Control: public,max-age=3600` 异步 XHR，启用 `WebCache` 与 `NSURLCache`）连续 **30 次**：**`0/30` 失败**
- `tests/m7/wv_cache_split.m 2` + `MallocScribble=1 MallocCheckHeapStart=1 MallocCheckHeapEach=50 MallocCheckHeapAbort=1` 连续 **20 次**：**`0/20` 失败**
- 已移除 `tests/m7/webkit_delegate_queue_test.m` 中 `/async` 的临时 `no-store` 规避，恢复 `Cache-Control: public,max-age=3600`，在 `--fast` 中稳定通过。
