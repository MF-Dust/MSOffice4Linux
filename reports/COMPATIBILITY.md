# COMPATIBILITY.md — Office for Mac 兼容性评估（M0）

> 阶段：M0 可行性验证
> 证据等级：✅ 已验证（本机实际运行）/ 🔍 静态确认（源码、CMake、Mach-O 元数据）/ ⚠️ 静态推测 / ⏳ 待实测
> 约束：本阶段**没有**获取、修改或提交任何 Microsoft Office 二进制；没有绕过任何 Office 授权/激活机制。
> 因此本文件中的 Office 兼容性结论以 **静态推测 + 框架能力实测** 为主，Office 专项缺口 ⏳ 待实测。

## 1. 本机已验证的 Darling 运行基线（✅）

环境：独立 DPREFIX `/home/mf/MSOffice4Linux/dprefix-m0`，`DARLING_ROOTLESS=1`，安装前缀
`/home/mf/MSOffice4Linux/opt/darling`，X11 后端 + Xvfb `:99`（1280x800）。
原始日志：`logs/runtime-*.txt`、`logs/runtime-script-output.txt`。

| 验证项 | 结果 | 证据 |
|---|---|---|
| Mach-O 加载（Darling 自带 `/bin/echo` 与交叉编译 guest 二进制） | ✅ 通过 | `logs/runtime-hello.txt`（`HELLO_MACHO_OK`）、`logs/runtime-shell-echo.txt`（`DARLING_SHELL_ECHO_OK`） |
| Foundation | ✅ 20/20 检查通过 | `logs/runtime-foundation.txt`（`FOUNDATION_TEST_OK fails=0`）：NSString/NSArray/NSDictionary/NSJSONSerialization/NSKeyedArchiver/NSRegularExpression/NSDateFormatter/NSPredicate/NSFileManager/NSURL/NSUserDefaults/NSNotificationCenter/NSBundle/NSOperationQueue/GCD/NSProcessInfo |
| Objective-C Runtime | ✅ 10/10 检查通过 | `logs/runtime-objc.txt`（`OBJC_RUNTIME_TEST_OK fails=0`）：objc_getClass、属性、objc_msgSend、动态类创建/注册/实例化、关联对象、Method 查询、KVC、NSInvocation、异常 |
| 基础 AppKit 窗口 | ✅ 通过 | `logs/runtime-appkit.txt`（`APPKIT_WINDOW_TEST_OK fails=0`）：NSApplication/NSWindow/NSView drawRect/NSColor/NSBezierPath/NSFont/NSScreen/NSTimer；X11 查询到已映射窗口 `title='M0 AppKit Test'`、`320x240`（`logs/runtime-appkit-x11-windows.txt`） |
| TextEdit.app | ✅ 启动并出窗 | `logs/runtime-textedit-launch.txt`、`logs/runtime-textedit-windows.txt`：窗口 `title='Untitled 1'`、`565x517`、`map_state=2`；guest `ps` 可见进程（`logs/runtime-textedit-ps.txt`） |
| Finder.app | ✅ 启动并出窗 | `logs/runtime-finder-launch.txt`、`logs/runtime-finder-windows.txt`：窗口 `title='mf'`、`800x562`、`map_state=2`；guest `ps` 可见进程（`logs/runtime-finder-ps.txt`） |
| CoreFoundation / CoreGraphics / CoreText / QuartzCore / Security 冒烟 | ✅ 全部通过 | `logs/runtime-smoke.txt`（`FRAMEWORK_SMOKE_TEST_OK fails=0`）：CF 四类对象；CG 位图填充像素读回；CT 字体/行排版/绘制 1245 深色像素；CALayer/动画/display；SecRandomCopyBytes 与 Keychain SecItemAdd/Copy/Delete 均 `errSecSuccess` |
| Mach-O 静态依赖分析工具 | ✅ 已验证 | `tests/test_macho_scan.sh` 合成 Mach-O 测试通过（弱引用/强引用/reexport/缺失库/缺失符号/JSON+TSV）；对 TextEdit.app（6 库、179 导入，0 缺失）与 Finder.app（7 库、199 导入，0 缺失）扫描通过（`logs/19/20-macho-scan-*`） |

