# BLOCKERS.md — M0 阻塞项与风险清单

> 状态说明：
> - **已解决**：M0 内已用隔离方式绕过或修复，并有验证证据；
> - **未解决**：仍阻塞后续目标，需要安装依赖/提供二进制/联合决策；
> - **风险/待实测**：不阻塞 M0，但可能成为 Office 兼容性阻断，需要 M1 实测确认。
> 原始证据：`logs/` 下对应日志；未修改系统环境。

## 1. 环境与依赖

| ID | 阻塞/风险 | 状态 | 影响 | 证据 / 处理 | 建议 |
|---|---|---|---|---|---|
| B1 | 系统缺少 Arch 构建依赖：`git-lfs`、`vulkan-headers`、`wayland-protocols`、`python3-yaml`（PyYAML） | **已解决（隔离绕过）** | 影响构建配置与 LFS 内容 | 项目内 `.venv` 安装 PyYAML 6.0.5；`upstream/third-party/Vulkan-Headers` 提供头文件；`upstream/third-party/wayland-protocols` + 本地 `.pc`；LFS 内容按 §2 恢复 | 如需完全复现，在有 sudo 时安装系统包；或在脚本中固化本地补齐流程 |
| B2 | 系统缺少 `ruby`（含 erb）、`gperf`、`unifdef` | **未解决** | **真实 WebKit 无法构建**；`webkit` 组件不可启用 | `src/external/WebKit/darling/CMakeLists.txt` 第 57/65/66/67 行 `find_program(... REQUIRED)`；当前系统 `which` 均为空 | 安装 `ruby`、`ruby-erb`（Arch 包名需确认）、`gperf`、`unifdef`；或确认 Office 不依赖 WebKit |
| B3 | 系统无免密 sudo，无法安装/修改系统包 | **未解决（约束）** | 后续需要 WebKit/Swift/其他依赖时受阻 | `sudo -n true` 失败；M0 全程未执行 pacman | 由项目方决定是否提供权限或采用用户态构建 |
| B4 | 无 Swift 工具链（`swiftc` 不存在） | **未解决** | `SWIFT_TOOLCHAIN=OFF`：Swift SDK overlays（Combine、libswiftFoundation、libswiftDispatch、CryptoKit、swiftUI 等）未构建；**Combine.framework 不存在**；链接 Combine 的应用启动会失败 | Darling README 明确说明；`logs/13-cmake-configure.txt` 有 "Swift SDK overlays will NOT be built... Combine.framework"；`Skipping FoundationModels/ImmersiveMediaSupport/WidgetKit: no Swift toolchain` | 若 Office 使用 Swift/Combine，安装 Swift 6.3+ Linux 工具链并以 `-DSWIFT_TOOLCHAIN=...` 重新配置；先扫描 Office 是否链接 Combine |
| B5 | 系统 FFmpeg 为 9.1，Darling 文档注明 Arch 缺 FFmpeg 8 | **风险/待实测** | 音频/视频解码在 Arch 上可能不可用 | `logs/08-build-instructions.txt` 明确 "Arch has FFmpeg 9... audio and video decoding not available"；但本机构建 `FindFFmpeg` 找到系统 FFmpeg 9.1 并成功编译（`logs/13-cmake-configure.txt`） | 运行时用 Office 音视频/媒体插入功能实测；必要时提供 FFmpeg 8 兼容层/构建 |
| B6 | `git-lfs` 缺失导致 LFS 文件为指针 | **已解决（大部分）** | 未处理会安装损坏的 Swift dylib / ICU 数据 | Swift 39 个预编译 dylib 从 `media.githubusercontent.com` 下载并校验 sha256/size 成功；ICU 数据由官方 `build_icusources.sh` 重建，`icudt78l.dat` SHA-256 与 `UPDATE_SOURCE.md` 期望值完全一致，压缩后 oid 与 LFS 指针一致（`logs/16-icu-data-summary.txt`） | 保留恢复后的工作区；后续 clone 请安装 `git-lfs` 或沿用此流程 |
| B7 | GitHub 上 `darling-icu` 的 LFS 对象返回 404 | **已解决（重建）** | 直接 `git lfs pull` 无法获得 ICU 数据 | GitHub LFS batch API 返回 `Object does not exist on the server`，`media.githubusercontent.com` 404；已按 `UPDATE_SOURCE.md` 重建并校验一致 | 可在构建脚本中加入"LFS 指针检测 + 自动重建/校验" |

## 2. 运行与安装方式

