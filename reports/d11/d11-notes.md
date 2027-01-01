# D11 隔离模块验收记录：pthread、同步原语、Blocks 与最小调度队列（方案 C / Agent H）

记录时间：2026-01-01（本地时区 +0800）
工作区基线：`git rev-parse HEAD` = `96108329a271d4a27baa3496bbffe3b361e3fc06`（仓库含多个并行 Agent 的未提交改动；本 Agent 只写说明书允许路径）
宿主工具链：GCC `16.2.1 20261122`（`gcc`/`g++`）、Clang `23.1.7`（`clang`/`clang++`）、`ld64.lld`（`clang -target x86_64-apple-macos10.15 -fuse-ld=lld`）、`llvm-nm` / `llvm-config 23.1.7`。

---

## 1. 文件清单与硬边界核对

仓库内新增/修改的**仅限**以下路径（全部为新建）：

- `compat/threading.h`：`namespace guest_threading` 下只声明 `wrap_...` 原型（64 个 `wrap_*` 函数原型：63 个绑定给 Mach-O，另加 `wrap_guest_thread_live_count` 仅作宿主泄漏诊断不绑定；去注释核对无其他函数声明；不 include `<pthread.h>` 等冲突头；dispatch block 在声明中以 `void *block` 传递，使包含方无需 `-fblocks`）。
- `compat/threading.cpp`：模块实现。显式 `-Wall -Wextra -Werror` 在 `g++`（无 `-fblocks`）与 `clang++` 下均零警告编译通过。
- `compat/blocks_runtime/`：
  - `Block.h`、`Block_private.h`、`runtime.c`、`data.c`：从 `upstream/darling/src/external/compiler-rt/lib/BlocksRuntime/` **逐字节复制**（保留 Apple 2008–2010 MIT 版权头）。
  - `config.h`：Linux 适配（仅定义 `HAVE_SYNC_BOOL_COMPARE_AND_SWAP_INT 1` 与 `HAVE_SYNC_BOOL_COMPARE_AND_SWAP_LONG 1`，替代上游 `config.h` 的 OSAtomic / AvailabilityMacros / TargetConditionals / libkern 宏；不改 `runtime.c` 源码）。
  - `LICENSE.txt`：完整 MIT 许可证文本与 Apple 版权归属、compiler-rt 双许可证说明。
  - `README.md`：来源路径、许可证、Linux 适配点、警告豁免与已核对符号表。
- `tests/compat/thread/`：
  - `run.sh`（来宾测试入口，可传 runner 路径参数）、`run-host-race.sh`（宿主 TSan 与 ASan+UBSan+LSan 竞态/内存检查入口）
  - `darwin_thread.h`、`dispatch_min.h`（freestanding Darwin 测试声明与常量）
  - 来宾夹具：`t_mutex_cond.c`、`t_threads.c`、`t_once_tsd.c`、`t_cxa_atexit.c`、`t_blocks.c`、`t_dispatch_serial.c`、`t_dispatch_conc.c`、`t_dispatch_main.c`、`t_tls_isolation.c`、`t_cpp_thread_local.cpp`、`tls_probe.c`（D9.2 能力探针，不计入 PASS）
  - 未绑定边界负例：`missing_pthread_cancel.c`、`missing_dispatch_source.c`
  - 宿主压力/竞态驱动：`host_test.cpp`
  - `libSystemThread.tbd`（复制仓库 `tests/compat/libSystem.tbd` 全部 symbols 后追加本模块符号并去重，单一 `install-name: '/usr/lib/libSystem.B.dylib'`，测试时只链接这一个 libSystem `.tbd`；另含 `_pthread_cancel`、`_dispatch_source_create` 两个真实 libSystem 导出项用于验证强导入缺失报错 rc=126，但二者**故意不放入** `bindings.cpp`）
  - `bindings.txt`（3 行 `#include` + 70 行可直接粘贴的 `BIND(system_lib, ...)`，与私有快照 `bindings.cpp` 逐行一致已脚本核对）
  - `make-snippet.txt`（精确 `OBJS`、规则、`-Wno-*` 局部豁免、链接库与绑定说明；私有快照 `Makefile` 用同样规则实测 GCC/Clang 构建链接通过）
- `reports/d11/d11-notes.md`（本文件）。

未改动仓库的 `compat/Makefile`、`compat/bindings.cpp`、`compat/loader.*`、`compat/tls.*`、`tests/compat/libSystem.tbd`、`tests/test_compat.sh`，未覆盖 `build/compat/macho-run`（其 mtime 为本次开工前的 `2027-01-01 18:31:28 +0800` 时钟下值，未变），未 `git add/commit/checkout/restore/reset/clean`，`git diff --cached` 为空，未修改 `upstream/`，未运行 Darling，未扫描/执行真实 Office 或 `dprefix-*`，未联网或安装系统包。

私有构建目录：`logs/agent-H/compat-src`（由 `bash logs/prepare-agent.sh H` 从 wave1 快照生成）。
- 在私有快照中同步了 `threading.h/.cpp`、`blocks_runtime/`、`bindings.cpp`（插入 `bindings.txt` 原文行）和 `Makefile`。
- 上述 wave1 私有快照 `lifecycle.cpp` 保留 wave1 scaffold（`guest_exit` = `std::_Exit(status)`，符合说明书允许）；测试早期仓库 `compat/tls.cpp` 尚为 scaffold 时，曾按说明书许可将 Agent B 早期私有 `tls.cpp` 拷入该私有快照做初轮 TLS 联测（仓库 `tls.cpp` 始终未由本 Agent 修改）。
- **补充：当前仓库官方 D9.1/D9.2 版本联测（最终一轮权威验证）**：测试尾声 Agent A 的正式 `lifecycle.cpp`（424 行）与 Agent B 的正式 `tls.cpp`（18.1K）以及其他 Agent 的模块已被合入仓库 `compat/`。为此另建私有副本 `logs/agent-H/compat-integ`（`cp -a compat/` 后**只加入**本模块 `threading.h/.cpp`、`blocks_runtime/`、按 `make-snippet.txt` 同样规则追加 Makefile、按 `bindings.txt` 原样加入 3 行 include + 70 行 BIND），分别用 GCC 与 Clang 构建出私有 runner `logs/agent-H/integ-gcc/macho-run` 与 `logs/agent-H/integ-clang/macho-run` 并跑 `run.sh`：两者**全部 12/12 PASS、`failed=0 skipped=0`、退出码 0**，连跑 4 轮全过（即 TLS 联测与正式 `lifecycle.cpp` 的 `exit(0)` 路径也已在本模块私有副本中用仓库当前正式 A/B 代码实测通过）。

---

## 2. ABI 核对事实（全部实测/读 SDK 核实，不靠猜）

### 2.1 结构大小与常量（MacOSX.sdk）

核对来源：`upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/include/sys/_pthread/_pthread_types.h`、`pthread.h`、`pthread_impl.h`、`sys/errno.h`，以及 `upstream/darling/src/external/libc/include/_time.h`。

