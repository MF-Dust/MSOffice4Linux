# D12 子集验证记录（Agent I：guard、operator new/delete、纯虚诊断与异常边界负例）

日期：2027-01-01（工作区实测）
负责范围（方案 C 的 D12 可安全独立验证子集）：

1. Itanium 函数局部静态量 guard（`__cxa_guard_acquire` / `__cxa_guard_release` / `__cxa_guard_abort`）。
2. `operator new` / `operator delete` 系列（普通、`new[]`、对齐 `align_val_t`、sized delete、nothrow 组合）。
3. `__cxa_pure_virtual` 与 `__cxa_deleted_virtual` 诊断陷阱。
4. 跨来宾 dylib 的虚表/虚函数覆盖调用、`new/delete` 跨库配对、多宿主线程驱动下的局部静态单次初始化与析构顺序；以及“异常不抛穿未验证边界”的负例和 `--exports` 反向证明。

**明确声明：本模块只覆盖 D12 的一个独立子集，不代表 D12 整体完成。** 按方案计划，D12 整体状态应由主集成者如实标为“部分验证 / 异常与 libc++ 整体阻塞”。本模块在 D5 的 libc++ 缺口上**没有任何跨库运行时覆盖**：所有新增符号均只绑定在 `/usr/lib/libSystem.B.dylib`（`system_lib`）下。D5 基线中 Word 启动候选 `libc++.1.dylib` 强导入为 **0 / 406**（`reports/d5/D5-STARTUP.md:76` 表格行 `libc++.1.dylib | 0 / 406 | 0 / 404 | 0 / 401 |`，TSV 明细 `reports/d5/D5-SYSTEM-LIBRARIES.tsv:44` 的 required 406 项）；该 406 个强导入以及 `/usr/lib/libc++.1.dylib` 安装名下的 libc++ 接口仍绝大部分未覆盖。本模块也未覆盖 RTTI `dynamic_cast`/`typeid` 语义、跨帧 C++ 异常抛出/捕获/栈展开、来宾内 `pthread_create` 并发（依赖 D11/H，改用宿主多线程驱动代替）。

---

## 1. 独占写入文件清单（未越界修改共享文件）

- `compat/cxx_abi.h`（新建）：`namespace guest_cxx` 下 `wrap_...` 函数原型。
- `compat/cxx_abi.cpp`（新建）：guard、new/delete、纯虚/已删除虚函数 wrapper 实现。
- `tests/compat/cxx/`（新建目录内 11 个文件）：
  - `run.sh`（可执行，0755）：接受可选 `$1` runner 绝对路径，默认 `<repo>/build/compat/macho-run`（只读执行，绝不覆盖）；每项输出 `PASS cxx_<name>` / `FAIL` / `SKIP`，末尾输出 `SUMMARY cxx passed=... failed=... skipped=...`，`failed != 0` 退出 1。
  - `bindings.txt`：顶部 `#include "cxx_abi.h"` 与 25 行精确 `BIND(system_lib, "<Mach-O 符号>", &guest_cxx::wrap_...)` 行。
  - `libSystemCxx.tbd`：复制仓库 `tests/compat/libSystem.tbd` 全部符号（当前实测 72 个）后追加绑定的 25 个精确 Mach-O 符号并去重，共 **97** 个唯一符号，`tbd-version: 4`，安装名 `/usr/lib/libSystem.B.dylib`。
  - 来宾夹具：`fixture_types.h`、`guest_lib_a.cpp`、`guest_lib_b.cpp`、`guest_main.cpp`、`throw_negative.cpp`。
  - 宿主测试源码：`host_tests.cpp`（链接 `cxx_abi.cpp` 直测）、`host_driver.cpp` + `driver_support.cpp`（宿主多线程驱动，使用 `LoadedProgram` 加载来宾可执行文件并从宿主 `std::thread` 调用导出的来宾 C++ 包装函数）。
- `reports/d12/d12-notes.md`：本报告。
- 私有快照与私有构建产物（仅在 `logs/agent-I/` 下，仓库未跟踪区）：`logs/agent-I/compat-src`（`bash logs/prepare-agent.sh I` 创建）及其 `out-gcc`、`out-clang` 等独立 `OUT` 目录。未改 `compat/Makefile`、`compat/bindings.cpp`、`compat/loader.*`、`compat/lifecycle.*`、`tests/compat/libSystem.tbd` 根文件，未动 `build/compat/macho-run`，未做任何 `git add/commit/checkout/restore/reset/clean`，未扫描或运行真实 Office、`dprefix-*` 或 Darling，未联网或修改 `upstream/`。

---

## 2. Mach-O 精确符号拼写核对（`llvm-nm` 实测佐证）

方法：所有符号名均先用 `clang++ -target x86_64-apple-macos10.15 -nostdlib -fno-exceptions -fno-rtti -O2 -c probe.cpp -o probe.o`（nothrow 显式调用 `::operator new/delete` 各重载）编译成 Mach-O 目标文件后用 `llvm-nm -u` 读取，不凭 ELF 名字猜测。例如 Mach-O C++ mangled 名前还要加一个 `_` 前缀：`operator new` 的 C++ mangled 名 `_Znwm` 在 Mach-O 是 `__Znwm`（2 个下划线）；`__cxa_guard_acquire` 的 C 名加 `_` 前缀是 `___cxa_guard_acquire`（3 个下划线）。

25 个绑定符号与 wrapper 对应关系（全部出现在 `bindings.txt` 与私有 runner `--exports` 中）：

