# M1-BLOCKERS.md — Office 2016 兼容性阻塞项分级

> 判据：**运行时确证** = 本轮在 `dprefix-m1` 实际运行 Word 观察到；**静态推测** = 由 Mach-O 依赖/符号对照 Darling
> 安装树与源码目录分析得出，尚未运行到该路径。
> 逐符号完整清单：`reports/M1-MISSING-SYMBOLS.tsv`、`reports/M1-SHARED-GAPS.tsv`、`logs/m1/20/21/22-scan-*.json`。
> 样本：Word / Excel / PowerPoint 16.16.27（见 `M1-SAMPLE.md`）；Darling：`9d3e7fc3`（M0 安装，`COMPONENTS=cli,gui_stubs`）。

## 0. 分级定义

| 级别 | 定义 |
|---|---|
| P0 | 阻止动态链接或进程初始化（dyld/Loader 阶段直接失败） |
| P1 | 阻止主窗口创建（启动/初始化路径调用失败、崩溃或关键机制不可用） |
| P2 | 阻止基础文档编辑（打开/编辑/保存/基本渲染所需能力缺失） |
| P3 | 影响排版、打印、动画等高级功能 |
| P4 | 非核心功能（辅助组件、可选插件、外设/系统集成、帮助、诊断等） |

## 1. 总计

| 级别 | 运行时确证项 | 静态推测项（组） | 代表符号/框架 |
|---|---:|---:|---|
| P0 | 1 | 1（同根因，Excel/PowerPoint） | `JavaScriptCore.framework` 缺失（57 个 JS C API 符号） |
| P1 | 0（被 P0 阻断，未观察到） | 6 组 | CoreText abort-on-call、QuartzCore CI 常量、CoreServices/CoreFoundation/libSystem 缺失符号、stub 框架启动引用、PowerPoint 媒体常量 |
| P2 | 0 | 2 组 | AddressBook 30 符号、Accelerate vImage 5 符号 |
| P3 | 0 | 5 组 | CoreGraphics PDF/print/display、CoreText NSFontCollection、WebKit、SystemConfiguration、stub 功能面 |
| P4 | 0 | 8 组 | AppKit 语音、CFNetwork 诊断、Metal/OLE weak、SecurityInterface/StoreKit/CoreLocation/CoreWLAN/AVKit/QuickLook/QTKit、Excel weak MsgrLibClient |

共享缺失项（三应用共同）：缺失库 1、共同缺失符号 135（strong 129 / weak 6）、共同 stub 导出符号 76、共同 abort 符号 1；见 `reports/M1-SHARED-GAPS.tsv`。

---

## 2. 运行时确证

### P0-R1 — 缺失系统框架 `JavaScriptCore.framework`（阻止动态链接/进程初始化）

| 字段 | 内容 |
|---|---|
| 符号 | 57 个 JavaScriptCore C API（完整列表见附录 A.1），如 `_JSClassCreate`、`_JSContextGetGlobalContext`、`_JSContextGetGlobalObject`、`_JSEvaluateScript`、`_JSGlobalContextCreateInGroup`、`_JSObjectCallAsFunction`、`_JSValueToStringCopy`、`_kJSClassDefinitionEmpty` |
| 所属框架 | `/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore`（Darling 安装树中**不存在**） |
| 调用方 | Word：`Contents/Frameworks/mso40ui.framework/Versions/A/mso40ui`（主程序直接 `@rpath` 加载；51 refs startup）；`SharedSupport/Open XML for Excel.app/Contents/MacOS/Open XML for Excel`（32 refs，optional/nested helper）。Excel：`mso40ui` + `Microsoft Excel`（83 refs 全部 startup）。PowerPoint：`mso40ui`（51 refs startup）+ `Open XML for Excel`（32 optional） |
| 证据 | 运行时确证（Word）：`logs/m1/45-word-launch-2-prefix-dyld.txt`：加载 203 个镜像后输出<br>`dyld: Library not loaded: /System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore`<br>`  Referenced from: /Applications/Microsoft Word.app/Contents/Frameworks/mso40ui.framework/Versions/A/mso40ui`<br>`  Reason: image not found`<br>`abort_with_payload: reason: dyld: No shared cache present`<br>退出码 134；无窗口（`logs/m1/45-word-windows-after.txt`）。静态：`logs/m1/20/21/22-scan-*.json` 均列此库为唯一 missing 系统库 |
| 当前实现 | M0 构建 `-DCOMPONENTS=cli,gui_stubs`，未启用 `jsc`/`webkit` 组件，Darling 安装树没有 `JavaScriptCore.framework`（源码在 `upstream/darling/src/external/WebKit`；真实 WebKit/JSC 构建需 `ruby`+erb、`perl`、`gperf`、`unifdef`，当前系统缺 ruby/gperf/unifdef）。不是 Office 安装包缺失：Word 自带 66 个 framework 全部解析成功，`unresolved_dependencies=0` |
| 建议修复方向 | 在 M1.5/M2 先启用并构建 `jsc` 组件（JavaScriptCore）并安装到 Darling（不要求本次构建真实 WebKit）；补齐构建工具链（ruby/erb、gperf、unifdef，本地或用户态安装），确认 `opt/darling/libexec/darling/System/Library/Frameworks/JavaScriptCore.framework` 存在后重启 Word 观察下一层阻塞。禁止用空 stub 冒充 JSC（会违反“不以空实现冒充功能完成”的约束） |

