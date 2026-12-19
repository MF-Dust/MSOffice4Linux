# BUILD.md — Darling 获取与构建记录

> 上游：https://github.com/darlinghq/darling
> 构建主机：CachyOS x86_64（见 `ENVIRONMENT.md`）
> 原始日志：`logs/07-clone-darling.txt`、`logs/07c-submodule-update.txt`、`logs/07e-submodule-force.txt`、`logs/07-fetch-summary.txt`、`logs/13-cmake-configure.txt`、`logs/15-build.txt`、`logs/16-icu-data-build.txt`

## 1. 源码与分支

| 项目 | 值 |
|---|---|
| 仓库 | `https://github.com/darlinghq/darling.git` |
| 克隆位置 | `/home/mf/MSOffice4Linux/upstream/darling`（未提交到本项目 git，见 `.gitignore`） |
| 上游分支 | `master` |
| 完整 commit SHA | `9d3e7fc337a4533cb6337d222e682cbb32b81914` |
| commit 时间 | `2026-12-19T00:02:48+01:00` |
| commit 标题 | `Merge pull request #4384 from darlinghq/carry-darling-for-swift-197` |
| 开发分支 | `darlingoffice/m0`（基于上述 commit 创建，见 `logs/07-fetch-summary.txt`） |
| 子模块 | 递归初始化完成；`git submodule status --recursive` 共 203 项，全部处于记录 commit（无 `-`/`+` 前缀） |
| 参考文档克隆 | `https://github.com/darlinghq/darling-skills` @ `fc62b40253ebfc2dbaa7d4a40772c7974813a022`（放于 `upstream/darling-skills`） |
| 本地第三方补齐 | `upstream/third-party/Vulkan-Headers` @ `b32b336a4e540ca06c830c48deee337b6f5bca20`；`upstream/third-party/wayland-protocols`（本地浅克隆） |

已阅读的文档：
- 仓库 `README.md`、`AGENTS.md`、`APP-COMPAT.md`
- Darling 官方构建文档 `https://docs.darlinghq.org/build-instructions.html`（原文保存于 `logs/08-build-instructions.html` / `.txt`）
- `ci/Darling.Dockerfile`、`ci/Debian.Dockerfile`、`debian/control`
- `darling-skills` 的 `README.md`、`darling-guest-testing/SKILL.md`、`darling-app-compat-scan/SKILL.md`

## 2. 子模块与 LFS 处理

1. 首次 `git clone` 因超时被中断，随后执行 `git submodule update --init --recursive --jobs 8`；`src/external/file_cmds` 模块目录损坏，删除其 worktree 与 `.git/modules/.../file_cmds` 后重新 update（`logs/07c-submodule-update.txt`，EXIT=0）。
2. 发现 148 个子模块只有 `.git`、worktree 为空（首次中断留下的 HEAD 已就位但 index/worktree 未 checkout）。执行：
   ```sh
   git submodule update --init --recursive --force --jobs 8
   ```
   后全部 203 个（含递归）子模块工作区完整（`logs/07e-submodule-force.txt`，EXIT=0）。
3. 系统没有 `git-lfs`。检查全树只有两个子模块使用 LFS：
   - `src/external/swift`：40 个 LFS 条目（Swift 5.2.2 预编译 runtime/overlay dylib）。其中 39 个通过
     `https://media.githubusercontent.com/media/darlinghq/darling-swift/<commit>/<path>` 下载并校验
     sha256/size 成功（`libswiftCompatibilitySpan.dylib` 本身是指向 `libswiftCore.dylib` 的符号链接）。
     未下载的只有该符号链接（无需下载）。
   - `src/external/icu`：`darling/data/icudt78l.dat.xz` 是 LFS 指针（oid `791d8f47...`，size 8,357,364）。
     GitHub LFS batch API 对该对象返回 404（`Object does not exist on the server`），`media.githubusercontent.com`
     也 404。按 `src/external/icu/darling/notes/UPDATE_SOURCE.md` 的官方流程，用
     `src/external/icu/darling/scripts/build_icusources.sh` 从子模块内 ICU 源码重新生成
     `tmp/build/data/out/icudt78l.dat`，再 `xz -9e` 写回 `darling/data/icudt78l.dat.xz`（见 §4）。
     该重建日志保存为 `logs/16-icu-data-build.txt`，生成文件 SHA-256 记录在 `logs/16-icu-data-summary.txt`。