补充观察（✅ 实测）：
- 使用 `guest-cc.sh` 默认链接选项时，链接出的可执行文件 `LC_BUILD_VERSION` 的 `sdk` 为 **10.6**（虽然 `minos=10.15`）。
  这会使 objc4 进入 `DisableNonpointerIsa` 模式；此时 `objc_allocateClassPair` 创建的动态类在
  `class_createInstance` 中触发断言 `Assertion failed: (!DisableNonpointerIsa), initIsa, objc-object.h:347`。
  在测试链接命令加入 `-Wl,-sdk_version,10.15` 后，动态类创建/实例化正常（`logs/runtime-objc-probe-sdk1015.txt`）。
  → 对真实应用：若其 `LC_BUILD_VERSION.sdk >= 10.11` 则不受此影响；旧 SDK（<10.11）应用会走 raw-isa 路径，
  而 Darling objc4 的动态类路径在该模式下存在断言问题。列为观察项/待确认（BLOCKERS.md）。
- `CTFontCreateWithName(CFSTR("Helvetica"), 24, NULL)` 实际返回 PostScriptName `MicrosoftYaHei`：
  CoreText 字体匹配使用 FreeType/fontconfig 回退到宿主可用字体；字体度量与绘制仍正常。
- TextEdit/Finder 在 Xvfb 下输出 `Failed to open XIM, falling back to im=none`（输入法不可用，回退）；
  Mesa 报 DRI3 不可用（Xvfb 软件渲染）；Finder 报 `convertFont:toHaveTrait: failed, San Francisco 2`（字体变体转换失败）。
- 安装阶段 `setcap` 失败（非 root）：`usr/sbin/fseventsd` 未获得 `CAP_SETFCAP`（`logs/17-install.txt`）。

## 2. 框架对 Office 的支撑评估

> 以下“Office 依赖”为基于 Office for Mac 常见架构的**静态推测**；实际依赖需对 Office `.app` 运行
> `tools/macho_scan.py` 后确认。

| 框架 | M0 状态 | 对 Office 的预期支撑（⚠️ 推测） | 主要风险/缺口 | 下一步 |
|---|---|---|---|---|
| Foundation | ✅ 基础稳定；`NSAppleScript` stub；Swift overlay/Combine 缺失 | 高：Office 核心对象模型、文件/偏好/通知/网络大量依赖 | `NSAppleScript` 不可用；`NSURLSession` 来自较旧 CFNetwork 基底；Combine/Swift overlay 缺失可能影响使用 Swift 的组件 | 扫描 Office 导入符号；按需补 CFNetwork/Combine |
| AppKit | ✅ 基础窗口/TextEdit/Finder 可用；大量方法 unimplemented 仅告警 | 极高：Office 全部 UI | 复杂控件/菜单/打印/剪贴板/输入法/拖放/OpenGL/Metal 视图未验证；Wayland 后端未运行验证；Swift overlay 缺失 | 用真实 Office 窗口路径逐项复现；优先修复阻断启动/主窗口的 unimplemented |
| CoreFoundation | ✅ 基础 CF 可用；基于 CF-1153.18 | 高：所有框架基础 | 现代 macOS 新 CF API 可能缺失 | 扫描 Office 的 CF 符号；对照现代头文件 |
| CoreServices | ✅ 重导出 5290 符号；TextEdit/Finder 导入满足；部分子框架 stub | 中高：LaunchServices/FSEvents/CarbonCore/AE | Metadata/Spotlight 覆盖低；LaunchServices 部分 API 未实现；`NSAppleScript`/AE 自动化受限 | 扫描 Office 对 LaunchServices/FSEvents/CarbonCore 的符号 |
| CoreGraphics | ✅ 位图/路径/像素读回通过；Metal/Vulkan 后端已编译 | 极高：绘制/图像/打印/PDF | ColorSync 相关 API 直接 `abort()`；部分私有 CGS API `abort()`；GPU/Metal 路径未实测 | 扫描 Office 是否引用 fail-loud 符号；实测 GPU 渲染 |
| CoreText | ✅ 字体/行排版/绘制通过；118 个未实现函数 `abort()` | 高：文字排版/字体度量/打印 | 复杂整形仅一对一字形；字体回退依赖宿主字体；`CTFontDrawGlyphsAtPoint(s)` 等 abort | 扫描 Office 的 CT 导入；准备字体环境；实测文档排版 |
| QuartzCore | ✅ Layer/动画/display 通过；重导出 CoreImage/CoreVideo | 高：现代 Office UI 动画/图层 | GPU 合成/Metal layer/CoreImage 滤镜覆盖未逐一验证 | 实测窗口动画/图层；扫描 CA/CI 符号 |
| Security | ✅ 随机数 + Keychain 增查删通过；codesigning 库存在 | 高：Keychain/证书/信任/代码签名 | Octagon/TrustedPeers/KeychainCircle 关闭；现代 Data Protection Keychain、公证/在线信任未实现；**不绕过 Office 授权/激活** | 扫描 Office 的 Security 符号；如失败源于授权/DRM 则停止并报告 |
| WebKit | ❌ 仅 stub（本机构建）；真实 WebKit 未构建 | 中：内嵌网页/帮助/登录/OneNote 等 | stub 无实际渲染/JS 能力；真实 WebKit 需 ruby/erb、gperf、unifdef | 确认 Office 是否链接 WebKit；如需要则补齐工具链重建 `webkit` 组件 |

