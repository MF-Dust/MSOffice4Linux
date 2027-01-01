# D10 报告：libSystem 基础系统、文件、时间与内存 ABI 适配

## 1. 范围、所有权与基线

- 基线 HEAD：`96108329a271d4a27baa3496bbffe3b361e3fc06`（开工时记录）。
- 模块形式：所有 C++ 适配函数声明在 `namespace guest_posix` 内，命名统一为 `wrap_<名>`（共 131 个 `wrap_` 函数原型），纯 C++ 头文件 `compat/posix_abi.h` 不暴露任何会与全局 `struct stat`/`FILE` 冲突的裸类型名，通过 `&guest_posix::wrap_x` 取地址绑定（无需 `extern "C"`）。
- 本任务实际写入路径（严格限于说明书授权范围）：
  - `compat/posix_abi.h`（新建）
  - `compat/posix_abi.cpp`（新建）
  - `tests/compat/posix/`（新建：`run.sh`、`gen_darwin_header.py`、`posix_guest.c`、`neg_mprotect.c`、`libSystemFull.tbd`、`bindings.txt`、`include/**` 精简 Darwin 头）
  - `reports/d10/d10-notes.md`（本文件）
  - 私有隔离构建目录 `logs/agent-F/**`（按说明书用 `bash logs/prepare-agent.sh F` 从 Wave-1 快照创建，内部修改了副本的 `bindings.cpp` 与 `Makefile` 用于编译验证）。
- 未修改 `compat/loader.*`、`compat/bindings.cpp`、`compat/Makefile`、`tests/compat/libSystem.tbd`、`tests/compat/include/*`、`tests/test_compat.sh`、`reports/BLOCKERS.md`、`reports/PROGRESS.md`，未触碰 `build/compat/macho-run`；无 `git add/commit/checkout/restore/reset/clean`；未扫描或执行真实 Office / `dprefix-*`、未运行 Darling、未联网或安装包、未改 `upstream/`；文件测试全部在 `mktemp -d` 临时树中完成。所有来宾运行均带 `ulimit -c 0`、`timeout 10`、`</dev/null`、独立 `HOME`/`TMPDIR`。

## 2. 构建、测试命令与真实结果

### 私有 runner 构建（Clang 与 GCC 两套，各自独立 OUT、独立 HOME/TMPDIR、`-j2`）

```bash
bash logs/prepare-agent.sh F
# 将 compat/posix_abi.h、compat/posix_abi.cpp 拷入 logs/agent-F/compat-src/；
# 按 bindings.txt 在副本 bindings.cpp 加入 139 条 BIND、#include "posix_abi.h"，
# 移除副本中 SYSTEM(perror) 与 SYSTEM(fflush)，并在副本 Makefile OBJS 增加 $(OUT)/posix_abi.o。

HOME=$PWD/logs/agent-F/home-clang TMPDIR=$PWD/logs/agent-F/tmp-clang \
  make -s -C logs/agent-F/compat-src OUT=$PWD/logs/agent-F/build-clang -j2 CC=clang CXX=clang++

HOME=$PWD/logs/agent-F/home-gcc TMPDIR=$PWD/logs/agent-F/tmp-gcc \
  make -s -C logs/agent-F/compat-src OUT=$PWD/logs/agent-F/build-gcc -j2 CC=gcc CXX=g++
```

- 两套完整 runner 均成功链接（`build-clang/macho-run`、`build-gcc/macho-run`）。
- `posix_abi.cpp` 单独用 `clang++ -std=c++17 -Wall -Wextra -D_GNU_SOURCE` 与 `g++ -std=c++17 -Wall -Wextra -D_GNU_SOURCE` 编译均为 **0 警告**；放入 Makefile（`WARN = -Wall -Wextra`）整体构建也是 **0 警告**。Makefile 现有规则通过 `$(LLVM_CXXFLAGS)` 提供 `-std=c++17` 与 `-D_GNU_SOURCE`，**无需新增额外编译 flags**（`.cpp` 中的 `tm_gmtoff`、`tm_zone`、`timegm`、`strdup`、`strndup` 均可用）。

### 端到端来宾测试

```bash
bash tests/compat/posix/run.sh "$PWD/logs/agent-F/build-clang/macho-run"   # rc = 0
bash tests/compat/posix/run.sh "$PWD/logs/agent-F/build-gcc/macho-run"     # rc = 0
```

真实结果（日志保存在 `logs/agent-F/test-clang.log`、`logs/agent-F/test-gcc.log`）：