| Mach-O 符号（`llvm-nm` 原文） | 下划线数 | `namespace guest_cxx` wrapper 原型 | 说明 |
|---|---:|---|---|
| `___cxa_guard_acquire` | 3 | `int wrap_cxa_guard_acquire(uint64_t *guard)` | 1=本线程负责初始化，0=已完成 |
| `___cxa_guard_release` | 3 | `void wrap_cxa_guard_release(uint64_t *guard)` | 发布完成字节并唤醒等待者 |
| `___cxa_guard_abort` | 3 | `void wrap_cxa_guard_abort(uint64_t *guard)` | 清除 pending，唤醒重试 |
| `__Znwm` | 2 | `void *wrap_operator_new(size_t)` | `operator new(size_t)` |
| `__Znam` | 2 | `void *wrap_operator_new(size_t)` | `operator new[](size_t)` |
| `__ZnwmRKSt9nothrow_t` | 2 | `void *wrap_operator_new_nothrow(size_t, void *)` | 第二参数为引用对应的指针 |
| `__ZnamRKSt9nothrow_t` | 2 | `void *wrap_operator_new_nothrow(size_t, void *)` | 同上 |
| `__ZnwmSt11align_val_t` | 2 | `void *wrap_operator_new_aligned(size_t, size_t)` | `align_val_t` 底层类型 `size_t` |
| `__ZnamSt11align_val_t` | 2 | `void *wrap_operator_new_aligned(size_t, size_t)` | 同上 |
| `__ZnwmSt11align_val_tRKSt9nothrow_t` | 2 | `void *wrap_operator_new_aligned_nothrow(size_t, size_t, void *)` | 对齐 nothrow new |
| `__ZnamSt11align_val_tRKSt9nothrow_t` | 2 | `void *wrap_operator_new_aligned_nothrow(size_t, size_t, void *)` | 对齐 nothrow new[] |
| `__ZdlPv` | 2 | `void wrap_operator_delete(void *)` | `operator delete(void*)` |
| `__ZdaPv` | 2 | `void wrap_operator_delete(void *)` | `operator delete[](void*)` |
| `__ZdlPvm` | 2 | `void wrap_operator_delete_sized(void *, size_t)` | sized delete，忽略 size |
| `__ZdaPvm` | 2 | `void wrap_operator_delete_sized(void *, size_t)` | sized delete[] |
| `__ZdlPvRKSt9nothrow_t` | 2 | `void wrap_operator_delete_nothrow(void *, void *)` | nothrow delete（编译器 `delete` nothrow 对象常见） |
| `__ZdaPvRKSt9nothrow_t` | 2 | `void wrap_operator_delete_nothrow(void *, void *)` | nothrow delete[] |
| `__ZdlPvSt11align_val_t` | 2 | `void wrap_operator_delete_aligned(void *, size_t)` | 非 sized 对齐 delete |
| `__ZdaPvSt11align_val_t` | 2 | `void wrap_operator_delete_aligned(void *, size_t)` | 非 sized 对齐 delete[] |
| `__ZdlPvmSt11align_val_t` | 2 | `void wrap_operator_delete_aligned_sized(void *, size_t, size_t)` | Clang 默认对 `delete` 对齐类型生成 sized 版本 |
| `__ZdaPvmSt11align_val_t` | 2 | `void wrap_operator_delete_aligned_sized(void *, size_t, size_t)` | sized 对齐 delete[] |
| `__ZdlPvSt11align_val_tRKSt9nothrow_t` | 2 | `void wrap_operator_delete_aligned_nothrow(void *, size_t, void *)` | 对齐 nothrow delete |
| `__ZdaPvSt11align_val_tRKSt9nothrow_t` | 2 | `void wrap_operator_delete_aligned_nothrow(void *, size_t, void *)` | 对齐 nothrow delete[] |
| `___cxa_pure_virtual` | 3 | `[[noreturn]] void wrap_cxa_pure_virtual()` | 纯虚诊断 + `std::abort()` |
| `___cxa_deleted_virtual` | 3 | `[[noreturn]] void wrap_cxa_deleted_virtual()` | 已删除虚函数诊断 + `std::abort()` |

`llvm-nm -u` 一次性核对输出（探针 `n.cpp` 显式调用上述全部 20 个 new/delete 重载加 guard/pure/deleted 引用）：

```text
__ZdaPv
__ZdaPvRKSt9nothrow_t
__ZdaPvSt11align_val_t
__ZdaPvSt11align_val_tRKSt9nothrow_t
__ZdaPvm
__ZdaPvmSt11align_val_t
__ZdlPv
__ZdlPvRKSt9nothrow_t
__ZdlPvSt11align_val_t
__ZdlPvSt11align_val_tRKSt9nothrow_t
__ZdlPvm
__ZdlPvmSt11align_val_t
__Znam
__ZnamRKSt9nothrow_t
__ZnamSt11align_val_t
__ZnamSt11align_val_tRKSt9nothrow_t
__Znwm
__ZnwmRKSt9nothrow_t
__ZnwmSt11align_val_t
__ZnwmSt11align_val_tRKSt9nothrow_t
___cxa_deleted_virtual
___cxa_guard_abort
___cxa_guard_acquire
___cxa_guard_release
___cxa_pure_virtual
```

另外实测 `try { throw 1; } catch (...) {}` 在 `-target x86_64-apple-macos10.15` 下的原始未定义符号：`__ZTIi`、`___cxa_allocate_exception`、`___cxa_begin_catch`、`___cxa_end_catch`、`___cxa_throw`、`___gxx_personality_v0`（`___` 开头均为 3 个下划线）。这些符号**一律未绑定**，在 `--exports` 中全部不存在（见第 7、8 节实测）。

---

## 3. Clang guard 内联字节偏移与析构注册顺序反汇编证据

### 3.1 内联 guard 检查偏移（guard 指针 `+0` 的字节）

用 `clang++ -target x86_64-apple-macos10.15 -nostdlib -fno-exceptions -fno-rtti -O2` 编译含非平凡构造/析构局部静态的代码：

```cpp
struct Obj { int v; Obj(int x):v(x){} ~Obj(){ printf("dtor %d\n", v); } };
extern "C" int get_obj(int k) { static Obj o(k); return o.v; }
```

目标文件 `llvm-objdump -dr`（关键片段，`__ZGVZ7get_objE1o` 为 8 字节 guard 符号，重定位 addend 为 0）：

```text
      50: 0f b6 05 00 00 00 00  movzbl (%rip), %eax   ## X86_64_RELOC_SIGNED __ZGVZ7get_objE1o
      57: 84 c0                  testb  %al, %al
      59: 74 07                  je     0x62           ## guard byte 非零则跳过初始化
      ...
      68: 48 8d 05 ...           leaq   (%rip), %rax   ## X86_64_RELOC_SIGNED __ZGVZ7get_objE1o
      71: 48 89 c7               movq   %rax, %rdi      ## %rdi = guard 指针
      74: e8 00 00 00 00          callq  ...
                                  X86_64_RELOC_BRANCH ___cxa_guard_acquire
      79: 85 c0                  testl  %eax, %eax
      7b: 74 2c                  je     0xa9            ## acquire 返回 0 则跳过初始化
```

链接成 dylib 后的绝对地址核对（`__ZGVZ7get_objE1o` 位于 `0x3040`，8 字节对齐；对象 `__ZZ7get_objE1o` 位于 `0x3038`，与 guard 字节完全分离）：

