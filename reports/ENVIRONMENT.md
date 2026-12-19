# ENVIRONMENT.md — DarlingOffice M0 环境普查

> 采集时间：2026-12-19 (UTC)
> 主机：CachyOS (Arch Linux rolling) / x86_64
> 原始日志：`logs/01-env-census.txt`、`logs/02-kernel-config.txt`、`logs/03-gpu-display.txt`、`logs/03b-gpu-display-probe.txt`、`logs/04-toolchain.txt`、`logs/05-darling-status.txt`、`logs/09-arch-deps.txt`

## 1. 结论摘要

| 项目 | 状态 | 说明 |
|---|---|---|
| 硬件 | ✅ 满足 | 6C/12T AMD Ryzen 5 1600X，31 GiB RAM + 31 GiB zram swap，根分区 btrfs 剩余 361 GiB |
| 内核 | ✅ 满足 | Linux 7.3.9-1-cachyos，`USER_NS=y`、`OVERLAY_FS=m`、`FUSE_FS=y`、`SECCOMP=y` |
| 用户命名空间 + overlayfs | ✅ 实测可用 | 在 btrfs 上以非特权用户命名空间挂载 overlayfs 成功（rootless DPREFIX 的前提） |
| GPU / 图形 | ✅ 可用 | AMD RX 580 2048SP (amdgpu, radeonsi)，Mesa 26.3.2，Vulkan 1.4.370 (radv)，KDE Plasma Wayland + XWayland |
| 编译工具链 | ✅ 可用 | Clang 23.1.7 / LLVM 23.1.7 / CMake 4.5.2 / Ninja 1.13.1 / GCC 16.2.1 / Python 3.14.10 |
| Darling 现有安装 | ⚠️ 无 | 系统上没有任何 Darling 安装、包、prefix 或 binfmt 注册 |
| Arch 构建依赖 | ⚠️ 部分缺失 | 文档列出的依赖中缺 `git-lfs`、`vulkan-headers`、`wayland-protocols`；另有 `ruby`/`gperf`/`unifdef`（仅 WebKit 需要）缺失；FFmpeg 为 9.1（Darling 文档注明 Arch 缺 FFmpeg 8） |
| 系统修改 | ✅ 未修改 | 无 sudo 密码；未安装/升级/删除任何系统包，所有补齐均在项目目录内完成 |

## 2. CPU / 内存 / 磁盘

- CPU：`AMD Ryzen 5 1600X Six-Core Processor`，12 个逻辑 CPU（6 核 × 2 SMT），支持 SSE3/SSE4.2/AVX/AVX2/FMA/BMI2/AES，满足 Darling 的 SSE3 最低要求。
- 内存：`MemTotal 32779076 kB`（约 31 GiB），可用约 21–22 GiB；swap 为 zram0 31.3 GiB。Darling 构建文档要求至少 4 GiB RAM，本机充足。
- 磁盘：`/dev/sda2` btrfs 477 GiB，已用 116 GiB，可用 361 GiB（25%）。Darling 文档估计源码最多 5 GiB、构建最多 16 GiB、安装最多 1 GiB；本机余量充足。
- 根/家目录均为 btrfs 子卷（`rootflags=subvol=@`）；已实测 btrfs 上非特权 userns 内 overlayfs 可挂载（`logs/02-kernel-config.txt` 与本次 M0 验证日志）。

## 3. 内核与配置

- 内核：`Linux cachyos 7.3.9-1-cachyos #1 SMP PREEMPT_DYNAMIC ... x86_64`，由 Clang 23.1.7 构建。
- 启动参数：`BOOT_IMAGE=/@/boot/vmlinuz-linux-cachyos root=UUID=... rw rootflags=subvol=@ nowatchdog nvme_load=YES splash loglevel=3`
- 关键配置（来自 `/proc/config.gz`）：
  - `CONFIG_BINFMT_MISC=y`（当前 `/proc/sys/fs/binfmt_misc` 已启用但**无任何注册项**）
  - `CONFIG_USER_NS=y`，`kernel.unprivileged_userns_clone = 1`，`user.max_user_namespaces = 127744`
  - `CONFIG_OVERLAY_FS=m`（模块按需自动加载；在用户命名空间中实测挂载成功）
  - `CONFIG_FUSE_FS=y`，`/dev/fuse` 为 `crw-rw-rw-`，存在 `fusermount3`/`fusermount`
  - `CONFIG_SECCOMP=y`、`CONFIG_SECCOMP_FILTER=y`
  - `CONFIG_IA32_EMULATION=y`（32 位 x86 兼容可用）
  - `CONFIG_USERFAULTFD=y`、`CONFIG_MEMFD_CREATE=y`、`CONFIG_IO_URING=y`
  - `CONFIG_PREEMPT=y`、`CONFIG_SCHED_CLASS_EXT=y`
  - 命名空间全部可用：cgroup2fs、user/pid/mnt/net/ipc/uts/time
  - LSM：`capability,landlock,lockdown,yama,bpf`（无 SELinux/AppArmor 阻碍）
- 其它：`vm.max_map_count = 1048576`；core_pattern 走 systemd-coredump。