> 注意：以上 LFS 内容恢复只修改了子模块工作区中的文件内容（即 LFS 本应 checkout 出来的二进制），
> 没有修改任何 Darling 源文件。

## 3. 构建依赖与本地隔离

- 系统上没有 Darling 安装；无免密 sudo，未执行任何 `pacman`/系统安装。
- 依赖核对结果见 `ENVIRONMENT.md` §6 与 `logs/09-arch-deps.txt`。缺失项及 M0 处理：
  | 缺失项 | M0 处理 |
  |---|---|
  | `python3-yaml` (PyYAML) | 项目内 `.venv`（`python3 -m venv --system-site-packages`）+ `pip install pyyaml==6.0.5`，配置时 `-DPython3_EXECUTABLE=/home/mf/MSOffice4Linux/.venv/bin/python3` |
  | `vulkan-headers` | 克隆 `KhronosGroup/Vulkan-Headers` 到 `upstream/third-party/Vulkan-Headers`，配置 `-DVulkan_INCLUDE_DIR=.../include`；`libvulkan.so` 系统已有 |
  | `wayland-protocols` | 克隆 `wayland-protocols` 到 `upstream/third-party/wayland-protocols`，生成 `upstream/third-party/pkgconfig/wayland-protocols.pc`，配置时设置 `PKG_CONFIG_PATH` |
  | `git-lfs` | 见 §2，按需下载/重建 LFS 内容 |
  | `ruby` / `gperf` / `unifdef` | 仅真实 WebKit 构建需要；M0 未启用 `webkit` 组件，未安装 |
  | `ffmpeg 8` | 系统为 FFmpeg 9.1；配置阶段 `FindFFmpeg` 找到系统 libavcodec/libavformat/libavutil/libswresample/libswscale 并继续构建（见 §5 备注） |
  | `llvm21-libs` | 不适用：源码构建使用系统 LLVM/Clang 23.1.7 |

- 其他构建期工具链：`clang`/`clang++` 23.1.7、`cmake` 4.5.2、`ninja` 1.13.1、`dsymutil`、`setcap` 均可用。

## 4. ICU 数据重建

```sh
cd upstream/darling/src/external/icu
bash darling/scripts/build_icusources.sh        # 日志: logs/16-icu-data-build.txt
xz -9e -c tmp/build/data/out/icudt78l.dat > darling/data/icudt78l.dat.xz
```

- 重建脚本用宿主 clang 构建 ICU 78.1（与子模块源码版本一致），数据包输出 `tmp/build/data/out/icudt78l.dat`。
- 实际结果（`logs/16-icu-data-summary.txt`）：
  - `icudt78l.dat` SHA-256 = `1e92a10cb251bcc0ad61f2994babcca44628b44003fbf71325cd3bf3691f0dbd`
    （与 `UPDATE_SOURCE.md` 记录的 ICU-76142.5.1.200 期望值**完全一致**），size 35,443,776
  - 压缩后 `icudt78l.dat.xz` SHA-256 = `791d8f47eeb8534e3297228ad7e509be9946f96a2ea302b57945635bf663d232`，size 8,357,364
    （与 LFS 指针中的 oid/size **完全一致**）
  - 因此可以确认重建数据与上游 LFS 对象逐字节一致；`logs/16-icu-data-build.txt` 保留完整构建日志。

## 5. 配置（CMake）

构建目录：`/home/mf/MSOffice4Linux/build`
安装前缀：`/home/mf/MSOffice4Linux/opt/darling`（自定义 `CMAKE_INSTALL_PREFIX`，不触碰 `/opt/darling` 与系统目录）