```text
   630: movzbl 0x2a09(%rip), %eax  ## 0x3040 <__ZGVZ7get_objE1o>   -> 读取 guard + 0 的字节
   637: testb  %al, %al
   639: je     0x642
   ...
   648: leaq   0x29f1(%rip), %rax  ## 0x3040 <__ZGVZ7get_objE1o>   -> lea guard, %rdi
   654: callq  0x6be               ## __la_symbol_ptr 0x3008 -> lazy-bind 表项 ___cxa_guard_acquire
   ...
   678: callq  0x6c4               ## __la_symbol_ptr 0x3010 -> ___cxa_atexit
   67d: leaq   ...                 ## 0x3040 <__ZGVZ7get_objE1o>
   684: callq  0x6b8               ## __la_symbol_ptr 0x3000 -> ___cxa_guard_release
```

结论：

- Clang 内联快路径检查的是 **guard 指针偏移 `+0` 的第一个字节**，条件是**整字节非零**（`testb %al, %al` / `movzbl` 后判零），而非只掩码 bit 0。因此只要我们的 release 把该字节写成 `1`、其余路径保持 `0`，无论按“bit 0”还是“字节非零”理解都完全一致。我们的实现统一写 `1`、读 `& 1`（值只有 `0`/`1` 时两者等价）。
- 慢路径把 `guard` 原样作为 `%rdi` 传给 `___cxa_guard_acquire`，返回 `int`：`eax != 0` 执行初始化，`eax == 0` 跳过。
- guard 指针在 `libCxxA` 的 `__bss` 中按 8 字节对齐；我们的实现额外兼容非 8 对齐地址（见 4.3）。

### 3.2 `__cxa_atexit` 注册与 `guard_release` 的先后（失败回滚不会重复注册）

同一反汇编显示 Clang 在慢路径的严格指令顺序为：

1. `0x654`：`call ___cxa_guard_acquire`（返回非零才进入）。
2. `0x65d`：构造函数写对象字段（`movl %ebx, ... <__ZZ7get_objE1o>`）。
3. `0x66a–0x671`：准备 `__cxa_atexit` 三个参数：`%rdi = 析构函数`（`__ZN3ObjD1Ev`），`%rsi = 对象地址`，`%rdx = ___dso_handle`。
4. `0x678`：`call ___cxa_atexit`。
5. `0x67d–0x684`：`%rdi = guard` 后 `call ___cxa_guard_release`。

即 **`__cxa_atexit` 注册在对象构造成功之后、`guard_release` 之前**（对象文件重定位佐证：`0x8d X86_64_RELOC_GOT_LOAD __ZN3ObjD1Ev@GOTPCREL`、`0x94 X86_64_RELOC_SIGNED ___dso_handle`、`0x99 X86_64_RELOC_BRANCH ___cxa_atexit`、`0xa5 X86_64_RELOC_BRANCH ___cxa_guard_release`）。

因此按 Itanium ABI 模拟构造失败回滚（`wrap_cxa_guard_abort`）时，失败尝试发生在 `__cxa_atexit` 注册之前，**不会**留下析构注册项；下一个被唤醒线程重新执行 `acquire`（得到 `1`）、构造对象并注册一次析构后 `release`，后续线程 `acquire` 均返回 `0` 不再注册。宿主单测 `test_guard_abort_retry` 用原子计数器模拟 `__cxa_atexit` 注册次数，断言失败一次 + 成功一次后 `registrations == 1`、后续再 `acquire` 仍保持 `1`，实测通过。

---

## 4. Guard 状态位布局、参考来源与并发/回滚策略

### 4.1 参考来源与行号（只读查阅，自行编写实现）

查阅了本地只读 `upstream/darling/src/external/libcxxabi/src/cxa_guard.cpp` 与 `cxa_guard_impl.h`（LLVM Project，Apache License v2.0 with LLVM Exceptions；文件头 1–6 行声明许可证）。本实现未复制其源码或 `atomic_support.h` 依赖，只采用 Itanium 公共 ABI 字节布局语义并用宿主标准 C++/`__atomic` 原语独立编写：

`cxa_guard_impl.h` 关键行号：

- **14–20 行**：布局跨 ARM 与 Itanium 一致；compiler 检查的 guard byte 只在 `release` 完成时置位；第二个 init byte 负责 pending/waiting 簿记。
- **26–29 行**：`a+0: guard byte | a+1: init byte | a+2: unused ... | a+4: thread-id ...`。
- **31–35 行**：不把 mutex 放进 guard 对象，且 acquire 与 release/abort 之间不持有 mutex。
- **177–180 行**：`UNSET = 0`、`COMPLETE_BIT = (1 << 0)`（即 `0x01`）、`PENDING_BIT = (1 << 1)`（即 `0x02`）、`WAITING_BIT = (1 << 2)`。
- **196、200 行**：`guard_byte.load(std::_AO_Acquire) != UNSET` 与 `guard_byte.store(COMPLETE_BIT, std::_AO_Release)`。
- **326–348 行**（`InitByteGlobalMutex::acquire`）：持全局锁检查 pending 与同线程递归（329–332 行检测同线程重入并报告诊断后终止），`while (pending)` 条件变量等待（335–338 行），之后写 pending 并返回（343–347 行）。注意该类内部 `acquire()` 返回 `true` 表示“已完成”（340–341 行 `return true`），而 Itanium 对外 `__cxa_guard_acquire` 的 C 返回约定相反：**`1` 表示调用方需执行初始化、`0` 表示已初始化**（本实现遵循 Clang 反汇编验证的对外约定 `1`/`0`）。
- **351–363 行**（`release`）：更新 init/complete 状态后广播唤醒等待者。
- **366–380 行**（`abort`）：清 pending（重置为 UNSET）后广播，让等待者重新竞争初始化。
- `cxa_guard.cpp` **24–27 行**：非 ARM 目标 `guard_type = uint64_t`，`__cxa_guard_acquire` 返回 `int`。

### 4.2 本实现的字节布局（小端）

对 8 字节 guard（`uint64_t`）：

