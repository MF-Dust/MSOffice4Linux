# D5 基线与当前 `--exports` 强导入绑定差异汇总（最终集成版，历史静态推断）

> **证据类别：`历史静态推断`（不是真实应用加载或绑定实测）。**
> 分母与基线 `bound` 布尔值来自已存 D5 JSON（`logs/loader-d5-wsvGuvoU/{Word,Excel,PowerPoint}.json` 的 `system_imports`，D4 规则留存元数据；本轮**未重新扫描 Office 包**）。当前命中 = 同一完整安装名与符号二元组 `(library, symbol)` 出现在最终 runner `--exports`（`reports/d9/exports-current.tsv`，共 **1227** 行；GCC 与 Clang 正式构建的 `.exports` 逐字节 `cmp` 相同）。
> 命中只表示绑定表存在该精确地址，**不证明行为正确或启动必然调用**；未绑定强导入在真实加载到达 `bind` 阶段仍会导致拒绝。

## 1. 三应用系统强导入汇总（启动候选范围）

| 应用 | 系统强导入总数 | D5 基线已绑强导入 | 当前命中强导入 | 净增绑定 | D5 未绑定强导入 | 当前仍缺强导入（推断） | 弱导入已绑（D5 → 当前） |
|---|---:|---:|---:|---:|---:|---:|---:|
| Word | 3,957 | 382 | **919** | **+537** | 3,575 | **3,038** | 0 / 71 → **1 / 71** |
| Excel | 3,607 | 373 | **883** | **+510** | 3,234 | **2,724** | 0 / 70 → **1 / 70** |
| PowerPoint | 3,738 | 373 | **878** | **+505** | 3,365 | **2,860** | 0 / 77 → **1 / 77** |

`--exports` 行数对比：D5/D4 历史基线 **423** 行 → D8 基线 **423** 行 → 当前 **1227** 行（新增项均登记精确完整安装名与 Mach-O 符号；合并时经 `--exports | sort | uniq -d` 核验为 **0** 重复，GCC 与 Clang 导出逐字节一致）。

## 2. Word 逐库强导入变化（全部有变化的库；完整安装名键见 `D5-METADATA-DELTA.md`）

| 库（末段名便于阅读，键为完整安装名） | D5 基线已绑 / 总数 | 当前命中 / 总数 | 净变化 | 说明 |
|---|---:|---:|---:|---|
| `libSystem.B.dylib` | 22 / 625 | **245 / 625** | **+223** | 含 D9 生命周期/TLS/D11 pthread/Blocks、`libsystem_extra`（原子/自旋锁/sincos/_dyld/_NSGet）、D10 POSIX（139 条）、D12 guard/new（25 条）与 `__Unwind_Resume`、CommonCrypto（含 MD2）40 条等；仍缺 **380** 个 libSystem 强导入（主要是 socket/网络 DNS/dlopen/更多未绑 C 函数与符号） |
| `libxml2.2.dylib` | 0 / 61 | **60 / 61** | **+60** | `_xmlCleanupParser` 未绑；2 个 `xmlBuf*` 仅静态绑定未做行为测试（行为覆盖 58/61） |
| `libsqlite3.dylib` | 0 / 55 | **55 / 55** | **+55** | 其中 3 个接口只验证了受限注册/错误语义（虚表实例化未完整覆盖） |
| `CoreFoundation` | 156 / 596 | **209 / 596** | **+53** | Q（PropertyList/CharacterSet/URL 百分号）与 R（RunLoop/Timer/Source/Observer/本地通知）及 N 的 `___CFConstantStringClassReference`；仍缺 **387** 个强导入（含 Stream、`CFBundle*`、DateFormatter/NumberFormatter 等） |
| `CoreText` | 0 / 120 | **46 / 120** | **+46** | L 的 D20 原型；仍缺 74 个（字体枚举/`CTFontDescriptor`/字体表等） |
| `libobjc.A.dylib` | 0 / 93 | **39 / 93** | **+39** | J 的 47 条运行时函数中的 37 个命中 Word 强导入 + 主集成者同地址补绑的 `_OBJC_CLASS_$_NSObject`/`_OBJC_METACLASS_$_NSObject`（与 Foundation 同一类对象身份）；仍缺 54 个（协议/ARC/weak 等） |
| `libc++.1.dylib` | 0 / 406 | **26 / 406** | **+26** | M 的异常桥在 `libc++.1.dylib` 安装名下绑定的 `__cxa_*`/personality/基础 RTTI 命中其中 26 个；仍缺 **380** 个（libc++ 标准库本体未适配） |
| `libz.1.dylib` | 0 / 15 | **15 / 15** | **+15** | 15/15 均行为测试通过 |
| `CoreGraphics` | 197 / 286 | **211 / 286** | **+14** | K 的 JPEG/mask/layer/blend/透明度层/PDF URL 等；仍缺 75 个 |
| `Foundation` | 0 / 189 | **4 / 189** | **+4** | N 绑定在 `Foundation` ordinal 下被 Word 该 ordinal 引用的 4 个类/元类符号（详见 §3 命名空间说明） |
| `libresolv.9.dylib` | 0 / 5 | **2 / 5** | **+2** | 离线域名解压/跳过；`res_9_search` 与 2 个私有 RR 结构函数未绑 |
| `Accelerate` | 7 / 10 | **7 / 10** | **0** | 3 个 SIMD 符号因 ABI 无权威依据未绑（保守） |
| 其余系统框架（AppKit 485、Security 232、CoreServices 145、CFNetwork 98、CFNetwork 等其余仍 0） | 0 / 对应总数 | **0** | **0** | 保持未绑定强加载/强导入阻塞 |