用 `clang -target x86_64-apple-macos10.15 -isysroot <MacOSX.sdk>` 编译 `_Static_assert` 全部通过（`logs/agent-H/work/sz2.c` 输出 `SIZES_OK`）：

| 类型 | Darwin 定义/总大小 | 静态初始化 `__sig`（`pthread_impl.h`） |
|---|---|---|
| `pthread_t` | `struct _opaque_pthread_t *`（8 字节指针） | —（我们用 `GuestThread*` 地址作来宾 `pthread_t`） |
| `pthread_key_t` | `unsigned long`（8 字节；宿主 glibc 是 4 字节 `unsigned int`） | — |
| `pthread_mutex_t` | `long __sig; char[56]` = **64B** | `PTHREAD_MUTEX_INITIALIZER` `0x32AAABA7`；ERRORCHECK `0x32AAABA1`；RECURSIVE `0x32AAABA2`（FIRSTFIT `0x32AAABA3` 懒创建按 NORMAL 处理） |
| `pthread_cond_t` | `long __sig; char[40]` = **48B** | `0x3CB0B1BB` |
| `pthread_once_t` | `long __sig; char[8]` = **16B** | `0x30B1BCBA` |
| `pthread_rwlock_t` | `long __sig; char[192]` = **200B** | `0x2DA8B3B4` |
| `pthread_attr_t` / `mutexattr` / `condattr` | 64B / 16B / 16B | 用 side-table 键判断有效性，无效 attr 返回 `EINVAL` |

关键常量差异（已用宿主程序实测对比，绝不直接透传）：

| 常量 | Darwin | Linux 宿主 | 处理 |
|---|---|---|---|
| `EDEADLK` | 11 | 35 | 映射表转换 |
| `EAGAIN` | 35 | 11 | 映射表转换 |
| `ETIMEDOUT` | 60 | 110 | 映射表转换 |
| `EBUSY` | 16 | 16 | 映射 |
| `EINVAL` | 22 | 22 | 映射 |
| `ENOMEM` | 12 | 12 | 映射 |
| `EPERM` | 1 | 1 | 映射 |
| `ESRCH` | 3 | 3 | 映射 |
| `EEXIST` | 17 | 17 | 映射 |
| `EINTR` | 4 | 4 | 映射 |
| `ENOTSUP` | 45 | 95（`EOPNOTSUPP`） | 映射（独立 `if (e == EOPNOTSUPP)` 避免重复 case） |
| `EOVERFLOW` | 84 | 75 | 映射 |
| `ECANCELED` | 89 | 125 | 映射 |
| `PTHREAD_CREATE_JOINABLE` / `DETACHED` | 1 / 2 | 0 / 1 | 显式映射；宿主线程统一以 joinable 创建，需要 detach 时再调宿主 `::pthread_detach` |
| `PTHREAD_MUTEX_NORMAL` / `ERRORCHECK` / `RECURSIVE` | 0 / 1 / 2 | 0 / **2 / 1**（与 Darwin 相反！） | `MutexSlot` 构造函数显式映射到 `PTHREAD_MUTEX_NORMAL`/`ERRORCHECK`/`RECURSIVE` |
| `CLOCK_REALTIME` / `CLOCK_MONOTONIC` | 0 / **6**（见 `libc/include/_time.h:163-166`） | 0 / 1 | `condattr` 记录 Darwin clock id（0 或 6，其他返回 22）；`CondSlot` 创建宿主 cond 时用 `::pthread_condattr_setclock` 设成对应宿主时钟（`CLOCK_MONOTONIC` 或 `CLOCK_REALTIME`），因此 `cond_timedwait` 的 `abstime` 基准与宿主 cond 一致可直接传给宿主 `pthread_cond_timedwait` |

SDK `sys/errno.h` 实测核对：`EPERM=1, ESRCH=3, EINTR=4, EDEADLK=11, ENOMEM=12, EBUSY=16, EEXIST=17, EINVAL=22, EAGAIN=35, ENOTSUP=45, ETIMEDOUT=60, EOVERFLOW=84, ECANCELED=89`。宿主 `pthread_*` 返回错误码本身（不设 `errno`），全部经 `map_host_rc`/`host_errno_to_darwin` 转换后返回来宾。

### 2.2 Mach-O 符号拼写实测（`llvm-nm -u` 与 `nm`）

编译来宾 `-fblocks` 对象 `t_blocks.c` 后 `llvm-nm -u` 实测（完整输出在 `logs/agent-H/evidence/blocks_undef.txt` 及 `all_guest_imports.txt`）：

- Blocks 未定义符号：`__Block_copy`、`__Block_release`、`__Block_object_assign`、`__Block_object_dispose`、`__NSConcreteStackBlock`、`__NSConcreteGlobalBlock`（`llvm-nm` 字符串含两个前导下划线，即 C 符号 `_Block_copy`、`_NSConcreteStackBlock` 等的 Mach-O 名字）。宿主 `data.o` 导出 `_NSConcreteStackBlock` 等 6 个数组与 `_Block_copy_error`，`runtime.o` 导出 `_Block_copy` 等（`nm` 实测清单见 `logs/agent-H/evidence/host_blocks_nm.txt`）。绑定表达式写 `_NSConcreteStackBlock`（数组首地址即 block `isa`）与 `&_Block_copy` 等。
- C++ `thread_local` 非平凡构造/析构对象（`t_cpp_thread_local.cpp` 单独编译 `.o` 后 `llvm-nm -u`）：`___dso_handle`、`__tlv_atexit`、`__tlv_bootstrap`（`__tlv_atexit` 两个下划线 = C 函数 `_tlv_atexit`；`__tlv_bootstrap` 已在基础 `bindings.cpp` 绑定）。**没有** `___cxa_guard_*` 依赖，也不依赖 `libc++`。`___dso_handle` 由 LLD `-nostdlib` 内部启动对象提供（链接时实测 LLD 报 duplicate 后移除自写定义即通过，最终链接产物未定义导入只剩 `__tlv_atexit`、`__tlv_bootstrap`、pthread 和 libc 基础函数）。段类型为 `__thread_bss`（`0x12`）和 `__thread_vars`（`0x13` TLV 描述符），**无** `0x15` init-func 指针节。
- `__cxa_thread_atexit`（C 标识符两个下划线）对应 Mach-O `___cxa_thread_atexit`（三个下划线），已绑定 `wrap_cxa_thread_atexit(fn, obj, dso)`；`__tlv_atexit` 绑定 `wrap_tlv_atexit(fn, obj)`，二者共用每线程 LIFO 析构链。

---

## 3. 核心设计要点与已验证的安全性质

### 3.1 Side-table 与锁纪律