| 字节偏移 | 字段 | 值 | 访问方式 |
|---:|---|---|---|
| `+0` | guard / complete byte（Clang 内联读取的唯一字节） | `0` 未完成，`1` 已完成 | `__atomic_load_n`（`__ATOMIC_ACQUIRE`）、release 时 `__atomic_store_n`（`__ATOMIC_RELEASE`） |
| `+1` | init byte（仅运行时内部簿记，编译器从不读取） | pending 时 `0x02`（`PENDING_BIT`）；release 后 `0x01`；初始/abort 后 `0x00` | `__atomic_store_n`（`__ATOMIC_RELAXED`，同时处于全局 mutex 保护内） |

关于任务提示中“pending 位放在第 2 个字节 bit 0（64 位字 `0x100`）”与 libc++abi 实际值：libc++abi 的 `init byte` 的 `PENDING_BIT` 是 bit 1（`cxa_guard_impl.h:179`），即字节 `0x02`、64 位小端字的 `0x200`。由于**编译器只读字节 `+0`**，字节 `+1` 完全由运行时私有解释，两种私有取值对外 ABI 等价；本实现选择直接对齐 libc++abi 的 `0x02`（`PENDING_BIT`）/`0x01`（`COMPLETE_BIT`）语义，并在上表写明精确布局。

### 4.3 同步结构、对齐与非空检查

- 全局状态：`std::mutex guard_mutex`、`std::condition_variable guard_cv`、`std::unordered_map<uintptr_t, uint64_t> guard_owners`（guard 地址 -> 正在执行初始化的线程 token，仅存在于 pending 期间），全部只在该 mutex 下读写。
- 线程 token：`static __thread uint64_t token = 0;`（POD `__thread` 零初始化，无动态 TLS 初始化 guard，避免自身递归调用 guard）配合全局 `std::atomic<uint64_t>` 计数分配，非 0 且进程内唯一。
- 非空与对齐：`guard == nullptr` 时向 stderr 输出 `macho-run: <fn> called with null guard` 并 `std::abort()`（子进程负例实测 SIGABRT）。
  - `addr % 8 == 0`（8 字节对齐）：先走无锁快路径 `__atomic_load_n(bytes, __ATOMIC_ACQUIRE) & 1` 非零直接返回 `0`。
  - 非 8 对齐：跳过无锁快读直接进入全局 mutex 路径；且**所有字节访问都使用对齐要求为 1 的 `unsigned char` 宽度 `__atomic_*` 操作**，从不使用 4/8 字节 `__atomic` 访问非对齐地址，因此不会产生 unaligned atomic UB，也不与 Clang 对字节 `+0` 的普通内联读产生非原子数据竞争。非对齐负例（`addr % 8 == 1`）实测 acquire/release/acquire 行为正确。

### 4.4 acquire / release / abort 算法

- `wrap_cxa_guard_acquire`：
  1. 快路径（对齐时）读字节 `+0` 为完成态返回 `0`。
  2. 加锁循环：再次读字节 `+0` 为完成态返回 `0`；查 `guard_owners` 无记录则退出循环认领初始化；若记录持有者 token 等于本线程 token，打印 `macho-run: __cxa_guard_acquire detected recursive initialization` 到 stderr 并 `std::abort()`（重入不死锁、不永久挂起）；否则 `guard_cv.wait(lock)` 阻塞（阻塞时释放 mutex）。
  3. 循环退出后在锁内 `guard_owners.emplace(addr, self)` 并写 init byte `0x02`，`unique_lock` 析构释放 mutex 后 `return 1`。**调用方拿到 `1` 后执行来宾初始化代码时绝不持有全局锁**，因此构造静态 `A` 内访问另一个（或嵌套链）静态 `B/C` 不会死锁。
- `wrap_cxa_guard_release`：锁内擦除 `guard_owners` 项、写 init byte `0x01`、以 `__ATOMIC_RELEASE` 写 complete byte 为 `1`（先写对象后 release-store 字节 `+0`，保证对象数据对其他线程 acquire-load 可见）；解锁后 `notify_all()`。
- `wrap_cxa_guard_abort`：锁内擦除 `guard_owners` 项、init byte 清 `0`、complete byte 保持/写回 `0`（不置已初始化）；解锁后 `notify_all()` 唤醒所有等待者，由 predicate-free 的外层 `for(;;)` 循环重新竞争 pending 所有权（正确处理 `notify_all` 后多等待者同时醒来及 spurious wakeup）。

### 4.5 实测结果（宿主直测 `host_tests` + 来宾 Mach-O 实测）

| 场景 | 方法 | 实测结果 |
|---|---|---|
| 多线程并发同一 guard | **12**（≥8）个宿主线程自旋屏障同步并发 `acquire` 同一 `alignas(8)` guard；得 `1` 者故意 sleep 20ms 让其余排队再写非原子数据并 `release` | 恰好 **1** 个返回 `1`、11 个返回 `0`，初始化计数 == 1，`release` 后再次 `acquire` == 0，字节 `+0` == 1（`PASS host_guard_once`） |
| 失败回滚重试 | T1 `acquire` 得 `1`，T2 进入 `acquire` 阻塞，T1 在模拟注册析构前调 `abort` | T2 被唤醒且其 `acquire` **返回 `1`** 重试，写数据 `222` 后 `release`；后续 4 线程及主线程全部返回 `0` 且读到 `222`；模拟析构注册计数恒为 `1`（`PASS host_guard_abort_retry`） |
| 嵌套 guard | 8 线程并发走 `A -> B -> C` 三层嵌套 acquire/init/release（B 在 A 的“构造”中初始化，C 在 B 中初始化），循环 500 次 | 无死锁，`ia/ib/ic` 初始化计数各 == 1，非原子值 `60/50/30` 一致可见（`PASS host_guard_nested`） |
| 同线程递归重入 | 子进程对同一 guard 先 `acquire` 得 `1` 后同线程再次 `acquire`（模拟构造函数访问自身） | 快速终止于 **SIGABRT**（非超时挂死），stderr 含 `__cxa_guard_acquire detected recursive initialization`（`PASS host_guard_faults`） |
| 内存可见性 | 8 个常驻线程并发遍历 **3000** 个独立 guard（共 24,000 次 acquire），赢家写 8 个非原子 `uint64_t` 后 `release`，其他线程在 `acquire==0` 后读 | 0 次数据不一致；所有 guard 完成后 `acquire` 均返回 `0`（`PASS host_guard_visibility rounds=3000`） |
| 来宾编译器真实 guard 并发 | 宿主 `host_driver` 用 `LoadedProgram` 加载来宾主程序后，**8** 个宿主 `std::thread` 并发首次调用导出的 `cxx_guest_static_worker`（内部触发主程序 `MainStatic`、跨库 `libCxxA` 的 `StaticA`（其构造内还访问另一局部 `static int` 嵌套 guard）与 `libCxxB` 的 `StaticB`），每线程 200 次共 1,600 次调用 | 5 次独立新进程运行全部通过：所有线程每次读到期望值，A/B/main 三处静态各自只初始化一次（合计 init 计数 == 3），析构前 dtor 计数 == 0（`DRIVER_STATIC_OK inits=3 threads=8`，`PASS cxx_driver_static_threads`） |