**静态补充（P0-S1）**：Excel 与 PowerPoint 均以 `mso40ui.framework` 强依赖同一 `JavaScriptCore.framework`；
扫描到的引用数均为 83，预计与 Word 相同在 dyld 阶段中止（⚠️ 尚未单独运行确证）。

---

## 3. 静态推测阻塞项（P1）

> 以下均在 Word 被 P0 阻断前尚未执行到；按启动链/调用方静态归级，需在 JSC 提供后按实际启动顺序验证。

### P1-S1 — CoreText 导出但调用即 `abort()` 的符号

| 字段 | 内容 |
|---|---|
| 符号 | `_CTFontManagerCopyAvailablePostScriptNames`（1 个；distinct） |
| 所属框架 | CoreText（`/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText`） |
| 调用方 | `MicrosoftFontLibrary.framework`、`mso40ui.framework`、`mso99.framework`（三应用均相同；每应用 3 refs，全部 startup） |
| 证据 | 源码 `src/external/cocotron/CoreText/CTNotImplemented.c`：`NOT_IMPLEMENTED(CTFontManagerCopyAvailablePostScriptNames)`，宏展开为 `fprintf(stderr, "... is not implemented")` + `abort()`；`logs/m1/30-darling-symbol-catalog.tsv` 标记为 abort |
| 当前实现 | Darling 导出该符号，但符号实现是 abort-on-call 占位（不是缺失符号，dyld 可通过） |
| 建议修复方向 | 在 CoreText 用现有 `CTFontManagerCopyAvailableFontFamilyNames`/FreeType 字体枚举实现该函数返回 CFArray；或先加受控错误返回避免 abort（需符合 Darling AGENTS 的通用行为，不针对 Office 特判）。随后观察启动/字体枚举是否触发 |

### P1-S2 — QuartzCore 缺失 14 个 CoreImage 常量（Oimg 启动依赖）

| 字段 | 内容 |
|---|---|
| 符号 | `_kCIApplyOptionExtent`, `_kCIApplyOptionUserInfo`, `_kCIAttributeIdentity`, `_kCIAttributeTypeCount`, `_kCIAttributeTypeGradient`, `_kCIAttributeTypeInteger`, `_kCIAttributeTypeOpaqueColor`, `_kCICategoryColorAdjustment`, `_kCISamplerFilterLinear`, `_kCISamplerFilterMode`, `_kCISamplerFilterNearest`, `_kCISamplerWrapBlack`, `_kCISamplerWrapClamp`, `_kCISamplerWrapMode` |
| 所属框架 | QuartzCore（重导出 CoreImage） |
| 调用方 | `Contents/Frameworks/Oimg.framework/Versions/A/Oimg`（三应用均有 14 refs；全部标记为 startup 可达；Word 的 203 个已加载库中尚无 Oimg，说明它在 `mso40ui` 之后才加载） |
| 证据 | `logs/m1/20/21/22-scan-*.json`：QuartzCore 状态 `incomplete`，14 个缺失 strong；DarlingIndex 检查 QuartzCore 导出不含这些符号；`logs/m1/45-word-launch-2-prefix-dyld.txt` 中 Oimg 未出现（在 JSC 失败点之后） |
| 当前实现 | Darling 构建的 QuartzCore 重导出 CoreImage（有效导出 2782），但 CoreImage 未导出/未定义这些常量（静态对照缺失） |
| 建议修复方向 | 在 CoreImage 源码（`src/frameworks/CoreImage`）补齐/导出这些公开常量（与 Apple CoreImage 头文件常量名/类型一致），确认 QuartzCore 重导出可见；在 JSC 可用后确认 Oimg 加载是否会因这些数据符号触发 dyld 绑定错误 |

### P1-S3 — Stub 框架的“已导出但为 stub”符号被启动链导入

| 字段 | 内容 |
|---|---|
| 符号 | 各应用 startup 导入的 stub 符号：Word 92 refs / 84 distinct；Excel 56 refs / 76 distinct；PowerPoint 101 refs / 110 distinct。框架：WebKit、AddressBook、AVFoundation、SecurityInterface、CoreLocation、Quartz、StoreKit、AVKit、CoreWLAN、QuickLook、QTKit |
| 所属框架 | 上述 11 个 M0 安装为 `DarlingStubForwarding` 的框架（源码 `src/frameworks/<Name>`，stub 文件比例 75%–99%；WebKit 为 168 个 stub 源文件） |
| 调用方 | Word：WebKit（ADAL/ADAL251/OfficeArt/mso40ui/mso99/OsfWebHost）、AddressBook（OfficeAddressBook/mso99）、AVFoundation（CocoaUI/OfficeArt/Microsoft Word）、SecurityInterface、CoreLocation（mso40ui）、Quartz（Microsoft Word）、StoreKit（mso99）、AVKit（OfficeArt）、CoreWLAN（SkypeForBusiness）、QuickLook（mso99）。Excel/PowerPoint 类似（PowerPoint AVFoundation 42 distinct / 56 refs 为最大项） |
| 证据 | `logs/m1/30-darling-symbol-catalog.json`（stub_frameworks 比例与源目录）；`logs/m1/50-m1-analysis.json` 各 app `stub_export_by_framework`、`stub_export_refs`；Word 启动日志显示这些 stub framework 已被 dyld 成功加载（`dyld: loaded:` 含 AVFoundation/WebKit/CoreLocation/AddressBook 等），说明加载不失败，但方法调用由 `DarlingStubForwarding` 返回零值/nil 或空转发 |
| 当前实现 | 仅提供转发桩（`forwardInvocation:` → `DarlingStubForwardInvocation`），无真实实现；不是缺失符号，dyld 不会报错 |
| 建议修复方向 | 按启动/编辑路径实际调用逐个补真实 API（优先 AVFoundation、WebKit 之外的核心 UI 依赖；WebKit 真实构建需先补工具链）；对确实需要的框架（如 AVFoundation/AddressBook）优先实现最小真实方法集合，避免用空实现冒充完成。运行时应记录 stub 调用日志（如 `STUB_VERBOSE`）以定位 |

