# D10 阶段验收记录（libSystem、文件、时间与内存）

**状态：`通过`（范围限定为自建来宾样本验证过的基础 C/POSIX 子集；不代表完整 macOS libSystem 覆盖）。**

## 1. 交付与实测结果
- 模块：`compat/posix_abi.h`、`compat/posix_abi.cpp`（131 个 `wrap_*` 函数，`namespace guest_posix`，精确 Darwin 布局 `GuestStat`/`GuestDirent`/`GuestTimeval`/`GuestTimespec`/`GuestTm` 及 `static_assert`）；绑定 139 条 `BIND(system_lib, ...)`（含按 D10 错误码语义替换的 `perror`、`fflush`，不重复绑定）。
- 测试入口：`tests/compat/posix/run.sh`（已接入 `tests/test_compat.sh`）。独立模块测试在两套集成 runner 上各 **32/32 PASS**（0 失败）；接入 D10 后的阶段全量回归在 `ws-d10` 为 GCC/Clang 各 **312/312**，后续合入全部 Wave 1 模块后的正式根目录回归为 **GCC/Clang 各 399/399 PASS、退出码 0**（见 `reports/d9/D9-ACCEPTANCE.md` 第 6 节与 `logs/word-plan-oqDHtUHG/formal-wave1-final/`）。
- 详细 ABI 表、常量与残留风险清单见 `reports/d10/d10-notes.md`。

## 2. 对照计划 D10 验收标准

| 验收点 | 结论与证据 |
|---|---|
| 正常及错误返回值、错误码和文件内容逐项符合约定 | 通过（自建用例）。从 SDK 头生成 292 个已核验常量（`darwin_constants_snapshot.h`），逐项断言 Darwin `errno`（如 `EAGAIN=35` 与 Linux 11 区分、`ENAMETOOLONG=63` vs 36、`EEXIST=17`、`EACCES`、`ENOSPC`、`EINVAL=22`），宿主 `open` flag 逐位转换（`O_CREAT=0x200` 不被误当 Linux `O_TRUNC`，有专门 `O_CREAT` 不截断 `"KEEPME"` 测试） |
| Unicode 路径、长文件名、短读写、只读目录、不存在文件、同目录临时文件+重命名、失败后清理/写失败 | 全部覆盖：中文+空格目录与文件名、255 字节边界与 `ENAMETOOLONG`、短读短写循环、`chmod` 权限拒绝与恢复、`ENOENT`、同目录临时文件 `rename` 替换与失败时原件不变、`/dev/full` 写失败 `ENOSPC` |
| 重复打开关闭无描述符增长，失败不覆盖原件 | 通过：500 次文件 `open`/`close` 与 100 次 `opendir`/`closedir` 循环后用 `opendir("/proc/self/fd")` 计数验证 fd 不增长；`O_CREAT|O_EXCL` 与失败 `rename` 下源文件校验内容不变 |
| `stat`/`lstat`/`dirent`/`timeval`/时钟结构布局 | 全部逐字段转换，144B `GuestStat`（含 `$INODE64` 变体 `_stat$INODE64` 等）、1048B `GuestDirent`（`d_name` 偏移与 `d_namlen`）、`gettimeofday` 的 32 位 `tv_usec` 字段转换、`CLOCK_MONOTONIC`（Darwin 值 ≠ Linux 值）显式映射，均经来宾断言 |
| 不把整个 glibc 名称空间开放给来宾 | 通过：只在 `bindings[]` 登记显式安装名+精确 Mach-O 符号（`provides_library` 仅按登记列表，绝不调 `dlsym` 泛化兜底）；`mprotect` 有意**不绑定**（测试 `posix_unbound_mprotect_rejected` 证明保持拒绝），保留映射非执行与权限边界 |

## 3. 干净检出兼容与 SDK 快照
F 原测试通过 `$root/upstream/.../MacOSX.sdk` 现场提取常量。主集成者实测发现暂存/干净检出没有 `upstream/` 时该步骤失败，已修改 `tests/compat/posix/gen_darwin_header.py`：有 SDK 时现场提取并校验 292 项常量，无 SDK 时使用由同一脚本生成的 `tests/compat/posix/darwin_constants_snapshot.h` 并在 stderr 注明回退。已在无 `upstream/`、无 `logs/` 的暂存目录验证 32/32 与全量回归通过。

## 4. 明确不支持/近似项（不开放、不假成功）
- 未绑定：`mprotect`、`statfs`/`fstatfs`/`getfsstat`、`getattrlist`、`setxattr`、`getpwuid*`、`sysctl*`、socket 网络系列（socket 函数未开放）、文件后备可执行 `mmap`（保持私有匿名非执行映射）及 `$NOCANCEL` 变体（清单见 `d10-notes.md` §6）。
- 近似（已在报告注明，非静默伪装）：`O_SYMLINK` → Linux `O_NOFOLLOW`；`st_birthtimespec` 取 `st_ctimespec`；`st_dev`/`st_rdev` 编码截断高位 major/minor；`readdir` 的 `d_seekoff` 为 `telldir` cookie；文本处理遵循宿主 C locale（进程未调用 `setlocale`）；`wrap_read`/`wrap_write` 遵循 POSIX 单次调用语义不自动循环短读。
- 残余边界：`macho-run` 不是沙箱，来宾 fd 即宿主进程 fd，可在宿主用户权限范围内访问路径；文件测试自律限定在 `mktemp -d` 目录。真实 Office 未执行、未授权。