## 4. GPU / Wayland / XWayland

- GPU：`AMD/ATI Polaris 20 XL/XTR [Radeon RX 580 2048SP / RX 590 GME]`（PCI `1002:6fdf`），内核驱动 `amdgpu`；DRM 节点 `/dev/dri/card1`、`/dev/dri/renderD128`；当前用户属于 `video` 组。
- 图形 API（实测）：
  - OpenGL：Mesa 26.3.2，`radeonsi` / `polaris10` / ACO，`direct rendering: Yes`，核心 profile 4.6，GLES 3.2。
  - Vulkan：实例版本 1.4.370，ICD `/usr/share/vulkan/icd.d/radeon_icd.json`。
  - 显存：8192 MB 可见。
- 桌面会话：KDE Plasma，`XDG_SESSION_TYPE=wayland`，`WAYLAND_DISPLAY=wayland-1`，`DISPLAY=:0`，`XDG_CURRENT_DESKTOP=KDE`。
- Wayland 合成器：`kwin_wayland` 正在运行（`--xwayland`），Wayland socket `/run/user/1000/wayland-1`。
- XWayland：`/usr/bin/Xwayland :0 ... -rootless` 正在运行；`/tmp/.X11-unix/X0`、`X1` 存在；`xrandr` 当前输出 1600x900。
- 开发/运行库：
  - 系统有 `wayland` 1.26.0、`wayland-scanner`、`xkbcommon` 1.13.3、X11 系列（x11/xext/xrandr/xcursor/xkbfile）开发包。
  - 系统**缺少** `wayland-protocols` 包；M0 构建时在 `upstream/third-party/wayland-protocols` 放置了本地副本并通过 `PKG_CONFIG_PATH` 提供（未改系统）。
  - 系统**缺少** `vulkan-headers` 包；M0 构建时在 `upstream/third-party/Vulkan-Headers` 放置了头文件并通过 `-DVulkan_INCLUDE_DIR=...` 提供（未改系统）。
- 无头 GUI 测试工具现状：
  - `Xvfb` 可用（`/usr/bin/Xvfb`）。
  - `xfwm4`、`sway`、`weston`、`xdotool`、`xwd`、`import`、`grim`、`wtype` 均**未安装**。
  - `xprop`、`xdpyinfo`、`xrandr` 可用；`xwininfo`/`wmctrl` 未安装。
  - 因此 M0 的 AppKit/TextEdit/Finder 运行时验证使用 `Xvfb` + X11 后端；Wayland 后端仅做构建产物静态确认，运行时交互测试标记为待实测。

## 5. 编译工具链

| 工具 | 版本 | 路径 | 备注 |
|---|---|---|---|
| clang / clang++ | 23.1.7 | `/usr/bin/clang` | 满足 ≥11 要求；资源目录 `/usr/lib/clang/23` |
| llvm-config | 23.1.7 | `/usr/bin/llvm-config` | |
| llvm-nm / llvm-objdump / llvm-otool / llvm-lipo / llvm-readobj / llvm-dwarfdump / llvm-strip / llvm-ar | 23.1.7 | `/usr/bin/` | Mach-O 分析工具可用 |
| lld / ld64.lld | 23.1.7 | `/usr/bin/lld`, `/usr/bin/ld64.lld` | 可链接 Mach-O（M0 工具测试用） |
| gcc / g++ | 16.2.1 | `/usr/bin/gcc` | |
| cmake | 4.5.2 | `/usr/bin/cmake` | Darling CI 要求 ≥4.2 |
| ninja | 1.13.1 | `/home/mf/.local/bin/ninja` | pacman 也安装了 1.13.2 |
| make | 4.4.1 | `/usr/bin/make` | |
| python3 | 3.14.10 | `/usr/bin/python3` | 构建时另建 `.venv` 安装 PyYAML 6.0.5 |
| git | 2.56.1 | `/usr/bin/git` | |
| ccache | 未安装 | — | 可选，构建自动跳过 |
| meson | 未安装 | — | 不需要 |
| patchelf | 未安装 | — | 不需要 |
| setcap | 可用 | `/usr/bin/setcap` | CMake `FindSetcap REQUIRED` 通过；非 root 安装时 setcap 步骤仅告警 |
| dsymutil | 可用 | `/usr/bin/dsymutil` | 构建配置 `-DDARLING_NO_DSYM=ON` |
| ruby / gperf / unifdef | 未安装 | — | 仅真实 WebKit 构建需要（见 BLOCKERS.md） |

系统库/头文件抽查：libxml2 2.15.4、libpng 1.6.59、freetype 26.7.20、libjpeg-turbo 3.2.1、libtiff 4.7.2、gnutls 3.8.14、OpenSSL 4.1.1、libbsd 0.12.2、xcb 1.17.0、icu 78.3、libcurl 8.24.0、dbus 1.16.6、libpulse 17.0、libcap 2.78、libedit 20260512、giflib 6.1.3、libelf 0.197、lib32-gcc-libs 16.2.1、lib32-glibc 2.44。

## 6. Arch Linux 构建依赖核对

