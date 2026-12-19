# M1-POWERPOINT.md — Microsoft PowerPoint 16.16.27 静态依赖分析

> 样本：`samples/office2016/installed/Applications/Microsoft PowerPoint.app`
> 扫描日志：`logs/m1/22-scan-powerpoint.{json,tsv,tsv-libs}`、`logs/m1/22-scan-powerpoint.txt`
> 聚合分析：`logs/m1/50-m1-analysis.json`、`reports/M1-MISSING-SYMBOLS.tsv`、`reports/M1-SHARED-GAPS.tsv`
> 说明：M1 仅要求 Word 首次启动；PowerPoint 本轮为**全量静态分析**，未做运行时启动
> （缺失 `JavaScriptCore` 与 Word 相同，运行时结果标记为静态推测 ⚠️）。

## 1. Bundle 与二进制元数据

| 项目 | 值 |
|---|---|
| CFBundleIdentifier | `com.microsoft.Powerpoint`（注意 `Powerpoint` 的 p 为小写） |
| CFBundleName / 版本 | PowerPoint / 16.16.27（build 16.16.20101200） |
| LSMinimumSystemVersion | 10.10 |
| 主程序 | `Contents/MacOS/Microsoft PowerPoint`，30,072,704 B |
| 主程序架构 / minOS / SDK | x86_64 / 10.10 / 10.13（`LC_VERSION_MIN_MACOSX`） |
| two-level namespace | True |
| Mach-O 文件/slice | 178 个文件，178 个 x86_64 slice（fat=0；解析失败=0） |
| minOS/SDK 分布 | 175×10.10/10.13；1×10.9/10.13；1×10.10/10.12；1×10.10/10.11 |
| 顶层自带 Frameworks | 65 个 `.framework` + 1 个 dylib（`mbupdx2009.dylib`） |

## 2. 依赖统计（x86_64）

| 指标 | 数值 | 说明 |
|---|---:|---|
| Mach-O 文件数 | 178 | 全部 x86_64 |
| 启动相关文件 | 60 | 主程序 + 59 可达文件 |
| 可选/非启动文件 | 118 | plugin 100、bundled dylib 12、nested app 5、nested dep 1 |
| 直接依赖数 | 71 | 主程序（三应用中最多） |
| 递归依赖数 | 236 | 沿解析后的加载链闭包 |
| 自带 Frameworks（已链接） | 63 个 framework（安装目录 65 framework + 1 dylib） | 全部解析成功 |
| Darling 已提供 Frameworks | 41 个（distinct system framework） | 三应用最多 |
| 缺失 Framework | **1**：`JavaScriptCore.framework` | |
| 缺失强引用符号（引用次数） | **208**（总缺失引用 215） | distinct (library,symbol) 179；startup 137 refs，optional 78 refs |
| 缺失弱引用符号（引用次数） | **7** | 见 §4 |
| 已导出但为 stub 的导入符号引用 | **150**（110 distinct；startup 101，optional 49） | 三应用中最高 |
| 已知调用即 abort | **3 refs / 1 distinct**：`_CTFontManagerCopyAvailablePostScriptNames` | 同 Word/Excel |

### 缺失强引用符号（按框架，PowerPoint）

| 框架 | refs | strong | weak | startup_refs | distinct symbols |
|---|---:|---:|---:|---:|---:|
| JavaScriptCore | 83 | 83 | 0 | 51 | 57 |
| CoreMedia | 33 | 33 | 0 | 33 | 33 |
| AddressBook | 30 | 30 | 0 | 0 | 30 |
| QuartzCore | 14 | 14 | 0 | 14 | 14 |
| CoreServices | 11 | 11 | 0 | 9 | 6 |
| CoreGraphics | 11 | 11 | 0 | 7 | 11 |
| Accelerate | 7 | 7 | 0 | 7 | 5 |
| `/usr/lib/libSystem.B.dylib` | 4 | 4 | 0 | 3 | 2 |
| WebKit | 4 | 4 | 0 | 1 | 4 |
| Metal | 4 | 0 | 4 | 0 | 4 |
| AVFoundation | 4 | 4 | 0 | 4 | 4 |
| CoreFoundation | 3 | 3 | 0 | 2 | 2 |
| `@rpath/OLE.framework/Versions/A/OLE` | 2 | 0 | 2 | 2 | 2 |
| CFNetwork | 2 | 2 | 0 | 2 | 2 |
| SystemConfiguration | 1 | 1 | 0 | 0 | 1 |
| CoreText | 1 | 1 | 0 | 1 | 1 (`_OBJC_CLASS_$_NSFontCollection`) |
| AppKit | 1 | 0 | 1 | 1 | 1 (`_OBJC_CLASS_$_NSScrubberSelectionView`) |
| **合计** | **215** | **208** | **7** | **137** | **179** |

PowerPoint 特有缺口（相对 Word/Excel）：
- **CoreMedia 33 个缺失强符号**（全部为 `kCMTextMarkup*` / `kCMTextVerticalLayout*` 常量，startup 33），
  由主程序导入；影响字幕/文本标记/媒体文本属性。