- Clang runner：`posix summary: passed=32 failed=0`，退出码 0。
- GCC runner：`posix summary: passed=32 failed=0`，退出码 0。
- 两套 runner 输出的 `PASS posix_*` 集合经 `diff` **完全一致**（32 项 PASS 名称及顺序一致）。
- 32 项构成：
  - 8 项脚本/宿主检查项：`posix_sdk_constants`（Python 调 `clang -E -dM` 从 SDK 提取 292 个常量并核对关键值，另从 Darling libc `_time.h` 提取 `CLOCK_*`）、`posix_guest_build`（`clang -target x86_64-apple-macos10.15 ... -Wall -Wextra -Werror` 零警告编译）、`posix_tbd_symbols`（`llvm-nm -u` 验证来宾二进制全部 150 个未定义符号均在 `libSystemFull.tbd` 中）、`posix_guest_exit_zero`、`posix_guest_pass_set`、`posix_guest_summary_count`、`posix_host_file_contents`（宿主 Python 独立检查 `atomic_target.txt` 内容为 `REPLACED`、临时文件已被 rename 移走、各测试临时文件/目录清理符合预期）、`posix_unbound_mprotect_rejected`（`mprotect` 不在 `libSystemFull.tbd`；用额外 tbd 强制链接出引用 `_mprotect` 的来宾，在私有 runner 中绑定阶段即被拒绝，rc=126，输出 `macho-run: missing import: /usr/lib/libSystem.B.dylib _mprotect`，且未输出 `MAIN_SHOULD_NOT_RUN`）。
  - 24 项来宾内部 `PASS posix_<name>` 测试项：
    `access`, `atomic_rename_enospc`, `clocks_sleep`, `conversions`, `dirent`, `env_ids`, `errno_strings`, `fcntl_dup`, `fd_no_leak`, `long_name_enametoolong`, `mmap_bounds`, `nonblock_eagain_perror`, `open_flags`, `permissions_missing`, `posix_memalign_realloc`, `random_entropy`, `short_rw_pio`, `snprintf_qsort_bsearch`, `stat_symlink`, `stdio_wrappers`, `strings_mem`, `time_calendar`, `unicode_paths`, `utimes`。

测试执行环境为普通用户 `mf`（非 root）：0555 目录下 `open(O_CREAT)`、`unlink` 与 0444 文件 `open(O_WRONLY)` 均真实返回 `-1` 且 Darwin `EACCES`(13)，测后恢复权限清理。来宾测试同时使用普通 `_stat`/`_lstat`/`_fstat`/`_fstatat`/`_readdir`/`_opendir` 和 `$INODE64` 变体符号，全部真实通过。

## 3. 映射表摘要与 SDK 来源

SDK 头文件根路径（只读）：
`upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/include/`（下文简称 `SDK/usr/include`）。
说明：该 SDK 自带 `time.h` 早于 macOS 10.12，尚无 `CLOCK_*` 宏；`CLOCK_*` 数值核对自同一仓库只读文件 `upstream/darling/src/external/libc/generated/private-include/_time.h` 的 `clockid_t` 枚举（211–224 行），并由 `gen_darwin_header.py` 每次测试自动提取和校验。

### 3.1 errno 映射

- 策略：`wrap___error()` 直接返回宿主 `&errno`（`int*`）。所有失败返回 `-1`/`NULL` 的 `wrap_` 函数在宿主失败后先读宿主 `errno`，经 `linux_to_darwin_errno()` 转换后写回宿主 `errno`；因此来宾 `*__error()` 读写与绑定符号 `___error` 指向的是同一个 `int`。`wrap_readdir` 调用宿主 `readdir` 前将宿主 `errno` 置 0：返回 NULL 且宿主 `errno != 0` 才映射错误码，正常到末尾返回 NULL 时 `errno` 保持 0（来宾测试断言 EOF 后 `errno == 0`）。
- `linux_to_darwin_errno()`：以 `switch` 覆盖 87 个宿主错误码（含 `case 0: return 0;`），其中 **54 个非恒等映射**，全部按 `SDK/usr/include/sys/errno.h` 与宿主 `<errno.h>` 数值核对生成：
  - 关键反转/差异：`EAGAIN` 11→35、`EWOULDBLOCK`→35、`EDEADLK` 35→11、`ENAMETOOLONG` 36→63、`ENOLCK` 37→77、`ENOSYS` 38→78、`ENOTEMPTY` 39→66、`ELOOP` 40→62、`ENOTSOCK` 88→38、`ENOTSUP` 95→45、`EINPROGRESS` 115→36、`EALREADY` 114→37、`EOVERFLOW` 75→84、`EILSEQ` 84→92、`ECANCELED` 125→89、`EOWNERDEAD` 130→105、`ENOTRECOVERABLE` 131→104。
  - 网络错误组（宿主 88–113 段）映射到 Darwin 38–61、64–65 段（如 `ECONNRESET` 104→54、`ETIMEDOUT` 110→60、`EHOSTUNREACH` 113→65）；IPC/STREAM 组（`ENOMSG` 42→91、`EIDRM` 43→90、`ENOSTR` 60→99 等）与 `EOWNERDEAD`/`ENOTRECOVERABLE` 同理转换。
  - 宿主 `EOPNOTSUPP` 与 `ENOTSUP` 同为 95，统一映射到 Darwin `ENOTSUP`=45。
  - 其余 Linux 专有错误码（如 `EKEY*`、`ELIB*`、`EUCLEAN` 等无 Darwin 对应项）回退映射到 Darwin `EIO`=5，绝不伪造成功。