依据 Darling 文档 `Arch Linux & Manjaro` 依赖列表与 `ci/Darling.Dockerfile`、`debian/control`：

| 包 | 状态 | 版本/说明 |
|---|---|---|
| make cmake clang flex bison icu fuse gcc-multilib lib32-gcc-libs pkg-config fontconfig cairo libtiff mesa glu llvm libbsd libxkbfile libxcursor libxext libxkbcommon libxrandr ffmpeg git vulkan-icd-loader lib32-vulkan-icd-loader | ✅ 已安装 | 版本见 `logs/09-arch-deps.txt` |
| git-lfs | ❌ 缺失 | 未发现任何子模块 `.gitattributes` 使用 LFS，M0 未受影响 |
| vulkan-headers | ❌ 缺失 | 用项目内 `upstream/third-party/Vulkan-Headers` 替代（仅头文件） |
| wayland-protocols | ❌ 缺失 | 用项目内 `upstream/third-party/wayland-protocols` + 本地 `.pc` 替代 |
| ruby（含 erb） | ❌ 缺失 | 仅真实 WebKit 组件需要 |
| gperf | ❌ 缺失 | 仅真实 WebKit 组件需要 |
| unifdef | ❌ 缺失 | 仅真实 WebKit 组件需要 |
| openssl（`libssl` 在 Arch 的包名） | ✅ 已安装 | 4.1.1；`pkg-config openssl` 正常 |
| llvm21-libs | ❌ 缺失 | 系统为 LLVM 23（clang 23 / llvm-libs 23.1.7）；nightly 运行库说明里的旧包名，对源码构建无影响 |
| FFmpeg 8 | ❌ 不可得 | 系统 FFmpeg 9.1（libavcodec 63.24.100）；Darling 文档明确 Arch 缺 FFmpeg 8，音视频解码不可用 |
| OpenGL ES 1 | ❌ 缺失 | Darling 文档注明仅 iOS 应用使用 |

额外发现：
- 系统无 `python3-yaml`（PyYAML），CMake 配置阶段 `src/frameworks/Carbon/Classic/CMakeLists.txt` 需要它。M0 在项目内创建 `.venv`（`--system-site-packages`）并安装 PyYAML 6.0.5，通过 `-DPython3_EXECUTABLE=...` 指定；未改动系统 Python。
- `libxml2`、`libpng` 等库版本较新（Arch rolling），可能触发构建警告，目前记录在构建日志中。

## 7. 当前 Darling 安装状态

- `PATH` 中无 `darling`、`darling-shell`、`darlingd`、`dmac`、`xcrun`。
- `pacman -Qs darling` 无结果。
- `/opt/darling`、`/usr/local/libexec/darling`、`/usr/libexec/darling`、`/usr/lib/darling`、`~/.darling`、`/usr/share/darling` 均不存在。
- 环境变量 `DPREFIX` 未设置；无任何 FUSE/Darling 挂载；`binfmt_misc` 无注册项。
- 结论：**系统上没有已安装的 Darling**。M0 从源码构建并安装到项目隔离目录 `/home/mf/MSOffice4Linux/opt/darling`（自定义 `CMAKE_INSTALL_PREFIX`，不触碰 `/opt/darling` 与系统目录），并使用独立 prefix `/home/mf/MSOffice4Linux/dprefix-m0`。

## 8. 隔离措施与未修改项

- 未使用 `sudo`/`pacman` 安装任何系统包（当前用户无免密 sudo）。
- 所有第三方补齐均在项目目录内：
  - `.venv/`：PyYAML 6.0.5
  - `upstream/third-party/Vulkan-Headers/`：Khronos Vulkan-Headers（`b32b336a4e540ca06c830c48deee337b6f5bca20`）
  - `upstream/third-party/wayland-protocols/`：wayland-protocols 本地副本
  - `upstream/darling/`：Darling 源码（分支 `darlingoffice/m0`，commit `9d3e7fc337a4533cb6337d222e682cbb32b81914`）
  - `build/`、`opt/darling/`、`dprefix-m0/`：构建、安装与运行 prefix
- 未修改系统内核参数、未注册 `binfmt_misc`、未修改系统 `/etc`。

## 9. 原始日志索引

| 日志 | 内容 |
|---|---|
| `logs/01-env-census.txt` | 时间、uname、os-release、lscpu、内存、磁盘、lsblk、swap |
| `logs/02-kernel-config.txt` | `/proc/cmdline`、`/proc/config.gz` 关键配置 |
| `logs/03-gpu-display.txt` | lspci、DRM、会话环境、Wayland/X11 socket、XWayland、Vulkan ICD、DRI、GL 库 |
| `logs/03b-gpu-display-probe.txt` | `glxinfo -B`、`vulkaninfo --summary`、`wayland-info`、`xrandr` |
| `logs/04-toolchain.txt` | clang/llvm/cmake/ninja/gcc/python/git、pkg-config 库版本 |
| `logs/05-darling-status.txt` | Darling 安装/包/prefix/挂载检查 |
| `logs/09-arch-deps.txt` | Arch 依赖逐包核对结果 |