---

## 5. `operator new/delete` 内存来源、对齐与 OOM 安全策略

实现位于 `namespace guest_cxx`（仅 `wrap_...` 命名空间函数，不覆盖宿主全局 `operator new` 符号，不干扰宿主 C++ 运行时和 ASan 拦截器）：

- **内存来源**：宿主 C 堆 `std::malloc` / `::posix_memalign` / `std::free`。所有 delete 变体（普通、`[]`、sized、对齐、nothrow、对齐 sized/nothrow）统一 `std::free(ptr)`（`free(NULL)` 安全），忽略 size/alignment/tag。因为底层全是同一宿主 `malloc/free` 分配器，跨来宾 dylib、跨主程序以及跨宿主线程分配释放天然配对。
- **0 字节**：`size == 0` 内部映射为分配 `1` 字节，按 C++ 标准返回非空且不与其他活跃分配重合的指针（单测连续分配 16 个 `size=0` 指针两两不同且非空，全部可写并释放）。
- **普通 `operator new` 的 OOM**（不支持跨边界异常前）：**绝不返回 NULL**（来宾会直接解引用）也**绝不抛宿主 `std::bad_alloc` 穿越来宾帧**。写 `errno = ENOMEM`（posix_memalign 时写其返回码），向 stderr 输出固定诊断：
  `macho-run: operator new allocation failed (exception path unsupported)\n`，随后 `std::abort()`（SIGABRT，安全明确失败）。
- **nothrow 版本 OOM**：返回 `NULL`（`errno = ENOMEM`），不 abort——nothrow 语义允许返回 NULL。来宾内 nothrow 通过 `cxx_a_nothrow_new(~0UL)` 实测返回 NULL 且进程继续正常退出 `CXX_GUEST_MAIN_OK`。
- **对齐 new**：先将 `< sizeof(void*)` 的 alignment 提升到 `sizeof(void*)`（8），再检查是否为 2 的幂（含提升到 8 的小数值 `1/2/3/4` 均合法；`>=8` 的非 2 幂如 `24/48` 非法）。非法时写 `errno = EINVAL`：nothrow 版返回 `NULL`，普通版向 stderr 输出 `macho-run: operator new invalid alignment (EINVAL)` 并 `std::abort()`。合法时用 `posix_memalign`（大小 0 同样映射为 1）并检查返回码，成功指针对齐严格满足请求 alignment。

实测覆盖：

- 10,000 次不同大小（`0` 到 `64 KiB`，含 `0`）循环分配、逐字节写入并回读校验、四种 delete 入口交替释放（宿主单测与来宾 3 模块循环各跑 10,000 次）。
- 跨线程分配/释放：两个线程经 mutex+cv 队列交叉分配/释放 20,000 个块，ASan+LSan 下 0 泄漏 0 错误。
- 对齐 `1/2/4/8/16/64/128/256/512/4096` 全部满足指针对齐断言；`alignas(64)` 与 `alignas(256)` 类对象在来宾库用编译器生成的 `__ZnwmSt11align_val_t` 分配并跨库释放验证。来宾实际导入的 `llvm-nm` 符号含 `__Znwm`、`__Znam`、`__ZdlPv`、`__ZdaPv`、`__ZdlPvm`、`__ZdlPvmSt11align_val_t`、`__ZdlPvSt11align_val_t`、`__ZnwmSt11align_val_t`、`__ZnwmRKSt9nothrow_t` 等。
- 跨库配对（`macho-run` CLI 正例实测）：
  - `libCxxA` `new DerivedA` -> `libCxxB` 调虚函数后 `delete` 基类指针（A 对象 B 释放）。
  - `libCxxB` `new DerivedB` -> `libCxxA` 调虚函数后 `delete` 基类指针（B 对象 A 释放）。
  - B 内 `new char[n]`（`__Znam`）由 A 内 `delete[]`（`__ZdaPv`）释放；A 内 `::operator new` 由主程序 `::operator delete`（`__ZdlPv`）释放。
  - 每次释放后两库 `live_objects` 计数均归 `0`，跨库虚函数值 `22`/`47` 精确断言通过。
- 子进程 OOM 测试：`SIZE_MAX` 下普通版与对齐普通版均以 **SIGABRT** 退出且 stderr 含精确 OOM 诊断，不会走到“返回后 `_exit`”分支；nothrow 返回 NULL。ASan 下测超大 `malloc` 需设置 `ASAN_OPTIONS=detect_leaks=1:allocator_may_return_null=1`（否则 ASan 自身默认对超尺寸请求直接报错退出而非返回 NULL），`run.sh` 已显式设置。
- 在链接 `cxx_abi.cpp` 的 ASan + LSan + UBSan 宿主单测下运行上述全部 10 组，零泄漏、零内存错误、零 UB。

---

## 6. `__cxa_pure_virtual` 与 `__cxa_deleted_virtual`

行为：

- `wrap_cxa_pure_virtual()`：向 stderr 写固定英文 `macho-run: pure virtual method called\n` 后 `std::abort()`（不抛异常、不返回）。
- `wrap_cxa_deleted_virtual()`：向 stderr 写固定英文 `macho-run: deleted virtual method called\n` 后 `std::abort()`。两符号均已验证拼写并绑定在 `system_lib` 下。

测试证据（双层）：

1. **宿主直接调用子进程**：`host_tests` 的 `pure-virtual` 与 `deleted-virtual` 子进程分别触发两 wrapper，验证退出状态为 `WIFSIGNALED && WTERMSIG == SIGABRT`、超时内退出且 stderr 含精确诊断（`PASS host_virtual_faults`）。
2. **来宾 dylib 导入绑定路径**：`libCxxA.dylib` 中 `cxx_call_pure_virtual()` 调用外部声明的 `__cxa_pure_virtual()`，Mach-O 导入符号为 `___cxa_pure_virtual`（`llvm-nm -u libCxxA.dylib` 实测含 `___cxa_pure_virtual`，而主程序 `cxx_main` 未直接导入该符号）。运行 `<runner> cxx_main --pure`（`ulimit -c 0`、`timeout` 10s、`</dev/null`）实测退出码 **134**（`128+SIGABRT`），stderr 输出：
   `macho-run: pure virtual method called`。证明来宾经跨库导入符号表命中的是我们的 wrapper。
