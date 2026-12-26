# M10-A — Office 2016 日常可用性打磨与遗留缺陷清零总结

基于 M9.5 基线（项目标签 `m9.5` / `bba3942`，Darling `darlingoffice/m9.5` / `59731b90c`），在项目分支 `m10-polish` 与 Darling 分支 `darlingoffice/m10-polish`（`fd09f1c2c`）上完成了五项日常可用性遗留缺陷的根因定位、修复、实机闭环验证与 `--fast` 回归。

全程复用 `build-m2`、`opt/darling-m2`、`opt/darling-slim` 与已激活前缀 `dprefix-m7`，未重置或清空钥匙串、Group Containers 或激活状态，未修改任何 Microsoft Office 二进制，未触发 WebKit 全量重编。所有文档读写测试均在 `logs/m10/work/` 独立副本上执行。

## 一、五项缺陷根因与修复总览

| # | 问题 | 根因 | 修复 | 验证结果 |
|---|---|---|---|---|
| 1 | 退出前无响应/退出期崩溃（`SIGTRAP` / `SIGSEGV`） | ① `CoreFoundation/NSURL.m` 的 `volumeInfoForURL` 在 `statfs` 失败时未设置 `*error`，`CFURLCopyResourcePropertyForKey(..., kCFURLVolumeIdentifierKey)` 返回 `true` + `NULL`，导致 Word `_PfmFRLFOnSameVolume` 调用 `CFEqual(NULL, ...)` 触发 `SIGTRAP (rc=133)`。② `NSApplication.m` `replyToApplicationShouldTerminate:` 调用 `exit(0)`，触发 `__cxa_finalize` 释放 `mso40ui` 静态 `CFSetRef`（`0x637430`），与仍在运行的 `Mso::Async` 后台线程竞态触发 `CFSetContainsValue(NULL)` 崩溃（12 轮压测 5/12 触发）。 | `NSURL.m` 补齐 `resourceReadError(error)`；`NSApplication.m` 在 `NSApplicationWillTerminateNotification` 后执行 `[[NSUserDefaults standardUserDefaults] synchronize]; fflush(NULL); _exit(0);` | Word 12 轮退出压测 **12/12 PASS (`rc=0`)**；PowerPoint（`7.47s`）/ Excel（`9.53s`）退出均为 **`rc=0`**；`m10_app_clean_exit` **PASS** |
| 2 | 首次点击画布文本框 `dwrite10` 约 `0.8–1.3s` 顿挫 | ① `O2FontCopyInstalledFaces` 每次均调用 `FcFontList` 重扫并重读元数据。② `CTFontManagerCopyAvailable{FontFamily,PostScript}Names` 每次重遍历并排序。③ `CoreFoundation` `-[NSDictionary hash]` 仅返回 `[self count]`，导致 `CTFontDescriptorCreateMatchingFontDescriptors` 与 `KTFontDescriptor -hash` 退化为 **O(N²)** 哈希冲突风暴。 | `O2Font_freetype` 引入带 `O2FontInstalledFacesGeneration()` 版本号的线程安全缓存（在 fontconfig 锁外查询/写入）；`CTFontManager` 按版本号缓存家族名与 PostScript 名列表；`CTFontDescriptor` 修复 `-hash`、改用按哈希分桶的 `NSMutableDictionary` 并缓存无条件查询结果。 | `Collection` 冷/热 **`1609.16 / 1584.56 ms → 40.79 / 5.25 ms`**（冷启动 **39.5×**，热路径 **301.8×**）；`5× (Families+PostScript)` **`481.33 ms → 0.02 ms`**；`m10_font_enum_cache` **PASS** |
| 3 | Word 偶发 `objc_msgSend` 崩溃（`RIP=0x...391`, `RSI=0x...b87`） | 两份归档堆栈确认 `RSI=Security+0x3abb87`（`"setObject:forKeyedSubscript:"`）、`R10=CoreFoundation+0x15ba2a`（`__NSCFDictionary \| 2`）。进一步在 PowerPoint（35 线程）与 Excel（27 线程）中实测 `thread_get_state(..., x86_THREAD_STATE64, ...)` 对所有存活线程均返回 `rip=0x0 rsp=0x0 rbp=0x0`，且 `task_restartable_ranges_synchronize()` 在 `darlingserver` 中为空操作，导致 `objc4` `_collecting_in_critical()` 误判无线程处于 `objc_msgSend` 的 `CacheLookup` 并提前 `free()` 活跃 `cache_t` 桶。 | `objc4/runtime/objc-cache.mm` 在 `#if defined(DARLING)` 下于 `collect_free` / `collectNolock` 保留死缓存桶，消除并发 `objc_msgSend` 缓存 UAF（总死桶内存受限于各已实现类最终缓存尺寸，量级约 1–2 MiB）。 | `m10_objc_cache_mt`（8 线程并发 `NSMutableDictionary` 下标写入 + 128 选择器动态类扩容）**PASS**；Word 12 轮打开/退出压测 **12/12 PASS（零 `0x...391`、零 `SIGBUS`/`SIGSEGV`）** |
| 4 | Excel 自动恢复 `NSAlert` 的 `Cancel` 点击高亮不关闭 | 存在两层叠加缺陷：① `X11Window.m -hideWindow` 将 `unmapNow` 延后至主循环块且 `CGSWindowX11.m` `kCGSOrderOut` 在 `XUnmapWindow` 后缺少 `XFlush(_display)`，导致模态/关闭窗口滞留映射态。② `Cancel` 返回后，`AppKit/NSTextInput.m` 的 `-[NSTextInputContext discardMarkedText]` 无条件调用 `[_client unmarkText]`，而 Excel 2016 的 `-unmarkText` 又尾调用 `[[self inputContext] discardMarkedText]`，引发 127% CPU 无限递归假死。 | `X11Window.m` 对已关闭或 `>= NSModalPanelWindowLevel` 窗口立即 `unmapNow`；`CGSWindowX11.m` 在 `XUnmapWindow` 后补 `XFlush(_display)`；`NSTextInput.m` 增加 `hasMarkedText` 检查及按实例重入保护（关联对象 `gDiscardingMarkedTextKey`）。 | Excel 点击 `Cancel` 立即关闭弹窗且主线程恢复响应；`cn_formula.xlsx` 副本编辑与保存 XML 闭环通过；PowerPoint 保存冲突 `NSAlert` 点击 `[Save]` 同样首次即关闭；`m10_nsalert_textinput` **PASS** |
| 5 | PowerPoint 打开 `/Volumes/SystemRoot/...` `.pptx` 显示 `(Read-Only)` | 实测 `/Volumes/SystemRoot`、`/tmp`、`~/Documents` 三路径全部只读，且 `statfs`/`access`/`NSURL`/`NSFileManager`/`fcntl`/`flock` 均判定可写。追踪 `MsoArrDetermineAssistedReadingReason` 返回 `0x10007`（源自 PowerPoint 全局未授权只读标志 `0x101995ca0` 为 `1`），而 `SetupUIWrapperObj.isAppLicensed` 在 `t=0ms` 即为 `1`。根因在于 `Cocotron AppKit` `NSApplication.m -finishLaunching` 在投递 `NSApplicationDidFinishLaunchingNotification` **之前**调用 `_openArgumentDocuments:`，抢在了 PowerPoint 的启动完成观察者（`0x1006c278f` → `0x1006c29f0`）清零 `0x101995ca0` 之前打开文档。 | `AppKit/NSApplication.m` 将 `_openArgumentDocuments:` 延后至 `_finishLaunchingIsDefault:` 投递 `NSApplicationDidFinishLaunchingNotification` 之后执行，同时保留 `argumentDocumentsOpened` 语义以避免多开空白文档，与 macOS 启动顺序对齐。 | PowerPoint 直接从 CLI 打开 `/Volumes/SystemRoot/.../ppt_m10_edit.pptx` 无 `(Read-Only)`（`Save` 可用）；备注编辑后 `Cmd+S` 原地保存成功并完成 XML 校验；`m10_appkit_launch_order_and_rw` **PASS** |

