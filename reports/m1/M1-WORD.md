# M1-WORD.md — Microsoft Word 16.16.27 静态依赖与首次启动

> 样本：`samples/office2016/installed/Applications/Microsoft Word.app`（静态重建自 Office 2016 16.16.20101200 PKG）
> 扫描日志：`logs/m1/20-scan-word.{json,tsv,tsv-libs}`、`logs/m1/20-scan-word.txt`
> 分析聚合：`logs/m1/50-m1-analysis.json`、`logs/m1/51-m1-analysis-summary.txt`
> 首次启动日志：`logs/m1/43-word-launch-1.txt`、`logs/m1/45-word-launch-2-prefix-dyld.txt`、`logs/m1/45-word-windows-after.txt`（Xvfb）

## 1. Bundle 与二进制元数据

| 项目 | 值 |
|---|---|
| CFBundleIdentifier | `com.microsoft.Word` |
| CFBundleName / 版本 | Word / 16.16.27（build 16.16.20101200） |
| LSMinimumSystemVersion | 10.10 |
| 主程序 | `Contents/MacOS/Microsoft Word`，39,051,040 B |
| 主程序架构 / minOS / SDK | x86_64 / 10.10 / 10.13（`LC_VERSION_MIN_MACOSX`） |
| two-level namespace | True |
| Mach-O 文件/slice | 201 个文件，201 个 x86_64 slice（fat=0；解析失败=0；unsupported=0） |
| minOS/SDK 分布 | 198×10.10/10.13；1×10.9/10.13；1×10.10/10.12；1×10.10/10.11 |
| 顶层自带 Frameworks | 66 个 `.framework` + 1 个 dylib（`mbupdx2009.dylib`） |

## 2. 依赖统计（x86_64）

| 指标 | 数值 | 说明 |
|---|---:|---|
| Mach-O 文件数 | 201 | 全部 x86_64；0 解析失败 |
| 启动相关文件（`main_executable`+`reachable_from_main`） | 67 | 主程序 + 66 个通过加载链可达的文件 |
| 可选/非启动文件（插件、helper、嵌套 app、不可达库） | 134 | `plugin_or_bundle_unreachable` 122、`bundled_dylib_unreachable` 5、`nested_app_executable` 5、`nested_app_dependency` 2 |
| 直接依赖数 | 69 | 主程序 LC_LOAD_DYLIB/LC_LOAD_WEAK_DYLIB/LC_REEXPORT_DYLIB（含 1 个弱依赖） |
| 递归依赖数 | 249 | 沿解析后的加载链闭包（含系统库的递归依赖） |
| 自带 Frameworks（已链接） | 65 个 framework（另有 dylib；安装目录共 66 framework + 1 dylib） | 扫描到的 bundle 依赖；全部解析成功，`unresolved_dependencies=0` |
| Darling 已提供 Frameworks | 39 个（distinct system framework） | `opt/darling/libexec/darling` x86_64 |
| 缺失 Framework | **1**：`JavaScriptCore.framework`（`/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore`） | 也是唯一缺失系统库 |
| 缺失强引用符号（按引用次数） | **169**（176 总缺失引用中） | distinct (library,symbol) 140；启动相关 134 refs / 125 items，可选 42 refs / 15 optional-only items |
| 缺失弱引用符号（按引用次数） | **7** | 见 §4 |
| 已导出但为 stub 的导入符号引用 | **117**（84 distinct symbols；startup 92，optional 25） | 来自 10 个 stub framework，见 §5 |
| 已知调用即 abort 的导入符号引用 | **3**（1 distinct symbol；startup 3，optional 0） | `_CTFontManagerCopyAvailablePostScriptNames`，见 §6 |

### 缺失强引用符号（按框架，Word）

数据来自 `logs/m1/50-m1-analysis.json` 与 `reports/M1-MISSING-SYMBOLS.tsv`（`refs` 为符号引用次数；`startup_refs` 为启动相关文件中的引用次数）：

