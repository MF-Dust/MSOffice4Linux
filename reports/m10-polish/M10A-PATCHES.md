# M10-A — Darling 与项目仓库补丁明细及 SHA-256 校验

## 一、Darling 分支与子模块提交（`darlingoffice/m10-polish`）

基于 M9.5 提交 `59731b90c`，当前 `upstream/darling` 提交为 **`fd09f1c2c`**（未触碰 `src/external/icu` 与 `src/external/swift`）。

| 仓库 / 子模块 | 分支 | 提交 | 变更文件与摘要 |
|---|---|---|---|
| `upstream/darling` | `darlingoffice/m10-polish` | `fd09f1c2c` | 更新 `cocotron`、`corefoundation`、`objc4` 三个子模块指针 |
| `src/external/cocotron` | `darlingoffice/m10-polish` | `6c3cde97c` | 8 files (`+229 / -21`)：<br>- `Onyx2D/include/Onyx2D/O2Font_freetype.h`、`Onyx2D/O2Font_freetype.m`：导出 `O2FontInstalledFacesGeneration()` 并缓存字体列表（注册新字体时递增版本号失效）<br>- `CoreText/CTFontManager.m`：线程安全缓存 `CTFontManagerCopyAvailableFontFamilyNames` 与 `CTFontManagerCopyAvailablePostScriptNames`<br>- `CoreText/CTFontDescriptor.m`：修复 `-[KTFontDescriptor hash]`，规避 `-[NSDictionary hash]` 仅返回 `count` 造成的 O(N²) 冲突，缓存空条件匹配结果<br>- `AppKit/X11.backend/X11Window.m`：已关闭或 `>= NSModalPanelWindowLevel` 窗口在 `-hideWindow` 立即 `unmapNow`<br>- `CoreGraphics/X11.backend/CGSWindowX11.m`：`kCGSOrderOut` 在 `XUnmapWindow` 后增加 `XFlush(_display)`<br>- `AppKit/NSTextInput.m`：`discardMarkedText` 增加 `hasMarkedText` 判断与按实例重入保护，阻断 Excel 2016 `-unmarkText` 尾调用死循环<br>- `AppKit/NSApplication.m`：延后 `_openArgumentDocuments:` 至 `NSApplicationDidFinishLaunchingNotification` 之后（修复 PowerPoint CLI 打开误判未授权只读）；`replyToApplicationShouldTerminate:` 改为 `synchronize` + `fflush(NULL)` + `_exit(0)`（规避 `__cxa_finalize` 竞态） |
| `src/external/corefoundation` | `darlingoffice/m10-polish` | `3e2b05b` | `NSURL.m` (`+9 / -3`)：`volumeInfoForURL` 在路径转换失败时设 `errno = EINVAL`，`createVolumePropertyForKey` 失败时调用 `resourceReadError(error)`，防止 `CFURLCopyResourcePropertyForKey(..., kCFURLVolumeIdentifierKey)` 返回 `true` + `NULL` 引发 `CFEqual(NULL, ...)` `SIGTRAP` |
| `src/external/objc4` | `darlingoffice/m10-polish` | `7aa85e1` | `runtime/objc-cache.mm` (`+15 / -0`)：`#if defined(DARLING)` 下于 `cache_t::collect_free` / `collectNolock` 保留死缓存桶，避免 `thread_get_state()` 返回 `rip=0x0` 及 `task_restartable_ranges_synchronize()` 空操作导致的并发 `objc_msgSend` 缓存 UAF |

## 二、8 个变更组件 SHA-256（`opt/darling-m2` 与 `opt/darling-slim` 实测完全一致）

| 组件 | 相对路径（`libexec/darling/...`） | SHA-256 |
|---|---|---|
| `AppKit` | `System/Library/Frameworks/AppKit.framework/Versions/C/AppKit` | `ed5e4ab68c1c7f6a528040f6dafafd30f036c2a07f61ce26dfb4f525eba45688` |
| `AppKit X11.backend` | `System/Library/Frameworks/AppKit.framework/Versions/C/Resources/Backends/X11.backend/Contents/MacOS/X11` | `bfa92851385537b6f1a0d036becf13e0dc271a5ee5742d225a767b91727e06d9` |
| `CoreGraphics` | `System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics` | `0f86d5851fbb27437693ba7ae68b38c49f0172f0f1f2306fe19c8e0cb9495fd9` |
| `CoreGraphics X11.backend` | `System/Library/Frameworks/CoreGraphics.framework/Versions/A/Resources/Backends/X11.backend/Contents/MacOS/X11` | `5493e4bdcffe68b3cac5d67dc470b3a053a0b3bb8943db33a2c9993a3b80ea04` |
| `CoreText` | `System/Library/Frameworks/CoreText.framework/Versions/A/CoreText` | `16afd00d09a59b9e6123717160999f9087e49e40b07c0d2c298ac1bf306bdc61` |
| `Onyx2D` | `System/Library/PrivateFrameworks/Onyx2D.framework/Versions/A/Onyx2D` | `f91f36076e83338ee4b744e98c6cb1e27d51e28966de6b0ec9648b24413b16ad` |
| `CoreFoundation` | `System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation` | `fbd110460ad22165081d63a1e32475064dad20ac9a09e94d00a2396df9654f7e` |
| `libobjc.A.dylib` | `usr/lib/libobjc.A.dylib` | `73b2c4b3c7800a6e2c09d92fac04bf18f7e5831a6414a56827dbedc4375561c2` |

## 三、项目仓库新增测试与脚本变更（分支 `m10-polish`）

- `tests/m10/font_enum_cache_test.m`：`CTFontManager` 与 `CTFontCollection` 缓存命中、计数一致性与性能阈值测试。
- `tests/m10/nsalert_textinput_test.m`：`NSTextInputContext -discardMarkedText` 重入 `-unmarkText` 回归与 `NSAlert` 模态 `Cancel` 按钮点击关闭测试（含 `NSModalPanelRunLoopMode` 定时器与 4s 超时保护）。
- `tests/m10/objc_cache_mt_test.m`：8 线程并发 `NSMutableDictionary` 下标写入与 128 选择器动态类缓存扩容压测（`-Wl,-sdk_version,10.15`）。
- `tests/m10/appkit_launch_order_and_rw_test.m`：`/Volumes/SystemRoot` 宿主路径可写与 `0444` 只读属性判定、`CFURLCopyResourcePropertyForKey(missingURL, kCFURLVolumeIdentifierKey)` 回归及 `NSApplicationDidFinishLaunchingNotification` 先于 `_openArgumentDocuments:` 启动顺序验证。
- `tests/m10/app_clean_exit_test.m`：`-[NSApplication terminate:]` 快速干净退出与 `NSApplicationWillTerminateNotification` 投递测试。
- `tests/run_tests.sh`：接入上述 5 项 M10-A guest 单元测试至 `--fast`。
- 报告归档：`reports/m10-polish/M10A-POLISH-SUMMARY.md`、`reports/m10-polish/M10A-PATCHES.md`、`reports/m10-polish/M10A-BLOCKERS.md`，并同步更新 `reports/INDEX.md` 与 `README.md`。