| ID | 阻塞/风险 | 状态 | 影响 | 证据 / 处理 | 建议 |
|---|---|---|---|---|---|
| B8 | 非 root 安装到用户目录，`darling` 无 setuid root | **已解决（rootless）** | 默认 root 模式不可用；需 `DARLING_ROOTLESS=1` | `darling status --json` 显示 `mode.selected=rootless`；`USER_NS=y`；btrfs 上 userns+overlayfs 实测成功；全部 runtime 测试在 rootless 下通过 | 文档化 rootless 启动；如需 root 模式，由有权限者安装到 `/opt/darling` 并设置 setuid |
| B9 | `ninja install` 顶层 `shutdown-user.sh` 要求 root（调用 sudo） | **已解决** | 非 root 安装直接失败 | 首次安装 `INSTALL_EXIT=1`（原始失败日志 `logs/17-install-attempt1-no-rootless.txt`；脚本要求 `CURRENT_USER=root` 或 `DARLING_ROOTLESS=1`）；设置 `DARLING_ROOTLESS=1` 后安装 `INSTALL_EXIT=0`（`logs/17-install.txt`） | 安装说明中写明 `DARLING_ROOTLESS=1 ninja install` |
| B10 | 安装阶段 `setcap` 失败（非 root） | **风险** | `usr/sbin/fseventsd` 未获得 `CAP_SETFCAP`；FSEvents 功能可能受限 | `logs/17-install.txt`：`unable to set CAP_SETFCAP effective capability: Operation not permitted` / `setcap failed (1)`（FSEvents cmake_install） | 需要 FSEvents 时由 root 设置 capability，或测试确认是否受影响 |
| B11 | 未注册 `binfmt_misc`，未做系统级集成 | **设计如此** | 只能通过 `darling shell` / `darling open` 显式运行，不能直接 `./app` 执行 Mach-O | `logs/02-kernel-config.txt` 显示 binfmt_misc 无注册项；M0 未修改内核配置 | 如需要直接执行，按 Darling `share/darling/binfmt/darling.conf` 注册（需 root） |
| B12 | 构建组件受限：`COMPONENTS=cli,gui_stubs`、`DARLING_ARCHS=x86_64` | **设计如此（M0 范围）** | 未构建 i386/arm64/ppc；未构建 `webkit`/`jsc`/`python`/`ruby`/`perl`/`cli_extra`；未构建 Swift overlays | `logs/13-cmake-configure.txt` 组件展开与开关 | 现代 Office 为 x86_64，预计不受 32 位影响；若需要脚本运行时/WebKit/多架构，重新配置扩展组件 |

## 3. 运行时验证范围与测试工具

| ID | 阻塞/风险 | 状态 | 影响 | 证据 / 处理 | 建议 |
|---|---|---|---|---|---|
| B13 | 无头 Wayland 合成器工具缺失（`sway`/`weston` 均无），`xfwm4`/`xdotool`/`xwininfo`/`xwd`/`ImageMagick` 未安装 | **未解决（测试限制）** | 仅验证 X11 后端（Xvfb，无窗口管理器）；Wayland 后端只确认已编译，未做运行时交互验证；无法截图/像素对比/注入输入 | `command -v` 检查结果；M0 自写 `tools/x11_list_windows.py` 用 libX11 查询窗口；TextEdit/Finder/AppKit 窗口已验证映射 | 安装 `sway`（或 `weston`）、`xfwm4`、`xdotool`、`xwd`/ImageMagick、`wtype` 后补 Wayland 与交互测试 |
| B14 | 无窗口管理器（Xvfb 裸跑） | **风险/待实测** | 窗口焦点/堆叠/最大化/菜单/停靠等依赖 WM 的行为未覆盖 | AppKit/TextEdit/Finder 在无 WM 下仍映射窗口；`xprop` 可用但无 WM | 安装 xfwm4 或用真实 KDE 会话做受控测试 |
| B15 | 运行时仅冒烟验证，未覆盖复杂 Office 场景 | **未解决（待 Office）** | 菜单、剪贴板、拖放、输入法、打印、OpenGL/Metal、多屏、辅助功能等未验证 | `logs/runtime-*.txt` 记录 XIM 失败回退、Mesa DRI3 警告、Finder 字体转换失败 | M1 按功能逐项测试 |

## 4. 框架能力缺口（可能阻断 Office）

