# M10-A — 已清零缺陷与后续观察项

## 一、本轮已根治并关闭的遗留项

1. **退出期 `SIGTRAP` 与 `CFSetContainsValue(NULL)` 竞态**：`CoreFoundation/NSURL.m` 补齐 `resourceReadError(error)`；`AppKit/NSApplication.m` 在 `terminate:` 完成保存与通知后使用 `synchronize` + `fflush(NULL)` + `_exit(0)`。Word 12 轮退出压测 `12/12 PASS (rc=0)`，PowerPoint 与 Excel 退出均 `rc=0`。
2. **首次点击画布文本框 `dwrite10` 顿挫**：`O2Font_freetype`、`CTFontManager`、`CTFontDescriptor` 缓存与哈希修复将 `Collection` 冷/热从 `1609.16 / 1584.56 ms` 压降至 **`40.79 / 5.25 ms`**，`5× (Families+PostScript)` 压降至 **`0.02 ms`**。
3. **Word 偶发 `objc_msgSend` 崩溃（`RIP=0x...391`, `RSI=0x...b87`）**：实证 Darling `thread_get_state()` 对存活线程返回 `rip=0x0` 且 `task_restartable_ranges_synchronize()` 为空操作，`objc4` 保留死 `cache_t` 桶消除并发缓存 UAF。12 轮 Word 压测与 8 线程并发压测零崩溃。
4. **Excel 自动恢复 `NSAlert` `Cancel` 不关闭与返回后假死**：`X11Window.m` / `CGSWindowX11.m` 立即 unmap 并 `XFlush`；`NSTextInput.m` 阻断 `discardMarkedText` ↔ `-unmarkText` 尾调用死循环。Excel 保存 XML 闭环与 PowerPoint 弹窗交互均通过。
5. **PowerPoint 打开 `.pptx` 显示 `(Read-Only)`**：根因为 `NSApplication.m` 在 `NSApplicationDidFinishLaunchingNotification` 之前调用 `_openArgumentDocuments:`，抢在 PowerPoint 授权完成观察者清零 `0x101995ca0` 之前打开文档。对齐 macOS 启动顺序后，`/Volumes/SystemRoot/...` 下原地 `Cmd+S` 保存与 XML 校验通过。

## 二、仍需留意的已知边界与低优先级观察项

1. **宿主只读文件（`0444`）在 Darling rootless 下的 POSIX 行为**：`NSURLIsWritableKey` 正确返回 `0`，但因 rootless user namespace 映射原因，宿主同一 uid 下 `access(W_OK)` / `open(O_RDWR)` 对 `0444` 仍可能返回成功。属 Darling rootless 安全边界既有特性，未做绕过或破坏性修改。
2. **PowerPoint 偶发提示 `"Another user or process has changed this document's file on disk"`**：自动化保存期间观察到该冲突确认框（点击 `[Save]` 可正常完成落盘且 XML 完整）。后续可排查 `stat`/`fstat` 纳秒时间戳精度或 `NSFileModificationDate` 一致性。
3. **历史未复现 / 非阻塞提示**：
   - M9.5 实机末尾无响应（`pv-fixed` `rc=159`）在本轮多轮退出压测中未复现；若后续 KDE 桌面复现，可配合信号抓取全线程栈进一步核对。
   - `objc_msgSend` 历史 `0x...391` 精确低 15 位（`0x6391`）在本轮 12 轮压测中零复现，同时 `objc4` 缓存 UAF 缺陷已修复。如未来再次出现，建议重点采集 `libobjc` 中 `method_t`/`__NSCFDictionary` 现场。
   - `NSTouchBar setPrincipalItemIdentifier:` 打印 `NSForwardSignatureError`（3 args vs 2 expected）与 `MacWorkspace noteFileSystemChanged:` 未实现日志均为既有良性提示，不阻塞编辑/保存/退出。
   - `btrfs filesystem du -s .` 对 `dprefix-*.workdir/private/work` 提示 `Permission denied` 属 overlayfs 正常权限。
   - `upstream/darling` 中 `src/external/icu` 与 `src/external/swift` 保持基线原样未触碰。
