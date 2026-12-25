# M8 — Darling 与项目仓库补丁清单

所有 Darling 补丁均通过单框架增量编译/链接/签名安装（未执行全量 `ninja install`，未触发 WebKit 重编），未修改 Office 二进制，未绕过授权或禁用缓存。

## Darling 子模块补丁

### 1. `src/external/xnu` — 修复 `sys_madvise` 的 macOS `MADV_DONTNEED` 语义
- 文件：`darling/src/libsystem_kernel/emulation/src/xnu_syscall/bsd/impl/mman/madvise.c`
- 变更：新增 `MADV_DONTNEED (4)` 显式分支，将 `round_to_pages()` 后的区间映射为 Linux 非破坏性的 `LINUX_MADV_COLD (20)`；`len == 0` 直接返回 `0`；`-LINUX_EINVAL` 返回 `0`。
- 原因：XNU `MADV_DONTNEED` 仅设置 `VM_BEHAVIOR_DONTNEED`（不丢弃、不清零），而 Linux `MADV_DONTNEED` 会立即清零整张 4 KiB 匿名页。`WebCore::CachedResource::deleteIfPossible()` 对可缓存响应的小块缓冲区调用 `madvise(ptr, 8, MADV_DONTNEED)` 导致同页 tiny 堆块、`libdispatch` 定时器与 AppKit/Foundation 对象被整页清零。
- 产物：`opt/darling-m2/libexec/darling/usr/lib/system/libsystem_kernel.dylib`（SHA-256 `2d7cef6a30155559875b180bbf9a39e4fdbf93656e287cff69dae57060756129`），已同步至 `opt/darling-slim`。

### 2. `src/external/cocotron` — 补全 `NSAccessibility` 方向与单位属性
- 文件：
  - `AppKit/NSAccessibilityStorage.h`
  - `AppKit/NSAccessibilityProtocols.m`
- 变更：新增 `ACCESSIBILITY_STORED_ENUM` 宏，在 `ACCESSIBILITY_COMMON_METHODS` 中实现：
  - `accessibilityOrientation` / `setAccessibilityOrientation:`
  - `accessibilityHorizontalUnits` / `setAccessibilityHorizontalUnits:`
  - `accessibilityVerticalUnits` / `setAccessibilityVerticalUnits:`
  并在 legacy 属性桥接函数中完成双向映射。
- 原因：PowerPoint 打开 `.pptx` / `.thmx` 时调用 `-[NSKVONotifying_PPTCollectionContentView setAccessibilityOrientation:]`，因选择器缺失触发异常并被转换为 `"Sorry, PowerPoint can't read ..."`。
- 产物：`opt/darling-m2/libexec/darling/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit`（SHA-256 `1ac46b83a6b45417454af869662421f7c965ec64f79f8627ee386c0c6a2c5018`），已同步至 `opt/darling-slim`。

> 说明：`upstream/darling` 中 `src/external/icu` 与 `src/external/swift` 为基线遗留未跟踪改动，保持原样未触碰。

## 项目仓库变更

- `.gitignore`：新增 `tests/bin-m8/`。
- `tests/m8/madvise_dontneed_test.c`：验证 8B 堆块与 4 KiB 映射页上的 `MADV_DONTNEED` 均非破坏性。
- `tests/m8/wv_cache_heap_test.m`：验证 `<img src='/a.svg'>` + `Cache-Control: public,max-age=3600` 异步 XHR 在开启 `WebCache` / `NSURLCache` 时无堆损坏。
- `tests/m8/nsaccessibility_orientation_test.m`：验证 `NSKVONotifying_NSView`、`NSAccessibilityElement`、`NSWindow` 的新旧 `accessibilityOrientation` / `HorizontalUnits` / `VerticalUnits` 往返读写。
- `tests/m8/coretext_cjk_audit.m`：M8/M9 `CoreText` 中文回退审计用例。
- `tests/m7/webkit_delegate_queue_test.m`：恢复 `/async` 的 `Cache-Control: public,max-age=3600`（移除 M7 临时 `no-store` 规避）。
- `tests/run_tests.sh`：将 3 项新增 M8 guest 回归测试接入 `--fast` 与 `--full` 精简运行时测试集。
- `reports/M8-*.md`：5 份里程碑报告。