| 框架 | refs | strong | weak | startup_refs | distinct symbols |
|---|---:|---:|---:|---:|---:|
| JavaScriptCore | 83 | 83 | 0 | 51 | 57 |
| AddressBook | 30 | 30 | 0 | 30 | 30 |
| QuartzCore | 14 | 14 | 0 | 14 | 14 |
| CoreServices | 13 | 13 | 0 | 12 | 8 |
| Accelerate | 7 | 7 | 0 | 7 | 5 |
| CoreGraphics | 6 | 6 | 0 | 5 | 6 |
| `/usr/lib/libSystem.B.dylib` | 4 | 4 | 0 | 3 | 2 (`_fegetexceptflag`, `_isnan`) |
| WebKit | 4 | 4 | 0 | 1 | 4 |
| CoreFoundation | 4 | 3 | 1 | 4 | 3 |
| Metal | 4 | 0 | 4 | 0 | 4 |
| `@rpath/OLE.framework/Versions/A/OLE` | 2 | 0 | 2 | 2 | 2 |
| CFNetwork | 2 | 2 | 0 | 2 | 2 |
| AppKit | 2 | 2 | 0 | 2 | 2 (`_NSSpeechStatusProperty`, `_NSSpeechStatusOutputPaused`) |
| SystemConfiguration | 1 | 1 | 0 | 1 | 1 (`_SCDynamicStoreCopyMultiple`) |
| **合计** | **176** | **169** | **7** | **134** | **140** |

### 缺失弱引用符号（7 refs）

| 框架 | 符号 | refs | startup/optional | 说明 |
|---|---|---:|---|---|
| CoreFoundation | `_kCFURLVolumeIsEncryptedKey` | 1 | 1/0 | weak import，缺失时解析为 NULL |
| Metal | `_OBJC_CLASS_$_MTLArrayType` | 1 | 0/1 | msospectre helper（optional） |
| Metal | `_OBJC_CLASS_$_MTLAttributeDescriptor` | 1 | 0/1 | 同上 |
| Metal | `_OBJC_CLASS_$_MTLBufferLayoutDescriptor` | 1 | 0/1 | 同上 |
| Metal | `_OBJC_CLASS_$_MTLStageInputOutputDescriptor` | 1 | 0/1 | 同上 |
| `@rpath/OLE.framework/Versions/A/OLE` | `_CleanROTForApartment` | 1 | 1/0 | bundle 内弱引用，COMBase 使用 |
| `@rpath/OLE.framework/Versions/A/OLE` | `_DragDropSetFDT` | 1 | 1/0 | bundle 内弱引用，COMBase 使用 |

> 完整逐符号/调用方/用户列表见 `reports/M1-MISSING-SYMBOLS.tsv` 中 `app=word` 的 140 行，
> 以及 `logs/m1/20-scan-word.tsv` 的 `import`/`missing` 记录。

## 3. 主程序启动依赖 vs 可选插件依赖

扫描器以 `Info.plist` 的 `CFBundleExecutable` 为根，沿解析后的 `LC_LOAD_DYLIB`/`LC_LOAD_WEAK_DYLIB`/
`LC_REEXPORT_DYLIB` 等构建加载链，将可达文件标记为启动相关；其余标记为可选：

- **启动相关（67 文件）**：主程序 `Microsoft Word` + 66 个可达文件；缺失引用 134 次（strong+weak）。
- **可选（134 文件）**：122 个 plugin/bundle（`Contents/Plugins`、proofing tools 等）、5 个 bundled dylib、
  5 个嵌套 app 可执行文件（如 `SharedSupport/Open XML for Excel.app`、`Office365ServiceV2.app` 等）、
  2 个 nested app 依赖；缺失引用 42 次（主要来自 AddressBook、WebKit、Metal、嵌套 helper 的 JavaScriptCore 等）。

注意：`JavaScriptCore` 在 Word 中 83 次引用：51 次来自启动链（`mso40ui.framework`），32 次来自嵌套 helper
`Open XML for Excel.app`（optional）。

## 4. 首次启动（独立 dprefix-m1 + X11）

### 环境与命令

