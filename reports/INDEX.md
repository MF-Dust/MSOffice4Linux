# MSOffice4Linux 报告总索引（M0 – M10-P）

本文档按里程碑索引所有阶段报告、核心根因/成果与对应提交哈希。空间瘦身与前缀收口审计见顶层 [STORAGE.md](STORAGE.md)。

> 注：历史报告正文中提及的同阶段文件名（如 `M4-BLOCKERS.md`）均位于同一里程碑子目录内；跨阶段引用路径以本索引为准。

独立运行器（不使用 Darling）：[D5 应用启动阻塞清单](d5/D5-STARTUP.md) · [系统安装名和导入统计](d5/D5-SYSTEM-LIBRARIES.tsv)
- 方案 C 执行进度与台账：[进度登记与文件所有权](PROGRESS.md) · [去重阻塞台账](BLOCKERS.md) · [执行计划](../docs/WORD-EXECUTION-PLAN.md)
- 独立层阶段报告（自建与宿主证据；真实 Office 未执行）：
  - D9：[D9 验收](d9/D9-ACCEPTANCE.md) · [D9.1/D9.3 说明](d9/d91-d93-notes.md) · [D9.2 TLS](d9/d92-notes.md) · [D9.4 证据说明](d9/d94-evidence-notes.md) · [D5 元数据差异](d9/D5-METADATA-DELTA.md) · [绑定差异汇总](d9/BINDING-DELTA-SUMMARY.md) · [D9.5 复用报告](d9/D9.5-REUSE.md) · [OOXML 工具说明](d9/ooxml-notes.md)
  - D10–D17：[D10 验收](d10/D10-ACCEPTANCE.md) · [D11 验收](d11/D11-ACCEPTANCE.md) · [D12 状态](d12/D12-STATUS.md)（[异常桥](d12/d12-unwind-bridge.md)、[guard/new](d12/d12-notes.md)） · [D13 验收](d13/D13-ACCEPTANCE.md) · [D14 状态](d14/D14-STATUS.md) · [D15 状态](d15/D15-STATUS.md)（[细节](d15/d15-notes.md)） · [D16 状态](d16/D16-STATUS.md) · [D17 状态](d17/D17-STATUS.md)
  - D19 / D20 与横向：[D19 状态](d19/D19-STATUS.md) · [D20 状态](d20/D20-STATUS.md) · [CommonCrypto/libresolv/横向状态](horizontal/HORIZONTAL-STATUS.md)（[细节](horizontal/crypto-accel-notes.md)） · [CF 补充（plist/字符集/URL）](cf/cf-extra-notes.md)

## 里程碑总览