## 二、`dwrite10` 字体枚举耗时前后对比

基准测试（`m10_font_bench` / `tests/m10/font_enum_cache_test.m`，367 个家族、1,119 个 PostScript 名、1,298 个字体描述符，优化前后计数完全一致）：

| 查询项 | 优化前（冷 / 热） | 优化后（冷 / 热） | 加速比（冷 / 热） |
|---|---:|---:|---:|
| `CTFontManagerCopyAvailableFontFamilyNames` | `62.02 ms / 29.72 ms` | `59.99 ms / 0.00 ms` | `1.0× / >2900×` |
| `CTFontManagerCopyAvailablePostScriptNames` | `65.40 ms / 67.81 ms` | `46.96 ms / 0.00 ms` | `1.4× / >6700×` |
| `CTFontCollectionCreateMatchingFontDescriptors` | `1609.16 ms / 1584.56 ms` | **`40.79 ms / 5.25 ms`** | **`39.5× / 301.8×`** |
| `5× (Families + PostScript)` | `481.33 ms` (`96.27 ms/pair`) | **`0.02 ms`** (`0.00 ms/pair`) | **`>24000×`** |

`--fast` 中 `m10_font_enum_cache` 实测：`families cold=60.94ms hot=0.01ms`、`postscript cold=50.81ms hot=0.00ms`、`collection cold=50.68ms hot=4.61ms`、`5x_pairs=0.01ms`（`fails=0`）。