- DPREFIX：`/home/mf/MSOffice4Linux/dprefix-m1`（新建；与 M0 的 `dprefix-m0` 隔离）
- 模式：`DARLING_ROOTLESS=1`，`DARLING_DISABLE_PTRAUTH=1`
- 显示：Xvfb `:99`（1280x800x24）+ `DISPLAY=:99` + `DARLING_APPKIT_BACKEND=x11`（沿用 M0 验证成功的 X11 后端）
- 部署：将 `installed/Applications/Microsoft Word.app` 复制到 `dprefix-m1/Applications/`；
  将 `Office16_all_licensing` 的 `Library/PrivilegedHelperTools/com.microsoft.office.licensingV2.helper` 与
  `Library/LaunchDaemons/...plist` 原样复制到 `dprefix-m1/Library/`（未执行、未修改授权/激活）。
- 测试条件：无登录账户、无外部文档参数；仅启动主程序（`/Applications/Microsoft Word.app/Contents/MacOS/Microsoft Word`）。
- 首次（从 `/Volumes/SystemRoot/.../Microsoft Word.app` 路径）与第二次（从 `/Applications/...` 路径）结果一致；
  第二次加 `DYLD_PRINT_LIBRARIES=1` 统计已加载动态库。

### 结果（运行时确证）

| 项目 | 结果 | 证据 |
|---|---|---|
| 退出码/信号 | **134**（128+SIGABRT；进程在 dyld 阶段 `abort_with_payload`） | `logs/m1/45-word-launch-2-prefix-dyld.txt` 末行 `word_launch2_rc=134` |
| stdout | 无应用输出（未进入 main/Objective-C 运行时） | 同上 |
| stderr / dyld 错误 | `dyld: Library not loaded: /System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore`<br>`  Referenced from: /Applications/Microsoft Word.app/Contents/Frameworks/mso40ui.framework/Versions/A/mso40ui`<br>`  Reason: image not found`<br>`abort_with_payload: reason: dyld: No shared cache present` | `logs/m1/45-word-launch-2-prefix-dyld.txt`；另见 `logs/m1/43-word-launch-1.txt` |
| **第一个致命错误** | 缺少系统框架 `JavaScriptCore.framework`（由 `mso40ui.framework` 强依赖） | 同上 |
| Objective-C 异常 | 无（尚未执行到 ObjC runtime；无 `uncaught exception`） | 同上 |
| 崩溃调用栈 | 无应用栈：失败发生在 dyld 的依赖加载阶段（`abort_with_payload`），无 lldb 回栈可用 | 同上 |
| 已加载动态库 | 在失败前成功加载 **203** 个镜像（含主程序、Word 自带 frameworks、系统框架与 `/usr/lib`/`/usr/lib/system` 库）；完整列表见日志 `dyld: loaded:` 行 | `logs/m1/45-word-launch-2-prefix-dyld.txt` |
| 窗口映射 | **未创建窗口**（Xvfb `:99` 顶层 children=0） | `logs/m1/45-word-windows-after.txt` |

### 失败根因归类

- 这是 **Darling 安装镜像缺少系统框架**导致的兼容性/组件缺失问题，**不是 Office 安装包部署不完整**：
  - `JavaScriptCore.framework` 属于 macOS 系统框架 `/System/Library/Frameworks`，不是 Office 安装包内容；
  - Word.app 自身 66 个顶层 framework + dylib 全部就位，扫描 `unresolved_dependencies=0`，所有对象引用均解析成功；
  - M0 的 Darling 构建使用 `-DCOMPONENTS=cli,gui_stubs`，未启用 `jsc`/`webkit` 组件，因此没有安装
    `JavaScriptCore.framework`（见 `FRAMEWORK-STATUS.md`、`BUILD.md`）。
- 失败发生在 dyld 加载 `mso40ui.framework` 时；Word 主程序直接依赖 `mso40ui`（`@rpath`），
  `mso40ui` 的 LC_LOAD_DYLIB 包含 `/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore`（strong）。
- 进程在进入 `main`/ObjC 运行前终止，因此后续 API/窗口问题本轮尚不可观察。

## 5. 已导出但为 stub 的符号（Word 导入）

Darling 中存在对应 framework 且导出该符号，但 framework 源码为 `DarlingStubForwarding` 转发桩（运行时不提供真实实现）；
统计口径为导入引用次数与 distinct 符号数（完整用户列表见 `logs/m1/20-scan-word.json`）：