### P1-S4 — CoreServices 缺失 8 个强符号（AE / TEC / CSIdentity）

| 字段 | 内容 |
|---|---|
| 符号 | `_AEObjectInit`, `_CSIdentityGetUUID`, `_CSIdentityQueryCopyResults`, `_CSIdentityQueryCreateForCurrentUser`, `_CSIdentityQueryExecute`, `_TECCountAvailableSniffers`, `_TECGetAvailableSniffers`, `_TECGetTextEncodingInternetName` |
| 所属框架 | CoreServices（及其子框架 AE / CarbonCore / OSServices） |
| 调用方 | `Microsoft Word` / `Microsoft Excel` / `Microsoft PowerPoint`（`_AEObjectInit`、TEC 接口）、`WinCrypto.framework`（CSIdentity 4 个，Word/Excel 启动）、`OutlookCore.framework`（`_TECGetTextEncodingInternetName`）、`mbupdx2009.dylib`（`_AEObjectInit`） |
| 证据 | `logs/m1/50-m1-analysis.json`：Word CoreServices 13 refs/8 distinct（12 startup），Excel 10 refs/6 distinct（9 startup），PPT 11 refs/6 distinct（9 startup）；DarlingIndex 对照 `src/frameworks/CoreServices` 导出不含这些符号 |
| 当前实现 | CoreServices 为 umbrella + 9 子框架实现；AE/OSServices/CarbonCore 有部分实现，未实现上述 API |
| 建议修复方向 | 优先核对 AE 初始化 `AEObjectInit`（Word/Excel/PPT 启动路径）与 TEC 字符编码 API；CSIdentity 可由账号/安全域框架补最小实现或确认调用路径是否延迟到账号功能；CSIdentity 相关属于非核心身份查询，可放 P3/P4。实现后回归 Word 启动 |

### P1-S5 — CoreFoundation 缺失 3 个符号（CFStream / 文件书签 / 弱常量）

| 字段 | 内容 |
|---|---|
| 符号 | `_CFStreamCreateBoundPair`（strong）、`_CFURLCreateBookmarkDataFromAliasRecord`（strong）、`_kCFURLVolumeIsEncryptedKey`（weak） |
| 所属框架 | CoreFoundation |
| 调用方 | `mbukernel.framework`、`mso99.framework`、`OutlookCore.framework`、`Microsoft Word`（`_CFURLCreateBookmarkDataFromAliasRecord` / `_kCFURLVolumeIsEncryptedKey`）、`Microsoft Excel`/`PowerPoint` |
| 证据 | Word 4 refs（CoreFoundation start 4，其中 weak 1）；Excel 3 refs；PPT 3 refs；`logs/m1/20/21/22-scan-*.json` 与 `reports/M1-MISSING-SYMBOLS.tsv` |
| 当前实现 | `src/external/corefoundation`（CF-1153.18）未导出这些较新/别名相关符号 |
| 建议修复方向 | 在 CoreFoundation 补 `CFStreamCreateBoundPair`（CFStream 已有基础）与 AliasRecord 书签转换；`_kCFURLVolumeIsEncryptedKey` 为 weak 常量，可返回合理 CFStringRef 常量。优先验证 Word 文件打开/路径 API 是否触发 |

### P1-S6 — libSystem 缺失 2 个强符号（`_isnan` / `_fegetexceptflag`）

| 字段 | 内容 |
|---|---|
| 符号 | `_isnan`, `_fegetexceptflag` |
| 所属框架 | `/usr/lib/libSystem.B.dylib` |
| 调用方 | `CocoaUI.framework`、`Visual Basic for Applications.framework`、`mso99.framework`、`msospectre.framework`（optional）、Excel/PowerPoint 对应框架 |
| 证据 | 三应用均 4 refs/2 distinct（startup 3/optional 1）；DarlingIndex 检查 libSystem 有效导出不含 `_isnan`/`_fegetexceptflag`（Darling libSystem 重导出的 `libsystem_m` 仅见 `___isnan`/`___isnand`/`___isnanf`，未导出旧符号 `_isnan`） |
| 当前实现 | libSystem.B 重导出列表不含旧式 `_isnan`/`_fegetexceptflag` |
| 建议修复方向 | 在 libSystem 或重导出 libsystem_m 补 `_isnan`、`_fegetexceptflag` 兼容符号（注意符号别名/ABI），验证 VBA/CocoaUI 初始化调用 |