- 所有 mutex/cond/once/rwlock/attr/mutexattr/condattr 全部以“来宾地址 `uintptr_t` -> 宿主 Slot”存放在 `Registry` 映射中，由短临界区 `std::mutex g_reg.mu`（或 `tsd_mu`）保护；`MutexSlot`/`CondSlot`/`RwSlot` 内含真正宿主 `pthread_mutex_t`/`pthread_cond_t`/`pthread_rwlock_t`。
- `pthread_mutex_init` 写对应类型的 `__sig`；`lock`/`trylock` 在 side-table 未命中且 `__sig` 匹配已知静态初始签名时，在 `g_reg.mu` 保护下懒创建默认类型 slot（并发首次 lock 同一静态锁只建一次）。`__sig` 不匹配且不在表中 -> 返回 Darwin `EINVAL`（22）。`destroy` 先调宿主 destroy，成功才从表删除并清 `__sig=0`，失败（如忙锁宿主返回 `EBUSY`）保留表项并返回映射错误码。
- **严格锁纪律**：拿到 `slot`/`cs` 指针后即释放 `g_reg.mu`，宿主 `pthread_mutex_lock`、`cond_wait`、`cond_timedwait` 以及一切来宾回调（`start_routine`、`init_routine`、TSD 析构、`__cxa_thread_atexit`/`_tlv_atexit` 析构、Block invoke、队列任务）均在**不持有注册表锁、不持有队列锁**的情况下执行。`pthread_once` 的 `os->mu` 也在调 `init_routine()` 前释放。来宾可重入调用 `dispatch_async` 或 `pthread_once` 不会死锁（有专门重入测试）。
- `cond_timedwait` 预检 `abstime != NULL` 且 `0 <= tv_nsec < 1000000000`（否则 `EINVAL` 22）；宿主返回的 `ETIMEDOUT`（110）映射为 Darwin `ETIMEDOUT`（60）。
- `pthread_once`：`OnceSlot` 状态 0/1/2 + `mu`/`cv`，状态 0 置 1 记 `owner`（当前 `GuestThread*`）后解锁执行 `init_routine()`，完成后置 2 并 `broadcast`。并发等待者在状态 1 时 `cond_wait`；若 `owner == 当前线程`（同线程递归 once）返回 `EDEADLK`（11）而不卡死（来宾测试内实调验证返回 11）。

### 3.2 线程生命周期与 `pthread_exit` 的重要工程决策

- `GuestThread` 含 `mtx`/`cv`/`done`/`joined`/`detached`/`result`/`exit_value`/`exited_explicitly`、原子 `refs`（初值 2：创建者句柄 ref + 运行线程 ref）、`host_tid`、`is_main` 等。主线程静态 `main_gt`（`is_main=1`），来宾 `pthread_self()` 返回 `GuestThread*`。非 `wrap_pthread_create` 创建的宿主线程（如全局队列池 worker 执行任务时调 `pthread_self()`）按需建立轻量 `GuestThread` 包装并用专用 TSD key 析构释放，`pthread_main_np()` 对其返回 0。
- **宿主线程创建入口**为 `extern "C"` 普通函数 `guest_thread_entry`（不使用 `std::thread`，避免析构 `terminate` 与强制 unwinding 冲突）。
- **`pthread_exit` 用 `_setjmp`/`_longjmp` 跳回宿主线程入口帧，再正常 `return` 出宿主线程入口函数**（本机实测验证后的选择，原因两条均有实测依据）：
  1. 来宾是映射在匿名内存中的 Mach-O 映像，其 `__eh_frame`/`__compact_unwind` **从未注册到宿主 ELF libgcc unwinder**（无对应 `PT_GNU_EH_FRAME`/`__register_frame`）。若 `wrap_pthread_exit` 直接调宿主 `::pthread_exit`，glibc 走 `_Unwind_ForcedUnwind` 穿越来宾栈帧时找不到 FDE，会跨不过来宾帧而异常终止。
  2. `sigsetjmp`/`siglongjmp`（及 `setjmp`/`longjmp`）在本机 Clang 23 TSan 下触发 `ThreadSanitizer: can't find longjmp buf` CHECK 崩溃（clang 将 setjmp 内建化为 builtin 导致 TSan 未登记 buf，实测复现 `jmp_tsan*.cpp`）；改用 **`_setjmp`/`_longjmp`** 后 TSan 完整跑通 0 报告（实测 `jmp_tsan5` 输出 `JMP_OK rc=0`）。
  - 跳转目标在同一宿主线程自己的栈上（向上跳回本线程入口帧，完全合法的 longjmp），随后从 `guest_thread_entry` 普通 `return` 触发 glibc **正常 TSD 析构循环**（用户 TSD 析构、`_tlv_atexit`/`__cxa_thread_atexit` 链和完成通知 key 都执行）。来宾 `pthread_exit` 的指针值在跳转前写入 `gt->result`（`gt->mtx` 保护），`pthread_join` 取回精确值（嵌套 4 层调用帧后 `pthread_exit` 测试取回 `0xABCDEF12` 精确指针）。
  - **明确记录的限制/边界**：此 `pthread_exit` 路径跳过中间来宾 C++ 自动局部对象析构（POSIX 本身只要求取消清理回调与 TSD 析构；跨来宾/宿主边界的 C++ 栈展开属 D12 范围，D12 前不支持也不伪造）。来宾普通 C++ 异常越界到宿主帧同样属 D12 未支持范围（代码中绝不用 `catch(...)` 吞异常）。
- **TSD 析构完成后 `pthread_join` 才返回的双重保证**：完成通知放在专用 TSD key `g_done_key` 的析构器 `thread_done_tsd_cb` 中（首行先把 TSD 值设为 `NULL` 防止 glibc 下一轮重复调用，再置 `done=true`、broadcast `gt->cv`、释放运行 ref），此外 `wrap_pthread_join` 在观察到 `done` 后还调用宿主 **`::pthread_join(gt->host_tid, nullptr)`**——既回收宿主 NPTL 线程栈/TCB（防止只 detach/不回收造成的宿主栈泄漏），又保证连后续 TSD pass 和宿主退出收尾也全部完成后才返回给来宾。
- 句柄安全（无 UAF、无 ABA 误判）：`GuestThread` 使用**不复用地址的 slab 池**分配（每块 128 个原始字节槽位，地址绝不重复分配给别的线程，进程退出时释放原始字节页），`gt_release` 归零时只减计数不销毁 `mtx`/`cv`、不归还单槽地址。因此重复 `pthread_join`、已 detach 后再 `detach`/`join`、并发 join/detach 都在 `gt->mtx` 下读到真实终态标志并返回 Darwin `EINVAL`（22），绝不解引用已释放内存，也不会出现“旧墓碑地址被 `new` 复用导致误拒新线程 join”（开发中曾用有界墓碑地址集合，被 slab 前 LSan/TSan 测试暴露地址复用 ABA 后立即改为非复用 slab 方案，TSan 随后全绿）。
  - 说明：slab 原始字节内存作为全局 `Registry` 可达内存保留到进程退出（不是 LSan 泄漏，LSan 0 报告）；活跃句柄计数 `wrap_guest_thread_live_count()` 在全部 join/detach 完成后严格回到 0（宿主压力驱动断言通过）。