| Stub 框架 | 导入 refs | distinct symbols | startup refs | 主要调用方 |
|---|---:|---:|---:|---|
| WebKit（M0 stub 安装） | 45 | 29 | 27 | ADAL、ADAL251、OfficeArt、mso40ui、mso99、OsfWebHost 等 |
| AddressBook | 27 | 25 | 27 | OfficeAddressBook、mso99 |
| AVFoundation | 23 | 14 | 23 | CocoaUI、OfficeArt、Microsoft Word |
| SecurityInterface | 8 | 3 | 4 | ADAL、ADAL251、OutlookCore、osf 等 |
| CoreLocation | 4 | 4 | 4 | mso40ui |
| Quartz | 4 | 3 | 1 | Microsoft Word（optional/启动各一部分） |
| StoreKit | 3 | 3 | 3 | mso99 |
| AVKit | 1 | 1 | 1 | OfficeArt |
| CoreWLAN | 1 | 1 | 1 | SkypeForBusiness |
| QuickLook | 1 | 1 | 1 | mso99 |
| **合计** | **117** | **84** | **92** | optional 25 refs |

## 6. 已知调用即 abort 的符号（Word 导入）

| 符号 | 框架 | 实现 | 导入方（调用方） | refs | startup |
|---|---|---|---|---:|---:|
| `_CTFontManagerCopyAvailablePostScriptNames` | CoreText | `src/external/cocotron/CoreText/CTNotImplemented.c`：打印 `CoreText: ... is not implemented` 后 `abort()` | `MicrosoftFontLibrary.framework`、`mso40ui.framework`、`mso99.framework` | 3 | 3 |

> 注意：该符号在 Darling 中存在导出（因此不是“缺失符号”），但一旦被调用将直接 abort。
> 本次启动在 dyld 阶段被 JavaScriptCore 阻断，尚未执行到该调用，是否在启动路径实际调用 ⏳ 待实测。

## 7. 三个应用共同缺失项中的 Word 部分

`reports/M1-SHARED-GAPS.tsv` 记录三应用共同缺失/共同 stub/共同 abort 项（共 213 行）：
- 共同缺失库 1：`JavaScriptCore.framework`（Word 83 refs / 51 startup）
- 共同缺失符号项 135（strong 129 + weak 6）：JavaScriptCore 57、AddressBook 30、QuartzCore 14、CoreGraphics 6、
  CoreServices 6、Accelerate 5、WebKit 4、CFNetwork 2、CoreFoundation 2、libSystem 2、SystemConfiguration 1、
  Metal weak 4、OLE weak 2
- 共同 stub 导出符号 76（WebKit 29、AddressBook 25、AVFoundation 9、CoreLocation 4、SecurityInterface 3、
  StoreKit 3、AVKit 1、CoreWLAN 1、QuickLook 1）
- 共同 abort 符号 1：CoreText `_CTFontManagerCopyAvailablePostScriptNames`

## 8. 结论与下一步

- 静态依赖面：除 `JavaScriptCore.framework` 外，Word 所需系统框架在 Darling 中均存在；自带 66 framework/dylib
  全部解析成功；导入符号 56,561/56,737 满足（缺 169 strong refs / 7 weak refs）。
- 运行时确证：首个（也是当前唯一观察到的）致命错误为缺少 `JavaScriptCore.framework`（P0），
  导致 dyld 中止、未创建窗口。要观察下一层阻塞，需要先由 Darling 提供 JavaScriptCore（或完成 jsc 组件构建/安装），
  然后重新启动 Word；本轮按 M1 约束未构建真实 WebKit/JSC 与 Swift 工具链。
- 下一层静态预测（⏳ 待实测）：`mso40ui`/`mso99`/`MicrosoftFontLibrary` 引用的 CoreText
  `CTFontManagerCopyAvailablePostScriptNames`（abort-on-call）；Oimg 加载时 QuartzCore 缺失 14 个 CoreImage 常量；
  AddressBook 缺失 30 个符号；CoreServices/CoreGraphics/Accelerate/CFNetwork 缺失符号；10 个 stub framework
  的 117 次导入（92 次 startup）。详见 `M1-BLOCKERS.md`。