- **AVFoundation 4 个缺失强符号**（`_AVMediaCharacteristicContainsOnlyForcedSubtitles`、`_AVMediaCharacteristicLegible`、
  `_AVMediaTypeClosedCaption`、`_AVMediaTypeSubtitle`，startup 4），同时 AVFoundation 自身是 stub framework，
  且 PowerPoint 对其有 42 个 satisfied-by-stub 符号导入（refs 56）——媒体/字幕相关兼容性风险最高。
- **CoreGraphics 11 个缺失强符号**（含 `CGBeginDisplayConfiguration`、`CGCompleteDisplayConfiguration`、
  `CGConfigureDisplayMirrorOfDisplay`、`CGDisplayIsAlwaysInMirrorSet` 等显示配置 API，startup 7）。
- **CoreText `_OBJC_CLASS_$_NSFontCollection`** 缺失（weak/strong 见 TSV，启动强引用），影响字体集合类。
- **AppKit `_OBJC_CLASS_$_NSScrubberSelectionView`** 为 weak import，缺失时解析为 nil。

### 缺失弱引用符号（7 refs）

| 框架 | 符号 | refs | startup/optional | 说明 |
|---|---|---:|---|---|
| AppKit | `_OBJC_CLASS_$_NSScrubberSelectionView` | 1 | 1/0 | weak import |
| Metal | `_OBJC_CLASS_$_MTLArrayType` | 1 | 0/1 | weak import |
| Metal | `_OBJC_CLASS_$_MTLAttributeDescriptor` | 1 | 0/1 | weak import |
| Metal | `_OBJC_CLASS_$_MTLBufferLayoutDescriptor` | 1 | 0/1 | weak import |
| Metal | `_OBJC_CLASS_$_MTLStageInputOutputDescriptor` | 1 | 0/1 | weak import |
| `@rpath/OLE.framework/Versions/A/OLE` | `_CleanROTForApartment` | 1 | 1/0 | 弱引用，COMBase |
| `@rpath/OLE.framework/Versions/A/OLE` | `_DragDropSetFDT` | 1 | 1/0 | 弱引用，COMBase |

## 3. 启动 vs 可选依赖

- 启动相关：60 文件；缺失引用 137 次。
- 可选：118 文件；缺失引用 78 次（高于 Word/Excel；主要来自 nested helper 的 JavaScriptCore 32 次、
  AddressBook 30、CoreGraphics 等设）。
- PowerPoint 的 stub satisfied 引用 150 次中，startup 101 次（AVFoundation 42 distinct、WebKit、AddressBook 等）。

## 4. 已导出但为 stub 的符号（PowerPoint 导入）

| Stub 框架 | 导入 refs | distinct symbols | startup refs | 主要调用方 |
|---|---:|---:|---:|---|
| AVFoundation | 56 | 42 | 56 | CocoaUI、OfficeArt、Microsoft PowerPoint |
| WebKit（M0 stub） | 48 | 29 | 30 | ADAL、ADAL251、OfficeArt、mso40ui、mso99、OsfWebHost |
| AddressBook | 27 | 25 | 3 | OfficeAddressBook、mso99 |
| SecurityInterface | 8 | 3 | 1 | ADAL、ADAL251、OutlookCore、osf 等 |
| CoreLocation | 4 | 4 | 4 | mso40ui |
| StoreKit | 3 | 3 | 3 | mso99 |
| AVKit | 1 | 1 | 1 | OfficeArt |
| CoreWLAN | 1 | 1 | 1 | SkypeForBusiness |
| QuickLook | 1 | 1 | 1 | mso99 |
| QTKit | 1 | 1 | 1 | （PowerPoint 媒体相关） |
| **合计** | **150** | **110** | **101** | optional 49 |

## 5. 已知调用即 abort 的符号

| 符号 | 框架 | 实现 | 调用方 | refs | startup |
|---|---|---|---|---:|---:|
| `_CTFontManagerCopyAvailablePostScriptNames` | CoreText | `CTNotImplemented.c` → `abort()` | MicrosoftFontLibrary、mso40ui、mso99 | 3 | 3 |

## 6. 三应用共同缺失项中的 PowerPoint 部分

- 共同缺失库：`JavaScriptCore`（83 refs / 51 startup + 32 optional）。
- 共同缺失符号 135 项、共同 stub 导出 76 项、共同 abort 1 项（见 `reports/M1-SHARED-GAPS.tsv`）；
  PowerPoint 另独有的 CoreMedia 33、AVFoundation 4、CoreGraphics 显示配置 5、CoreText 1 等见上表与
  `reports/M1-MISSING-SYMBOLS.tsv`（`app=powerpoint`，179 行）。

## 7. 结论

- PowerPoint 静态依赖缺口在三应用中最多（215 缺失引用、179 distinct items；stub 导出 150 refs / 110 distinct），
  且音频/视频/字幕（CoreMedia、AVFoundation、QTKit）和显示配置（CoreGraphics）风险突出。
- 第一个运行时阻断预计与 Word 相同：`JavaScriptCore.framework` 缺失（⚠️ 静态推测，未单独启动 PowerPoint）。
- 若后续修复 JavaScriptCore，PowerPoint 仍需优先处理 CoreMedia 33 常量、AVFoundation 4 常量 + stub 实现、
  QuartzCore 14 常量与 AddressBook 30 符号。