```sh
cd /home/mf/MSOffice4Linux/build
export PKG_CONFIG_PATH=/home/mf/MSOffice4Linux/upstream/third-party/pkgconfig
cmake ../upstream/darling \
  -GNinja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_INSTALL_PREFIX=/home/mf/MSOffice4Linux/opt/darling \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_C_FLAGS_INIT="-Wno-incompatible-pointer-types" \
  -DCMAKE_CXX_FLAGS_INIT="-Wno-incompatible-pointer-types" \
  -DDARLING_ARCHS=x86_64 \
  -DDARLING_NO_DSYM=ON \
  -DCOMPONENTS=cli,gui_stubs \
  -DSWIFT_TOOLCHAIN=OFF \
  -DDARLING_BUILD_OPENSWIFTUI=OFF \
  -DPython3_EXECUTABLE=/home/mf/MSOffice4Linux/.venv/bin/python3 \
  -DVulkan_INCLUDE_DIR=/home/mf/MSOffice4Linux/upstream/third-party/Vulkan-Headers/include
```

配置结果（`logs/13-cmake-configure.txt`）：
- `cmake_exit=0`，生成 Ninja 构建文件。
- 组件展开：`cli`、`gui_stubs` 及依赖 `system`、`dev_gui_common`、`iokitd`、`core`、`dev_gui_stubs_common` 等。
- 关键开关：
  - `DARLING_ARCHS=x86_64`：只构建 64 位 x86_64 slice（与 CI Dockerfile 一致；不构建 i386/arm64/ppc）。
  - `BUILD_METAL=ON`：`FindVulkan` 找到 `/usr/lib/libvulkan.so` 1.4.372 与 `glslc`/`glslangValidator`，使用本地 Vulkan-Headers；Metal 后端（`src/external/metal`）纳入构建。
  - Wayland 后端：`wayland-client`/`wayland-cursor`/`xkbcommon`/`wayland-scanner` 均找到，且本地 `wayland-protocols.pc` 提供协议 XML；`AppKit` 的 `Wayland.backend` 已生成（`build.ninja` 中有 `WaylandAppMenu.m` 等）。
  - `SWIFT_TOOLCHAIN=OFF`：不构建 Swift SDK overlays（Combine、libswift* 等）；Foundation/AppKit/CoreGraphics/CoreText 无 Swift overlay 重导出。
  - WebKit：未启用 `webkit` 组件，`src/frameworks/WebKit` 的 stub 框架会构建（见 `FRAMEWORK-STATUS.md`）。
  - Python 2 不可用：`COMPILE_PY2_BYTECODE=OFF`（正常）。
  - `Could NOT find LibEdit` / `Could NOT find FFI (HAVE_FFI_CALL)`：配置日志中的非致命提示（libedit 系统库存在但 CMake 未匹配；libffi 仅 python/ruby 组件使用，本配置未启用）。
  - FFmpeg：`Found FFMPEG or Libav: /usr/lib/libavcodec.so;...`（系统 FFmpeg 9.1；Darling 文档注明 Arch 缺 FFmpeg 8，运行时音视频解码兼容性需实测）。

## 6. 编译与安装

```sh
cd /home/mf/MSOffice4Linux/build
ninja -j12            # 日志: logs/15-build.txt
DARLING_ROOTLESS=1 ninja install   # 日志: logs/17-install.txt
```

- 构建结果：**成功**。
  - `logs/15-build.txt` 共 29622 个 Ninja 步骤，末尾 `NINJA_EXIT=0`。
  - 配置完成时间 2026-12-19 16:36:55 +0800，构建日志最后写入 16:59:02 +0800（约 22 分钟，`-j12`）。
  - 构建日志含大量编译告警（含 `-Wno-incompatible-pointer-types` 之外的告警），但无致命错误；未使用 `-Werror`。
  - 构建目录大小约 2.9 GiB；`upstream/darling` 含子模块与 LFS 恢复文件约 8.5 GiB。