其他横向风险：
- **Swift / Combine**：本机无 Swift 工具链，`Combine.framework` 未安装；链接 Combine 的应用启动直接报
  `Library not loaded: .../Combine.framework/...`（Darling README）。若 Office 包含 Swift/Combine 组件，这是硬阻断 ⏳。
- **FFmpeg**：系统 FFmpeg 9.1，Darling 文档注明 Arch 缺 FFmpeg 8；本机构建已找到并链接系统 FFmpeg，但音视频解码
  运行时兼容性 ⏳ 未实测。
- **X11 vs Wayland**：X11（Xvfb）路径已验证；Wayland 后端已构建但 ⏳ 未在合成器上运行验证；
  当前主机无 sway/weston/xfwm4/xdotool 等测试工具。
- **输入法/剪贴板/拖放**：未验证；TextEdit/Finder 日志显示 XIM 打开失败回退 `im=none`。
- **32 位**：本机构建仅 x86_64；现代 Office for Mac 为 64 位，预期不阻塞，但 32 位插件/辅助工具不支持。
- **AppleScript/自动化**：`NSAppleScript` stub、AE 子框架部分实现；依赖脚本自动化的功能可能失败。
- **授权与激活**：Office 的许可/激活/DRM 属于明确边界；若 Office 失败源于此类机制，不尝试绕过，按约束停止并报告。

## 3. Office 二进制扫描方法（待提供 Office `.app` 后执行）

工具：`tools/macho_scan.py`（纯 Python，读取 Mach-O 元数据，不反汇编，不修改二进制）。

```sh
python3 tools/macho_scan.py /path/to/Microsoft\ Word.app \
    --arch x86_64 \
    --darling-root /home/mf/MSOffice4Linux/opt/darling/libexec/darling \
    --json  logs/office-word-scan.json \
    --tsv   logs/office-word-scan.tsv \
    --tsv-libraries logs/office-word-scan-libs.tsv
```

判读规则：
1. `summary.libraries_missing > 0`：Office 链接了 Darling 未安装的系统库（`/System/...` 或 `/usr/lib/...`）→ 启动即可能
   `Library not loaded`。
2. `libraries[].missing_strong`：**强引用缺失**会让 dyld 拒绝加载对应镜像；按 `users` 分组优先处理主程序与启动期框架。
3. `libraries[].missing_weak`：弱引用缺失只会变成 `NULL`，不一定阻止加载，但相关功能可能失效。
4. `files[].dylibs[].load_type == "reexport"` / `exports[].kind == "reexport"`：确认 Office 通过哪个伞框架绑定符号
   （工具已跟随 `LC_REEXPORT_DYLIB` 解析 Darling 有效导出，`darling_via` 字段给出重导出链）。
5. 对 bundle 内 `@rpath`/`@loader_path` 库，工具按 `LC_ID_DYLIB` 匹配并单独标记为 `bundle`，不误报为系统缺失。
6. 扫描结果中 `imports[].status == "symbol_missing"` 且 `ref_kind == "strong"` 是下一阶段优先修复/实现清单。

## 4. M1 建议（等待联合分析）

1. 取得 Office `.app`（x86_64，合法持有）后立即运行 `macho_scan.py`，生成缺失库/强/弱符号清单。
2. 以 `timeout -s KILL` + 独立 DPREFIX 运行 Office 主可执行文件（先尝试 CLI/无头参数或 `--help`/`--version`），
   记录首个致命错误（`Library not loaded` / `Symbol not found` / `unrecognized selector`）。
3. 按“启动阻断 → 主窗口 → 核心功能 → 次要功能 → 自带 helper”排序缺口，逐项对照 `FRAMEWORK-STATUS.md` 定位层次并修复
   （遵守 Darling `AGENTS.md` 的 layering/clean-room 规则）。
4. 补齐/验证 Wayland 运行时、真实 GPU/Metal 路径、FFmpeg 9 兼容性、Swift 工具链（若 Office 需要）。
5. 任何授权/激活/DRM 失败：记录并上报，不绕过。