- `pthread_join` 错误语义（报告明确）：`t == NULL` -> `ESRCH`(3)；自 join -> `EDEADLK`(11)；已 detach / 已 joined / 并发 detach 获胜 -> `EINVAL`(22)。`pthread_detach` 对已 detach 或已 joined -> `EINVAL`(22)。
- TSD key：来宾 `uint64_t` 包装宿主 4 字节 `pthread_key_t`；有效 key 集合用 `tsd_mu` 保护。越界（高 32 位非 0）或未分配/已删除 key：`get` 返回 `NULL`、`set` 与 `delete` 返回 `EINVAL`(22)。TSD 析构函数指针直接交给宿主 `pthread_key_create`（x86_64 C ABI 一致），由 glibc 在线程退出阶段按 POSIX 规则调用——普通 `return` 和 `pthread_exit`（`_longjmp` 回入口后正常返回）两条路径均各执行一次（来宾与宿主双重测试通过）。
- `__cxa_thread_atexit` / `_tlv_atexit`：每线程单链表头插（新节点在表头），宿主 key `g_tlv_key` 析构器每次**先摘下表头节点再调析构函数**（不持任何锁）：回调期间新注册的析构器插回当前链表表头，下一个立即被执行，构成真 LIFO。测试验证注册序 `1,2,3,4,5` 且 5 的析构里再注册 6 时，执行序精确为 **`5,6,4,3,2,1`**（普通 return 与 `pthread_exit` 各 6 线程验证通过）。防失控上限 4096 次/线程，超限节点释放内存但不再调用，绝不死循环；结束时仅当 TSD 槽仍指向本链表时清 `NULL` 并释放链表头，因此 glibc 不会二次调用本析构器，也不会漏掉回调内新注册项（早期版本因在析构末尾无条件清槽覆盖回调内新注册导致第 6 项丢失，修复后实测精确通过）。

### 3.3 Blocks（compiler-rt MIT BlocksRuntime）

- 本地把 `runtime.c`、`data.c` 编译成宿主 `.o` 链入 `macho-run`（无 ObjC、无 GC，`isGC=false`）。
- `threading.cpp` 为同时兼容 **g++（不支持 `-fblocks`）与 clang++**，自身代码不写 block 字面量：block 存为 `void*`，调用经 `Block_private.h` 的 `Block_layout` 读取 `invoke` 指针调用（SysV AMD64 block 首参为 block 自身地址，与零参/一参 block 的 ABI 一致——本模块 dispatch block 全为零参 `void (^)(void)`），复制/释放调 `_Block_copy`/`_Block_release`（`Block.h` 的 C 函数，无 `-fblocks` 依赖）。因此 GCC 构建的私有 runner 与 Clang 构建行为完全一致（实测两套 runner 均全过）。
- 队列与 `dispatch_sync` 绝不裸传栈 block 到异步队列：
  - `dispatch_async` 入队前 `_Block_copy(block)` 到堆，任务执行完在 `run_qitem` 中 `_Block_release`（即使队列 shutdown 丢弃未执行任务也逐一 `_Block_release`）。
  - `dispatch_sync`/`dispatch_sync_f` 使用栈上 `{mu, cv, done, ...}` 上下文，`ctx` 入队，调用线程在 `cv` 上等待 `done`，执行方先执行完 block/fn 再置 `done` 并发信号，调用方重新持锁唤醒后才销毁 `mu/cv` 返回（出栈前执行方已结束访问上下文）。`dispatch_sync` 直接传调用者栈上的 block 但调用者全程阻塞不返回，生命周期严格覆盖执行期。

### 3.4 最小调度队列与信号量（及不移植完整 libdispatch 的依据）

- **未采用完整 libdispatch 的评估依据**（方案第 9 节复用规则）：SDK `dispatch/queue.h`、`object.h` 只公开 API，但上游 libdispatch 实现深度耦合 Darwin 内核与用户态原语：Mach port（队列目标/唤醒端口、mach_msg）、kqueue/kevent（`dispatch_source_*` 事件源与全局事件循环）、`pthread_workqueue` / workqueue 内核 SPI（`pthread_workqueue.h` 不在基础绑定内）、以及 libSystem 内部队列结构（`_dispatch_main_q` 静态全局布局、`DISPATCH_GLOBAL_OBJECT` 宏把对象地址当全局变量符号引用——来宾编译若直接引用 `dispatch_get_main_queue()` 内联形式还会导入 `_dispatch_main_q` 数据符号而非函数，因此我们的测试头声明为普通 extern C 函数，由我们的 wrapper 返回宿主队列对象指针）。满足这些依赖需要移植 Mach IPC + kqueue + 线程池内核扩展，远超 D11“最小实现”边界。故按方案第 9 节“自建最小实现”规则自建窄实现，且强导入只绑定我们实现并验证过的公开函数。
- 队列模型：
  - `dispatch_queue_create(label, attr)`：`attr == NULL`（`DISPATCH_QUEUE_SERIAL`）创建串行队列，配 **1 个专属宿主 worker 线程**；`attr != NULL` 返回 `NULL`（并发任务请用 `dispatch_get_global_queue`，已在测试验证并在此写明）。
  - `dispatch_get_global_queue(priority, flags)`：返回单一共享**并发队列（4 个常驻 worker 线程共享一个 FIFO `deque`）**；`priority`（如 0/-2/2）与 `flags`（测试传 0）不影响返回值（同一指针，测试验证）。4 个 worker 在进程内常驻，测试用 4 任务同时到达的 barrier 证明并行度 >=4（若串行执行该测试必超时失败）。
  - `dispatch_get_main_queue()`：进程级串行主队列单例，**无后台 worker**，只由 `dispatch_main()` 在调用线程（主线程）循环 `cond_wait` 取任务执行（`dispatch_main` 不主动返回，与 Darwin 一致；测试中由 block 内 `exit(0)` 结束进程）。
  - 回调锁纪律：worker 在锁内从 FIFO 取出任务并出队后立即解锁 `q->mu`，再设置 `t_current_queue = q` 调用 `run_qitem`；执行完恢复 `t_current_queue` 再重新加锁。专门的重入测试在 q 的任务 block 内部再 `dispatch_async(q, inner)` 到同一 q——若持锁执行回调必死锁超时，实测正常完成。
  - 自 `dispatch_sync` 死锁检测：若目标队列 `== t_current_queue` 或 `q->serial && pthread_equal(q->worker_tid, pthread_self())`，打印诊断 `macho-run: dispatch_sync to current serial queue would deadlock` 到 stderr 后 `abort()`（按说明书指示）。宿主压力驱动在 fork 子进程中实测子进程收到 `SIGABRT`（宿主 sanitizer 日志里的这行 stderr 文案即此预期诊断）。
  - `dispatch_suspend`/`dispatch_resume`：计数 `suspended`（`suspend` +1，`resume` -1 到 0 时 `broadcast` `q->cv`）。worker 循环条件为 `(items.empty() || suspended > 0) && !shutting_down`，因此暂停时已出队在跑的任务跑完、未开始的留在队列不取；resume 后继续按 FIFO 执行。
  - `dispatch_retain`/`dispatch_release` 与退出清理：队列 `user_refs` 计数。`release` 减到 0 时置 `shutting_down=true` 并 `broadcast`；worker 跑完当前正在执行的任务后清空并释放剩余排队 block（`_Block_release`）并退出循环；`dispatch_release` 在外部线程调用时用宿主 `::pthread_join(wtid)` 等待 worker 完全退出后才 `delete q`（在 worker 自身上调用 release 则设 `delete_on_worker_exit` 由 worker 退出后自释放，避免自 join）。因此 **`dispatch_release` 返回到调用者后没有任何该队列的后台任务还在执行**。全局并发队列与主队列是 `is_singleton` 进程级对象，`dispatch_retain`/`release` 为安全 no-op（与 Darwin 对 global/main 队列的处理一致）。`dispatch_retain`/`release` 通过对象头 magic 同时兼容队列与信号量对象，`dispatch_semaphore_release` 直接转发到 `dispatch_release`。
  - 信号量 `dispatch_semaphore_create(value)`：`value < 0` 返回 `NULL`。`dispatch_semaphore_wait(sem, timeout)` 返回类型 `intptr_t`（SDK `semaphore.h:89`）：`0`（`DISPATCH_TIME_NOW`）立即尝试不阻塞；`DISPATCH_TIME_FOREVER`（`~0ull`）无限等待；**其他值按本任务说明书规定作为相对纳秒超时**（注意：上游 libdispatch 原生 API 把非 0 非 FOREVER 解释为绝对 `dispatch_time_t` 时间点，这里按 H 说明书明确要求实现为相对纳秒，特此写明差异）。超时返回非 0（`1`），成功返回 `0`。`dispatch_semaphore_signal` 唤醒一个等待者、计数 +1，按 SDK `semaphore.h:111` 注释返回“是否唤醒了等待线程”的 `long`/`intptr_t` 值（`waiters > 0` 返回 1，否则返回 0）。