## 三、Excel 与 PowerPoint 原地保存 XML 校验

### 1. Excel（`logs/m10/work/excel_m10_saved2.xlsx`，源 `samples/m8/cn_formula.xlsx`）
- `Cancel` 关闭自动恢复弹窗后，将 `B2` 从 `10` 修改为 `42`，公式 `B4 = SUM(B2:B3)` 实时重算为 `67`，执行 `File -> Save` 后标题脏标记 `*` 清除，文件体积 **`2,070 B → 10,356 B`**。
- `xl/sharedStrings.xml`：`['项目', '数值', '合计', '苹果', '香蕉']`（中文完整无乱码）。
- `xl/worksheets/sheet1.xml`：`B2 = 42`、`B3 = 25`、`B4 = <f>SUM(B2:B3)</f><v>67</v>`。

### 2. PowerPoint（`logs/m10/work/ppt_m10_edit.pptx`，源 `clean_sample.pptx`）
- 直接通过 CLI 打开 `/Volumes/SystemRoot/home/mf/MSOffice4Linux/logs/m10/work/ppt_m10_edit.pptx`，窗口标题无 `(Read-Only)`，`File -> Save` `enabled=1`。
- 在备注栏输入 `M10Notes`，按 **`Cmd+S` (`Super_L+s`)** 触发保存并在确认弹窗点击 **`[Save]`**，文件体积 **`28,420 B → 40,679 B`**。
- `ppt/notesSlides/notesSlide1.xml`：`['M10Notes', '1']`。
- `ppt/slides/slide1.xml`：`['DarlingOffice M5 Sample', 'Hello from PowerPoint under Darling!', 'CFCalendar &amp; fontconfig thread-safety fixed.']`。

## 四、精简运行层、Btrfs 空间与 `--fast` 回归

- **`opt/darling-slim`**：已同步全部 8 个变更二进制，SHA-256 与 `opt/darling-m2` 完全一致（见 [M10A-PATCHES.md](M10A-PATCHES.md)）；表观体积 **`375.57 MiB`**。
- **Btrfs 空间（`btrfs filesystem du -s .`）**：Total `32.71 GiB` / Exclusive **`12.64 GiB`**（预算上限 `20 GiB`）/ Set shared `2.54 GiB`。
- **Word 12 轮打开/退出压测**：修复前 `7/12 PASS`（5 次退出期 `CFSetContainsValue(NULL)` `rc=139`）；修复后 **`12/12 PASS (rc=0)`**，平均单轮 `~7.4s`（其中退出 `~1.4s`）。
- **PowerPoint / Excel 退出复验**：PowerPoint `rc=0 (7.47s)`、Excel `rc=0 (9.53s)`。
- **`tests/run_tests.sh --fast --rebuild`**：**`M5_FAST_RESULT PASS failures=0 wall=35.9s`**（编译 `51/51` `3.0s`，热容器 `57/57` `18.1s`，含全部 5 项新增 M10 测试及三应用启动冒烟：Word `5.1s` / Excel `4.4s` / PowerPoint `4.4s`）。