### P1-S7 — PowerPoint 启动期媒体/文本标记常量缺失（CoreMedia 33 + AVFoundation 4）

| 字段 | 内容 |
|---|---|
| 符号 | CoreMedia：`_kCMTextMarkupAlignmentType_{Start,Middle,End,Left,Right}`, `_kCMTextVerticalLayout_{LeftToRight,RightToLeft}`, `_kCMTextMarkupAttribute_*` 共 24 个等（完整 33 个见附录 A.2）；AVFoundation：`_AVMediaCharacteristicContainsOnlyForcedSubtitles`, `_AVMediaCharacteristicLegible`, `_AVMediaTypeClosedCaption`, `_AVMediaTypeSubtitle` |
| 所属框架 | CoreMedia（33 strong）、AVFoundation（4 strong；AVFoundation 同时为 stub 框架） |
| 调用方 | `Microsoft PowerPoint` 主程序（CoreMedia 33 refs 全部 startup；AVFoundation 4 refs startup）；AVFoundation 另被 `CocoaUI`/`OfficeArt`/`Microsoft PowerPoint` 导入 56 refs（42 distinct，全部 stub 实现） |
| 证据 | `logs/m1/22-scan-powerpoint.json`；`logs/m1/50-m1-analysis.json` PowerPoint CoreMedia 33、AVFoundation 4、AVFoundation stub 42 distinct/56 refs |
| 当前实现 | CoreMedia 已存在但未导出这些 `kCMTextMarkup*` 常量（`src/frameworks/CoreMedia` 10 个源文件）；AVFoundation 为 stub 转发桩 |
| 建议修复方向 | 在 CoreMedia 补公开常量定义并导出；AVFoundation 需实现或至少提供正确常量与媒体基础类；PowerPoint 媒体/字幕/文本标记是其主要功能，优先级高（若后续要支持 PowerPoint） |

---

## 4. 静态推测阻塞项（P2）

### P2-S1 — AddressBook 缺失 30 个强符号（联系人集成）

| 字段 | 内容 |
|---|---|
| 符号 | `_ABCopyArrayOfAllGroups`, `_ABCopyArrayOfAllPeople`, `_ABCopyRecordForUniqueId`, `_ABCreateFormattedAddressFromDictionary`, `_ABGetMe`, `_ABGetSharedAddressBook`, `_ABGroupCopyArrayOfAllMembers`, `_ABGroupCopyArrayOfAllSubgroups`, `_ABRecordCopyValue`, 以及 21 个 `_kAB*` 键常量（完整见附录 A.3） |
| 所属框架 | AddressBook（`src/frameworks/AddressBook`，475/478 源文件为 `DarlingStubForwarding` stub 框架） |
| 调用方 | `OfficeAddressBook.framework`（Word 中为 startup 30 refs；Excel/PowerPoint 中 `OfficeAddressBook` 为 optional，30 refs 均 optional） |
| 证据 | 三应用均 30 refs/30 distinct；Word `dyld: loaded` 中 `OfficeAddressBook` 已加载且未立即崩溃（在其后仍继续加载到 JSC），说明不是加载期强绑；但一旦调用联系人 API 会因符号缺失失败（dyld `Symbol not found` 或 lazy bind 失败） |
| 当前实现 | AddressBook 是 stub 框架，未导出这些 C 函数/常量 |
| 建议修复方向 | 属于联系人/地址簿功能（非文档编辑核心），可列为 P3/P4；若 Office 启动路径实际调用 `ABGetMe`/`ABGetSharedAddressBook` 等，需补最小实现或让相关功能优雅降级。先测运行路径是否调用 |

### P2-S2 — Accelerate vImage 缺失 5 个强符号（图像处理）

| 字段 | 内容 |
|---|---|
| 符号 | `_vImageDilate_ARGBFFFF`, `_vImageHistogramCalculation_ARGB8888`, `_vImagePremultiplyData_RGBA8888`, `_vImageUnpremultiplyData_RGBA8888`, `_vImageVerticalReflect_ARGB8888` |
| 所属框架 | Accelerate（`src/frameworks/Accelerate`，实际 vImage 符号未导出） |
| 调用方 | Word：Gfx、Oimg、mso40ui（7 refs，startup）；Excel：Gfx、Oimg、mso40ui（7 refs，startup）；PowerPoint：相同（7 refs，startup） |
| 证据 | `reports/M1-SHARED-GAPS.tsv`；`reports/M1-MISSING-SYMBOLS.tsv`；三应用共同缺失 |
| 当前实现 | Accelerate 仅有少量符号（导出较少），未提供 vImage 实现 |
| 建议修复方向 | 实现或映射到系统库/标量参考实现上述 vImage 函数；这些用于图像缩放/alpha 预乘/直方图/反射，影响图像编辑/显示；补齐后可避免 Office 图像路径调用缺失 |

---

## 5. 静态推测阻塞项（P3）

### P3-S1 — CoreGraphics PDF/打印/显示配置符号缺失