| 里程碑 | 标签 / 项目提交 | Darling 提交 | 核心主题与关键成果 |
|---|---|---|---|
| **M0** | `m0` / `a517d7c` | `3f6e63790` | 环境普查、Darling 源码构建、运行时验证、目标框架清点与 `macho_scan.py` v1 |
| **M1** | `m1` / `dc1c179` | `348b873f1` | Office 2016（16.16.27）样本解包、`macho_scan.py` v2、Word/Excel/PowerPoint 静态依赖分析 |
| **M2** | `m2` / `4627ea9` | `5b616fdbc` | 真实 `JavaScriptCore.framework` 构建、CoreText 与 `CFStreamCreateBoundPair`/`CFURL` 符号补齐 |
| **M3** | `m3` / `2f6e07e` | `6aa79ae34` | guest 崩溃采集器与离线符号化、`NSAtom`/tagged pointer、`LaunchServices`、`CFHTTPMessage` 与 `hostcerts` 修复 |
| **M4** | `m4` / `251bd0f` | `3e8d5fc2e` | `login.keychain` 守护进程、`Accelerate vImage`、AppKit 追踪区域递归修复、三应用主窗口点亮与 WebKit 探测 |
| **M4.5** | `m4.5` / `206251d` | `a1a07d17b` | nib `NSColor` UAF 与 `NSGraphicsContext`/`NSCopyObject` 下溢修复、文档打开验证、`opt/darling-slim` 裁剪原型 |
| **M5** | `m5` / `1c7de8c` | `0dce211f1` | 扁平高速测试框架 `tests/run_tests.sh`、`CFCalendar` 与 `fontconfig` 多线程安全修复、标准 `sample.pptx` 替换 |
| **M6** | `m6` / `69b6b74` | `c61c5db21` | X11/XIM 中文 UTF-8 输入修复、真实 `WebKit.framework` 构建接入、`tools/run_office_desktop.sh` 桌面启动器 |
| **M7** | `m7` / `3a88a41` | `efb44cd29` | 微软登录页 WebView 白屏/挂起根治、SVG/XHR 异步渲染验收与空间瘦身收口 |
| **M8** | `m8` / `f9301d2` | `015816b48` | WebKit 缓存 XHR 堆损坏（`MADV_DONTNEED` → `MADV_COLD`）根治、PowerPoint `can't read`（`NSAccessibility` 属性）修复 |
| **M9** | `m9` / `75dcd46` | `43a7be861` | Excel 首启门控定位（`SetupUI_HasAppCompletedFirstRun`）、CoreText 拉丁/中文/数学分层字体回退修复 |
| **M9.5** | `m9.5` / `bba3942` | `59731b90c` | 激活态三应用验收、39 页复杂演示文稿样本性能与交互修复：SSE2 渐变/遮罩与零拷贝图层池（`NSThemeFrame.drawRect` -88.0%）、右键菜单、退出卡死、空白窗格、`-[NSEvent context]`（演讲者视图翻页 `SIGILL`）、`CATextLayer` 翻转页码、`MacWorkspace` 路径查询；`--fast` **57/57 PASS (40.0s)** |
| **M10-A** | `m10-polish` / `1f34612` | `65e61344c` | Office 2016 日常可用性五项清零（含模板库缩略图/标题/按钮文字修复与 `NSOpenPanel validateVisibleColumns`）：字体枚举/描述符哈希缓存、Excel 保存 XML 闭环、PowerPoint 原地 `Cmd+S` 保存 XML 闭环、Word 12/12 退出压测零崩溃；`--fast` **63/63 PASS (34.4s)** |
| **M10-P** | `m10-perf` | `956612bbf` | 渲染/交互/启动性能优化：`O2ColorConversion` LUT + 转换缓存（全窗 **`8.7×`**）、16.16 定点直读双线性缩放（**`2.4×`**）、`x86_64` SSE2 混合（**`9.7×`**）、平滑偏好缓存与单遍纯色字形（**`2.8×`–`3.1×`**）、真实脏区收敛（光标闪烁 **`19.0×`** / 悬停 **`10.6×`** / 输入 **`7.3×`**）+ 事件合并 + opt-in MIT-SHM；暖启动首帧提速 **`8.4%`–`14.7%`**；`--fast` **64/64 PASS (39.9s)** |

## 专项与顶层文档

- [STORAGE.md](STORAGE.md) — 磁盘占用审计、历史前缀清理、WebKit 中间产物回收与 Btrfs 独占空间记录
- [PUBLISH-AUDIT.md](PUBLISH-AUDIT.md) — GitHub 开源发布前安全、合规、隐私扫描与去硬编码审计报告

## 分阶段报告目录

### M0 — 环境基线与静态扫描（[m0/](m0/)）
- [ENVIRONMENT.md](m0/ENVIRONMENT.md) — 宿主环境、内核、文件系统与隔离依赖清点
- [BUILD.md](m0/BUILD.md) — Darling 初始编译与安装记录
- [FRAMEWORK-STATUS.md](m0/FRAMEWORK-STATUS.md) — 目标框架实现度与 stub 状态
- [COMPATIBILITY.md](m0/COMPATIBILITY.md) — Office 兼容性评估方法与后续路线
- [BLOCKERS.md](m0/BLOCKERS.md) — M0 阻塞项与风险清单

### M1 — Office 2016 静态分析（[m1/](m1/)）
- [M1-SAMPLE.md](m1/M1-SAMPLE.md) — Office 2016（16.16.27）合法样本结构与解包记录
- [M1-WORD.md](m1/M1-WORD.md) — Word 静态依赖与首次启动分析
- [M1-EXCEL.md](m1/M1-EXCEL.md) — Excel 静态依赖分析
- [M1-POWERPOINT.md](m1/M1-POWERPOINT.md) — PowerPoint 静态依赖分析
- [M1-BLOCKERS.md](m1/M1-BLOCKERS.md) — M1 缺失符号与阻塞分级
- 数据表：[M1-MISSING-SYMBOLS.tsv](m1/M1-MISSING-SYMBOLS.tsv)、[M1-SHARED-GAPS.tsv](m1/M1-SHARED-GAPS.tsv)

