# MSOffice4Linux

在 Linux 上运行 **Microsoft Office 2016 for Mac（16.16.27，x86_64）**。现有桌面启动器使用 [Darling](https://github.com/darlinghq/darling)，[独立兼容层](compat/README.md) 正按 Office 的实际导入逐步接管 macOS 接口。

> **合规声明**：本仓库**不包含**任何 Microsoft 或 Apple 专有二进制、安装包、字体、文档样本、钥匙串或激活/破解工具。所有测试与展示均需使用用户**合法持有授权的 Microsoft Office 2016 副本**与合法账户。

## 独立兼容层

在 x86_64 Linux 上，安装 LLVM 开发文件、Clang、LLD、Make、Python 3、Pillow、pkg-config、ICU 和 libpng 开发文件、支持 PDF 的 Cairo 开发文件和 Poppler 命令行工具后，可直接运行以下测试，无需 Darling、macOS SDK、Office 或图形会话。

```bash
tests/run_tests.sh --compat
```

新运行器能执行部分 Mach-O C 程序，支持加载[同目录动态库](compat/README.md#同目录动态库)及[应用包内的动态库](compat/README.md#应用包内的动态库)，解析多层依赖、调用库函数并读写共享数据，还能[按依赖顺序运行 C 构造函数](compat/README.md#初始化器与入口-abi)。它与打过补丁的 Darling 共用 [八个 vImage 接口](compat/vimage.c)，支持用 [CFMutableData](compat/cfdata.c) 编辑字节，再用数据快照创建 [Core Graphics 位图](compat/coregraphics.c) 并[转换 8 位四通道像素](compat/vimage_converter.c)。可以通过[本地文件 URL](compat/README.md#用文件-url-读取图像)、[文件名或内存](compat/README.md#从文件或内存读取-png)读取 PNG，也可以[通过回调顺序读取](compat/README.md#通过回调顺序读取数据)。解码后可以[裁出子图](compat/README.md#从图像中裁出子图)，交给 vImage 或画到位图和 PDF 上。[位图上下文](compat/README.md#在位图上绘制并保存快照) 可以绘制矩形和图像、清除区域并生成快照。

位图和 PDF 都可以用 [RGB 或灰度颜色对象](compat/README.md#用颜色对象设置填充和描边)分别设置填充色和描边色，也可以在裁剪区域内[绘制线性或径向渐变](compat/README.md#绘制线性或径向渐变)。用 [CGPath](compat/README.md#复用路径和绘制曲线) 可在位图和 PDF 间复用曲线、圆弧和圆角矩形，查询边界或生成虚线和描边轮廓。[绘制多边形](compat/README.md#绘制线段和多边形)时支持实线、虚线、线帽和转角样式。可以[计算矩形的交集和外接矩形](compat/README.md#计算矩形边界与交集)，再[用路径或矩形裁剪](compat/README.md#用路径或矩形裁剪)绘制区域，并查询当前坐标系中的裁剪边界。[PDF 上下文](compat/README.md#输出多页-pdf) 共用绘图状态、坐标变换和透明度，通过 CGDataConsumer 把含有图像的多页 PDF 写入可变数据或交给回调。

独立层支持[拆分和拼接字符串，批量查找子串](compat/README.md#拆分和拼接字符串批量查找子串)、[读写 Pascal 字符串和 MacRoman](compat/README.md#读写-pascal-字符串和-macroman)、[从字符串读取整数和小数](compat/README.md#从字符串读取整数和小数)、[按字符串中的数字排序](compat/README.md#比较字符串和排序文件名)、[按 UTF-16 区间查找子串](compat/README.md#按-utf-16-区间查找子串)、[在 CFString 和 CFData 之间转换文本](compat/README.md#在-cfstring-和-cfdata-之间转换文本)、[按字节长度转换字符串](compat/README.md#按字节长度转换字符串)、[按 UTF-16 区间读取字符串](compat/README.md#按-utf-16-区间读取字符串)和[修改文件 URL 的路径和扩展名](compat/README.md#修改文件-url-的路径和扩展名)。可以用 [CFArray 管理一组文件 URL](compat/README.md#用-cfarray-管理文件-url)，也可以用 [CFDictionary 按文件名查找 URL](compat/README.md#用-cfdictionary-按文件名查找-url)。

可以[用 CFDate 计算时间差](compat/README.md#用-cfdate-计算时间差)、[用 CFTimeZone 查询时区和夏令时](compat/README.md#用-cftimezone-查询时区和夏令时)、[用 CFUUID 查找字典条目](compat/README.md#用-cfuuid-查找字典条目)、[在字典中保存布尔值和数字](compat/README.md#在字典中保存布尔值和数字)，也可以[用字典保存和还原矩形](compat/README.md#用字典保存和还原矩形)，再按还原的区域裁图。

独立兼容层除上述 CoreFoundation / CoreGraphics / vImage 接口外，还支持[终止器、`__cxa_atexit` 与正常/`exit`/`_exit` 退出协调](compat/README.md#终止器与退出协调d91--d93)、[常规 `__thread` 线程局部存储](compat/README.md#线程局部变量d92)、[`--preflight` 非执行预检](compat/README.md#非执行预检d94)，以及自建的 [D10 POSIX 子集](compat/README.md#posix文件时间与内存子集d10)、[pthread/Blocks 与最小队列](compat/README.md#pthreadblocks-与最小队列d11)、[D12 guard/new 与跨库异常子集](compat/README.md#c-局部静态量newdelete-与跨库异常子集d12部分)、[zlib/SQLite/libxml2 适配](compat/README.md#压缩数据库与-xml-子集d13与自建-ooxml-工具)最小 [Objective-C](compat/README.md#objective-c-最小原型运行时d14部分) 与 [Foundation 桥接](compat/README.md#foundation-桥接cfrunloop-与-cf-补充d15--d16--d17部分)、[CommonCrypto 与离线 DNS](compat/README.md#commoncryptolibresolv-与最小-cf-扩展) 以及 [CoreText 排版](compat/README.md#coregraphics-与-coretext-补充d19--d20部分)原型（各自有明确未支持边界）。

正式全量自建回归 `tests/test_compat.sh` 在本轮通过 GCC 与 Clang 各 **507/507**（D8 的 211 项全部按序保留，`--exports` 共 **1227** 行且两编译器一致；无 `upstream/`、`logs/` 的干净目录模拟同样各 **507/507**）。按 D5 留存元数据做静态比对（`历史静态推断`，非真实应用运行），Word 强导入符号命中由 **382/3,957** 升至 **919/3,957**（未绑定强导入静态推断由 3,575 降至 **3,038**；Excel 为 883/3,607，PowerPoint 为 878/3,738），44 个强加载必需系统安装名中有 **12 个**被加载器认可（其余 **32 个**仍在 `parse_id` 拒绝；已认可的 `libc++`/`Foundation` 等也仍有大量强导入未绑）。此外 `libc++.1.dylib` 中 26 个异常/RTTI 相关符号已绑定，跨库非标准库类型的 C++ 异常抛出/捕获已在自建样本中跑通；但 `libc++` 标准库本体、协议/ARC、完整 Foundation/AppKit 等仍阻塞。**真实 Office 仍不能在此独立层启动运行（Office 的既有可运行路径仍是 Darling）；本轮未执行任何真实 Office 程序，也未做文档打开/编辑/保存操作。** 详见[支持范围、导入清单和构建方法](compat/README.md)与[D9 验收记录](reports/d9/D9-ACCEPTANCE.md)、[进度与阻塞台账](reports/PROGRESS.md)。

[D5 启动阻塞清单](reports/d5/D5-STARTUP.md)从三个应用的主程序追踪依赖，不把整个应用包的导入都算作启动需求。按 D4 基线，三者首先受弱定义合并限制。D6 已实现[来宾映像间的弱定义合并和传统弱绑定](compat/README.md#弱定义与弱绑定)，D7 增加[包内版本化框架及相对别名解析](compat/README.md#版本化框架)。D8 支持[循环依赖和重导出](compat/README.md#循环依赖和重导出)，独立来宾库上限从 64 调整到 128，映射总额仍限 1 GiB。Word 的 65 个强路径库（含可定位弱库时为 66 个）不再超出数量限制。静态清单和自建测试不代表 Office 已能运行。 D9 及之后的分阶段实测记录见 `reports/d9/`–`reports/d20/` 的验收/状态报告与 `reports/PROGRESS.md`、`reports/BLOCKERS.md`（执行方案为 [docs/WORD-EXECUTION-PLAN.md](docs/WORD-EXECUTION-PLAN.md)）。

## 效果展示（M10-P）

| Microsoft Word（中文与 OMML 公式） | Microsoft Excel（中文表头与公式重算） |
|---|---|
| ![Word rendering](docs/screenshots/word-formula.png) | ![Excel rendering](docs/screenshots/excel-grid.png) |

| Microsoft PowerPoint（模板库缩略图与名称） | Microsoft PowerPoint（主编辑界面） |
|---|---|
| ![PowerPoint gallery](docs/screenshots/powerpoint-gallery.png) | ![PowerPoint slide](docs/screenshots/powerpoint-slide.png) |

## M10-P 核心性能对比

基于隔离 `Xvfb` 微基准（[tests/m10p/perf_bench.m](tests/m10p/perf_bench.m)）与三应用暖启动首帧测量（详见 [M10P-PROFILE.md](reports/m10-perf/M10P-PROFILE.md)、[M10P-BENCHMARK.md](reports/m10-perf/M10P-BENCHMARK.md)）：

| 指标 | 优化前基线（avg / p95） | 优化后（avg / p95） | 加速比 |
|---|---:|---:|---:|
| `x11_cursor_blink_16x24` | `1.597 / 2.203 ms` | **`0.084 / 0.096 ms`** | **`19.0×`** |
| `x11_hover_dirty_200x40` | `1.673 / 2.208 ms` | **`0.158 / 0.163 ms`** | **`10.6×`** |
| `o2_blend_span_normal_400x1280` | `2.425 / 2.514 ms` | **`0.249 / 0.260 ms`** | **`9.7×`** |
| `x11_full_window_1280x720` | `67.346 / 77.492 ms` | **`7.720 / 8.182 ms`** | **`8.7×`** |
| `x11_textbox_typing_320x36` | `1.503 / 2.111 ms` | **`0.205 / 0.276 ms`** | **`7.3×`** |
| `o2_text_sheared_12lines` | `3.570 / 4.038 ms` | **`1.163 / 1.256 ms`** | **`3.1×`** |
| `o2_text_20lines` | `4.209 / 4.567 ms` | **`1.530 / 1.582 ms`** | **`2.8×`** |
| `o2_image_12x_scaled_alpha` | `17.484 / 19.059 ms` | **`4.392 / 8.178 ms`** | **`4.0×`** |

**暖启动至首帧可见耗时**：Word `2,938 → 2,507 ms`（`-14.7%`）、Excel `3,181 → 2,915 ms`（`-8.4%`）、PowerPoint `2,292 → 1,978 ms`（`-13.7%`）。最终轮 `ITIMER_PROF` 总采样数从 `2,711` 降至 `644`（`-76.2%`），`pow()` 与 `floorl()` 均彻底退出 Top 15。`--fast` 全套回归在 M10-P2 后由 `39.9s` 缩短至 `33.0s`（64/64 PASS）；接入原生 Linux WebView 测试后为 **`43.3s`（65/65 PASS）**。

## Linux 原生 WebKit2GTK 4.1 WebView（M11）

已将 Darling 庞大的内置 `WebKit.framework`（`149 MB`）替换为基于宿主 **WebKit2GTK 4.1（`2.54.6`）+ GTK3（`3.24.52`）** 的轻量实现（`1.1 MB`）与独立 C helper `/usr/libexec/darling-webview-gtk`（`~49 KB`），同时保留 Office 2016 直接导入的 `JavaScriptCore.framework`（`42 MB`，57/57 JSC 符号完整）：

- **进程外隔离与 X11 原生子窗口嵌入**：`WKLinuxNativeBridge` 通过管道以 Base64 协议拉起宿主 `darling-webview-gtk`（stdin EOF 自动退出，无孤儿进程），采用 `GTK_WINDOW_POPUP` + `XReparentWindow`（RGBA 深度匹配 + `gdk_x11_display_error_trap_push/pop` 与短重试）嵌入 Darling `NSWindow`（`-[X11Window nativeWindowID]` 自动 `XSync` CoreGraphics `Display *`）。
- **完整双代 API 兼容**：`WebView`（legacy）与 `WKWebView`（`WKLinuxNativeWebViewBackend`）均已接入，覆盖 `decide-policy` 异步回调、`LOAD_FINISHED` 前有序 Cookie 同步、同步/异步 `EVAL_JS`、用户脚本与消息通道。
- **体积显著下降**：`opt/darling-m2` `714M → 567M`（`-147M`），`opt/darling-slim` `386M → 238M`（**`-148M`，`-38.3%`**），`build-m2/src/external/WebKit` 清理废弃 WebCore/WebKit 对象后 `644M → 384M`（释放 `260M`）。
- **端到端与可视验证**：三款 Office 应用 `WebKit` 导入均为 `33/33`（`missing_strong=0`）；`JavaScriptCore` `57/57` 齐全；Live HTTPS Microsoft 登录页（`https://odc.officeapps.live.com/odc/v2.0/hrd`）在 Darling `NSWindow` 内正常渲染（`Sign in` / Microsoft 徽标 / 输入框 / 蓝色 `Next` 按钮清晰）；`tests/run_tests.sh --fast` **65/65 PASS**（含 `guest_m11_native_webview`、`guest_m6_webkit_smoke`、`guest_m7_webkit_delegate_queue`、`guest_m8_wv_cache_heap`）。

## 核心 Darling 补丁集（`patches/`）

所有自 M0 上游基线（`9d3e7fc337a4533cb6337d222e682cbb32b81914`）起的改动已导出并按模块重整为 **38 个标准 `git format-patch` 补丁**（原 74 个，其中 `cocotron` 43 个重叠补丁压缩为 5 个零重叠模块补丁，详见 [patches/MANIFEST.md](patches/MANIFEST.md)）：

| 组件 | 补丁数 | 核心修复摘要 |
|---|---:|---|
| `darling` | 12 | `JavaScriptCore` / 轻量 `WebKit` + Linux 原生 `WebKit2GTK 4.1` helper、`LaunchServices`、`Accelerate vImage`、`hostcerts` 并发原子更新、`login.keychain` 守护进程 |
| `cocotron` | 5 | 按 `CoreText` / `Onyx2D` / `QuartzCore` / `CoreGraphics` / `AppKit` 五模块重整：X11/XIM UTF-8 中文输入、`O2Font_freetype` 分层回退与枚举缓存、SSE2 渐变/混合/遮罩/`sover`/纯色字形与零拷贝图层池、`O2ColorConversion` 预缓存 + `BGRA8` 原生 LUT、`O2ImageBilinear` 轴对齐 SSE2 定点缩放、真实脏区收敛与事件合并、延迟同步 MIT-SHM、`-[X11Window nativeWindowID]`、`NSImageView updateLayer`、`NSAlert` / `NSTextInput` / `NSApplication` / `NSSavePanel` 修复 |
| `corefoundation` | 6 | `CFStreamCreateBoundPair`、`CFCalendar` 线程安全、卷属性 `resourceReadError` 补齐 |
| `foundation` | 6 | `NSFileManager replaceItemAtURL` 跨卷 `EXDEV` 与 `NSAtom` / `NSCopyObject` 修复 |
| `cfnetwork` | 3 | `CFHTTPMessage` 与登录页异步 XHR 修复 |
| `objc4` | 3 | 保留死 `cache_t` 桶（规避 `thread_get_state` 返回零寄存器下的并发缓存 UAF） |
| `xnu` | 2 | macOS `MADV_DONTNEED` → Linux `MADV_COLD` 消除堆损坏；补齐 SysV SHM 系统调用（`shmget`/`shmat`/`shmdt`/`shmctl`）启用 MIT-SHM |
| `security` | 1 | Keychain 与授权持久化兼容修复 |

> 注：`CGSWindowX11.m` 现默认启用带延迟同步的 MIT-SHM 局部上传（失败自动回退 `XPutImage`）；可通过环境变量 `DARLING_X11_DISABLE_SHM=1` 手动关闭。

## 从零复现与打补丁

```bash
# 1. 克隆本仓库与 Darling 上游（含子模块）
git clone https://github.com/MF-Dust/MSOffice4Linux.git && cd MSOffice4Linux
git clone --recursive https://github.com/darlinghq/darling.git upstream/darling

# 2. 校验并一键应用全部 38 个补丁
tools/apply_patches.sh upstream/darling --check
tools/apply_patches.sh upstream/darling

# 3. 隔离构建与安装 Darling（示例，请按环境调整构建参数）
cmake -S upstream/darling -B build-m2 -G Ninja \
  -DCMAKE_INSTALL_PREFIX="$PWD/opt/darling-m2" \
  -DMSOFFICE_COMPAT_DIR="$PWD/compat" \
  -DDARLING_ENABLE_ROOTLESS=ON
cmake --build build-m2 -j"$(nproc)"
cmake --install build-m2
```

详细构建依赖、隔离安装与精简运行层裁剪说明见 [reports/m0/BUILD.md](reports/m0/BUILD.md) 与 [reports/STORAGE.md](reports/STORAGE.md)。

## KDE Plasma 桌面运行

通过 [tools/run_office_desktop.sh](tools/run_office_desktop.sh) 在宿主 X11/XWayland 桌面启动，自动透传 `DISPLAY`、`XAUTHORITY`、`LANG`、`LC_CTYPE`、`XMODIFIERS`（不修改系统包或全局环境）：

```bash
# 预览实际执行的环境变量与命令
tools/run_office_desktop.sh word --dry-run

# 启动 Word / Excel / PowerPoint（可选 --slim 使用精简运行时）
tools/run_office_desktop.sh word
tools/run_office_desktop.sh excel --slim -- /path/to/file.xlsx
tools/run_office_desktop.sh powerpoint

# 取消打开文件后，找回同一前缀内仍在运行的 PowerPoint
tools/run_office_desktop.sh ppt --reopen

# 直接把文档发给原进程（需先构建 open_running）
tools/run_office_desktop.sh ppt --open-running -- '/path/to/演示 #1.pptx'

# Excel 已用 slim 启动，处理完文件恢复提示后再发送工作簿
tools/run_office_desktop.sh excel --slim --open-running -- '/path/to/表格 #1.xlsx' </dev/null

# 结束当前前缀中的指定应用
tools/run_office_desktop.sh powerpoint --kill
```

[`--reopen`](tools/README.md#找回已关闭最后一个窗口的应用) 通过来宾 Launch Services 请求重开。若应用已退出，会尝试启动它。KWin 可能只高亮任务栏条目，点击该条目即可切回。PowerPoint 的两条取消路径均在默认 m2 运行时验证。

[`--open-running`](tools/README.md#powerpoint-已运行时打开本地文档) 向同一前缀内唯一匹配的进程发送一个文件。没有匹配进程或有多个时会报错。m2 和 slim 均已在 KWin/XWayland 验证取消文件选择器后直接在原进程显示幻灯片。省略该选项并传入文件时，启动器仍会启动新进程。

如果 Excel 询问是否打开上次保存的版本，请先按需要处理[文件恢复提示](tools/README.md#excel-已运行时打开工作簿)。命令返回成功只表示请求已发送，请在 Excel 中核对工作簿标题和单元格内容。

旧版 slim 缺少 `diskarbitrationd`，PowerPoint 可能在显示首窗前退出 139。[更新精简运行时](tools/README.md#生成精简运行时) 后，普通启动和无实例时的 `ppt --slim --reopen` 均已在 KWin/XWayland 显示引导窗。

## 测试运行

统一主入口为 [tests/run_tests.sh](tests/run_tests.sh)（脚本自动推导仓库根目录，无硬编码路径）：

```bash
tests/run_tests.sh --compat          # Linux 直接运行 Mach-O C 测试和检查导入清单
tests/run_tests.sh --fast            # 日常回归含 nib 加载、控件动作、应用重开、Apple Event 文件转换、跨进程打开文档（含模态面板和自定义事件处理器）、文档控制器回调、X11 模态窗口和三应用快速冒烟，共 75 项
tests/run_tests.sh --full            # 追加 Mach-O 扫描、M1/M2 差异、裁剪测试，检查 slim 根卷、/dev/null、时区及 Word 与 PowerPoint 启动
tests/run_tests.sh --soak            # 稳定性压测：Word 10× 打开 .docx + PowerPoint 10× 启动
tests/run_tests.sh --fast --rebuild  # 强制重编全部 guest 测试二进制至 tests/build/
```

排查来宾 `open -a` 时，可用[同一份对照程序](tools/README.md#对照-apple-event-文件转换)在 Darling 和 macOS 上检查文件 URL 与书签转文本的结果。该测试不需要安装 Office。

## 目录结构

```text
.
├── README.md                  # 项目总览与快速入口
├── LICENSE                    # MIT 许可证及上游补丁许可声明
├── compat/                    # 独立 Mach-O 运行器、接口绑定和共享 vImage 实现
├── docs/screenshots/          # 精选无隐私渲染展示截图
├── patches/                   # 按模块重整导出的 38 个标准 Darling 补丁与 MANIFEST.md
├── reports/                   # M0–M10-P 报告总索引、空间审计与 PUBLISH-AUDIT.md
├── tools/                     # apply_patches.sh、run_office_desktop.sh、prune_runtime.py、macho_scan.py 等
├── tests/                     # 统一入口 run_tests.sh 与 M0–M10-P guest 单元/基准测试
└── [gitignore]                # build-m2/、opt/、dprefix-*/、samples/、logs/、upstream/
```

## 许可证与合规声明

- 本仓库原创脚本、测试、文档与报告采用 [MIT License](LICENSE)。
- `patches/` 下所有补丁均沿用对应 Darling 上游子模块的开源许可证（详见 [LICENSE](LICENSE)）。
- Microsoft、Office、Word、Excel、PowerPoint 为微软公司商标；macOS 为苹果公司商标。
- 本项目严格遵守合法授权边界：**禁止**绕过授权、激活或 DRM，不提供任何专有软件下载或破解工具。