### 3.5 明确不支持 / 不绑定的清单（保持强导入缺失报错，绝不做假成功桩）

以下符号**故意不绑定**到 `bindings.cpp`（`macho-run` 对强导入在 `main` 执行前拒绝并返回 `rc=126`）：

- `pthread_cancel`、`_tlv_atexit` 以外的取消控制：`pthread_testcancel`、`pthread_setcancelstate`、`pthread_setcanceltype`（**强制取消正在执行中来宾代码未支持**，只用队列 suspend/resume 表达可暂停语义）。已实测 `pthread_cancel` 负例来宾二进制：链接 `.tbd` 含该导出但绑定缺失，`macho-run` 输出精确 `missing import: /usr/lib/libSystem.B.dylib _pthread_cancel` 且 rc=126，`main` 中标记未打印。
- 全部 `_dispatch_source_*`（`dispatch_source_create`、`dispatch_source_cancel` 等事件源）。已实测 `dispatch_source_create` 强导入缺失 rc=126 和精确 missing import 报错。
- 其他未实现 pthread 接口如 `pthread_setschedparam`/`getschedparam`、`pthread_mutexattr_setprotocol`/`pshared`（**进程共享 `PTHREAD_PROCESS_SHARED` 同步原语不支持**，attr setters 未绑定；`rwlock_init` 的非 NULL attr 目前忽略，仅限私有进程内使用，见边界说明）、`pthread_attr_setstack`（自定义栈地址，避免来宾栈宿主管理风险；支持 `stacksize`）、`pthread_mach_thread_np`、`pthread_getname_np` 等均未绑定。
- 其他未实现 dispatch 接口：`dispatch_barrier_*`、`dispatch_group_*`、`dispatch_apply`、`dispatch_after`、`dispatch_time`/`dispatch_walltime`、`dispatch_once`（请用已实现的 `pthread_once`）、`dispatch_set_target_queue` 均未绑定。

---

## 4. 并发测试与隔离纪律（无假成功、无固定 sleep）

- 全部来宾测试由 `run.sh` 执行：外层 `(ulimit -c 0; export HOME="$td" TMPDIR="$td"; timeout 10 "$runner" "$bin" </dev/null >...)`，每个测试用 `mktemp -d "$work/case-XXXXXX"` 独立临时目录作独立 `HOME`/`TMPDIR`，`</dev/null` 关闭标准输入，core dump 关闭，超时上限 10s。
- 源码与脚本用 `grep` 核对：**没有任何 `sleep(`/`usleep(`/`nanosleep(` 固定休眠判断完成**。
- 同步手段全部用互斥锁 + 条件变量 barrier（`arrived` 计数 + `go` 标志）或信号量计数：
  - 关键并发栅栏的谓词广播统一使用 `pthread_cond_broadcast`（修复了早期测试夹具在“同一 condvar 上混合多个不同谓词却用 `cond_signal`”导致的信号被错误谓词线程抢走的夹具问题——gdb 证实宿主实现行为正确后修正夹具并连跑验证零抖动）。唯一保留 `cond_signal` 的测试是单等待者专用 cond 或一一交替的 ping-pong。
  - 有限超时兜底：来宾内 detached 完成等待用 `pthread_cond_timedwait` 带上界绝对时间；队列测试用 `dispatch_semaphore_wait(sem, 5000000000ULL)`（5s 相对 ns 上限，符合相对 ns 语义），外层脚本再用 `timeout 10` 兜底。`cond_timedwait` 超时测试用确定性的过去时间 `{1,0}` 立即返回验证 Darwin 60，唤醒测试用未来时间 `{4102444800,0}`（2100 年）配合持锁信号握手确定性唤醒，无时间竞态。
  - `dispatch_suspend` 测试的“未执行”断言用 `dispatch_semaphore_wait(s_sem, DISPATCH_TIME_NOW) != 0`（0 超时立即状态检查）+ 在全局队列完成 40 个有自旋工作量的任务并等完所有信号量后再次断言 `s_count == 0`，零固定 sleep。

---

## 5. D11 验收标准逐项对照与实测证据

本地实测使用最终 `-O2 -g` 私有 runner（GCC `logs/agent-H/out-gcc/macho-run`、Clang `logs/agent-H/out-clang/macho-run`），私有 `bindings.cpp` 与 `tests/compat/thread/bindings.txt` 逐行一致，`Makefile` 规则与 `make-snippet.txt` 一致，`threading.cpp` 与 `blocks_runtime/runtime.c` 等编译链接零警告（`-Wall`；`threading.cpp` 额外通过 `-Werror`）。

### 5.1 来宾 `run.sh` 结果

命令：

```bash
ulimit -c 0
bash tests/compat/thread/run.sh "$PWD/logs/agent-H/out-gcc/macho-run"
bash tests/compat/thread/run.sh "$PWD/logs/agent-H/out-clang/macho-run"
```

两套 runner 每次均输出同样 12 行 PASS：