- `darwin_to_linux_errno()`（供 `strerror` 反向查消息）：88 项显式映射，含 Darwin `ENOTSUP`(45)→宿主 `ENOTSUP`(95) 和 Darwin `EOPNOTSUPP`(102)→宿主 `EOPNOTSUPP`(95)。对于仅 Darwin 定义而在 Linux 无对应项的 errno（如 67 `EPROCLIM`、72–76、79–83 等部分平台/配额保留码），`strerror` 走回退格式 `"Unknown error: %d"`，写入函数内 `static thread_local char buf[64]`，线程安全且不占堆内存。
- `wrap_strerror`：先反向映射成宿主 errno 再调宿主 `strerror`，保证 Darwin 35 对应宿主 `EAGAIN` 消息 `"Resource temporarily unavailable"`，而非 `"Resource deadlock avoided"`（来宾断言 `strerror(35)` 含 `temporarily` 且不含 `deadlock`/`dead lock`，与 `strerror(11)` 文本不同）。
- `wrap_strerror_r`：POSIX 签名返回 `int`（0 或 Darwin `ERANGE`=34），使用长度检查拷贝 `strerror` 文本，不调用 GNU 版 `strerror_r`。
- `wrap_perror`：读取当前 `errno`（Darwin 数值）经 `wrap_strerror` 转换后向 `stderr` 输出 `"prefix: msg\n"`（无前缀或空前缀时只输出 `msg\n`）。在来宾中通过 `pipe`+`dup`/`dup2` 捕获 stderr，逐字节比对 `posix_probe: <strerror(35)>\n` 与 `posix_enoent: <strerror(ENOENT)>\n`，精确匹配。

### 3.2 `open` / `fcntl` 标志与 `AT_*` 常量（SDK `sys/fcntl.h`）

Darwin 与 Linux `open` 标志对照（转换逻辑逐位判断，绝不透传）：

| 含义 | Darwin 值 | Linux 宏/转换行为 |
|---|---|---|
| `O_RDONLY` / `O_WRONLY` / `O_RDWR` | `0x0` / `0x1` / `0x2` | 同值（访问模式 3 判为非法返回 Darwin `EINVAL`=22） |
| `O_NONBLOCK` | `0x4` | `O_NONBLOCK` |
| `O_APPEND` | `0x8` | `O_APPEND` |
| `O_SYNC` | `0x80` | `O_SYNC` |
| `O_NOFOLLOW` | `0x100` | `O_NOFOLLOW` |
| `O_CREAT` | `0x200` | `O_CREAT`（Linux 对应值不同，核心测试验证不截断） |
| `O_TRUNC` | `0x400` | `O_TRUNC` |
| `O_EXCL` | `0x800` | `O_EXCL` |
| `O_NOCTTY` | `0x20000` | `O_NOCTTY` |
| `O_DIRECTORY` | `0x100000` | `O_DIRECTORY` |
| `O_SYMLINK` | `0x200000` | 近似映射为 `O_NOFOLLOW`（语义近似：不跟随符号链接打开链接本身） |
| `O_DSYNC` | `0x400000` | `O_DSYNC` |
| `O_CLOEXEC` | `0x1000000` | `O_CLOEXEC` |
| `O_NOFOLLOW_ANY` | `0x20000000` | **显式拒绝**返回 `-1`，Darwin `EINVAL`=22 |

- 任何不在上述支持掩码内的标志位（`O_SHLOCK` 0x10、`O_EXLOCK` 0x20、`O_ASYNC` 0x40、`O_EVTONLY` 0x8000、`O_RESOLVE_BENEATH` 0x1000、`O_UNIQUE` 0x2000、`O_CLOFORK` 0x08000000、`O_EXEC` 0x40000000、`O_SEARCH` 等）一律返回 `-1` 与 Darwin `EINVAL`。
- 可变参数：`wrap_open`/`wrap_openat` 仅在 `flags` 含 Darwin `O_CREAT`(0x200) 时执行 `va_arg(ap, unsigned int)` 并传 `mode & 07777` 调三参 `open`/`openat`，否则调两参形式。`wrap_creat` 复用 `O_CREAT|O_WRONLY|O_TRUNC`。
- `fcntl`（`F_*` 数值来自 SDK `sys/fcntl.h`）：
  - `F_DUPFD`(0)、`F_GETFD`(1)、`F_SETFD`(2)、`F_GETFL`(3)、`F_SETFL`(4)（Darwin 与 Linux 这五项数值恰好相同，但显式按 cmd 分支处理）；`F_DUPFD_CLOEXEC` Darwin **67** → 宿主 `F_DUPFD_CLOEXEC`。
  - `FD_CLOEXEC` 两边均为 1；`F_SETFD` 只传 `arg & FD_CLOEXEC`，`F_GETFD` 返回 `r & FD_CLOEXEC`。
  - `F_SETFL` 参数先经 `convert_setfl_flags` 转换 Darwin `O_APPEND`(0x8)/`O_NONBLOCK`(0x4)/`O_SYNC`(0x80)/`O_DSYNC`(0x400000)，忽略访问模式位，其余位拒绝 `EINVAL`；`F_GETFL` 把宿主状态标志反向转换回 Darwin 标志（测试空管道非阻塞设置与读取均通过）。
  - 其它 `F_GETLK`/`F_SETLK`/`F_GETOWN`/`F_FULLFSYNC` 等 cmd 显式返回 Darwin `EINVAL`。
- `AT_*`（SDK `sys/fcntl.h`）与转换：
  - `AT_FDCWD`：Darwin `-2` → 宿主 `AT_FDCWD`（Linux `-100`）。`dirfd >= 0` 直接传；其它负 `dirfd`（包括 `-5` 等）一律返回 `-1` 与 Darwin `EBADF`(9)。
  - `AT_SYMLINK_NOFOLLOW`：Darwin `0x20` → 宿主 `AT_SYMLINK_NOFOLLOW`（`0x100`），用于 `fstatat` 与 `utimensat`（其它 flag 位拒绝 `EINVAL`）。
  - `AT_REMOVEDIR`：Darwin `0x80` → 宿主 `AT_REMOVEDIR`（`0x200`），仅 `unlinkat` 支持该 flag（其它位拒绝 `EINVAL`）。
  - `AT_EACCESS`：Darwin `0x10` → 宿主 `AT_EACCESS`（`0x200`），`faccessat` 支持 `0` 或 `AT_EACCESS`（如 `AT_SYMLINK_NOFOLLOW` 等其它 flag 返回 Darwin `EINVAL`）；`F_OK=0/R_OK=4/W_OK=2/X_OK=1` 两边一致并校验非法位（`mode & ~7` 拒绝）。

