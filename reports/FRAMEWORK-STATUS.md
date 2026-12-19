# FRAMEWORK-STATUS.md — 9 个目标框架实现现状分析

> 分析基线：Darling `9d3e7fc337a4533cb6337d222e682cbb32b81914`（分支 `darlingoffice/m0`）
> 本机构建：`-DCOMPONENTS=cli,gui_stubs`、`-DDARLING_ARCHS=x86_64`、`BUILD_METAL=ON`、Wayland 后端启用、Swift overlay 关闭、WebKit 使用 stub
> 原始数据：`logs/18-framework-inventory.{json,tsv,txt}`、`logs/13-cmake-configure.txt`、`logs/15-build.txt`、`logs/runtime-*.txt`、`logs/19/20-macho-scan-*`

## 0. 证据等级说明

| 标记 | 含义 |
|---|---|
| ✅ 已验证 | 在本机 M0 安装的 Darling 中实际运行测试并得到明确结果 |
| 🔍 静态确认 | 来自源码/CMake/构建产物/Mach-O 元数据的直接事实（未运行） |
| ⚠️ 静态推测 | 根据源码结构与 Office 常见 API 面推断，**尚未**用 Office 二进制实测 |
| ⏳ 待实测 | 需要 Office 二进制、真实交互或未安装的工具链/依赖才能确认 |

## 1. 总览

| 框架 | 源码位置 | 规模（源文件/行数） | 本机构建产物 | 自身导出符号 | 含重导出有效符号 | SDK 头文件 | 运行时验证 |
|---|---|---|---|---:|---:|---:|---|
| Foundation | `src/external/foundation` | 975 / 176k | `Foundation.framework` (x86_64) | 2114（含 262 重导出） | 5312 | 633 | ✅ 20/20 检查通过 |
| AppKit | `src/external/cocotron/AppKit` | 1034 / 224k | `AppKit.framework` (x86_64) | 5152 | 17724 | 849 | ✅ 基础窗口 + TextEdit/Finder 窗口 |
| CoreFoundation | `src/external/corefoundation` | 1331 / 677k | `CoreFoundation.framework` | 2598 | 2598 | 297 | ✅ 4/4 检查通过 |
| CoreServices | `src/frameworks/CoreServices` | 211 / 61k | `CoreServices.framework` + 9 子框架 | 36（umbrella 重导出 32） | 5290 | 690 | ✅ 间接（TextEdit/Finder 导入全部满足） |
| CoreGraphics | `src/external/cocotron/CoreGraphics` (+Onyx2D) | 248 / 65k | `CoreGraphics.framework` | 1435 | 1435 | 210 | ✅ 位图/路径/像素读回通过 |
| CoreText | `src/external/cocotron/CoreText` | 55 / 9.2k | `CoreText.framework` | 607 | 607 | 63 | ✅ 字体/排版/绘制通过 |
| QuartzCore | `src/external/cocotron/QuartzCore` | 131 / 21.8k | `QuartzCore.framework` | 849 | 2782 | 138 | ✅ Layer/动画/display 通过 |
| Security | `src/external/security` | 3858 / 1.12M | `Security.framework` + securityd/trustd 等 | 4151 | 4151 | 372 | ✅ 随机数/Keychain 增查删通过 |
| WebKit | `src/external/WebKit` (真实) / `src/frameworks/WebKit` (stub) | 37,676 / 10.1M（真实）；368 / 7.6k（stub） | **stub** `WebKit.framework` | 1889（stub） | 1889 | 645 | ⏳ 仅 stub；真实 WebKit 未构建 |

> 说明：`自身导出符号` 为该 framework 主二进制的 export trie 条目数（含弱定义/重导出条目）；
> `含重导出有效符号` 为跟随 `LC_REEXPORT_DYLIB` 与 trie 重导出后的符号并集（`tools/macho_scan.py` 的
> `DarlingIndex` 计算，见 `logs/18-framework-inventory.*`）。
> 所有产物均只构建了 **x86_64** slice（未构建 i386/arm64/ppc）；min OS 分别为 10.10 / 11.0（见 inventory）。

---

## 2. Foundation