3. **纯虚 vtable 槽位佐证**：`libCxxA` 中抽象类 `PureIface` 的 vtable `__ZTV9PureIface` 在 `__const` 中的两个槽位（偏移 `0x20` 与 `0x48`）具有重定位 `X86_64_RELOC_UNSIGNED ___cxa_pure_virtual`（`llvm-objdump -r` 实测），说明真实抽象类虚表纯虚槽同样指向该已绑定符号。

---

## 7. 为什么异常抛出/捕获与 RTTI 动态类型匹配保持未绑定

方案计划 `docs/WORD-EXECUTION-PLAN.md` **D12** 明确规定：

- “禁止仅凭符号同名在两套不兼容 C++ 运行时之间传递对象。”
- “依次验证同映像、跨来宾库的抛出捕获、栈展开和析构。确认 Mach-O 展开信息能被所选机制识别；**无法证明时标为阻塞，不让异常穿越未验证的宿主边界**。”

在本机 Linux x86_64 上，`macho-run` 宿主进程链接的是宿主 glibc 与宿主 C++ 运行时，其 C++ ABI 为 ELF Itanium（`__cxa_*` 导出符号也是 2 个前导下划线风格的 ELF 名字、异常对象头部/unwind cookie 结构、typeinfo 指针指向 ELF 映像内 `__ZTI*` 地址）；而来宾是 Mach-O 可执行映像：

1. **展开表格式未证明互通**：Mach-O 使用 `__compact_unwind` / Mach-O 风格 `__eh_frame` + `___gxx_personality_v0` 自定义 LSDA 编码（LSDA 内 PC/数据指针重定位到 Mach-O 映像地址）。宿主 libgcc `__Unwind_*` 不处理 Mach-O compact unwind 段，也没有已验证机制证明能安全展开任意来宾 Mach-O 栈帧并执行清理。
2. **异常对象与 typeinfo 跨运行时布局/身份不等价**：`___cxa_allocate_exception` / `___cxa_throw` 若直接指向宿主 libstdc++ 同名函数，抛出的 exception header、`_Unwind_Exception` 偏移与 RTTI typeinfo 对象指针都来自 Mach-O 来宾内存；宿主 `__cxa_begin_catch`/`catch(...)` 及 `typeid` 匹配使用 ELF typeinfo 指针比较或 `__si_class_type_info` 布局，跨两套未验证运行时传递异常对象极可能崩溃或误判类型。
3. **新/delete 与纯虚 wrapper 已主动切断异常外泄路径**：普通 `operator new` OOM 用“stderr 诊断 + `std::abort()`”而非 `throw std::bad_alloc`；guard 冲突/重入与纯虚调用也统一用 `abort()` 而非抛宿主异常。`cxx_abi.cpp` 自身不执行任何 `throw`。

因此以下符号**有意保持未绑定**（且严禁绑定到宿主 libstdc++ 同名符号）：`___cxa_throw`、`___cxa_allocate_exception`、`___cxa_begin_catch`、`___cxa_end_catch`、`___gxx_personality_v0`、`__Unwind_*`。同理，跨库 RTTI 动态类型匹配（`__dynamic_cast` / `typeid` 跨安装名）本阶段也不宣称支持（本模块正例只用 `-fno-rtti -fno-exceptions` 虚表调用验证跨库继承与覆盖，继承体系通过编译期基类指针/虚析构安全转换，不依赖 RTTI）。

### 负例与反向证明实测结果（两套私有 runner 均通过）

- 负例夹具 `throw_negative.cpp`：含真实 `try { throw 1; } catch (...) { return 0; }`（编译时**开启**默认异常，不加 `-fno-exceptions`）。为了让加载器报出的**第一个**缺失强导入精确是 `___cxa_throw` 而不是 bind 表中排在它前面的 `__ZTIi` 等辅助符号，测试源用 `__asm__` 标签把另外 5 个非抛出原语辅助符号作为本地哑定义提供，从而来宾唯一的 `libSystem` C++ 异常强导入就是 `___cxa_throw`（`llvm-nm -u` 实测未定义符号仅 `___cxa_throw`、`_puts`、`dyld_stub_binder`）。链接使用测试目录下生成的 `libSystemThrow.tbd`（由 `libSystemCxx.tbd` 追加声明 `___cxa_throw`、`___cxa_allocate_exception`、`___cxa_begin_catch`、`___cxa_end_catch`、`___gxx_personality_v0`、`__ZTIi` 等符号），链接器成功产出 Mach-O 可执行文件。
- 另设全局 C++ 构造函数与 `main` 首行分别 `printf("BAD_CTOR_RAN\n")` / `printf("BAD_MAIN_RAN\n")` 作为副作用标记。
- 实测 `<runner> thrower`（独立临时目录、`ulimit -c 0`、`timeout` 10s、`</dev/null`）：
  - 退出码：**`126`**（非超时 `124`、非崩溃）。
  - stderr 原文：`macho-run: missing import: /usr/lib/libSystem.B.dylib ___cxa_throw`。
  - 输出中**不含** `BAD_CTOR_RAN` 或 `BAD_MAIN_RAN`：证明在任何 ctor、`main` 运行之前加载器已在 `bind` 阶段拒绝（对应 `loader.cpp` `bind_imports` 的 `LoadStage::Bind` `fail_code("missing_import", ...)`）。
- `--exports` 反向证明（`macho-run --exports`，输出格式 `library<TAB>symbol`）：
  - 全部 25 个 `bindings.txt` 符号均以 `/usr/lib/libSystem.B.dylib` 安装名精确存在（25 个 BIND 地址来自 `&guest_cxx::wrap_...`）。
  - 全部导出行中（不限于 libSystem 安装名）均**不包含** `___cxa_throw`、`___gxx_personality_v0`、`___cxa_begin_catch`、`___cxa_end_catch`、`___cxa_allocate_exception`，也不存在 `libSystem` 安装名下任何 `__Unwind_` 前缀符号。

---