### 3.3 Darwin `struct stat`（`GuestStat`）

来源：`SDK/usr/include/sys/stat.h` 的 `__DARWIN_STRUCT_STAT64`（`__DARWIN_64_BIT_INO_T=1` 分支；`st_birthtimespec` 属于 `__DARWIN_STRUCT_STAT64_TIMES`，见 138–143 行），字段宽度来自 `SDK/usr/include/sys/_types.h`（`dev_t`=`__int32_t`、`mode_t`=`__uint16_t`、`nlink_t`=`__uint16_t`、`off_t`=`__int64_t`、`blkcnt_t`=`__int64_t`、`blksize_t`=`__int32_t`），`ino_t`/`ino64_t` 为 8 字节，`timespec` 为 `{long tv_sec; long tv_nsec;}` 16 字节。另用 LLVM IR（`clang -target x86_64-apple-macos10.15 -isysroot ... -S -emit-llvm` 编译 `offsetof` 全局数组）交叉确认与下表完全一致，并用 Python `ctypes` 独立复核：

- `sizeof(GuestStat) = 144`（`align 8`），所有偏移写入 `static_assert`：

| 字段 | 类型 | 偏移 | 字段 | 类型 | 偏移 |
|---|---|---|---|---|---|
| `st_dev` | `int32_t` | 0 | `st_birthtimespec` | `timespec`(16B) | 80 |
| `st_mode` | `uint16_t` | 4 | `st_size` | `int64_t` | 96 |
| `st_nlink` | `uint16_t` | 6 | `st_blocks` | `int64_t` | 104 |
| `st_ino` | `uint64_t` | 8 | `st_blksize` | `int32_t` | 112 |
| `st_uid` | `uint32_t` | 16 | `st_flags` | `uint32_t` | 116 |
| `st_gid` | `uint32_t` | 20 | `st_gen` | `uint32_t` | 120 |
| `st_rdev` | `int32_t` | 24 | `st_lspare` | `int32_t` | 124 |
| `st_atimespec` | `timespec` | 32 | `st_qspare[2]` | `int64_t[2]` | 128 |
| `st_mtimespec` | `timespec` | 48 | | | |
| `st_ctimespec` | `timespec` | 64 | | | |

- `st_mode`：`S_IFMT` 用显式 switch 将宿主 `S_IFIFO`/`S_IFCHR`/`S_IFDIR`/`S_IFBLK`/`S_IFREG`/`S_IFLNK`/`S_IFSOCK` 映射为 Darwin 常量（核对结果两边 `S_IF*` 与 `07777` 权限位数值一致），`st_mode` 取低 16 位。
- `st_dev`/`st_rdev`：Darwin `dev_t` 是 32 位 BSD 编码，用宿主 `major()`/`minor()` 重新编码为 `(major << 24) | (minor & 0xffffff)`，避免直接截断 Linux 64 位 dev_t 编码。
- `st_atimespec`/`st_mtimespec`/`st_ctimespec` 由宿主 `st_atim`/`st_mtim`/`st_ctim` 逐字段填入；`st_flags`、`st_gen`、`st_lspare`、`st_qspare` 清零。Linux `stat(2)` 无创建时间，本模块将 `st_birthtimespec` 近似填为 `st_ctimespec`（见残留风险说明）。
- 原子写入语义：先调宿主 `stat`/`fstat`/`lstat`/`fstatat` 到局部 `struct stat`，**只有成功后才一次性填充并写回来宾缓冲区**。来宾测试将 `struct stat` 预填 `0xAA` 再对不存在文件调 `stat`，断言 144 字节完全未变。
- 符号变体：`stat` 在真实 SDK 10.15 目标下编译为 `_stat$INODE64`（只读核实 `logs/loader-d5-wsvGuvoU/Word.json` 中 Word 引用 `_stat$INODE64`、`_lstat$INODE64`、`_fstat$INODE64`、`_fstatat$INODE64`），因此同时绑定普通与 `$INODE64` 两组符号（见 §6 清单），两者布局完全相同（144B）。

### 3.4 `dirent` 与目录句柄（SDK `sys/dirent.h`）

来源：`SDK/usr/include/sys/dirent.h` 的 `__DARWIN_STRUCT_DIRENTRY`（`d_name` 大小 `__DARWIN_MAXPATHLEN`=1024，无额外 `__d_padding` 字段）。`sizeof(GuestDirent)=1048`（align 8，尾部 3 字节对齐填充），LLVM IR 与 Python `ctypes` 复核一致。

| 字段 | 类型 | 偏移 |
|---|---|---|
| `d_ino` | `uint64_t` | 0 |
| `d_seekoff` | `uint64_t` | 8 |
| `d_reclen` | `uint16_t` | 16 |
| `d_namlen` | `uint16_t` | 18 |
| `d_type` | `uint8_t` | 20 |
| `d_name` | `char[1024]` | 21 |