**来源与组成（🔍）**
- `src/external/foundation`：基于 Appportable Cocotron 等的重实现（README 明确说明已不再基于 GNUstep）。
- 437 个 `NS*` 接口/类声明；211 个公开头文件；CMake 源列表 276 个源文件。
- 关键类均有实现文件（行数示例）：`NSFileManager` 2179、`NSKeyedArchiver` 1425、`NSKeyedUnarchiver` 2423、`NSPredicate` 2538、
  `NSRegularExpression` 357、`NSJSONSerialization` 1354、`NSXMLParser` 630、`NSUserDefaults` 716、`NSFileCoordinator` 850、
  `NSXPCConnection` 1460、`NSProgress` 830、`NSOperation`（含 `NSOperationQueue`/`NSBlockOperation`）、`NSPort` 等。
- 网络类不在 Foundation 源目录内，而在 `src/external/cfnetwork`（66 个源文件，基于 Apple CFNetwork-129.20 + Darling 的 URL
  loading 子系统）：`NSURLSession`、`NSURLConnection`、`NSURLCache`、`NSHTTPCookie`、`NSURLAuthenticationChallenge`、
  `CFURLRequest/Response/Connection` 等。
- `services/filecoordinationd` 提供 `NSFileCoordinator` 守护进程。
- 测试：`src/external/foundation/tests` 394 个文件。

**已实现/可用（✅ 运行时验证）**
- 本机 guest 测试 `tests/guest/foundation_test.m` 20 项全部 PASS（`logs/runtime-foundation.txt`）：
  `NSString`/`NSMutableString`、`NSArray`/`NSMutableArray`、`NSDictionary`、`NSJSONSerialization` 往返、
  `NSKeyedArchiver/NSKeyedUnarchiver` 往返、`NSRegularExpression`、`NSDateFormatter`、`NSPredicate`、
  `NSFileManager` 读写、`NSURL` 解析、`NSNumber`、`NSUserDefaults`、`NSNotificationCenter` block observer、
  `NSBundle`、`NSOperationQueue`/`NSBlockOperation`、libdispatch 全局队列、`NSProcessInfo`。
- Swift 5.2.2 预编译 runtime dylib 已从 LFS 恢复并安装到 `opt/darling/libexec/darling/usr/lib/swift/`
  （`libswiftCore.dylib` 为 x86_64+arm64 Mach-O）。

**已知缺口/风险（🔍/⚠️）**
- `NSAppleScript` 是明确 stub（`src/external/foundation/src/NSAppleScript.m`：compile/execute 均返回错误 "not supported"）。
- `NSFileCoordinator` 有 2 处 `NSUnimplementedMethod()`；`NSXPCConnection` 有多处 TODO（消息发送/签名兼容性等）；
  `NSKeyedUnarchiver`、`NSScanner`、`NSNumberFormatter` 等有少量 stub 标记。
- 无 Swift 工具链，`SWIFT_TOOLCHAIN=OFF`：Swift SDK overlay（`src/external/swift-foundation` 等）未构建；
  `Combine.framework` 不存在（Darling README 明确提示：链接 Combine 的应用启动会报
  `Library not loaded: /System/Library/Frameworks/Combine.framework/Versions/A/Combine`）。
- CFNetwork 基于 2007 年的 Apple CFNetwork-129.20 加 Darling 自研 URL loading，现代 `NSURLSession` 高级特性
  （HTTP/2、QUIC、WebSocket、ATS、代理、cookie 策略等）覆盖度需用真实应用实测。
- ⚠️ Office for Mac 可能使用 Swift/Combine 或现代 `NSURLSession`/`NSXPCConnection` 特性；实际缺口需扫描 Office 二进制后确认。

---

## 3. AppKit