CommonCrypto 单列：D5 在 `libSystem.B.dylib` 下归属的 CommonCrypto 强导入共 **37** 个，当前 **37/37 已绑定且经行为向量测试**（O 的 AES/摘要/HMAC/PBKDF 34 个 + 主集成者自包含 RFC 1319 MD2 3 个；O 脚本打印的 34/37 仅为 O 自己 `bindings.txt` 子集口径）。

## 3. 两级命名空间注意事项（为什么不把 Word 命中刷高到不匹配的真实 ordinal）
- 加载器 `Image::lookup` 严格按导入 ordinal 对应的安装名解析（两级命名空间），绝不跨库兜底。
- N 的最小 Foundation 类对象绑定在 `Foundation` 安装名下（除 `NSObject` 与 `__CFConstantString` 特殊处理外）。D5 中 Word 的多数 `_OBJC_CLASS_$_NSArray` 等类引用 ordinal 在 D5 记录里指向 CoreFoundation 或 libobjc——因为 N 的 wrapper 不是与裸 CFArray 指针兼容的 toll-free 内存布局，主集成者**没有**为了刷高 CoreFoundation 命中数字而把 wrapper 类对象乱挂到 CoreFoundation ordinal 下（那会让传 CF 裸对象的代码走错结构偏移）。同理 `libobjc` 下只对 `NSObject` 类对象做了同地址双 ordinal 绑定（因为真实运行时 `NSObject` 就是同一个类对象，单地址多 ordinal 符合 dyld 语义）。
- 因此上表严格反映 Word 每个 ordinal 对应安装名的真实命中情况。

## 4. 强加载系统库存在性（`provides_library`）—— D25 前置硬门槛（`历史静态推断`）

当前加载器在 `Image::parse` 对不在 `provides_library` 列表且非包内前缀的系统绝对安装名直接报 `unsupported library`。**即使某框架强导入数为 0（如 `Cocoa.framework`、`ExceptionHandling.framework`），只要被 `LC_LOAD_DYLIB` 强加载就会拒绝**。

| 应用 | 声明系统库总数 | D5 强加载必需库数 | 当前 `provides_library` 认可强必需库数 | 仍未认可（`parse_id` 拒绝）的强必需库数 |
|---|---:|---:|---:|---:|
| Word | 45 | 44 | **12** | **32** |
| Excel | 45 | 44 | **12** | **32** |
| PowerPoint | 45 | 44 | **12** | **32** |

当前已认可的 **12 个**强必需系统安装名（均在 `--exports` 中出现）：
`/usr/lib/libSystem.B.dylib`、`Accelerate`、`CoreFoundation`、`CoreGraphics`、`CoreText`、`Foundation`、`libz.1.dylib`、`libsqlite3.dylib`、`libxml2.2.dylib`、`libobjc.A.dylib`、`libc++.1.dylib`、`libresolv.9.dylib`（各为完整框架/库安装路径）。