- 宿主 `readdir` 指针绝不直接返回。`GuestDir` 为 `guest_posix` 命名空间内的不透明包装（定义在 `.cpp` 内，含宿主 `DIR *host` 和一份 `GuestDirent entry` 缓冲区），`readdir` 返回的是该 `GuestDir` 内部 `entry` 的地址（生命周期与 Darwin `readdir` 缓冲区语义一致，直到下一次同句柄读取或 `closedir`）。
- `d_ino` 取宿主 inode；`d_seekoff` 用宿主 `telldir(dir)` cookie 近似；`d_namlen = strlen(d_name)`（若 `strlen >= 1024` 报错 Darwin `ENAMETOOLONG` 63）；`d_name` 拷入并保证 NUL 结尾。
- `d_reclen` 采用 XNU `DIRENT_LEN(namelen)` 公式（`upstream/darling/src/external/xnu/bsd/vfs/vfs_syscalls.c` 9509 行）：`((sizeof(struct dirent) + (namlen + 1) - 1024 + 3) & ~3)`，对 64 位 `dirent`（sizeof 1048）等价于 `(namlen + 28) & ~3`，保证 4 字节对齐并至少容纳头部 21B+名称+NUL，上限截断到 1048。
- `d_type` 显式 switch 映射（SDK `DT_*` 值 `0/1/2/4/6/8/10/12` 与 Linux 对应宏核对一致，默认回退 `DT_UNKNOWN`=0，不强转未知值）。
- 所有权：`wrap_opendir`/`wrap_fdopendir` 分配 `GuestDir`（`new (std::nothrow)` 失败时关闭宿主 DIR 并返回 Darwin `ENOMEM` 12）；`wrap_closedir` 调宿主 `closedir` 释放宿主 `DIR*`（关闭对应 fd）并 `delete` 包装对象。`fdopendir` 成功后接管传入 fd，来宾测试验证 `closedir` 后原 fd 已关闭（`fcntl` 返回 `EBADF`）。

### 3.5 时间、时区、`timeval`/`timespec`/`tm` 与 `CLOCK_*`

- `GuestTimespec`：`{int64_t tv_sec; int64_t tv_nsec;}`，sizeof=16（两边 `long` 均为 8B，`static_assert(sizeof(long)==8)`）。
- `GuestTimeval`（SDK `sys/_types/_timeval.h`，`tv_sec` 为 `__darwin_time_t` 8B，`tv_usec` 为 `__darwin_suseconds_t` = `__int32_t`）：`{int64_t tv_sec; int32_t tv_usec;}`，sizeof=16、`tv_usec` 偏移 8（尾部 4B 填充），与 Linux `{long, long}` 显式逐字段转换，**绝不 memcpy 宿主 `struct timeval`**。
- `utimes`/`utimensat` 同理转换；`utimensat` 额外处理 Darwin `UTIME_NOW=-1`、`UTIME_OMIT=-2`（SDK `sys/stat.h` 578–579 行）到宿主 `UTIME_NOW`/`UTIME_OMIT`（Linux 分别为 `((1l<<30)-1)`、`((1l<<30)-2)`）的映射，`tv_nsec` 非 0–999999999 且非 `-1/-2` 返回 Darwin `EINVAL`。来宾测试验证了显式纳秒、`UTIME_OMIT` 保留旧 atime 与 `UTIME_NOW` 更新。
- `GuestTm`（SDK `_time.h` 79–91 行）：9 个 `int`（`tm_sec` 0 至 `tm_isdst` 32，4B 填充）+ `int64_t tm_gmtoff`（偏移 40）+ `char *tm_zone`（偏移 48），`sizeof=56`，与 glibc `struct tm` 字段逐个转换。`localtime_r`/`gmtime_r` 的 `tm_zone` 指向宿主时区静态字符串指针（生命周期与 Darwin `tm_zone` 指向 tz 静态区字符串的语义一致，不 strdup、不泄漏）。`mktime`/`timegm` 在宿主栈上执行后把规范化字段（含 `tm_yday`/`tm_wday`）写回 `*tm`。`tzset` 调宿主 `tzset`；测试环境 `TZ=UTC`，`1700000000` 解析为 `tm_year=123, tm_mon=10, tm_mday=14, tm_hour=22, tm_min=13, tm_sec=20` 并经 `timegm`/`mktime`/`strftime` 往返验证。`tzname`/`timezone`/`daylight` 全局数据符号**不绑定**（避免数据符号别名与初始化布局差异）。

`CLOCK_*` 转换表（Darwin 值来自上述 `private-include/_time.h`）：

| 常量 | Darwin ID | Linux 目标 | 说明 |
|---|---|---|---|
| `CLOCK_REALTIME` | 0 | `CLOCK_REALTIME` (0) | 精确 |
| `CLOCK_MONOTONIC` | 6 | `CLOCK_MONOTONIC` (1) | 精确（Darwin 非 1） |
| `CLOCK_MONOTONIC_RAW` | 4 | `CLOCK_MONOTONIC_RAW` (4) | 精确 |
| `CLOCK_MONOTONIC_RAW_APPROX` | 5 | `CLOCK_MONOTONIC_RAW` (4) | 近似（精度略保守） |
| `CLOCK_UPTIME_RAW` | 8 | `CLOCK_MONOTONIC` (1) | 近似（Linux BOOTTIME 含休眠而 MONOTONIC 不含；此处选择不含休眠语义） |
| `CLOCK_UPTIME_RAW_APPROX` | 9 | `CLOCK_MONOTONIC` (1) | 近似，同上 |
| `CLOCK_PROCESS_CPUTIME_ID` | 12 | `CLOCK_PROCESS_CPUTIME_ID` (2) | 精确语义 |
| `CLOCK_THREAD_CPUTIME_ID` | 16 | `CLOCK_THREAD_CPUTIME_ID` (3) | 精确语义 |