**来源与组成（🔍）**
- `src/external/cocotron/AppKit`（Cocotron 系 + Darling 大量扩展），492 个 `NS*` 类，1034 个源/头文件，约 224k 行。
- 平台后端：`X11.backend` 与 `Wayland.backend` 均已构建（本机用本地 wayland-protocols 启用 Wayland）。
- 主要子模块：`NSWindow` 6677 行、`NSView` 5737、`NSApplication` 3843、`NSTableView` 4237、`NSOutlineView` 1721、
  `NSTextView` 5521、`NSScrollView` 1930、`NSMenu` 1192、`NSSavePanel` 831、`NSOpenPanel` 320、
  `NSDocument` 2016、`NSDocumentController` 1553、`NSPrintOperation` 586、`NSWorkspace` 673、
  `NSRunningApplication` 401、`NSCollectionView` 1817、`NSToolbar` 847、`NSColorPanel`/`NSFontPanel`、
  `nib.subproj`、`RTF.subproj`、`NSOpenGL`、`NSEvent.subproj` 等。
- 测试目录（含 Wayland backend tests）93 个文件。

**已实现/可用（✅ 运行时验证）**
- `tests/guest/appkit_window_test.m` 在 Xvfb `:99` + X11 后端通过（`logs/runtime-appkit.txt`）：
  `NSApplication`、`NSWindow`（frame 320x240）、`NSView` 子类 `drawRect:`（`NSColor`/`NSBezierPath`）、
  `makeKeyAndOrderFront:`、`isVisible`、`NSScreen`（1280x1024）、`NSFont systemFontOfSize:`、`NSImage`、`NSTimer`/`NSApp run`。
- 宿主 X11 查询（`tools/x11_list_windows.py`）确认窗口已映射：`title='M0 AppKit Test'`、`geometry=100,684 320x240`、`map_state=2`
  （`logs/runtime-appkit-x11-windows.txt`）。
- **TextEdit.app**（`/Applications/TextEdit.app`，x86_64）启动并保持运行；X11 窗口已映射：`title='Untitled 1'`、
  `geometry=241,76 565x517`、`map_state=2`；guest `ps` 可见进程（`logs/runtime-textedit-*.txt`）。
- **Finder.app**（`/System/Library/CoreServices/Finder.app`，x86_64）启动并保持运行；X11 窗口已映射：
  `title='mf'`（当前用户主目录）、`geometry=240,116 800x562`、`map_state=2`；guest `ps` 可见进程
  （`logs/runtime-finder-*.txt`）。
- `tools/macho_scan.py` 对 TextEdit.app（6 个库、179 个导入符号）与 Finder.app（7 个库、199 个导入符号）扫描：
  所有系统库在 Darling 中存在、所有导入符号均满足，无缺失强/弱引用（`logs/19/20-macho-scan-*`）。

**已知缺口/风险（🔍/⚠️/⏳）**
- 源码中 `NSUnimplementedMethod`/`unimplemented` 命中约 302 处（例如 `NSWindow` 30、`NSView` 31、`NSApplication` 16、
  `NSDocument` 10、`NSSpellChecker` 16、`NSDocumentController` 6、`NSTextView` 7）。这些方法通常只打印日志并返回，
  不会中止进程，但功能不完整。
- `AppKitSwiftStubs.m` 为 SwiftUI/AppKit Swift 符号提供 no-op/占位导出（如 `NSGlassEffectView` 相关符号），
  不是真实 Swift overlay 实现。
- 本机没有 Swift 工具链：AppKit 的 Swift overlay 未构建/未重导出。
- 运行时仅验证了 X11 后端（Xvfb，无窗口管理器）；Wayland 后端**已编译**但 ⏳ 未做运行时验证
  （主机缺 sway/weston 等无头合成器工具；未在真实 KDE 会话做交互测试）。
- ⏳ 未验证：菜单栏/NSMenu 交互、剪贴板/拖放、输入法、打印、OpenGL/Metal 视图、复杂文本/输入、多屏、
  NSOpenPanel/NSSavePanel 实际对话框、辅助功能、Touch Bar 等。
- 观察到日志告警：`Failed to open XIM, falling back to im=none`；Xvfb 下 Mesa DRI3 警告；
  Finder 日志 `convertFont:toHaveTrait: failed, San Francisco 2`（字体转换回退）。
- ⚠️ Office 大量使用复杂 AppKit 控件/布局/文本/菜单/打印/剪贴板；静态上看覆盖面广，但 Office 真实 UI 能否完整工作 ⏳ 待实测。