### M2 — JSC 与关键符号补齐（[m2/](m2/)）
- [M2-JSC.md](m2/M2-JSC.md) — `JavaScriptCore.framework` 隔离工具链构建与校验
- [M2-CORETEXT.md](m2/M2-CORETEXT.md) — CoreText 字体枚举与接口补齐
- [M2-RUNTIME.md](m2/M2-RUNTIME.md) — M2 三应用运行时进展
- [M2-PATCHES.md](m2/M2-PATCHES.md) — Darling 补丁汇总
- [M2-BLOCKERS.md](m2/M2-BLOCKERS.md) — M2 遗留问题
- 数据表：[M2-SYMBOL-DIFF.tsv](m2/M2-SYMBOL-DIFF.tsv)（`tests/run_tests.sh --full` 持续刷新）

### M3 — 崩溃采集与启动期修复（[m3/](m3/)）
- [M3-CRASH-HARNESS.md](m3/M3-CRASH-HARNESS.md) — `libm3crash.dylib` 与 `m3_symbolize.py` 崩溃采集与符号化
- [M3-CRASH-ANALYSIS.md](m3/M3-CRASH-ANALYSIS.md) — tagged pointer、`LaunchServices`、`CFHTTPMessage`、`hostcerts` 根因分析
- [M3-RUNTIME.md](m3/M3-RUNTIME.md) — M3 运行时验证与三应用启动结果
- [M3-PATCHES.md](m3/M3-PATCHES.md) — Darling 补丁汇总
- [M3-BLOCKERS.md](m3/M3-BLOCKERS.md) — M3 遗留问题

### M4 — Keychain 与主窗口点亮（[m4/](m4/)）
- [M4-KEYCHAIN.md](m4/M4-KEYCHAIN.md) — `login.keychain` 与守护进程持久化修复
- [M4-MAIN-WINDOW.md](m4/M4-MAIN-WINDOW.md) — AppKit 追踪区域递归修复与三应用主窗口点亮
- [M4-WEBKIT-PROBE.md](m4/M4-WEBKIT-PROBE.md) — Sign In 登录页 WebKit 探测
- [M4-PATCHES.md](m4/M4-PATCHES.md) — Darling 补丁汇总
- [M4-BLOCKERS.md](m4/M4-BLOCKERS.md) — M4 遗留问题

### M4.5 — UAF 修复与精简运行时（[m4.5/](m4.5/)）
- [M4.5-UAF-ANALYSIS.md](m4.5/M4.5-UAF-ANALYSIS.md) — nib `NSColor` UAF 与 `NSCopyObject` 下溢根因与修复
- [M4.5-DOC-RENDERING.md](m4.5/M4.5-DOC-RENDERING.md) — 三应用本地文档打开与渲染观察
- [M4.5-RUNTIME-SLIM.md](m4.5/M4.5-RUNTIME-SLIM.md) — `tools/prune_runtime.py` 与 `opt/darling-slim` 审计
- [M4.5-PATCHES.md](m4.5/M4.5-PATCHES.md) — Darling 补丁汇总
- [M4.5-BLOCKERS.md](m4.5/M4.5-BLOCKERS.md) — M4.5 遗留问题

### M5 — 扁平高速测试框架与偶发崩溃根治（[m5/](m5/)）
- [M5-TEST-SPEEDUP.md](m5/M5-TEST-SPEEDUP.md) — `tests/run_tests.sh` 重构与提速对比
- [M5-CRASH-FIXES.md](m5/M5-CRASH-FIXES.md) — `MsoReleasePDFObj`（`CFCalendar`）与 PowerPoint `si_addr=0x8`（`fontconfig`）多线程竞态修复
- [M5-RUNTIME.md](m5/M5-RUNTIME.md) — 标准 `sample.pptx` 与精简运行时验证
- [M5-PATCHES.md](m5/M5-PATCHES.md) — Darling 补丁汇总
- [M5-BLOCKERS.md](m5/M5-BLOCKERS.md) — M5 遗留问题

### M6 — XIM 中文输入与真实 WebKit（[m6/](m6/)）
- [M6-XIM-INPUT.md](m6/M6-XIM-INPUT.md) — Cocotron X11/XIM UTF-8 中文输入修复
- [M6-SIGNIN-WEBKIT.md](m6/M6-SIGNIN-WEBKIT.md) — 真实 `WebKit.framework` 构建与登录页加载
- [M6-DESKTOP.md](m6/M6-DESKTOP.md) — `tools/run_office_desktop.sh` KDE Plasma 实机桌面启动
- [M6-PATCHES.md](m6/M6-PATCHES.md) — Darling 补丁汇总
- [M6-BLOCKERS.md](m6/M6-BLOCKERS.md) — M6 遗留问题