其它 clock id（如来宾测试的 9999）在 `clock_gettime`/`clock_getres` 中均返回 `-1` 并设 Darwin `EINVAL`=22。

## 4. 所有权与 `FILE*` 不透明策略

- `FILE*` 对来宾是不透明 token：在 `posix_abi.h` 中原型用 `void *` 表示 `FILE*`（ABI 完全相同），在 `.cpp` 内转换回宿主 `FILE*`，来宾测试头用不完整的 `struct guest_test_file` 声明 `FILE`，任何代码都无法按 Darwin `FILE` 结构字段解析它。
- 按说明书要求，保持 `___stdoutp`/`___stderrp` 现有绑定不动（`&stdout`/`&stderr`）。薄包装覆盖 `fopen/fclose/fflush/fread/fwrite/fgets/fputs/fgetc/fputc/feof/ferror/clearerr/fseek/ftell/rewind/fileno/fdopen`，把 `EOF`/短读错误上的宿主 errno 映射为 Darwin errno；`rewind`/`clearerr`/`feof`/`ferror` 返回语义本身兼容。glibc 支持 C11 `"x"` 模式（`"wx"` 已存在文件测试返回 NULL 且 Darwin `EEXIST`=17）。`fdopen` 打开的 `FILE*` 经 `fclose` 后底层 fd 关闭已验证。
- 其它内存所有权：
  - `wrap_realpath(path, NULL)` 用宿主 `realpath(path, nullptr)` 的 glibc `malloc` 分配返回，来宾 `free` 已绑定宿主 `free`（同一分配器，兼容）；非空 `resolved` 缓冲区先在宿主侧 `realpath(path, nullptr)` 再拷入并限制小于 Darwin `PATH_MAX`(1024)，避免 Linux `PATH_MAX=4096` 溢出来宾 1024B 缓冲区，超长路径返回 Darwin `ENAMETOOLONG`(63)。
  - `wrap_posix_memalign` 严格遵循 POSIX：返回错误码数值（Darwin `EINVAL`=22 / `ENOMEM`=12）而**不设置 errno**，参数非法或分配失败绝不修改 `*memptr`（来宾测试验证哨兵指针不变）。`wrap_realloc` 透传宿主 `realloc`。
  - `wrap_getenv` 返回宿主环境字符串指针（不释放）；`putenv` 使用宿主 `putenv`（语义一致，来宾测试用可写 `static char[]` 字符串传入）。
  - `wrap_qsort`/`wrap_bsearch` 透传宿主 `qsort`/`bsearch`（SysV ABI 兼容，来宾普通 C 比较器回调已在测试中真实调用并排序/查找成功）。
  - `wrap_getentropy`：长度 >256 返回 `-1` 并设 Darwin `EIO`=5；否则调宿主 `getentropy`。`arc4random` 循环读宿主 `getentropy` 4B；`arc4random_buf` 按 ≤256B 分块填充，`n=0` 安全；`arc4random_uniform` 采用标准 BSD 无偏拒绝采样（`min = (0u - upper_bound) % upper_bound`，拒绝 `< min`，`upper_bound < 2` 返回 0）。
- `mmap`/`munmap`/`madvise`：按说明书保持现有 `bindings.cpp` 绑定不动（`guest_mmap` 仅放行 `MAP_PRIVATE|MAP_ANON` 且非 `PROT_EXEC` 映射）。来宾测试确认 RW 匿名私有映射可写并 `munmap` 成功，`PROT_EXEC`(4) 与 `MAP_SHARED` 均被拒绝为 `MAP_FAILED` 且 `errno` 为 `EINVAL`(22)。`mprotect` **不绑定**，避免绕过该映射边界。
- 不重复绑定 `bindings.cpp` 已有的 `memcpy`/`memset`/`memcmp`/`strcmp`/`malloc`/`calloc`/`free`/`printf`/`fprintf`/`puts`/`setvbuf` 等。

## 5. 完整绑定 Mach-O 符号清单（本次新增 139 个精确符号，`bindings.txt` 与私有副本一致）

- `___stdoutp`/`___stderrp` 沿用现有绑定不动，不在下面 139 个新增 BIND 内；`___error` 为本次新增；`wrap_errno` 按说明书不做。
- errno/stdio/路径/目录/时间/内存/字符串/环境/随机全部 139 个符号如下（`wrap_` 函数名与符号对应关系逐行见 `tests/compat/posix/bindings.txt`）：