---

## 4. CoreFoundation

**来源与组成（🔍）**
- `src/external/corefoundation`：Apple 开源 CF-1153.18（macOS 10.13 时代）的 Darling fork + 补丁。
- 98 个 `.c` 核心源文件；297 个 SDK 头文件；树内 1331 个文件（含测试/子模块）；测试目录 236 个文件。
- CMake 构建 `CoreFoundation.framework`（x86_64，min 10.10）；自身导出 2598 个符号。

**已实现/可用（✅ 运行时验证）**
- `tests/guest/framework_smoke.m`：`CFString`、`CFArray`、`CFDictionary`、`CFURL` 全部 PASS（`logs/runtime-smoke.txt`）。
- TextEdit/Finder 导入的 CoreFoundation 符号全部满足（TextEdit 17、Finder 18 个）。

**已知缺口/风险（🔍/⚠️）**
- 基础版本较旧（CF-1153.18，约 macOS 10.13），现代 macOS（14/15/26）新增的 CF API/常量/行为可能缺失；
  具体缺口需对 Office 二进制做 `macho_scan` 对照 ⏳。
- 源码中仅少量显式 not-implemented（例如 `CFFileUtilities.c` 的架构相关 `#error` 分支）；大量功能来自 Apple 开源实现，
  基础稳定性较高。
- 相关网络功能在独立 `CFNetwork` 子模块（见 Foundation）。

---

## 5. CoreServices

**来源与组成（🔍）**
- `src/frameworks/CoreServices`：Darling 自研实现，211 个源/头文件，约 61k 行；`CoreServices.framework` 为 umbrella，
  通过 `LC_REEXPORT_DYLIB` 重导出 9 个子框架（有效导出 5290）：
  | 子框架 | 行数 | 说明/缺口 |
  |---|---:|---|
  | CarbonCore | 21,123 | 旧 Carbon/File Manager 兼容层；14 处 TODO/未实现标记 |
  | LaunchServices | 10,691 | 应用注册/打开/图标等；25 处 TODO/未实现（含 `LSRunning`、图标 quirks） |
  | OSServices | 3,507 | OpenTransport/Power 等 |
  | AE | 3,392 | AppleEvents/AppleScript 支撑（但 `NSAppleScript` 仍为 stub） |
  | SearchKit | 2,239 | 索引/搜索 |
  | FSEvents | 1,539 | 文件系统事件 + `fseventsd` |
  | Metadata | 1,041 | Spotlight 元数据（39 处 TODO/未实现，覆盖度较低） |
  | SharedFileList | 952 | 共享文件列表 |
  | DictionaryServices | 539 | 字典查询 |
- 另有 `src/libsystem_coreservices` 与 `CFNetwork` 作为 reexport 链的一部分。

**已实现/可用（✅ 间接验证）**
- TextEdit/Finder 的 CoreServices 导入符号全部满足（7/7、6/6）。
- CoreServices 有效导出 5290 个符号（含子框架与 CF/CFNetwork 重导出）。

**已知缺口/风险（🔍/⚠️）**
- `TODO.md` 指出其未按真实 macOS 拆分为嵌套 framework（当前以子框架 + 重导出实现）。
- Metadata/Spotlight、LaunchServices 部分 API、CarbonCore 旧 API 存在较多未实现/占位；Office 可能使用
  LaunchServices（打开 URL/文档）、FSEvents（文件同步）、CarbonCore（旧式路径/别名）、AppleEvents（自动化）——
  ⚠️ 需用 Office 二进制确认实际依赖；`NSAppleScript` 不可用是明确缺口。

---

## 6. CoreGraphics

**来源与组成（🔍）**
- `src/external/cocotron/CoreGraphics` + `Onyx2D`（CPU 光栅化/字体/图像编解码基础）；248 个文件，约 65k 行。
- 覆盖：`CGContext`（位图/PDF/窗口/layer/IOSurface）、`CGImage`、`CGColor`/`CGColorSpace`/`CGColorConversionInfo`、
  `CGPath`、`CGPattern`、`CGShading`/`CGGradient`、`CGFont`、`CGPDF*`、`CGDisplay*`、`CGWindow*`、`CGEvent*`、`CGS*` 等。