### M7 — 登录页 WebView 白屏与挂起根治（[m7/](m7/)）
- [M7-SIGNIN-RENDER.md](m7/M7-SIGNIN-RENDER.md) — 登录页白屏/挂起根因、修复与渲染截图结论
- [M7-PATCHES.md](m7/M7-PATCHES.md) — Darling 补丁汇总
- [M7-BLOCKERS.md](m7/M7-BLOCKERS.md) — M7 遗留问题

### M8 — 堆损坏根治与 PowerPoint 文件解析打通（[m8/](m8/)）
- [M8-HEAP-FIX.md](m8/M8-HEAP-FIX.md) — WebKit 缓存 XHR tiny 堆损坏根治（macOS `MADV_DONTNEED` → Linux `MADV_COLD`）
- [M8-PPT-READ.md](m8/M8-PPT-READ.md) — PowerPoint `can't read` 根治（`NSAccessibility` 方向与单位属性）
- [M8-RUNTIME.md](m8/M8-RUNTIME.md) — 回归验证、精简同步与 Word/Excel 字体审计
- [M8-PATCHES.md](m8/M8-PATCHES.md) — Darling 补丁汇总
- [M8-BLOCKERS.md](m8/M8-BLOCKERS.md) — M8 遗留问题

### M9 — Excel 打开链路定位与 CoreText 字体回退（[m9/](m9/)）
- [M9-EXCEL-OPEN.md](m9/M9-EXCEL-OPEN.md) — Excel `Code=3072` 首启门控（`SetupUI_HasAppCompletedFirstRun`）排查
- [M9-FONT-FALLBACK.md](m9/M9-FONT-FALLBACK.md) — `O2Font_freetype.m` 拉丁/中文/数学分层字体回退修复
- [M9-RUNTIME.md](m9/M9-RUNTIME.md) — M9 `--fast`/`--full` 回归、精简同步与空间复核
- [M9-PATCHES.md](m9/M9-PATCHES.md) — Darling 与项目仓库补丁汇总
- [M9-BLOCKERS.md](m9/M9-BLOCKERS.md) — M9 遗留问题与合规边界

### M9.5 — Office 2016 激活态全功能验收（[m9.5/](m9.5/)）
- [M9.5-ACTIVATED-VERIFICATION.md](m9.5/M9.5-ACTIVATED-VERIFICATION.md) — 三应用激活态渲染、Word `.docx` 保存 XML 校验、39 页复杂演示文稿样本性能对比、演讲者视图与实机修复验收、`--fast` 57/57 回归与空间复核
- [M9.5-PATCHES.md](m9.5/M9.5-PATCHES.md) — M9.5 全量 Darling/项目补丁明细（至 `59731b90c` / `58315d8`）与 7 组件 SHA-256 校验
- [M9.5-BLOCKERS.md](m9.5/M9.5-BLOCKERS.md) — 已关闭缺陷与待 M10 解决的真实遗留项（无响应挂起待复现、`dwrite10` 首次点击顿挫、Word `0x...391`、Excel 恢复弹窗、PowerPoint `(Read-Only)`）

### M10-A — 日常可用性打磨与遗留缺陷清零（[m10-polish/](m10-polish/)）
- [M10A-POLISH-SUMMARY.md](m10-polish/M10A-POLISH-SUMMARY.md) — 五项缺陷根因与修复总结、`dwrite10` 前后耗时表、Excel/PowerPoint 保存 XML 校验、Word 12/12 压测、Btrfs 空间与 `--fast` 62/62 回归
- [M10A-PATCHES.md](m10-polish/M10A-PATCHES.md) — M10-A Darling/子模块补丁（`fd09f1c2c`）与 8 个变更组件 SHA-256 校验表
- [M10A-BLOCKERS.md](m10-polish/M10A-BLOCKERS.md) — 已关闭缺陷与后续观察项（rootless `0444` 语义、PowerPoint 文件变更提示等）

### M10-P — 渲染、交互与启动性能优化（[m10-perf/](m10-perf/)）
- [M10P-PROFILE.md](m10-perf/M10P-PROFILE.md) — 优化前基线微基准、三应用暖启动耗时与 `ITIMER_PROF` 前 5 大热点剖析
- [M10P-BENCHMARK.md](m10-perf/M10P-BENCHMARK.md) — 四项优化前后量化对比表、MIT-SHM 实测说明、像素一致性与视觉回归验收、`--fast` 64/64 回归
- [M10P-PATCHES.md](m10-perf/M10P-PATCHES.md) — M10-P 四项独立 `cocotron` 提交（`956612bbf`）与 7 组件 SHA-256 校验表