## 8. 局部静态析构与 D9.3 的协作及主集成联测状态

- **协作方式**：局部静态完成初始化路径为 `ctor -> ___cxa_atexit(dtor, &obj, &__dso_handle) -> ___cxa_guard_release`（见第 3.2 节反汇编）。析构回调注册依赖 `___cxa_atexit`（已由仓库 `bindings.cpp` 绑定到 `guest_lifecycle::cxa_atexit`），正常退出由 `macho_run.cpp` 在 `call_main` 返回后调用 `guest_lifecycle::finish_normal_exit` 统一执行一次。
- **D9.1 与 D9.3 不重复**：`llvm-objdump -h` 实测 `libCxxA.dylib` 中**不存在** `__mod_term_func`（`S_MOD_TERM_FUNC_POINTERS`）节；局部静态析构只通过 `__cxa_atexit` 注册，不会同时出现在 D9.1 静态终止器表中，因此 D9.1 表与 D9.3 回调不会双重析构同一局部静态对象。
- **仓库 lifecycle 状态与私有副本验证**：本任务开始时 `compat/lifecycle.cpp` 为 scaffold（`cxa_atexit` 返回 `-1`）；工作期间 Agent A 的完整实现已写入仓库 `compat/lifecycle.cpp`（非 scaffold，`lifecycle.h` 未变）。已按任务指示把该完整实现拷入私有副本 `logs/agent-I/compat-src/lifecycle.cpp` 并增量 `make` 重建 GCC 与 Clang 私有 runner（独立 `OUT`、` -j2`），同时 `host_driver` 也直接链接仓库 `compat/lifecycle.cpp`（`-DDRIVER_USE_PROD_LIFECYCLE`）实测。
- **实测通过的正常析构结果**（非 scaffold 的真实 D9.3 实现）：
  - **生产 runner CLI 路径**：`<runner> cxx_main`（GCC 与 Clang 私有 runner 均实测 rc=0）stdout 精确为以下 4 行，证明 `main` 正常返回后才按 LIFO 执行局部静态析构（注册顺序 A -> B -> M，执行顺序 M -> B -> A），且每条只执行一次：
    ```text
    CXX_GUEST_MAIN_OK
    CXX_DTOR_M
    CXX_DTOR_B
    CXX_DTOR_A
    ```
  - **宿主多线程驱动 + 生产 lifecycle 路径**：`host_driver ... dtor` 先调用 worker 并发/顺序触发三模块局部静态，再调 `guest_lifecycle::finish_normal_exit(0)`：断言注册待执行回调数 `pending_before == 3`、析构日志精确为 `"MBA"`、析构计数 `3`；随后再次调用 `finish_normal_exit(0)` 与 `cxa_finalize(nullptr)`，析构日志仍为 `"MBA"`、计数仍为 `3`、`pending_count()` 为 `0`（正常退出不重复析构）。输出 `DRIVER_DTOR_OK log=MBA dtors=3 once=1`。
- **兼容 scaffold 的处理（非假 PASS）**：若日后某 runner 是在 lifecycle 仍为 scaffold 时链接的，`run.sh` 的 `cxx_guest_dtor_order_cli` 只在仓库 lifecycle 也非 scaffold 且输出异常时判 FAIL；对“rc=0、主逻辑正确但完全无析构输出”的旧 scaffold runner 打印 `SKIP ...` 并计入 `skipped`（不计入 `passed`）。`host_driver` 也保留未定义 `DRIVER_USE_PROD_LIFECYCLE` 时的最小测试用 lifecycle（仅作 scaffold 期回退，已验证 GCC/Clang `-Wall -Wextra -Werror` 零告警）。本次交付的两套私有 runner 实际均为真实 lifecycle 运行，**passed=22、failed=0、skipped=0**，无待跳过的未执行项。主集成者合并后在全量回归中再次确认“guard 初始化 + 生产 `__cxa_atexit` 析构一次”组合即可。

---

## 9. 构建与测试命令、真实运行结果

### 9.1 私有 runner 构建（两套编译器，独立 `OUT`、`-j2`、独立 `HOME`/`TMPDIR`）

私有快照创建与同步步骤（已执行）：

```bash
bash logs/prepare-agent.sh I
cp compat/cxx_abi.h compat/cxx_abi.cpp logs/agent-I/compat-src/
cp compat/lifecycle.cpp logs/agent-I/compat-src/lifecycle.cpp   # A 的完整 D9.3 实现（非 scaffold 时）
# 私有 Makefile：OBJS 行追加 $(OUT)/cxx_abi.o
# 私有 bindings.cpp：加入 #include "cxx_abi.h" 与 bindings.txt 中完全相同的 25 行 BIND(...)
```

私有构建命令（GCC 与 Clang 各用独立 `OUT`/`HOME`/`TMPDIR`，每次 `make` 带 `-j2`）：

```bash
root=/home/mf/MSOffice4Linux
# GCC
HOME="$root/logs/agent-I/home-gcc" TMPDIR="$root/logs/agent-I/tmp-gcc" \
  make -C logs/agent-I/compat-src OUT="$root/logs/agent-I/out-gcc" CXX=g++ -j2
# Clang
HOME="$root/logs/agent-I/home-clang" TMPDIR="$root/logs/agent-I/tmp-clang" \
  make -C logs/agent-I/compat-src OUT="$root/logs/agent-I/out-clang" CXX=clang++ -j2
```

两套构建退出码均为 0；`cxx_abi.o` 与修改后的 `bindings.o` 在 `-Wall -Wextra` 下零告警（`run.sh` 另以 `-Wall -Wextra -Werror` 单独编译 `compat/cxx_abi.cpp` 验证 GCC/Clang 双零告警）。私有 runner 位置：

- GCC：`logs/agent-I/out-gcc/macho-run`
- Clang：`logs/agent-I/out-clang/macho-run`

### 9.2 测试命令与真实 PASS 统计

命令（在仓库根执行）：

```bash
bash tests/compat/cxx/run.sh "$PWD/logs/agent-I/out-gcc/macho-run"
bash tests/compat/cxx/run.sh "$PWD/logs/agent-I/out-clang/macho-run"
```

两次实测退出码均为 `0`，输出结尾均为：

```text
SUMMARY cxx passed=22 failed=0 skipped=0
```

两套私有 runner 各自打印的 22 个 `PASS` 项完全一致：