- 后端：X11 + Wayland（`X11.backend`/`Wayland.backend`）；本机构建 `BUILD_METAL=ON`（`src/external/metal` 基于 Vulkan 翻译）。
- 自身导出 1435 个符号；min 10.10。

**已实现/可用（✅ 运行时验证）**
- `framework_smoke`：`CGBitmapContextCreate`、填充红/蓝矩形后**实际读回像素**校验通过、`CGPathContainsPoint`、
  `CGBitmapContextCreateImage`/`CGImageGetWidth/Height` 全部 PASS（`logs/runtime-smoke.txt`）。
- TextEdit/Finder 导入符号全部满足（TextEdit 经 AppKit 间接依赖；Finder 含 ImageIO 4/4）。

**已知缺口/风险（🔍/⚠️）**
- `CGUnimplemented.c`/`CGSUnimplemented.c`/`CGPrivateFailLoud.c` 中对部分私有/新 API 采用 **打印后 `abort()`**：
  如 `CGColorSpaceCreateWithColorSyncProfile`（明确注明 Darling 无 ColorSync）、`CGWindowContextCreate`、
  `CGSSessionCopyAllSessionProperties`、`CGSGetOnScreenWindowList`、`CGImageWriteToFile` 等。
- 源码中约 85 处 not-implemented 标记。
- Metal 后端通过 Vulkan 翻译（indium/mslc）已编译，但本机运行时测试仅覆盖 CPU 位图（Xvfb 下无 DRI3），
  GPU/Metal 渲染路径 ⏳ 未验证。
- ColorSync/ICC 高级色彩管理不完整；PDF 高级特性、打印、部分 CGS 私有窗口服务器接口 ⚠️ 风险。
- ⚠️ Office 的图形/打印/PDF/图像路径可能触发上述私有/新 API，需实测。

---

## 7. CoreText

**来源与组成（🔍）**
- `src/external/cocotron/CoreText`：55 个文件，约 9.2k 行；FreeType 后端（`KTFont_FT`、`KTFont`、`KTFontSuitcase`）。
- 覆盖：`CTFont`、`CTFontDescriptor`、`CTFontCollection`、`CTFontManager`、`CTLine`、`CTRun`、`CTTypesetter`、
  `CTFramesetter`、`CTFrame`、`CTGlyphInfo`、`CTParagraphStyle`、`CTTextTab`、`CTRunDelegate`、`CTAttributedString` 等。
- 自身导出 607 个符号；min 10.10。
- `CTNotImplemented.c` 列出 **118 个**函数，调用时打印名称并 `abort()`（例如 `CTFontDrawGlyphsAtPoint`、
  `CTFontDrawGlyphsAtPositions`、`CTFontCollectionCopyAttributes`、`CTFontCreateForCharacters`、
  `CTFontCopyDefaultCascadeList` 等）。

**已实现/可用（✅ 运行时验证）**
- `framework_smoke`：`CTFontCreateWithName`（本机请求 Helvetica，实际 PostScriptName 返回 `MicrosoftYaHei` ——
  字体回退到宿主 fontconfig 可用字体）、字体度量、`CTLineCreateWithAttributedString`、
  `CTLineGetGlyphCount > 0`、`CTLineGetTypographicBounds`（166.88）、`CTLineDraw` 实际栅格化出 1245 个深色像素，全部 PASS。
- TextEdit/Finder 导入符号全部满足（CoreText 通过 AppKit 重导出/间接依赖）。

**已知缺口/风险（🔍/⚠️）**
- **复杂文本整形有限**：`CTFontShapeGlyphs` 注释明确 "glyphs stay one per character"（一对一字形映射），
  未接入 HarfBuzz 等复杂脚本整形/连字/字距调整引擎；阿拉伯语、印度语系、复杂组合字符、部分拉丁连字/kerning 可能不准确。
- 大量新/私有 CT API 以 `abort()` 失败（118 个）；字体管理（下载/资产/集合属性）、系统 UI 字体变体、
  表情符号/自适应图像等未实现。
