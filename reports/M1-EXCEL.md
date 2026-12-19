# M1-EXCEL.md — Microsoft Excel 16.16.27 静态依赖分析

> 样本：`samples/office2016/installed/Applications/Microsoft Excel.app`
> 扫描日志：`logs/m1/21-scan-excel.{json,tsv,tsv-libs}`、`logs/m1/21-scan-excel.txt`
> 聚合分析：`logs/m1/50-m1-analysis.json`、`reports/M1-MISSING-SYMBOLS.tsv`、`reports/M1-SHARED-GAPS.tsv`
> 说明：M1 仅要求 Word 首次启动；Excel 本轮为**全量静态分析**，未做运行时启动（其缺失 `JavaScriptCore`
> 与 Word 相同，运行时结果标记为静态推测 ⚠️）。

## 1. Bundle 与二进制元数据

| 项目 | 值 |
|---|---|
| CFBundleIdentifier | `com.microsoft.Excel` |
| CFBundleName / 版本 | Excel / 16.16.27（build 16.16.20101200） |
| LSMinimumSystemVersion | 10.10 |
| 主程序 | `Contents/MacOS/Microsoft Excel`，82,845,600 B |
| 主程序架构 / minOS / SDK | x86_64 / 10.10 / 10.13（`LC_VERSION_MIN_MACOSX`） |
| two-level namespace | True |
| Mach-O 文件/slice | 177 个文件，177 个 x86_64 slice（解析失败=0；unsupported=0） |
| fat 二进制 | 1：`Contents/Frameworks/libntlm.dylib`（`llvm-lipo`: 仅 x86_64 slice） |
| minOS/SDK 分布 | 173×10.10/10.13；1×10.9/10.13；1×10.10/10.12；1×10.10/10.11；1×无 build-version（libntlm） |
| 顶层自带 Frameworks | 64 个 `.framework` + 2 个 dylib（`libntlm.dylib`、`mbupdx2009.dylib`） |

## 2. 依赖统计（x86_64）

| 指标 | 数值 | 说明 |
|---|---:|---|
| Mach-O 文件数 | 177 | 全部 x86_64 |
| 启动相关文件 | 58 | 主程序 + 57 个加载链可达文件 |
| 可选/非启动文件 | 119 | plugin 100、bundled dylib 14、nested app 4、nested dep 1 |
| 直接依赖数 | 69 | 主程序 |
| 递归依赖数 | 242 | 沿解析后的加载链闭包 |
| 自带 Frameworks（已链接） | 61 个 framework（安装目录 64 framework + 2 dylib） | 另有 1 个弱可选依赖 `@rpath/MsgrLibClient.framework` 未被 Excel 安装脚本复制（见下） |
| Darling 已提供 Frameworks | 38 个（distinct system framework） | |
| 缺失 Framework | **1**：`JavaScriptCore.framework` | 三应用共同缺失 |
| 缺失强引用符号（引用次数） | **164**（总缺失引用 171） | distinct (library,symbol) 136；启动相关 127 refs，optional 44 refs |
| 缺失弱引用符号（引用次数） | **7** | 见 §4 |
| 已知调用即 abort | **3 refs / 1 distinct**：`_CTFontManagerCopyAvailablePostScriptNames` | 同 Word |
| 已导出但为 stub 的导入符号引用 | **105**（76 distinct；startup 56，optional 49） | 见 §5 |

### 缺失强引用符号（按框架，Excel）

| 框架 | refs | strong | weak | startup_refs | distinct symbols |
|---|---:|---:|---:|---:|---:|
| JavaScriptCore | 83 | 83 | 0 | 83 | 57 |
| AddressBook | 30 | 30 | 0 | 0 | 30 |
| QuartzCore | 14 | 14 | 0 | 14 | 14 |
| CoreServices | 10 | 10 | 0 | 9 | 6 |
| Accelerate | 7 | 7 | 0 | 7 | 5 |
| CoreGraphics | 6 | 6 | 0 | 3 | 6 |
| `/usr/lib/libSystem.B.dylib` | 4 | 4 | 0 | 3 | 2 |
| WebKit | 4 | 4 | 0 | 1 | 4 |
| Metal | 4 | 0 | 4 | 0 | 4 |
| CoreFoundation | 3 | 3 | 0 | 2 | 2 |
| `@rpath/OLE.framework/Versions/A/OLE` | 2 | 0 | 2 | 2 | 2 |
| CFNetwork | 2 | 2 | 0 | 2 | 2 |
| SystemConfiguration | 1 | 1 | 0 | 0 | 1 |
| `@rpath/MsgrLibClient.framework/Versions/A/MsgrLibClient` | 1 | 0 | 1 | 1 | 1 |
| **合计** | **171** | **164** | **7** | **127** | **136** |

> Excel 的 JavaScriptCore 引用全部来自启动相关文件（83 refs / 57 symbols，`mso40ui.framework` 等），
> 静态上同样会在 dyld 加载阶段失败（⚠️ 静态推测，未单独启动 Excel）。