| ID | 阻塞/风险 | 状态 | 影响 | 证据 | 建议 |
|---|---|---|---|---|---|
| B16 | `NSAppleScript` 为 stub（编译/执行均返回不支持） | **未解决** | 依赖 AppleScript 的自动化/脚本功能失败 | `src/external/foundation/src/NSAppleScript.m` 明确 `// STUB`；`compileAndReturnError`/`execute*` 返回错误 | 若 Office 使用 AppleScript，需要实现或确认不依赖 |
| B17 | CoreText 复杂文本整形有限 + 118 个未实现函数调用即 `abort()` | **未解决** | 复杂脚本/连字/字距不准确；调用未实现 CT API 会直接终止进程 | `src/external/cocotron/CoreText/CTNotImplemented.c` 118 个 `NOT_IMPLEMENTED`；`CTFont.m` 注释 "glyphs stay one per character"；`logs/runtime-smoke.txt` 字体回退为 MicrosoftYaHei | 扫描 Office 的 CT 导入；优先补齐会触发 `abort()` 的符号；评估 HarfBuzz 整形 |
| B18 | CoreGraphics ColorSync 与部分私有 CGS API `abort()` | **未解决** | 调用即崩溃（如 `CGColorSpaceCreateWithColorSyncProfile`、`CGWindowContextCreate`、`CGImageWriteToFile` 等） | `CGUnimplemented.c` / `CGSUnimplemented.c` / `CGPrivateFailLoud.c` | 扫描 Office 是否导入这些符号；按需实现/返回受控错误（遵守 clean-room） |
| B19 | CoreServices Metadata/Spotlight 覆盖低、LaunchServices 部分未实现 | **未解决** | 文件元数据/搜索/应用注册/打开文档等功能可能不完整 | `src/frameworks/CoreServices` 各子目录 TODO/未实现计数（Metadata 39、LaunchServices 25、CarbonCore 14） | 扫描 Office 的 CoreServices 导入；优先补 LaunchServices 路径 |
| B20 | Security 高级能力未启用：Octagon/TrustedPeers/KeychainCircle 关闭，SharedWebCredentials=0，Secret Service 默认关闭 | **未解决** | iCloud Keychain、现代 Data Protection Keychain、部分在线信任/凭证功能不可用 | `src/external/security/CMakeLists.txt` 注释与定义；README 说明 | 本地 keychain 已实测可用；如 Office 需要高级 keychain/信任特性，再评估 |
| B21 | Office 授权/激活/DRM 边界 | **约束** | 若失败源于授权/激活/DRM，不属于 API 兼容问题；**禁止绕过** | 任务约束与 Darling `AGENTS.md` §7/§10 | 遇到此类失败：记录并上报，不尝试绕过 |
| B22 | 没有 Office 二进制可供分析 | **未解决（待输入）** | Office 精确依赖/缺失符号/首个运行时阻断未知 | 工作区初始为空；M0 未下载 Office（遵守不提交专有文件约束）；`tools/macho_scan.py` 已就绪 | 提供合法持有的 Office `.app`（x86_64）后执行 `COMPATIBILITY.md` §3 的扫描与运行 |
| B23 | Swift/Combine 缺失（同 B4） | **未解决** | 若 Office 组件链接 Combine/swift overlays，启动即失败 | Darling README 警告；`Combine.framework` 未安装 | 先扫描 Office；必要时安装 Swift 工具链重建 overlays |
| B24 | 真实 WebKit 未构建（同 B2） | **未解决** | 任何 WKWebView/WebView 功能不可用 | 本机只安装 stub WebKit（1889 符号，转发桩） | 先确认 Office 是否链接 WebKit；如需要则安装依赖后构建 `webkit` 组件 |

## 5. 其他观察（非阻塞但需记录）

- **objc4 raw-isa 断言（测试链接器默认 SDK 10.6）**：`guest-cc.sh` 默认链接产物 `sdk=10.6`，触发
  `DisableNonpointerIsa`，导致动态类 `class_createInstance` 断言（`objc-object.h:347`）。加入
  `-Wl,-sdk_version,10.15` 后正常。真实应用若 `LC_BUILD_VERSION.sdk >= 10.11` 不受影响；老 SDK 应用存在此风险。
  证据：`logs/runtime-objc-rawisa.txt`、`logs/runtime-objc-probe-sdk1015.txt`。
- **CoreText 字体解析依赖宿主字体环境**：请求 Helvetica 返回 `MicrosoftYaHei`（`logs/runtime-smoke.txt`）；
  Office 文档字体匹配/度量需在目标字体集合下实测。
- **安装树中 Swift 预编译 dylib 已恢复**：`libswiftCore.dylib` 等 39 个为真实 Mach-O；`libswiftCompatibilitySpan.dylib`
  为指向 `libswiftCore.dylib` 的符号链接（LFS 指针列表中无独立对象）。但 Swift overlay 源码构建部分仍缺失（B4）。
- **`git clone` 首次中断导致子模块 worktree 为空**：已用 `git submodule update --init --recursive --force` 修复，
  203 个递归子模块全部完整（`logs/07e-submodule-force.txt`）。
- **系统环境未被覆盖**：未安装/升级任何 pacman 包，未改内核参数/系统目录；所有新增文件在项目目录内。