- 安装结果：**成功**（`logs/17-install.txt` 末尾 `INSTALL_EXIT=0`）。
  - 首次不带 `DARLING_ROOTLESS=1` 的安装尝试失败（顶层 `shutdown-user.sh` 要求 root 并尝试 sudo），失败原始日志保留在
    `logs/17-install-attempt1-no-rootless.txt`（`INSTALL_EXIT=1`）；后续使用 `DARLING_ROOTLESS=1` 安装成功。
  - 安装位置：`/home/mf/MSOffice4Linux/opt/darling`；文件 11558 个、符号链接 1902 个、约 523 MiB。
  - 安装脚本顶层的 `tools/shutdown-user.sh` 默认要求 root（会调用 sudo）；使用 `DARLING_ROOTLESS=1` 环境变量后按
    rootless 模式检查本用户容器（当前无运行中容器），安装通过。
  - 安装阶段 `setcap` 因非 root 失败，仅产生 CMake Warning：
    `setcap failed (1)`（`usr/sbin/fseventsd`，`logs/17-install.txt` 第 13052 行附近）；未影响安装完成。
  - 安装后 `darling status --json` 显示：`install_prefix=/home/mf/MSOffice4Linux/opt/darling`，
    `mode.selected=rootless`（reason `DARLING_ROOTLESS`），prefix 状态 `initialized`、`overlayfs`、无 warnings
    （`logs/runtime-status.json`）。
- 关键产物确认：
  - `opt/darling/bin/darling`、`darlingserver` 等宿主可执行文件存在；
  - `opt/darling/libexec/darling/Applications/TextEdit.app/Contents/MacOS/TextEdit`（238.3 KiB，Mach-O x86_64）；
  - `opt/darling/libexec/darling/System/Library/CoreServices/Finder.app/Contents/MacOS/Finder`（347.0 KiB，Mach-O x86_64）；
  - `opt/darling/libexec/darling/usr/share/icu/icudt78l.dat`（33.8 MiB，非指针）；
  - `opt/darling/libexec/darling/usr/lib/swift/libswiftCore.dylib` 为真实 Mach-O（x86_64+arm64），不是 LFS 指针。

## 7. 运行方式（非 setuid / rootless）

由于安装在用户目录且未设置 setuid，启动器要求使用 rootless 模式（`src/startup/darling.c` 提示）：
```sh
export PATH=/home/mf/MSOffice4Linux/opt/darling/bin:$PATH
export DARLING_ROOTLESS=1
export DPREFIX=/home/mf/MSOffice4Linux/dprefix-m0   # 独立 prefix，不使用 ~/.darling
darling status --json
darling shell echo "Hello world"
```
- 本机内核 `USER_NS=y`、`unprivileged_userns_clone=1`，btrfs 上 overlayfs 已在用户命名空间实测可挂载。
- 未注册 `binfmt_misc`、未修改系统环境；`darling` 仅通过显式 PATH + `DPREFIX` 使用。

## 8. 复现命令摘要

```sh
# 1) 获取源码（含 LFS 内容需系统有 git-lfs；本机用 §2 的本地方式补齐）
git clone https://github.com/darlinghq/darling.git upstream/darling
cd upstream/darling && git submodule update --init --recursive
git checkout -b darlingoffice/m0

# 2) 本地补齐依赖（无 sudo 场景）
#    - PyYAML: .venv/bin/pip install pyyaml
#    - Vulkan-Headers / wayland-protocols: 见 §3
#    - Swift LFS dylib: media.githubusercontent.com 下载并校验 sha256
#    - ICU 数据: build_icusources.sh 重建（见 §4）

# 3) 配置与构建（见 §5、§6）
cd build
export PKG_CONFIG_PATH=/home/mf/MSOffice4Linux/upstream/third-party/pkgconfig
cmake ../upstream/darling -GNinja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_INSTALL_PREFIX=/home/mf/MSOffice4Linux/opt/darling \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_C_FLAGS_INIT="-Wno-incompatible-pointer-types" \
  -DCMAKE_CXX_FLAGS_INIT="-Wno-incompatible-pointer-types" \
  -DDARLING_ARCHS=x86_64 -DDARLING_NO_DSYM=ON \
  -DCOMPONENTS=cli,gui_stubs \
  -DSWIFT_TOOLCHAIN=OFF -DDARLING_BUILD_OPENSWIFTUI=OFF \
  -DPython3_EXECUTABLE=/home/mf/MSOffice4Linux/.venv/bin/python3 \
  -DVulkan_INCLUDE_DIR=/home/mf/MSOffice4Linux/upstream/third-party/Vulkan-Headers/include
ninja -j12
DARLING_ROOTLESS=1 ninja install
```