### 缺失弱引用符号（7 refs）

| 框架 | 符号 | refs | startup/optional | 说明 |
|---|---|---:|---|---|
| Metal | `_OBJC_CLASS_$_MTLArrayType` | 1 | 0/1 | weak import |
| Metal | `_OBJC_CLASS_$_MTLAttributeDescriptor` | 1 | 0/1 | weak import |
| Metal | `_OBJC_CLASS_$_MTLBufferLayoutDescriptor` | 1 | 0/1 | weak import |
| Metal | `_OBJC_CLASS_$_MTLStageInputOutputDescriptor` | 1 | 0/1 | weak import |
| `@rpath/OLE.framework/Versions/A/OLE` | `_CleanROTForApartment` | 1 | 1/0 | 弱引用，COMBase |
| `@rpath/OLE.framework/Versions/A/OLE` | `_DragDropSetFDT` | 1 | 1/0 | 弱引用，COMBase |
| `@rpath/MsgrLibClient.framework/Versions/A/MsgrLibClient` | `_OBJC_CLASS_$_MsgrPresenceIconButton` | 1 | 1/0 | `bundle_unresolved`（weak，Excel 安装脚本未复制 MsgrLibClient，属正常包裁剪） |

### Excel 特有观察：`MsgrLibClient` 未安装

- `Office_frameworks.pkg` 的 `postinstall` 映射中，Excel 的 Frameworks 列表（66 项）不含 `MsgrLibClient.framework`
  （Word/PowerPoint 含 67/66 项且包含它）。
- `mso99.framework` 对 `@rpath/MsgrLibClient.framework/Versions/A/MsgrLibClient` 为 `LC_LOAD_WEAK_DYLIB`，
  对其类 `_OBJC_CLASS_$_MsgrPresenceIconButton` 也是 weak import；因此这是安装包选择导致的**正常弱可选缺失**，
  不应按系统库缺失处理（`libraries_bundle_unknown=1`，`imports_unknown=1`）。

## 3. 启动 vs 可选依赖

- 启动相关：58 文件（主程序 + 57 可达）；缺失引用 127 次。
- 可选：119 文件（plugin 100、bundled dylib 14、nested app 4、nested dep 1）；缺失引用 44 次
  （其中 AddressBook 30 全在 OfficeAddressBook 但 Excel 中该文件属于 optional；Metal 4 weak 亦 optional）。

## 4. 已导出但为 stub 的符号（Excel 导入）

| Stub 框架 | 导入 refs | distinct symbols | startup refs | 主要调用方 |
|---|---:|---:|---:|---|
| WebKit（M0 stub） | 45 | 29 | 27 | ADAL、ADAL251、OfficeArt、mso40ui、mso99、OsfWebHost |
| AddressBook | 27 | 25 | 3 | OfficeAddressBook、mso99 |
| AVFoundation | 15 | 9 | 15 | CocoaUI、OfficeArt |
| SecurityInterface | 8 | 3 | 1 | ADAL、ADAL251、OutlookCore、osf 等 |
| CoreLocation | 4 | 4 | 4 | mso40ui |
| StoreKit | 3 | 3 | 3 | mso99 |
| AVKit | 1 | 1 | 1 | OfficeArt |
| CoreWLAN | 1 | 1 | 1 | SkypeForBusiness |
| QuickLook | 1 | 1 | 1 | mso99 |
| **合计** | **105** | **76** | **56** | optional 49 |

## 5. 已知调用即 abort 的符号

| 符号 | 框架 | 实现 | 调用方 | refs | startup |
|---|---|---|---|---:|---:|
| `_CTFontManagerCopyAvailablePostScriptNames` | CoreText | `CTNotImplemented.c` 打印 `not implemented` → `abort()` | MicrosoftFontLibrary、mso40ui、mso99 | 3 | 3 |

## 6. 三应用共同缺失项中的 Excel 部分

- 共同缺失库：`JavaScriptCore`（Excel 83 refs 全部 startup）。
- 共同缺失符号 135 项、共同 stub 导出符号 76 项、共同 abort 符号 1 项，明细见 `reports/M1-SHARED-GAPS.tsv`；
  逐符号 Excel 行见 `reports/M1-MISSING-SYMBOLS.tsv`（`app=excel`，136 行）。

## 7. 结论

- Excel 与 Word 共享同一 P0：缺失系统框架 `JavaScriptCore`（57 distinct symbols / 83 refs，均在启动链）。
- Excel 包自身差异：未安装 `MsgrLibClient`（weak optional，非阻断）；安装 64 framework + 2 dylib；
  Apple 自带依赖 61 framework 已链接。
- 其它静态缺口与 Word 高度重合（AddressBook 30、QuartzCore 14、CoreServices 10、Accelerate 7、CoreGraphics 6、
  CoreFoundation/CFNetwork/WebKit 等）；运行时阻塞点预计与 Word 相同（⚠️ 待 JSC 提供后实测）。