```
PASS thread_mutex_cond
PASS thread_threads_lifecycle
PASS thread_once_tsd
PASS thread_cxa_thread_atexit
PASS thread_blocks
PASS thread_dispatch_serial
PASS thread_dispatch_concurrent_suspend
PASS thread_dispatch_main_affinity
PASS thread_missing_pthread_cancel_unbound
PASS thread_missing_dispatch_source_unbound
PASS thread_tls_isolation
PASS thread_cpp_thread_local_tlv_atexit
SUMMARY thread passed=12 failed=0 skipped=0
```

实测轮数（wave1 基私有快照 `-O2` 干净构建，含 `threading.o`）：
- GCC runner：`logs/agent-H/run-gcc.log`、`repeat-gcc-1..3.log`、`final-gcc.log`、`verify-gcc-final.log`、`final-check-gcc.log` 等共 **7 轮全部 `passed=12 failed=0 skipped=0`、退出码 0**（84 个用例次通过，0 失败）。
- Clang runner：对应 **7 轮全部 `passed=12 failed=0 skipped=0`、退出码 0**（84 个用例次通过，0 失败）。
- **基于仓库当前已合入 A/B 及其他模块的 `compat/` 私有集成副本 `logs/agent-H/compat-integ`**（仅加本模块与精确 Makefile/BIND 片段）：GCC 私有 runner `integ-gcc` 与 Clang 私有 runner `integ-clang` 各 **4 轮全部 `passed=12 failed=0 skipped=0`、退出码 0**（日志 `integ-gcc-run.log`、`integ-gcc-r1..3.log`、`integ-clang-run.log`、`integ-clang-r1..3.log`；共 8 轮、96 个用例次全过，含正式 A `lifecycle` 与正式 B `tls.cpp`）。
- `libSystemThread.tbd` 最终为 281 个去重符号（生成时仓库 `libSystem.tbd` 全部符号超集 + 本模块 70 个绑定符号 + 2 个负例导出符号 `_pthread_cancel`/`_dispatch_source_create`，Python 核对 281 项无重复、70 个 `BIND` 符号全部在其中）。
- 基线/旧 runner 缺口复现（10.1 检查表）：对未合入本模块的默认旧 runner `/home/mf/MSOffice4Linux/build/compat/macho-run`（只读执行，不覆盖）跑同一 `run.sh`：输出 `FAIL thread_* rc=126 missing import`（缺 `_pthread_rwlock_destroy`、`__NSConcreteStackBlock` 等），`passed=2 failed=8 skipped=2`、脚本 rc=1（日志 `logs/agent-H/run-default-build.log`）。证明测试确实检验了本模块绑定，旧版本无法通过，不存在假成功。旧 runner 上 `tls_probe` 未通过时 `run.sh` 的 `SKIP` 分支也如实打印 `SKIP` 并计入 `skipped`（不冒充 PASS）。

### 5.2 方案 D11 各条验收对照

| 验收项 | 实现与实测证据 | 结果 |
|---|---|---|
| 并行 once 仅执行一次 | `t_once_tsd.c`：16 线程 barrier 同时进入 `pthread_once`，`init_routine` 内用 `__sync` 冲突检测 + 200000 次自旋放大重叠窗口 + 内层递归 `pthread_once` 返回 `EDEADLK(11)`；join 后 `once_calls==1`、overlap=0、16/16 调用方看到完成态。宿主 `host_test` 另有 16 线程并发 `wrap_pthread_once` 计数 ==1。 | 通过（实测） |
| 不同线程 TLS 不串值（含 D9.2 联测） | `t_tls_isolation`（静态 `__thread` 初值 1234、zerofill、64B 对齐、4 线程同时存活验证地址两两不同且不等于主线程地址、改值后再同步互不串、主线程 TLS 未被 worker 改动、退出后再建 3 个新线程恢复初值 1234）；`t_cpp_thread_local`（`thread_local` 非平凡 C++ 类，6 个 worker 各自构造、同线程多次取址一致、跨线程实例地址不同、退出经 `__tlv_atexit` 各析构 1 次，join 后 ctor=6/dtor=6；再建 5 个新线程恢复初值 ctor=11/dtor=11，主线程未构造故计数精确）。 | 本地用私有快照中 B 的 `tls.cpp` **实测通过**（两套 runner 均 PASS）；合入主树后由主集成者重跑必跑确认（见第 7 节） |
| 串行任务有序 | `t_dispatch_serial`：串行队列 100 个任务记录提交序号，`order100[i] == i` 严格成立；两个不同串行队列各 30 个 `dispatch_async_f` 任务带自旋交错执行，各自队列内顺序检查全对、两个队列计数独立。 | 通过（两套 runner 实测） |
| 回调不持锁调用 | 队列任务 block 内部再 `dispatch_async` 到**同一队列**成功执行并 signal 信号量（若持队列锁执行回调必死锁）；`pthread_once` 在锁外调 `init_routine`（其内还成功调了重入检查并返回）；所有来宾析构、block、start_routine 均在注册表锁外调用（代码审查 + TSan 0 锁错误）。 | 通过（实测） |
| 重复建销线程不泄漏 | 来宾 10 波 x 20 = 200 个 joinable 线程全部创建/join 精确取回值 + 21 个 detach 路径线程 + 200 线程后 fd/TSD 正常；宿主驱动另做 **25 批 x 20 = 500 个 joinable 线程**（半数 `pthread_exit`）+ **100 个 detached 线程**（事件驱动 cond 有限超时等待 TSD 析构计数到 600 且 `wrap_guest_thread_live_count()==0`），`/proc/self/fd` 前后计数差 == 0；ASan+LSan 退出泄漏检查 0 报告。 | 通过（实测 + LSan） |
| 同步/异步派发与主线程亲和性 | `dispatch_async`/`dispatch_sync`/`dispatch_async_f`/`dispatch_sync_f` 覆盖；worker pthread 内 `dispatch_sync` 到串行队列阻塞取回 `77`；q1 任务内嵌套 `dispatch_sync` 到 q2 取回 `99`。主队列：`t_dispatch_main` 向 `dispatch_get_main_queue()` 先排 3 个 block 再调 `dispatch_main()`，block 检查 `pthread_main_np()==1`、`pthread_equal(pthread_self(), main_tid)`、严格 FIFO 序号 0/1/2 后打印 `MAIN_QUEUE_MAIN_THREAD_OK` 并 `exit(0)`。脚本检查真实进程 rc=0 且输出含标记，两套 runner 均通过（证明任务跑在主线程且非伪造输出）。 | 通过（两套 runner 实测） |
| 取消（suspend/resume 语义）与退出无后台任务残留 | `dispatch_suspend` 后提交 5 任务：0 超时信号量非 0、`s_count==0`、完成其他队列 40 任务后仍 `s_count==0`；`dispatch_resume` 后 5 任务按序全部完成。`dispatch_release` 在正常空闲及挂起状态均安全回收（挂起丢弃未开始任务并 `_Block_release`、worker join 后返回），释放后完成更多其他队列任务验证原队列计数零增长。不支持 `pthread_cancel`/`dispatch_source_cancel`（负例 rc=126 实测）。 | 通过（实测） |
| Blocks 复制/释放/捕获对象生命周期 | `t_blocks`：栈 block 捕获值直调；`Block_copy` 到堆跨栈帧返回调用；`__block` 两 block 共享存储与直接改值；嵌套 block 捕获（`_Block_object_assign`/`dispose`）跨函数生命周期正确；全局 block `Block_copy` 返回同指针且 release 安全；8 线程 barrier 同步并发对同一堆 block `Block_copy`/`invoke`/`Block_release` 各 3000 次零错误；中文 UTF-8 字符串与 `malloc` 缓冲捕获生命周期；200 轮反复 heap 分配释放。宿主驱动另有 8 线程并发 copy/release/nested byref 压力，LSan 验证所有堆 block/byref 节点全部回收。 | 通过（两套 runner + LSan 实测） |
| 目标未支持项不绑定 | `pthread_cancel`、`dispatch_source_create` 两个强导入缺失负例来宾精确 rc=126 且输出 `missing import: /usr/lib/libSystem.B.dylib <精确符号名>`，且未打印 `main` 内标记。 | 通过（两套 runner 实测） |