> 注意区分两层：虽然 `libc++.1.dylib`（406 中命中 26）、`Foundation`（189 中命中 4）、`libresolv.9.dylib`（5 中命中 2）、`libxml2.2.dylib`（61 中命中 60 缺 `_xmlCleanupParser`）进入了 `provides_library`（可过 `parse_id` 的库存在性检查），**它们各自未绑的强导入仍会在随后的 `bind` 阶段以 `missing import` 拒绝**。所以“`provides_library` 认可 12/44”不等于这 12 个库已能完整加载真实二进制，仅表示不会被 `unsupported library` 在 `parse_id` 提前拒绝。

仍未被 `provides_library` 认可的 **32 个**强必需完整安装名（三应用共同集合，各自总数均为 32）：

```text
/System/Library/Frameworks/AVFoundation.framework/Versions/A/AVFoundation
/System/Library/Frameworks/AVKit.framework/Versions/A/AVKit
/System/Library/Frameworks/AddressBook.framework/Versions/A/AddressBook
/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit
/System/Library/Frameworks/ApplicationServices.framework/Versions/A/ApplicationServices
/System/Library/Frameworks/AudioToolbox.framework/Versions/A/AudioToolbox
/System/Library/Frameworks/CFNetwork.framework/Versions/A/CFNetwork
/System/Library/Frameworks/Carbon.framework/Versions/A/Carbon
/System/Library/Frameworks/Cocoa.framework/Versions/A/Cocoa
/System/Library/Frameworks/CoreAudio.framework/Versions/A/CoreAudio
/System/Library/Frameworks/CoreData.framework/Versions/A/CoreData
/System/Library/Frameworks/CoreLocation.framework/Versions/A/CoreLocation
/System/Library/Frameworks/CoreMedia.framework/Versions/A/CoreMedia
/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices
/System/Library/Frameworks/CoreVideo.framework/Versions/A/CoreVideo
/System/Library/Frameworks/CoreWLAN.framework/Versions/A/CoreWLAN
/System/Library/Frameworks/DiskArbitration.framework/Versions/A/DiskArbitration
/System/Library/Frameworks/ExceptionHandling.framework/Versions/A/ExceptionHandling
/System/Library/Frameworks/GSS.framework/Versions/A/GSS
/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit
/System/Library/Frameworks/ImageIO.framework/Versions/A/ImageIO
/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore
/System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL
/System/Library/Frameworks/Quartz.framework/Versions/A/Quartz
/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore
/System/Library/Frameworks/QuickLook.framework/Versions/A/QuickLook
/System/Library/Frameworks/ScriptingBridge.framework/Versions/A/ScriptingBridge
/System/Library/Frameworks/Security.framework/Versions/A/Security
/System/Library/Frameworks/SecurityInterface.framework/Versions/A/SecurityInterface
/System/Library/Frameworks/StoreKit.framework/Versions/A/StoreKit
/System/Library/Frameworks/SystemConfiguration.framework/Versions/A/SystemConfiguration
/System/Library/Frameworks/WebKit.framework/Versions/A/WebKit
```

处理原则：不允许仅注册空绑定条目欺骗强加载检查；必须等一个库所需的强导入与加载语义具备真实实现后才纳入绑定表。32 个未认可强加载库、以及已进入 `provides_library` 但仍缺的强导入，都是 D25 的真实 P1 阻塞。

## 5. 复现与相关报告
- C 工具的完整 48 安装名逐库状态表（含三应用强弱、加载类别、优先级候选）：`reports/d9/D5-METADATA-DELTA.md`（已用最终 `reports/d9/exports-current.tsv` 重新生成）。
- 复现命令见 `reports/d9/D9-ACCEPTANCE.md` 与本文件同目录工具 `tools/compat_preflight.py delta --after-exports reports/d9/exports-current.tsv --d5-json-dir logs/loader-d5-wsvGuvoU --d5-tsv reports/d5/D5-SYSTEM-LIBRARIES.tsv --out-md /tmp/d.md`。无 `logs/` 干净检出时不依赖 D5 JSON 的测试见 `tests/test_compat_preflight.py`。