| 字段 | 内容 |
|---|---|
| 符号 | `_CGPDFPageGetTypeID`, `_CGPSConverterConvert`, `_CGPSConverterCreate`, `_kCGPDFContextAllowsCopying`, `_kCGPDFContextAllowsPrinting`, `_CGDisplayGetDrawingContext`, `_CGBeginDisplayConfiguration`, `_CGCancelDisplayConfiguration`, `_CGCompleteDisplayConfiguration`, `_CGConfigureDisplayMirrorOfDisplay`, `_CGDisplayIsAlwaysInMirrorSet`（11 个，Word 6、Excel 6、PowerPoint 11） |
| 所属框架 | CoreGraphics |
| 调用方 | `OutlookCore.framework`、`mso99.framework`、`Microsoft Word`、`Microsoft Excel`、`Microsoft PowerPoint`、`Open XML for Excel`（optional） |
| 证据 | `logs/m1/20/21/22-scan-*.json`；PowerPoint 全部 display configuration 符号来自主程序（startup 7） |
| 当前实现 | Cocotron CoreGraphics 未导出这些 API；PDF 相关仅部分实现（CGPDF* 基础类有），PS 转换器/部分 PDF 常量/显示配置缺失 |
| 建议修复方向 | 补 `CGPDFPageGetTypeID`、PDF context 选项常量，随后补 PS 转换器（可返回不支持错误或真实实现）；显示配置 API 可在 X11/Wayland 后端映射为 no-op/查询；优先处理 Word/Excel 的 PDF 打印路径（P3） |

### P3-S2 — PowerPoint CoreText 类缺失

| 字段 | 内容 |
|---|---|
| 符号 | `_OBJC_CLASS_$_NSFontCollection` |
| 所属框架 | CoreText |
| 调用方 | `Microsoft PowerPoint` 主程序（1 startup ref） |
| 证据 | `logs/m1/22-scan-powerpoint.json`；Word/Excel 也导入 CoreText 但未导入该类（或通过 AppKit 重导出？） |
| 当前实现 | Cocotron CoreText 实现了 `CTFontCollection` 等，但未导出 `NSFontCollection` ObjC 类 |
| 建议修复方向 | 若 PowerPoint 字体集合功能需要，补 `NSFontCollection` 兼容类/桥接；当前标记 P3 排版功能 |

### P3-S3 — WebKit 4 个缺失强符号 + stub 化 WebKit

| 字段 | 内容 |
|---|---|
| 符号 | `_OBJC_CLASS_$_DOMHTMLButtonElement`, `_OBJC_CLASS_$_DOMHTMLLabelElement`, `_OBJC_CLASS_$_DOMText`, `_WebArchivePboardType`（4 个缺失） |
| 所属框架 | WebKit（M0 安装为 stub 框架，`src/frameworks/WebKit`；真实 WebKit 未构建） |
| 调用方 | 缺失符号：`OLE.framework`（Word/Excel/PPT 各 1 startup refs）、`OsfWebHost.app`（optional）；stub 导出 29 distinct/45 refs（Word/Excel），48 refs（PPT） |
| 证据 | `logs/m1/30-darling-symbol-catalog.json`（WebKit 168 文件 80% stub，且 M0 未构建真实 WebKit）；`logs/m1/20-scan-word.json` |
| 当前实现 | stub 转发框架；真实 WebKit 源码存在但需 ruby/erb、gperf、unifdef 才能构建（见 BLOCKERS/M0） |
| 建议修复方向 | 先确认 Office 的 Web 视图/帮助/登录功能是否依赖 WebKit；若需要真实渲染，安装工具链并构建 `webkit` 组件；否则先让缺失类/常量不阻断（但禁止以空实现冒充功能完成；应明确不支持并避免调用） |

### P3-S4 — SystemConfiguration 缺失 1 符号

| 字段 | 内容 |
|---|---|
| 符号 | `_SCDynamicStoreCopyMultiple` |
| 所属框架 | SystemConfiguration |
| 调用方 | `Netlib.framework`（Word startup 1；Excel/PPT optional 1） |
| 证据 | `logs/m1/20/21/22-scan-*.json`；`reports/M1-MISSING-SYMBOLS.tsv` |
| 当前实现 | `src/external/configd/libSystemConfiguration` 实现部分 SCDynamicStore API，未导出该符号 |
| 建议修复方向 | 补 `SCDynamicStoreCopyMultiple` 查询（网络配置/代理）；标记 P3/P4（网络功能） |

### P3-S5 — CoreText/AppKit 复杂排版与未实现方法（静态源码，非符号级）

| 字段 | 内容 |
|---|---|
| 符号/行为 | 非单一符号：CoreText 118 个 `CTNotImplemented`（调用 abort）、`CTFontShapeGlyphs` 一对一字形整形限制；AppKit 302 处 `NSUnimplementedMethod` 仅日志返回；`NSAppleScript` 为 stub（Office 导入 `_OBJC_CLASS_$_NSAppleScript` 及错误常量） |
| 所属框架 | CoreText / AppKit / Foundation |
| 调用方 | Word/Excel/PowerPoint 导入 `_OBJC_CLASS_$_NSAppleScript`、`_NSAppleScriptError*`、`_OBJC_CLASS_$_NSFileCoordinator`、`_OBJC_CLASS_$_NSXPCConnection`、`_OBJC_CLASS_$_NSURLSession*`（均在三应用扫描中出现） |
| 证据 | `logs/m1/30-darling-symbol-catalog.json`（197 abort symbols）；`FRAMEWORK-STATUS.md`；扫描 import 集合含上述 Foundation 类 |
| 当前实现 | Foundation 类多数可用，但 NSAppleScript 方法为 stub（返回错误）；NSFileCoordinator/NSXPCConnection 有未实现方法；CoreText/AppKit 有未实现/受限实现 |
| 建议修复方向 | 后续用真实文档测试排版/脚本/文件协调；对 Office 实际调用的方法用运行时日志/堆栈定位逐步补全（不得针对 Office 特判） |