```
___error, _strerror, _strerror_r, _perror,
_open, _openat, _creat, _close, _read, _write, _pread, _pwrite, _lseek, _fsync,
_ftruncate, _truncate, _unlink, _unlinkat, _rename, _renameat, _mkdir, _mkdirat,
_rmdir, _link, _symlink, _readlink, _readlinkat, _realpath, _getcwd, _chdir,
_fchdir, _access, _faccessat, _chmod, _fchmod,
_stat, _stat$INODE64, _fstat, _fstat$INODE64, _lstat, _lstat$INODE64,
_fstatat, _fstatat$INODE64,
_dup, _dup2, _pipe, _fcntl, _isatty, _getpid, _getppid, _getuid, _geteuid,
_getgid, _getegid, _umask,
_opendir, _opendir$INODE64, _fdopendir, _fdopendir$INODE64,
_readdir, _readdir$INODE64, _closedir, _rewinddir, _rewinddir$INODE64,
_fopen, _fclose, _fflush, _fread, _fwrite, _fgets, _fputs, _fgetc, _fputc,
_feof, _ferror, _clearerr, _fseek, _ftell, _rewind, _fileno, _fdopen, _snprintf,
_time, _gettimeofday, _clock_gettime, _clock_getres, _nanosleep, _usleep, _sleep,
_utimes, _utimensat, _localtime_r, _gmtime_r, _tzset, _mktime, _timegm,
_difftime, _strftime,
_realloc, _posix_memalign, _memmove, _memchr, _strcpy, _strncpy, _strcat, _strncat,
_strncmp, _strcasecmp, _strncasecmp, _strchr, _strrchr, _strstr, _strspn, _strcspn,
_strpbrk, _strtok, _strtok_r, _strdup, _strndup, _strlen, _strnlen,
_getenv, _setenv, _unsetenv, _putenv, _qsort, _bsearch, _abs, _labs, _llabs,
_strtol, _strtoll, _strtoul, _strtoull, _strtod,
_arc4random, _arc4random_buf, _arc4random_uniform, _getentropy
```

- 符号命名核实：将引用上述函数的 C 文件用 `clang -target x86_64-apple-macos10.15 -isysroot <SDK> -c` 编译后 `llvm-nm -u` 实测（同时验证了 `__error` → `___error`，`openat` 在默认 `__DARWIN_NON_CANCELABLE=0` 下为 `_openat` 而非 `$NOCANCEL`）。`$INODE64` 后缀来自 `__DARWIN_ALIAS_I`/`__DARWIN_INODE64`（`opendir`、`fdopendir`、`readdir`、`rewinddir` 的 `__DARWIN_ALIAS_I` 在默认配置下为空后缀，故两组都绑）。
- `libSystemFull.tbd`：包含当前 `tests/compat/libSystem.tbd` 全部 72 个符号以及 `_optional`（与说明书列出的 `_optional` 一致），并集加上上述 139 个符号后去重共 **209 个导出符号**，`install-name: '/usr/lib/libSystem.B.dylib'`。

## 6. 明确不支持 / 未绑定清单与原因

- `_mprotect`：**有意不支持**。开放 `mprotect` 可能允许来宾把数据段改为 RWX 执行任意代码，破坏 `guest_mmap` 的非可执行映射边界。未列入 `libSystemFull.tbd` 也未绑定，负样本实测 `missing import` 拒绝（rc=126）。
- `O_NOFOLLOW_ANY`（0x20000000）：Darwin 特有的“路径任意组件均不得为符号链接”语义在 Linux `open` 中无单 flag 对应（`openat2` `RESOLVE_NO_SYMLINKS` 不同调用），显式拒绝 `EINVAL`，不静默降级为 `O_NOFOLLOW`。
- 不支持的 `O_*` 标志：`O_SHLOCK`、`O_EXLOCK`（BSD open 时 flock 语义 Linux `open` 无对应，绝不忽略导致锁语义虚假成功）、`O_ASYNC`、`O_EVTONLY`（kqueue 事件专用）、`O_EXEC`/`O_SEARCH`、`O_RESOLVE_BENEATH`/`O_UNIQUE`、`O_CLOFORK` —— 均返回 Darwin `EINVAL`。
- 不支持的 `fcntl` 命令：`F_GETLK`/`F_SETLK`/`F_SETLKW`/`F_SETLKWTIMEOUT`（`flock` 结构布局差异未转换）、`F_GETOWN`/`F_SETOWN`、`F_NOCACHE`、`F_FULLFSYNC`、`F_GETPATH` 等 —— 显式 `EINVAL`。
- 不支持的 `*at` flag：`fstatat` 仅 `AT_SYMLINK_NOFOLLOW`（`AT_REALDEV`、`AT_FDONLY` 等 Darwin 特有或 `AT_EACCESS` 返回 `EINVAL`）；`faccessat` 仅 `0` 或 `AT_EACCESS`（`AT_SYMLINK_NOFOLLOW` 在 Linux `faccessat` 无通用原生支持，返回 `EINVAL`）；`utimensat` 仅 `AT_SYMLINK_NOFOLLOW`。
- 未绑定的符号：
  - `tzname`、`timezone`、`daylight` 全局数据符号（数据对象别名与生命周期风险）。
  - `_openat$NOCANCEL` / `_read$NOCANCEL` 等 `$NOCANCEL` 变体（默认 macOS 10.15 编译不生成；若后续真实模块引用，语义同为非取消包装可直接复用）。
  - `fstatfs`/`statfs`/`getfsstat`（Word.json 中见 `_statfs$INODE64` 等文件系统统计结构，属于独立 `statfs` 布局模块，不在本批 D10 清单内，保留强导入缺失报错）、`getattrlist`/`fgetattrlist`、`setxattr` 系列、`getpwuid*`、`sysctl*`、socket 系列函数（socket 类型虽可透传但本批不在清单内，未绑定即不开放 glibc 命名空间）。
  - `mlock`/`mlockall`、`munlock`、`mmap` 文件映射等（保留现有边界）。