- 字体回退/匹配依赖宿主 fontconfig 与 FreeType，结果可能随宿主字体环境变化（本机 Helvetica → MicrosoftYaHei）。
- ⚠️ Office 文档排版、字体度量、打印/PDF 导出对 CoreText 精度敏感，需用真实 Office 文档实测。

---

## 8. QuartzCore

**来源与组成（🔍）**
- `src/external/cocotron/QuartzCore`：131 个文件，约 21.8k 行；约 40 个 `CA*` 类（`CALayer`、`CAAnimation`、
  `CABasicAnimation`、`CAKeyframeAnimation`、`CATransaction`、`CARenderer`、`CATextLayer`、`CAShapeLayer`、
  `CAGradientLayer`、`CAEmitterLayer`、`CAReplicatorLayer`、`CAScrollLayer`、`CATiledLayer`、`CATransformLayer`、
  `CAOpenGLLayer`、`CAMetalLayer`/`CAMetalDrawable`、`CARemoteLayerServer/Client` 等）。
- 重导出 `CoreImage`（`src/frameworks/CoreImage` 约 421 个 `.m` 实现文件）与 `CoreVideo`、`libobjc`；
  自身导出 849，有效导出 2782；min 11.0。
- Metal 相关源（`CAMetalLayer.mm` 等）在 `BUILD_METAL=ON` 下编译（本机已启用）。

**已实现/可用（✅ 运行时验证）**
- `framework_smoke`：`CALayer` 创建、bounds/position/backgroundColor、`addSublayer`、
  `CATransaction` + `CABasicAnimation` + `animationForKey:`、`drawInContext:`、`display` 后 `contents != nil` 全部 PASS。
- TextEdit/Finder 导入符号全部满足（经 AppKit 重导出/间接依赖）。

**已知缺口/风险（🔍/⚠️）**
- 源码中仅 4 处显式 not-implemented 标记（相对完整），但 Cocotron 的 CA 实现与 Apple 的 GPU 合成管线不同：
  渲染通过 CoreGraphics/Metal 后端，复杂合成、离屏渲染、隐式动画时序、CoreImage 滤镜（CoreImage 为独立框架，
  421 个滤镜文件但覆盖度未逐一验证）、Metal layer 在 Vulkan 翻译层上的表现 ⏳ 未实测。
- 本机运行时测试仅在 Xvfb 软件环境验证对象模型与 `display` 位图内容，未验证真实窗口动画/GPU 合成。
- ⚠️ Office 使用大量动画/图层/视觉特效（尤其现代 UI），需真实运行验证。

---

## 9. Security

**来源与组成（🔍）**
- `src/external/security`：Apple `Security-59754.140.13` 开源版本的 Darling fork + 补丁（README 说明）。
- 3858 个源/头文件，约 1.12M 行；测试相关文件约 462 个；自身导出 4151 个符号；min 11.0。
- 构建目标包含：`Security.framework`、`securityd`、`trustd`、`authd`、`SecurityTool`、libDER、libsecurity_* 系列、
  `keychain`/`SecureObjectSync`、codesigning（`SecCode`/`SecStaticCode`/`SecCodeSigner`）等。
- CMake 明确关闭：`OCTAGON`、`TRUSTEDPEERS`、`SHAREDWEBCREDENTIALS=0`、`KeychainCircle`（缺 ProtocolBuffer 框架）；
  `secd` 的 freedesktop Secret Service 后端默认关闭（使用 prefix 内 keychain 数据库）。

**已实现/可用（✅ 运行时验证）**
- `framework_smoke`：`SecRandomCopyBytes` 返回 `errSecSuccess` 且输出非零随机字节；
  `SecItemAdd` → `SecItemCopyMatching` → `SecItemDelete` 全部返回 `0`（`errSecSuccess`），
  证明 `securityd` 在独立 prefix 内启动并完成本地 keychain 增查删（`logs/runtime-smoke.txt`）。
- guest `ps` 可见 `/usr/sbin/securityd -i` 运行（`logs/runtime-textedit-ps.txt`）。