---

## 6. 静态推测阻塞项（P4：非核心/可选）

| ID | 项 | 符号/框架 | 调用方 | 证据/当前实现 | 建议 |
|---|---|---|---|---|---|
| P4-S1 | AppKit 语音相关缺失 | `_NSSpeechStatusProperty`, `_NSSpeechStatusOutputPaused`（AppKit；Word main 2 strong）；PowerPoint weak `_OBJC_CLASS_$_NSScrubberSelectionView` | Word 主程序；PowerPoint 主程序 | Word 加载 AppKit 后未因它们立即崩溃（未调用）；语速/语音合成属于可选功能 | 补常量或懒加载保护；P4 |
| P4-S2 | CFNetwork 网络诊断缺失 | `_CFNetDiagnosticCreateWithURL`, `_CFNetDiagnosticCopyNetworkStatusPassively`（CFNetwork） | `MicrosoftCloudServices`（Word/Excel/PPT 各 2 startup refs） | 导出缺失；诊断 API 非联网核心 | 补最小实现/返回错误；P4 |
| P4-S3 | Metal 弱类缺失 | `_OBJC_CLASS_$_MTLArrayType`, `_OBJC_CLASS_$_MTLAttributeDescriptor`, `_OBJC_CLASS_$_MTLBufferLayoutDescriptor`, `_OBJC_CLASS_$_MTLStageInputOutputDescriptor`（Metal，weak） | `msospectre.framework`（optional；三应用各 4 refs weak） | weak import 缺失时解析为 nil；非核心遥测/渲染辅助 | 可保持 weak NULL，需确认调用方判空；P4 |
| P4-S4 | OLE 内部弱符号缺失 | `_CleanROTForApartment`, `_DragDropSetFDT`（bundle 内 `@rpath/OLE.framework`，weak） | `COMBase.framework`（startup 2/应用） | OLE.framework 自身未导出；weak 引用，缺失为 NULL | 由 Word 自带 OLE 组件兼容性决定；P4/P3 视 OLE 自动化/拖放使用 |
| P4-S5 | Excel 弱可选 `MsgrLibClient` 未安装 | `_OBJC_CLASS_$_MsgrPresenceIconButton`（weak；`@rpath/MsgrLibClient.framework`） | `mso99.framework`（Excel 1 startup weak ref） | Excel postinstall 映射本来不含 MsgrLibClient；weak bundle_unresolved，**不是 Darling 缺失，也不是安装错误** | 无需修复；确认 weak 判空即可；P4 |
| P4-S6 | SecurityInterface / StoreKit / CoreLocation / CoreWLAN / AVKit / QuickLook / QTKit stub 导出（部分 startup） | 各框架分别 3/3/4/1/1/1/1 distinct stub 符号（Word+Excel+PPT 共同） | ADAL/ADAL251/OutlookCore/mso40ui/mso99/OfficeArt/SkypeForBusiness 等 | `src/frameworks/<Name>` stub；dyld 可加载，调用返回 nil/0 | 按需实现；多数属登录/商店/定位/无线/预览/媒体辅助，P4（AVFoundation 例外见 P1-S7） |
| P4-S7 | PowerPoint 媒体 stub/旧框架（QTKit/AVKit） | QTKit 1、AVKit 1 distinct（AVFoundation 见 P1-S7） | PowerPoint/OfficeArt | stub 转发 | PowerPoint 若要完整媒体支持再实现；P4 |
| P4-S8 | Office 授权/激活/DRM 边界 | 非符号项 | — | 本轮 Word 在 dyld 阶段即失败，未进入授权流程；已原样复制 licensing helper 文件但未执行/绕过 | 若后续出现授权/激活失败，按约束停止并报告，不绕过；不在此处修复 |

---

## 7. 附录 A — 缺失符号完整清单（合并三应用，按框架）

> 符号前的 `_` 为 Mach-O 符号名。每项附引用方（合并用户代表）；更细的 per-app/startup/optional 见
> `reports/M1-MISSING-SYMBOLS.tsv` 与 `reports/M1-SHARED-GAPS.tsv`。

### A.1 JavaScriptCore（57 个，三应用共同缺失；library missing）