### 5.3 宿主竞态与内存检查（真实 TSan 与 ASan/UBSan/LSan）

命令：`bash tests/compat/thread/run-host-race.sh`（编译产物放脚本内 `mktemp -d`，运行各自用独立 `mktemp -d` HOME/TMPDIR、`ulimit -c 0`、`</dev/null`、`timeout 60`）。脚本编译并运行：

1. `clang++ -fsanitize=thread`（C runtime 用 `clang -fsanitize=thread` 编译）+ `TSAN_OPTIONS=halt_on_error=1:detect_leaks=1` -> 输出 `PASS thread_host_tsan`
2. `clang++ -fsanitize=address,undefined` + `ASAN_OPTIONS=detect_leaks=1`、`UBSAN_OPTIONS=halt_on_error=1`（含 LeakSanitizer） -> 输出 `PASS thread_host_asan_ubsan`

两种构建内部都真实运行并打印（实测日志 `logs/agent-H/evidence/final-host/tsan.log` 与 `asan.log`）：

```
PASS host_self_sync_abort
PASS host_mutex_once_stress
PASS host_cond_monotonic_clock
PASS host_thread_lifecycle_tsd
PASS host_queues_blocks_lifecycle
HOST_ALL_OK
```

- 本机 TSan **可用**（未出现容器 ASLR `unexpected memory mapping` 错误），`halt_on_error=1` 下 **0 data race 报告**。
- `host_cond_monotonic_clock`：宿主按 `CLOCK_MONOTONIC` 计算 `now+60ms` 的 `abstime` 调 `wrap_pthread_cond_timedwait`（clock=6 的 condattr），实测返回 Darwin `ETIMEDOUT`(60) 且实测等待耗时在 45ms–2000ms 区间——证明宿主 condvar 确实创建在 `CLOCK_MONOTONIC` 基准上（若错用 REALTIME 会因时间戳在 1970 年而 <1ms 立即返回）。
- ASan+UBSan+LSan：`detect_leaks=1` 退出时 **0 内存泄漏、0 UB、0 ASan 错误**；`t_blocks` 同类的嵌套/`__block` 堆 block 全部释放（`dispatch_async` 的 `_Block_copy`/`_Block_release` 入队出队配对）均被验证。
- 额外交叉验证：用 `g++ -fsanitize=address,undefined` 编译 `compat/threading.cpp` 并与 Clang `-fblocks` 编译的 `host_test.cpp` 链接跑 ASan+LSan，同样全部通过、0 报告（输出 `HOST_ALL_OK rc=0`）。
- 轮数：最终 `run-host-race.sh` 共完整跑过 **3 次独立完整执行 + 1 次最终单独执行**，每次 TSan 与 ASan/UBSan 两项均 PASS、rc=0；最终源码另存编译的 TSan 与 ASan 二进制各再跑 1 次也全 PASS。

---

## 6. D9.2 TLS 联测本地实测与待集成复验范围

- **已本地实测**（两个层次的私有构建均通过）：
  1. wave1 私有快照 + 私有 TLS 实现的 GCC/Clang runner；
  2. **当前仓库 `compat/`（含官方 Agent A `lifecycle.cpp` 与官方 Agent B `tls.cpp` 及已合入的其他模块）+ 仅本模块改动的私有副本 `logs/agent-H/compat-integ` 构建的 GCC 与 Clang runner（`integ-gcc`/`integ-clang`）**。
  在以上 runner 上实测 PASS 的 TLS 相关项：
  - `thread_tls_isolation`（C `__thread` 初值/bss/64B 对齐/多线程同时存活隔离/退出后新线程恢复初值 + `pthread_create` 线程生命周期）：全部实测 PASS。
  - `thread_cpp_thread_local_tlv_atexit`（C++ `thread_local` 动态构造 + `_tlv_atexit` 析构 + `__tlv_bootstrap` TLV 描述符，配合 D11 每线程析构链和线程生命周期）：全部实测 PASS。
- **主集成后仍须复验的项**（遵守“不覆盖 `build/compat/macho-run`”铁律，未在正式 `build/compat/macho-run` 上做替换）：
  - 主集成者完成全部剩余合入并正式构建 `build/compat/macho-run`（及 GCC 构建）后，重跑：
    `bash tests/compat/thread/run.sh "$PWD/build/compat/macho-run"`。
  - `run.sh` 内建 `tls_probe`（极简 `static __thread` Mach-O）自动检测 D9.2 是否就绪：就绪时必跑 `thread_tls_isolation` 与 `thread_cpp_thread_local_tlv_atexit` 并计入 PASS；若某 runner 未集成 D9.2 TLS 则明确输出 `SKIP` 并计入 `skipped`（绝不假 PASS）。无 TLS 但有本模块绑定的 runner 预期结果为 `passed=10 failed=0 skipped=2`。
  - 注意 A 模块合入后的交互：`lifecycle` 完整版 `guest_exit` 会先跑 `cxa_finalize`/terminators 再退出（`t_dispatch_main` 的 block 在**主线程**内调 `exit(0)` 并先 `fflush(0)`，符合正常主线程退出路径，兼容 A 模块正式实现；若 terminators 表非空也会走 A 模块正式终止器逻辑）。`t_cxa_atexit` 中 `__cxa_thread_atexit` 绑定的是本模块 `wrap_cxa_thread_atexit`（3 参数 `fn, obj, dso`），与 A 模块的进程级 `__cxa_atexit`（`___cxa_atexit`，不同符号）互不冲突；`dso` 参数在本模块忽略（每线程析构顺序只取决于 LIFO），符合窄范围语义。

---

## 7. 主集成合入精确说明

### 7.1 源码文件（已在仓库目标位置，直接保留）