**已知缺口/风险（🔍/⚠️）**
- iCloud Keychain/Octagon、TrustedPeers、SharedWebCredentials 未启用；KeychainCircle 未构建。
- 现代 macOS 的 Data Protection Keychain（`kSecUseDataProtectionKeychain`）、生物识别/SEP、公证/在线信任评估等
  依赖 Apple 服务/硬件的功能不可用或未验证。
- 源码中 169 处 not-implemented 标记（多为 Apple 内部/未移植路径）。
- **Office 授权与激活**：按任务约束，不绕过 Office 授权/激活机制。若 Office 依赖特定 Apple 信任/证书/钥匙串/设备绑定
  或在线激活服务，可能在 Darling 中失败；这是兼容性/授权边界问题，不通过绕过解决 ⏳。
- ⚠️ 需用 Office 二进制确认其导入的 Security 符号（`SecCode*`、`SecTrust*`、`SecKeychain*`、`SecItem*` 等）覆盖情况。

---

## 10. WebKit

**本机构建现状（🔍 + ✅ 产物确认）**
- 本机 `-DCOMPONENTS=cli,gui_stubs` **未启用** `webkit` 组件，因此安装的是 **stub** `WebKit.framework`
  （`src/frameworks/WebKit`：368 个文件、168 个 `.m`、约 7.6k 行；`WebKit.m` 7.6k 行；
  通过 `DarlingStubForwarding` 动态转发，1889 个导出符号；min 11.0）。
- 可确认安装产物存在：`opt/darling/libexec/darling/System/Library/Frameworks/WebKit.framework`（x86_64 stub）。
- 真实 WebKit 源在 `src/external/WebKit`（37,676 个源/头文件、约 10.1M 行；WebKit 版本配置 `MAJOR 624 / MINOR 1 / TINY 16`），
  Darling 的构建入口 `src/external/WebKit/darling/CMakeLists.txt` 通过 ExternalProject 交叉编译 macOS 端口，
  目标为 macOS 14 部署目标，64 位 slice 才构建 WebCore/WebKitLegacy/WebKit，i386 仅拼接 stub。

**未构建原因（🔍）**
- 真实 WebKit 构建硬性要求：`ruby`（且 `require 'erb'` 成功）、`perl`、`gperf`、`unifdef`；
  本机缺 `ruby`、`gperf`、`unifdef`（且无 sudo 安装）。
- 启用 `webkit` 组件会拉入 `jsc`、`gui_frameworks`、`dev_gui_stubs_common` 等，构建规模大（Darling 文档估计额外 30–60 分钟+）。

**风险/待实测（⏳）**
- 任何依赖 WebKit/`WKWebView`/`WebView` 的 Office 功能（帮助、网页内容、登录/OAuth 内嵌浏览器、OneNote Web 剪辑等）
  在本机构建中会命中 stub 框架，功能不可用或运行时行为未定义。
- 需安装 `ruby`（含 erb）、`gperf`、`unifdef` 后以 `-DCOMPONENTS=...,webkit` 重新构建并实测；或确认 Office 是否实际链接 WebKit。

---

## 11. 与 Office 相关的横向观察

- **可用性基线**：核心 Cocoa 栈（Foundation/AppKit/CoreFoundation/CoreGraphics/CoreText/QuartzCore/Security/CoreServices）
  在 x86_64 + X11 后端下可运行真实 GUI 应用（TextEdit/Finder 已出窗），基础 API 冒烟测试全部通过。
- **明确硬缺口**：`NSAppleScript` stub、Combine/Swift overlay 缺失、真实 WebKit 未构建、CoreText 复杂整形有限、
  CoreGraphics ColorSync/部分私有 CGS `abort()`、CoreServices Metadata/LaunchServices 部分未实现。
- **环境相关**：FFmpeg 9 vs 文档 FFmpeg 8（音视频解码 ⏳ 未实测）；无头 Wayland 未测；无窗口管理器/输入注入工具。
- **Office 专项**：尚未获取/扫描 Office 二进制（约束：不提交专有文件、不修改二进制、不绕过授权）。
  需提供 Office `.app`（x86_64）后运行 `tools/macho_scan.py` 获取精确的缺失库/符号清单，再逐项实测。