`_JSClassCreate`, `_JSClassRelease`, `_JSContextGetGlobalContext`, `_JSContextGetGlobalObject`,
`_JSContextGroupCreate`, `_JSContextGroupRelease`, `_JSEvaluateScript`, `_JSGlobalContextCreateInGroup`,
`_JSGlobalContextRelease`, `_JSGlobalContextSetName`, `_JSObjectCallAsConstructor`, `_JSObjectCallAsFunction`,
`_JSObjectCopyPropertyNames`, `_JSObjectGetPrivate`, `_JSObjectGetProperty`, `_JSObjectGetPropertyAtIndex`,
`_JSObjectHasProperty`, `_JSObjectIsConstructor`, `_JSObjectIsFunction`, `_JSObjectMake`,
`_JSObjectMakeArray`, `_JSObjectMakeDate`, `_JSObjectMakeError`, `_JSObjectMakeFunctionWithCallback`,
`_JSObjectSetPrivate`, `_JSObjectSetProperty`, `_JSObjectSetPropertyAtIndex`, `_JSPropertyNameArrayGetCount`,
`_JSPropertyNameArrayGetNameAtIndex`, `_JSPropertyNameArrayRelease`, `_JSStringCopyCFString`,
`_JSStringCreateWithCFString`, `_JSStringCreateWithCharacters`, `_JSStringCreateWithUTF8CString`,
`_JSStringGetCharactersPtr`, `_JSStringGetLength`, `_JSStringGetMaximumUTF8CStringSize`,
`_JSStringIsEqualToUTF8CString`, `_JSStringRelease`, `_JSStringRetain`, `_JSValueCreateJSONString`,
`_JSValueGetType`, `_JSValueIsBoolean`, `_JSValueIsNull`, `_JSValueMakeBoolean`, `_JSValueMakeFromJSONString`,
`_JSValueMakeNull`, `_JSValueMakeNumber`, `_JSValueMakeString`, `_JSValueMakeUndefined`, `_JSValueProtect`,
`_JSValueToBoolean`, `_JSValueToNumber`, `_JSValueToObject`, `_JSValueToStringCopy`, `_JSValueUnprotect`,
`_kJSClassDefinitionEmpty`

调用方：`mso40ui.framework`（Word/Excel/PPT startup）、`Open XML for Excel.app`（optional nested）。

### A.2 CoreMedia（33 个，PowerPoint 独有缺失）

`_kCMTextMarkupAlignmentType_End`, `_kCMTextMarkupAlignmentType_Left`, `_kCMTextMarkupAlignmentType_Middle`,
`_kCMTextMarkupAlignmentType_Right`, `_kCMTextMarkupAlignmentType_Start`,
`_kCMTextMarkupAttribute_Alignment`, `_kCMTextMarkupAttribute_BackgroundColorARGB`,
`_kCMTextMarkupAttribute_BaseFontSizePercentageRelativeToVideoHeight`, `_kCMTextMarkupAttribute_BoldStyle`,
`_kCMTextMarkupAttribute_CharacterBackgroundColorARGB`, `_kCMTextMarkupAttribute_FontFamilyName`,
`_kCMTextMarkupAttribute_ForegroundColorARGB`, `_kCMTextMarkupAttribute_GenericFontFamilyName`,
`_kCMTextMarkupAttribute_ItalicStyle`, `_kCMTextMarkupAttribute_OrthogonalLinePositionPercentageRelativeToWritingDirection`,
`_kCMTextMarkupAttribute_RelativeFontSize`, `_kCMTextMarkupAttribute_TextPositionPercentageRelativeToWritingDirection`,
`_kCMTextMarkupAttribute_UnderlineStyle`, `_kCMTextMarkupAttribute_VerticalLayout`,
`_kCMTextMarkupGenericFontName_Casual`, `_kCMTextMarkupGenericFontName_Cursive`, `_kCMTextMarkupGenericFontName_Default`,
`_kCMTextMarkupGenericFontName_Fantasy`, `_kCMTextMarkupGenericFontName_Monospace`,
`_kCMTextMarkupGenericFontName_MonospaceSansSerif`, `_kCMTextMarkupGenericFontName_MonospaceSerif`,
`_kCMTextMarkupGenericFontName_ProportionalSansSerif`, `_kCMTextMarkupGenericFontName_ProportionalSerif`,
`_kCMTextMarkupGenericFontName_SansSerif`, `_kCMTextMarkupGenericFontName_Serif`,
`_kCMTextMarkupGenericFontName_SmallCapital`, `_kCMTextVerticalLayout_LeftToRight`, `_kCMTextVerticalLayout_RightToLeft`

调用方：`Microsoft PowerPoint` 主程序。

### A.3 AddressBook（30 个，三应用共同）

`_ABCopyArrayOfAllGroups`, `_ABCopyArrayOfAllPeople`, `_ABCopyRecordForUniqueId`,
`_ABCreateFormattedAddressFromDictionary`, `_ABGetMe`, `_ABGetSharedAddressBook`, `_ABGroupCopyArrayOfAllMembers`,
`_ABGroupCopyArrayOfAllSubgroups`, `_ABRecordCopyValue`, `_kABAddressCityKey`, `_kABAddressCountryKey`,
`_kABAddressHomeLabel`, `_kABAddressStateKey`, `_kABAddressStreetKey`, `_kABAddressWorkLabel`, `_kABAddressZIPKey`,
`_kABAnniversaryLabel`, `_kABEmailHomeLabel`, `_kABEmailWorkLabel`, `_kABHomePageLabel`, `_kABNoteProperty`,
`_kABPhoneHomeFAXLabel`, `_kABPhoneHomeLabel`, `_kABPhoneMainLabel`, `_kABPhoneMobileLabel`,
`_kABPhonePagerLabel`, `_kABPhoneWorkFAXLabel`, `_kABPhoneWorkLabel`, `_kABRelatedNamesProperty`, `_kABSpouseLabel`

调用方：`OfficeAddressBook.framework`。

### A.4 QuartzCore（14 个，三应用共同）