- `compat/threading.h`、`compat/threading.cpp`
- `compat/blocks_runtime/`（整个目录：`Block.h`、`Block_private.h`、`runtime.c`、`data.c`、`config.h`、`LICENSE.txt`、`README.md`）

### 7.2 `compat/Makefile` 合入

与 `tests/compat/thread/make-snippet.txt` 完全一致（注意 Makefile recipe 行以 Tab 开头）：

1. 在 `OBJS = ...` 列表末尾追加（或用 `OBJS +=` 单独一行）：
   `$(OUT)/threading.o $(OUT)/blocks_runtime/runtime.o $(OUT)/blocks_runtime/data.o`
2. 可追加 `CPPFLAGS += -Iblocks_runtime`（源码内已用 `"blocks_runtime/Block.h"` 相对包含，加它也不冲突）。
3. 添加以下规则（放在 `$(OUT)/%.o` 通用规则前后均可，显式目标规则优先）：

```make
$(OUT)/threading.o: threading.cpp threading.h | $(OUT)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(WARN) $(LLVM_CXXFLAGS) -fexceptions -pthread -MMD -MP -c $< -o $@

$(OUT)/blocks_runtime/runtime.o: blocks_runtime/runtime.c blocks_runtime/config.h | $(OUT)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -fPIC -Wall -Wno-unused-function -Wno-unused-but-set-global -pthread -MMD -MP -c $< -o $@

$(OUT)/blocks_runtime/data.o: blocks_runtime/data.c | $(OUT)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -fPIC -Wall -pthread -MMD -MP -c $< -o $@
```

- 要点：`threading.cpp` **不需要也不能给 g++ 加 `-fblocks`**（代码刻意只用 `Block_layout->invoke` 与 `_Block_copy`/`_Block_release`，使 GCC runner 与 Clang runner 同样工作）；链接行已有 `-pthread` 与 `-lm`，**不需要任何额外库**（x86_64 无需 `-latomic`）；`-include $(OBJS:.o=.d)` 已覆盖新 `.o`（显式规则也带 `-MMD -MP`）。
- 已用完全相同的规则在私有快照 `Makefile` 上跑通 `make OUT=... -j2 CC=gcc CXX=g++` 与 `CC=clang CXX=clang++`，两套完整 `macho-run` 均链接成功。

### 7.3 `compat/bindings.cpp` 合入

- 把 `tests/compat/thread/bindings.txt` 中 3 行 `#include`（`"threading.h"`、`"blocks_runtime/Block.h"`、`"blocks_runtime/Block_private.h"`）加到 `compat/bindings.cpp` 顶部 include 区。
- 把该文件中全部 **70 行** `BIND(system_lib, "...", ...)`（以 `,` 结尾）原样粘贴进 `bindings[]` 数组内（`system_lib` 已在 `bindings.cpp` 定义为 `"/usr/lib/libSystem.B.dylib"`）。在 `blocks_runtime/Block.h` / `Block_private.h` 中这些 C 函数与 `_NSConcrete*` 数组均已包在 `extern "C"` 中，C++ 直接取地址无需额外 extern 声明（私有快照实测编译通过）。
- 与仓库当前 `bindings.cpp` 检查：**0 个符号与现有 `BIND` 或 `SYSTEM(...)` 冲突，不替换任何现有绑定**（已脚本扫描核对）。
- 不改动 `provides_library` / `list_exports` 逻辑（数组新增项自动使 `list_exports` 多出这 70 个 libSystem 符号，安装名不变）。若主集成需要合并 `--exports` 基线快照，新增 70 项均为本阶段已实测的 `libSystem.B.dylib` 导出。
- 提醒：`bindings.cpp` 不要绑定 `pthread_cancel`、`dispatch_source_*` 等未支持符号，否则会使我们的 `thread_missing_*_unbound` 负例测试失败（负例要求它们保持强导入缺失 rc=126）。

### 7.4 测试 `.tbd` 与运行命令

- `tests/compat/thread/libSystemThread.tbd` 自包含 `libSystem.B.dylib` 符号表（单 install-name），`run.sh` 只链接它，避免两个同 ID libSystem `.tbd` 并列冲突。注意主集成时其他模块也会往仓库 `tests/compat/libSystem.tbd` 加符号，本文件是生成时刻的仓库副本超集（281 项）；本模块来宾测试不依赖其他 Agent 的 POSIX 符号。
- 合入重建后运行（脚本只读传入的 runner，不会重建或覆盖它）：

```bash
ulimit -c 0
bash tests/compat/thread/run.sh "$PWD/build/compat/macho-run"
bash tests/compat/thread/run-host-race.sh
```

---

## 8. 已知边界、残余风险与回滚/下一项

- **非复用 slab 句柄内存策略**：`GuestThread` 槽位地址不重复利用以保证任何陈旧 `pthread_t` 句柄查询都安全返回 `EINVAL`（无 UAF），其原始字节存储在全局 `Registry` 中可达、进程退出时统一释放。代价是长期极端频繁建线程进程会保留少量句柄结构存储（每次约几百字节线性增长，远超常规量时才可见）；活跃对象数在全部线程 join/退出后严格为 0（宿主测试断言）。这比重复使用裸地址产生 ABA/UAF 更安全。
- **`pthread_exit` 不展开来宾 C++ 局部自动对象析构**（见 3.2，D12 边界）；`__cxa_thread_atexit`/`_tlv_atexit` 与 TSD 析构在 `pthread_exit` 和正常返回时均完整运行。
- **`_setjmp`/`_longjmp` 不保存/恢复信号掩码**（来宾调用 `pthread_exit` 不改信号屏蔽字，普通路径无影响）。
- **导出非 `static` 的全局 `__thread` 变量限制**：开发中发现来宾 `__thread int tls_val`（非 static）被导出到 Mach-O export trie 时，现有 `loader.cpp` 拒绝并报 `unsupported export flags 0x1 for symbol _tls_val`（属 D8/D9 loader 现有导出 flags 检查边界，不在本任务文件所有权内，未改 loader）。因此 `t_tls_isolation.c` 使用 `static __thread`（`tls_probe.c` 也是 `static __thread`），已实测完整通过 TLS 分配/隔离/退出清理/新线程恢复初值。建议 TLS/loader 负责人后续评估对 thread-local 导出 flags 的支持范围。
- **`pthread_rwlock_init` 非 NULL attr**：忽略 attr 值按默认私有读写锁处理（不伪造进程共享支持）；`dispatch_queue_create` 非 NULL attr 返回 `NULL`；`dispatch_semaphore_wait` 非 0 非 FOREVER 参数按 H 说明书为相对 ns 而非上游绝对 `dispatch_time_t`——均已在对应章节写明，后续如 Word 实际导入需要绝对 `dispatch_time`/`dispatch_walltime` 或 `dispatch_group`，需另立项薄适配并补测试。
- 回滚办法：本模块全部文件均为新增，删除 `compat/threading.{h,cpp}`、`compat/blocks_runtime/` 与对应 Makefile/BIND 行即可干净回滚，不影响其他模块。