```text
PASS cxx_tbd_symbols
PASS cxx_abi_zero_warnings_gcc
PASS cxx_abi_zero_warnings_clang
PASS cxx_host_guard_once
PASS cxx_host_guard_abort
PASS cxx_host_guard_nested
PASS cxx_host_guard_visibility
PASS cxx_host_guard_edges
PASS cxx_host_guard_faults
PASS cxx_host_new_basic
PASS cxx_host_new_align
PASS cxx_host_new_oom
PASS cxx_host_virtual_faults
PASS cxx_guest_macho_symbols
PASS cxx_guest_cross_lib_cli
PASS cxx_guest_dtor_order_cli
PASS cxx_guest_pure_virtual_cli
PASS cxx_driver_static_threads
PASS cxx_driver_dtor_lifo_once
PASS cxx_exception_throw_unbound
PASS cxx_bindings_exports_present
PASS cxx_exception_exports_absent
```

此外：

- 单独运行 `host_tests all`（单进程跑完 10 组）在 `ASan+LSan+UBSan` 下也通过（`detect_leaks=1` 无泄漏报告）。
- `host_driver` 链接的生产 `compat/lifecycle.cpp` 正例测试使用宿主多线程驱动（不依赖 D11/H 的来宾 `pthread_create`）；`tls.cpp` 在私有快照内保持 wave1 快照原样（来宾未使用任何 TLS 节，`loader.cpp` 对无 TLS 映像不调用 `prepare_images`）。

---

## 10. 不支持边界汇总（必须随交付保留）

1. **跨来宾帧的 C++ 异常抛出/捕获/栈展开不支持**：`___cxa_throw`、`___cxa_allocate_exception`、`___cxa_begin_catch`、`___cxa_end_catch`、`___gxx_personality_v0`、`__Unwind_*` 有意未绑定；含这些强导入的来宾在加载阶段以 `rc=126 missing import` 拒绝。`throw std::bad_alloc` 同样未实现。
2. **普通 `operator new` OOM 不抛 `std::bad_alloc`**：改为 stderr 固定诊断 + `std::abort()`（明确安全失败）；仅 nothrow `operator new` 在 OOM 返回 `NULL`。
3. **RTTI 动态类型匹配 / `dynamic_cast` / `__dynamic_cast` 跨库类型信息未验证、未绑定**；正例跨库继承与覆盖只用 `-fno-rtti` 虚表派发和虚析构验证。
4. **libc++ 标准库本体未提供**：未绑定 `/usr/lib/libc++.1.dylib` 安装名符号；Word 的 406 个 `libc++.1.dylib` 强导入（D5 基线 `0/406`）与绝大多数 libc++ 容器/iostream/字符串接口不在本模块范围内。
5. **构造失败重试以 `abort` + `acquire` 模拟回滚验证**：因跨边界 C++ 异常未支持，真实 C++ 构造函数抛异常触发编译器自动调用 `__cxa_guard_abort` 的端到端展开路径待异常模块解决后联测；当前已按 Itanium ABI 语义直接验证 `abort` 唤醒重试与单次析构注册语义。
6. **来宾内 `pthread_create` 多线程未依赖**：使用宿主 `std::thread` 多线程驱动加载后的来宾代码验证局部静态并发单次初始化；来宾自身创建线程访问局部静态由主集成者在 D11 合入后补验。
7. **模块整体状态**：D12 应标为**部分验证 / 阻塞**（异常与展开阻塞、libc++ 406 强导入大部未覆盖），不能据本子集全绿宣称 D12 完成。

---

## 11. `bindings.txt` 与合入说明（供主集成者）

1. **`compat/bindings.cpp`**：
   - 顶部 `#include` 区加入 `bindings.txt` 中的 `#include "cxx_abi.h"`（本私有验证加在 `#include "bindings.h"` 之后）。
   - 在 `bindings[]` 数组体内加入 `bindings.txt` 的 25 行 `BIND(system_lib, "...", &guest_cxx::wrap_...),`（原样文本，私有快照中统一加 4 空格缩进，与周围数组项风格一致；已实测仓库 `bindings.cpp` 当前无重复 `__Znwm`/`cxa_guard` 符号且 `system_lib` 常量名一致）。
2. **`compat/Makefile`**：在 `OBJS` 变量首行加入 `$(OUT)/cxx_abi.o`，例如：

   ```make
   OBJS = $(OUT)/macho_run.o $(OUT)/loader.o $(OUT)/preflight.o $(OUT)/lifecycle.o $(OUT)/tls.o $(OUT)/macho_exports.o $(OUT)/macho_path.o $(OUT)/bindings.o $(OUT)/cxx_abi.o \
   ```

   现有规则 `$(OUT)/%.o: %.cpp` 与 `-Wall -Wextra` 会自动编译链接 `compat/cxx_abi.cpp`（已在私有 Makefile 用完全相同的改法以 GCC 和 Clang 构建成功）。
3. **TBD 文件**：
   - `run.sh` 编译来宾固定链接 `tests/compat/cxx/libSystemCxx.tbd`（已含根 `libSystem.tbd` 当前全部 72 符号 + 新增 25 符号，去重共 97 个），因此只要完成上面两步 `bindings.cpp`/`Makefile` 合入并用新 `macho-run` 重跑 `bash tests/compat/cxx/run.sh`（不传参数时默认 `$root/build/compat/macho-run`），无需先改根 `tests/compat/libSystem.tbd` 即可全量验证。
   - 若主集成者希望其他直接链接 `-lSystem`（根 `tests/compat/libSystem.tbd`）的 C++ 用例也能链接这些 C++ 符号，可将 `bindings.txt` 的 25 个符号名去重追加进根 `tests/compat/libSystem.tbd`（根文件归主集成者所有，本任务未改）。
4. **合并顺序与冲突提示**：当前仓库 `compat/lifecycle.cpp` 已是 Agent A 非 scaffold 实现，`run.sh` 的析构测试默认优先链接生产 `compat/lifecycle.cpp` 并严格断言 `CXX_DTOR_M / CXX_DTOR_B / CXX_DTOR_A` LIFO 顺序；若集成者更换 D9.3 退出顺序语义，请先确认 D9.3 验收记录再调整该预期顺序。合并后建议按 GCC、Clang 分别执行仓库全量回归，确认未把 `___cxa_throw` 等异常符号误绑进 `bindings[]`（`run.sh` 的 `cxx_exception_exports_absent` 与 `cxx_exception_throw_unbound` 会直接拦截此类误绑）。