`_kCIApplyOptionExtent`, `_kCIApplyOptionUserInfo`, `_kCIAttributeIdentity`, `_kCIAttributeTypeCount`,
`_kCIAttributeTypeGradient`, `_kCIAttributeTypeInteger`, `_kCIAttributeTypeOpaqueColor`,
`_kCICategoryColorAdjustment`, `_kCISamplerFilterLinear`, `_kCISamplerFilterMode`, `_kCISamplerFilterNearest`,
`_kCISamplerWrapBlack`, `_kCISamplerWrapClamp`, `_kCISamplerWrapMode`

调用方：`Oimg.framework`。

### A.5 CoreGraphics（11 个，三应用并集）

`_CGBeginDisplayConfiguration`, `_CGCancelDisplayConfiguration`, `_CGCompleteDisplayConfiguration`,
`_CGConfigureDisplayMirrorOfDisplay`, `_CGDisplayGetDrawingContext`, `_CGDisplayIsAlwaysInMirrorSet`,
`_CGPDFPageGetTypeID`, `_CGPSConverterConvert`, `_CGPSConverterCreate`, `_kCGPDFContextAllowsCopying`,
`_kCGPDFContextAllowsPrinting`

调用方：`OutlookCore.framework`, `mso99.framework`, `Microsoft Word`, `Microsoft Excel`, `Microsoft PowerPoint`,
`Open XML for Excel`（optional）。

### A.6 CoreServices（8 个，三应用并集）

`_AEObjectInit`, `_CSIdentityGetUUID`, `_CSIdentityQueryCopyResults`, `_CSIdentityQueryCreateForCurrentUser`,
`_CSIdentityQueryExecute`, `_TECCountAvailableSniffers`, `_TECGetAvailableSniffers`, `_TECGetTextEncodingInternetName`

调用方：`Microsoft Word/Excel/PowerPoint`, `WinCrypto.framework`, `OutlookCore.framework`, `mbupdx2009.dylib`。

### A.7 Accelerate（5 个，三应用共同）

`_vImageDilate_ARGBFFFF`, `_vImageHistogramCalculation_ARGB8888`, `_vImagePremultiplyData_RGBA8888`,
`_vImageUnpremultiplyData_RGBA8888`, `_vImageVerticalReflect_ARGB8888`

调用方：`Gfx.framework`, `Oimg.framework`, `mso40ui.framework`。

### A.8 CoreFoundation（3 个，三应用并集）

`_CFStreamCreateBoundPair`（strong）, `_CFURLCreateBookmarkDataFromAliasRecord`（strong）,
`_kCFURLVolumeIsEncryptedKey`（weak）

调用方：`mbukernel.framework`, `mso99.framework`, `OutlookCore.framework`, `Microsoft Word`。

### A.9 其他

- WebKit（4）：`_OBJC_CLASS_$_DOMHTMLButtonElement`, `_OBJC_CLASS_$_DOMHTMLLabelElement`, `_OBJC_CLASS_$_DOMText`, `_WebArchivePboardType`
- AVFoundation（PowerPoint 4）：`_AVMediaCharacteristicContainsOnlyForcedSubtitles`, `_AVMediaCharacteristicLegible`,
  `_AVMediaTypeClosedCaption`, `_AVMediaTypeSubtitle`
- libSystem（2）：`_fegetexceptflag`, `_isnan`（三应用）
- CFNetwork（2）：`_CFNetDiagnosticCopyNetworkStatusPassively`, `_CFNetDiagnosticCreateWithURL`（三应用）
- AppKit（Word 2 + PPT 1）：`_NSSpeechStatusOutputPaused`, `_NSSpeechStatusProperty`（Word strong）；
  `_OBJC_CLASS_$_NSScrubberSelectionView`（PowerPoint weak）
- SystemConfiguration（1）：`_SCDynamicStoreCopyMultiple`
- OLE（2，weak，三应用）：`_CleanROTForApartment`, `_DragDropSetFDT`
- Metal（4，weak，三应用）：`_OBJC_CLASS_$_MTLArrayType`, `_OBJC_CLASS_$_MTLAttributeDescriptor`,
  `_OBJC_CLASS_$_MTLBufferLayoutDescriptor`, `_OBJC_CLASS_$_MTLStageInputOutputDescriptor`
- CoreText（PowerPoint 1）：`_OBJC_CLASS_$_NSFontCollection`
- Excel 弱可选（1）：`_OBJC_CLASS_$_MsgrPresenceIconButton`（`@rpath/MsgrLibClient` 未安装）

## 8. 下一步建议顺序

1. **P0**：在 M0 安装基础上补建 `JavaScriptCore.framework`（`jsc` 组件；解决 ruby/erb、gperf、unifdef 构建工具问题），
   重启 `dprefix-m1` 下 Word 并重新采集第一个致命错误/加载库/窗口状态。
2. 观察 **P1**：Oimg 加载时的 QuartzCore 14 常量、CoreServices/CoreFoundation/libSystem 缺失符号是否在启动路径被触发；
   `CTFontManagerCopyAvailablePostScriptNames` 是否被调用；stub 框架启动调用是否返回空导致后续失败。
3. 逐项实现通用 API（遵守 Darling AGENTS.md 的 layering/clean-room/QUIRK 规则），每项加契约测试；
   不针对 Office 做应用特判，不绕过授权/激活/DRM。
4. Excel/PowerPoint 在 JSC 可用后按同样流程做首次启动，验证是否与静态分析一致。