- 已绑定但内部有限制的点（非静默成功，错误路径均显式 errno）：
  - `O_SYMLINK` 近似为 `O_NOFOLLOW`。
  - `mktime`/`timegm` 返回 `-1` 时不强设 errno（1969-12-31 23:59:59 UTC 的合法时间戳本身就是 -1；溢出由宿主 errno 决定，未额外改写）。

## 7. 残留风险

1. **非沙箱边界**：`macho-run` 不是安全沙箱。文件描述符直接映射宿主进程 fd 号（`wrap_open` 返回宿主 fd），来宾可在宿主进程权限范围内读写任何路径（本测试自律限制在 `mktemp -d` 临时树与 `/dev/full`）。不能用于运行不受信代码。
2. **`mprotect` 未开放与 `mmap` 限制**：依赖文件映射可执行页（`MAP_PRIVATE` 文件映射）或运行时 `mprotect` 解锁可执行页的模块（如某些 C++ 异常表/JIT/ObjC 运行时技巧）会失败。保留这是安全边界决策，后续模块若受阻应显式申请并审查，不应绕过。
3. **语义近似项**：
   - `O_SYMLINK`→`O_NOFOLLOW`（打开的是链接本身 fd，但对该 fd 调 `read` 在 Linux 行为与 Darwin 细节可能不同；一般用于 `lstat` 类路径探测）。
   - `st_birthtimespec` 取 `st_ctimespec` 近似（`stat(2)` 无 birthtime；如后续需要精确创建时间可改 `statx`）。
   - `st_dev`/`st_rdev` 采用 32 位 `major<<24|minor` 编码（超高位 major/minor 会截断）。
   - `CLOCK_MONOTONIC_RAW_APPROX`/`CLOCK_UPTIME_RAW*` 的近似映射见上表。
   - `readdir` 的 `d_seekoff` 是宿主 `telldir` cookie（未绑定 `seekdir`/`telldir` 对外符号），不适合直接当内核目录偏移使用。
   - `strftime`/`strerror`/`strtod`/`strcasecmp` 文本与格式行为遵循宿主 glibc（`macho-run` 从不调用 `setlocale`，宿主保持默认 C locale，与 Darwin 默认 C locale 下 ASCII 行为一致；非 C locale 名称未支持）。
   - `wrap_read`/`wrap_write` 未自动循环重试短读或 `EINTR`（遵循 POSIX 单次调用语义，测试程序自行循环处理，符合 D10“短读写”要求）。

## 8. 主集成者合入说明（重要）

1. **`compat/Makefile`**：在 `OBJS` 中**追加** `$(OUT)/posix_abi.o`（不要覆盖 `OBJS` 行，当前主仓 `Makefile` 已被其他模块加入 `$(OUT)/libsystem_extra.o` 等项）。现有模式规则 `$(OUT)/%.o: %.cpp` 的 flags（`-Wall -Wextra $(LLVM_CXXFLAGS) -fexceptions`）已足够，无需任何额外 CPPFLAGS/CXXFLAGS。
2. **`compat/bindings.cpp`**：
   - 顶部加 `#include "posix_abi.h"`。
   - **必须移除或替换**原有的 `SYSTEM(perror)` 和 `SYSTEM(fflush)`（`bindings.txt` 已包含 `BIND(system_lib, "_perror", &guest_posix::wrap_perror)` 与 `BIND(system_lib, "_fflush", &guest_posix::wrap_fflush)`；不替换会留下死代码重复项或前向冲突，虽然 `resolve()` 线性查找先匹配项，但重复条目不干净）。
   - 将 `tests/compat/posix/bindings.txt` 中全部 139 条 `BIND(system_lib, ...)` 原样粘贴进 `bindings[]`（注意行尾逗号格式已就位）。
   - 与当前主仓 `bindings.cpp`（已含 `libsystem_extra`）的符号重叠检查结果：除 `_perror`/`_fflush` 外 **0 重叠**。若合并时又有其它新模块（如 `common_libs`）也绑定了同名 libSystem 符号，因 `resolve()` 采用数组**顺序首个匹配**，主集成者必须显式去重并选定唯一语义正确的实现。
   - 保留 `___stdoutp`/`___stderrp`、`guest_mmap`/`guest_madvise`、`munmap`、内存/分配等现有绑定不动。
3. **`stat`/`readdir` 符号变体**：本清单同时提供普通符号与 `$INODE64` 变体（Word 实测引用 `_stat$INODE64` 等，见 §3.3），全部指向同一套 144B `GuestStat` 与 1048B `GuestDirent` 转换函数。若其它模块也绑了 `_stat$INODE64`，务必确认对方也按 64 位 ino + `st_birthtimespec`（144B）布局实现，否则同一符号绑错布局会导致来宾内存破坏。
4. **`.tbd` 与回归**：来宾链接用 `tests/compat/posix/libSystemFull.tbd`（或将其新增符号合并进 `tests/compat/libSystem.tbd`）。合入后建议用主构建树分别运行 `tests/compat/posix/run.sh`（默认参数即 `$root/build/compat/macho-run`）以及 `tests/test_compat.sh` 全量回归；本次按硬边界未改动默认运行器。
