# D9.1 终止器与正常退出 / D9.3 C/C++ 析构注册 — 实现与实测记录（Agent A）

## 1. 基本信息与硬边界核对

- 任务分支基准 HEAD（开工时 `git rev-parse HEAD`）：`96108329a271d4a27baa3496bbffe3b361e3fc06`
- 工作区本身带有其他并行任务未提交改动；本代理只写入以下归属路径：
  - `compat/lifecycle.cpp`（完整替换原 TEMPORARY SCAFFOLD）
  - `tests/compat/lifecycle/**`（新建 `run.sh`、`host_test.cpp`、`macho_tool.py`、`bindings.txt` 与 `fixtures/`）
  - `reports/d9/d91-d93-notes.md`（本文件）
- 隔离源码快照与私有构建产物位于 `logs/agent-A/`（按说明书运行 `bash logs/prepare-agent.sh A` 及独立 `OUT` 构建）。未修改仓库 `compat/loader.*`、`compat/macho_run.cpp`、仓库 `compat/Makefile`、`compat/bindings.cpp`、`tests/compat/libSystem.tbd`、`tests/test_compat.sh`、`reports/BLOCKERS.md`、`reports/PROGRESS.md`、`upstream/`，未做 `git add/commit/checkout/restore/reset/clean`，`git diff --cached` 为空（0 staged files）。未运行 Darling、未扫描或运行真实 Office/`dprefix-*`、未联网或安装包。
- 两套 runner 实测前均已核对私有快照 `bindings.cpp` 含说明书规定的 5 条 lifecycle 精确绑定（见 `tests/compat/lifecycle/bindings.txt`），且两套 `macho-run --exports` 都导出 `___cxa_atexit`、`___cxa_finalize`、`_atexit`、`_exit`、`__exit`。

## 2. `compat/lifecycle.cpp` 设计要点

### 2.1 注册表与回调安全
- 回调项区分 `EntryKind::Cxa`（`void(*)(void*)` + `arg`）、`EntryKind::Atexit`（`void(*)(void)`）与 `EntryKind::Sentinel`（内部终止器哨兵），分别按精确函数指针类型直接调用，绝不用不兼容函数指针类型做 `reinterpret_cast` 调用。
- 所有 `Entry` 由 `std::unique_ptr<Entry>` 堆分配长期持有，外层容器 `std::vector<std::unique_ptr<Entry>>` 扩容不会移动 `Entry` 本体；`called` 与元数据只在持锁期间读写，解锁后回调项指针稳定有效。
- `reset()` 清空注册表、序号计数器、终止器表、`mark_image_initialized` 完成序列、`enter_image` 栈、`finalizing`/`exit_kind`/`exit_status` 与 trace，并在最底部 `[0]` 重新放入内部哨兵；保留 `validator`、`resolver` 与 `trace_enabled`（说明书允许），guest loader 路径在 `reset()` 后会重新设置 `validator`/`resolver`。
- 互斥锁 `std::mutex` + `std::lock_guard` / `std::unique_lock`；**任何来宾/宿主回调调用均在锁作用域之外执行**。每次循环从表尾重新扫描下一个 `!called` 且匹配 `dso` 的项：
  - `called = true` **在解锁调用回调之前**置位，因此重复 `finalize`、重入 `cxa_finalize(NULL)` 或并发 `finalize` 都不会重复执行当前项；
  - 回调内新注册的项位于容器尾部，下一轮从尾部扫描立即按 LIFO 先执行；
  - 回调内重入 `cxa_finalize(NULL)` 不死锁（锁未持有），只清理其余未执行项，当前项与静态终止器均不重复。
- 异常安全：
  - `cxa_atexit` / `atexit` 内部全部 C++ 代码（含 `std::make_unique`、vector 扩容、trace 构造、`validator`/`resolver` 调用）包裹 `try { ... } catch (...) { return -1; }`，内部 C++ 异常绝不跨出来宾帧；`func == nullptr` 或 `code_validator` 判定非代码地址返回 `-1` 且不注册。
  - `run_finalize` 内部簿记（锁内查找、`static_batch` 拷贝分配等）包在 `try/catch(...)` 中，内部异常不跨出来宾帧；trace 辅助函数自身 `try/catch(...)`。
  - 直接调用的宿主回调抛出的 C++ 异常在 `cxa_finalize` 中向外传播（锁已释放、该项已标 `called`、后续可继续注册/清理且该项不重跑——符合宿主测试契约）；`guest_exit` 与 `finish_normal_exit` 额外 `catch (...)` 保证退出流程与状态码不被异常打断。
- 不将任何来宾回调挂到宿主进程 `atexit`；最终退出使用 POSIX `::_exit(status)`，不触发宿主 C++ `atexit`。

### 2.2 终止器与 DSO 归属
- `register_terminators(dso, terms)` 记录每个映像按表序展开的 `terms`（loader 在任何初始化器之前对所有映像调用，含空 vector）。空表只登记空 vector，不进入实际终止循环。
- 哨兵仅在 `dso == nullptr`（`cxa_finalize(NULL)`、`guest_exit`、`finish_normal_exit`）时触发；`cxa_finalize(nonnull_dso)` 只精确匹配 `entry->dso == dso`（哨兵永不匹配非空 `dso`），绝不触发静态终止器。
- 哨兵触发时先标记 `called` 并快照 `mark_image_initialized` 完成顺序的逆序列表（跳过空终止表，未 `mark_image_initialized` 的映像不在列表中），再逆槽序调用 `void(*)()`，之后回到外层循环处理哨兵执行期间新注册的回调；整个哨兵只执行一次（`main` 内显式 `__cxa_finalize(NULL)` 触发后，`finish_normal_exit` 不会重跑静态终止器，但之后新注册的回调仍可在退出时执行）。
- `atexit` 项归属：优先 `resolver(func)` 返回的非零映像加载基址；为 0 或未设置时回退到当前 `enter_image` 栈顶 `dso`；再为空则为 `nullptr`。`cxa_atexit` 项使用调用者传入的 `dso` 精确匹配。

### 2.3 退出路径
- `guest_exit(status)`（C `exit`，符号 `_exit`）：若尚未 `finalizing`，置 `finalizing`、`ExitKind::ExplicitExit`、记录 status，执行完整 `run_finalize(nullptr)`（含回调与静态终止器）后 `fflush(nullptr)` 再 `::_exit(status)`；若已在 `finalizing`（回调中递归 `exit`），跳过再次 finalize，直接 `fflush(nullptr)` 后 `::_exit(status)`（实际退出码为递归 `exit` 的 status）。
- `guest_underscore_exit(status)`（C `_exit`，符号 `__exit`）：只记录 `ExitKind::UnderscoreExit`/status，**不跑析构/终止器、不 flush stdio**，直接 `::_exit(status)`。
- `finish_normal_exit(main_status)`：若尚未 finalize 则执行一次完整退出序列；`exit_kind` 非 `ExplicitExit` 时设为 `NormalReturn`，记录 status，`fflush(nullptr)`，原样返回 `main_status`（非零如 37、23 保留）。
- `pending_count()` 只统计未执行的 `Cxa`/`Atexit` 项（排除内部哨兵）；`enable_trace` / `trace_snapshot` 记录 `reg cxa seq=N dso=K`、`call atexit seq=N`、`call term dso=K slot=J`、`exit ...` 等确定性文本（`dso` 映射为递增小整数序号，不写入任何裸内存地址，兼容可比较文本断言）。

### 2.4 参考源码
- `upstream/darling/src/external/dyld/src/ImageLoaderMachO.cpp` `doTermination`（约 2515 行，表内逆槽序调用 `Terminator func = terms[j-1]`）。
- `upstream/darling/src/external/dyld/src/dyld2.cpp` `runAllStaticTerminators`（1926 行，逆初始化记录数组序执行 `doTermination`）及 `runAllStaticTerminators` 通过 `__cxa_atexit` 注册在最底部（1988 行附近）——因此 `__cxa_atexit` 回调先于 `__mod_term_func` 执行。
- `upstream/darling/src/external/libc/stdlib/FreeBSD/atexit.c`（先标记空再解锁调用、重启扫描以执行新注册项、`__cxa_finalize(NULL)` 全量清理与非空精确匹配）。

## 3. 隔离构建与实测结果（真实运行）

### 3.1 构建命令（两套独立 OUT、`-j2`）

```bash
bash logs/prepare-agent.sh A   # -> /home/mf/MSOffice4Linux/logs/agent-A/compat-src
cp compat/lifecycle.cpp logs/agent-A/compat-src/lifecycle.cpp
make -s -C logs/agent-A/compat-src OUT=$PWD/logs/agent-A/build-clang -j2 CC=clang CXX=clang++
make -s -C logs/agent-A/compat-src OUT=$PWD/logs/agent-A/build-gcc -j2 CC=gcc CXX=g++
```

- 私有源码快照 `compat-src/bindings.cpp` 未被修改；两套 `macho-run` 均一次构建成功。
- 单文件严格告警检查均零告警通过：
  `g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsyntax-only compat/lifecycle.cpp`
  `clang++ -std=c++17 -O2 -Wall -Wextra -Werror -fsyntax-only compat/lifecycle.cpp`
  （完整 runner `make` 使用 Makefile 的 `-Wall -Wextra`，`lifecycle.o` 零告警。）

### 3.2 来宾 + 宿主总测试命令与真实通过数

`tests/compat/lifecycle/run.sh` 默认 runner 为 `$root/build/compat/macho-run`，也可传 `$1` 指定 runner。脚本自身 `ulimit -c 0`；每次来宾运行均使用独立 `mktemp -d "$work/rundir.XXXXXXXX"` 作为 cwd 并设独立 `HOME`/`TMPDIR`，执行 `cd rundir && ulimit -c 0 && HOME=... TMPDIR=... timeout 10 <runner> ... </dev/null`；`trap` 在 EXIT/INT/TERM 清理临时目录。失败用例不中途退出，跑完统计 `failed==0` 才退出 0。所有 PASS 行格式为 `PASS lifecycle_<name>`。

实测命令与结果：

| 命令 | 真实结果 |
|---|---|
| `bash tests/compat/lifecycle/run.sh "$PWD/logs/agent-A/build-clang/macho-run"` | `lifecycle summary: passed=34 failed=0`（rc=0，日志 `logs/agent-A/run-clang.log`） |
| `bash tests/compat/lifecycle/run.sh "$PWD/logs/agent-A/build-gcc/macho-run"` | `lifecycle summary: passed=34 failed=0`（rc=0，日志 `logs/agent-A/run-gcc.log`） |

每轮 34 个 PASS 中包含 32 个来宾/结构断言 + 2 个宿主测试（`host_gcc` 与 `host_clang` 均链接仓库根 `compat/lifecycle.cpp`，各含 8 个子测试，全部通过，即每轮 16 个宿主孙子项全过）。

### 3.3 宿主单元测试独立命令与结果

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -Icompat \
  tests/compat/lifecycle/host_test.cpp compat/lifecycle.cpp -o <tmp>/host-gcc
# 独立 mktemp 目录、ulimit -c 0、HOME/TMPDIR 隔离、timeout 10、</dev/null 下运行：
# host_test summary: passed=8 failed=0（rc=0）

clang++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -Icompat \
  tests/compat/lifecycle/host_test.cpp compat/lifecycle.cpp -o <tmp>/host-clang
# 同上：host_test summary: passed=8 failed=0（rc=0）
```

额外内存/UB 检查（非验收替代项）：`clang++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer` 编译同一 `host_test.cpp` + `lifecycle.cpp` 运行，`passed=8 failed=0`，ASan/UBSan 无任何报告。

### 3.4 34 项覆盖明细（与说明书【必须覆盖的验收】对应）

D9.1 正例（run.sh PASS 名）：
- `main_term_section_type`、`multi_two_term_sections`：用 `llvm-readobj --sections` 与 `macho_tool.py` 确认产物含真实 `ModTermFuncPointers (0xA)` 节（非仅靠 `__cxa_atexit` 伪装）。
- `main_multi_slot_reverse`：主程序 3 槽 `{T1,T2,T3}` 逆槽序输出 `MAIN, T3, T2, T1`。
- `main_nonzero_return_37`：主程序返回 37 原样保留且终止器全跑。
- `multi_lib_reverse_init`：链 `C <- B <- A <- root` 初始化 `IC, IB, IA` 后按完成逆序跑 `TR2, TR1, TA2, TA1, TB2, TB1, TC2, TC1`。
- `diamond_shared_leaf`：共享叶子 C 只初始化一次，终止也只跑一次且次序精确。
- `cycle_back_edge_present`、`cycle_terminators`：`libA <-> libB` 双向 LC_LOAD_DYLIB 环（`llvm-objdump --dylibs-used` 确认回边存在），初始化按 D8 Tarjan SCC 顺序 `IB, IA`（`init_order` 顺序），终止严格为其完成逆序 `TR2, TR1, TA2, TA1, TB2, TB1`。
- `image_without_term_table`：无 `__mod_term_func` 节的映像（loader 传空 vector）正常参与初始化与逆序退出。
- `empty_term_table`：链接 `empty_term.s` 产生真实 size=0 节并置类型 0xA（无 rebase 冲突），映像同时有非空表与 0 大小表时正常按序执行非空表。
- `multi_term_sections`：同映像 `__mod_term_func` 与自定义 `__term_extra`（patch type=0xA）两个独立终止节，合并后整体逆槽序精确为 `MB2, MB1, MA2, MA1`。
- `interleave_cxa_atexit_before_terms`：跨 3 库 + 根 + main 交错注册 `__cxa_atexit`（含 `__attribute__((destructor))` 生成的回调 `DA`）与 `atexit`，精确验证回调全部按注册逆序先于全部 `__mod_term_func` 静态终止器。
- `interleave_nonzero37_callbacks_once`：上述交错场景 main 返回 37 时退出码保留且所有回调/终止器只跑一次。
- `explicit_finalize_null_static_once`：`main` 内显式 `__cxa_finalize(NULL)` 立即跑剩余回调和全部静态终止器一次；`MAIN_AFTER_FIN` 后新注册的回调在 `finish_normal_exit` 执行而静态终止器不重跑。

D9.1 负例与退出中断（全部无任何初始化器/`main` 输出，`rc=126` 单行 `macho-run:` 诊断）：
- `neg_null_slot`：槽在文件中置 0（rebase 后不在 `__text`）→ `invalid terminator target`。
- `neg_data_pointer_target`：C 中表项指向数据全局变量 `&target_data` → `invalid terminator target`。
- `neg_outside_image_target`：C 中表项指向外部导入函数 `printf`（绑定后地址在来宾映像之外的宿主侧）→ `invalid terminator target`。
- `neg_size_not_multiple`：section size 16 改 12（非 8 倍数）→ `invalid terminator section`。
- `neg_addr_misaligned`：仅 section addr 加 4（8 字节未对齐）→ `invalid terminator section`。
- `neg_section_beyond_file`：section size 超出段 `filesize`/vmsize 范围 → 在任何初始化器前拒绝（rc=126、单行诊断、0 副作用；此项被 LLVM Mach-O 节范围检查先行拒绝，报 `truncated or malformed object`）。
- `neg_root_bad_table_blocks_deps`：根程序自身坏表且链接了带正常 ctor（`EARLY_CTOR_RAN`）的库，根 ctor 与该库 ctor 均未运行。
- `neg_postdep_bad_table_no_ctor_side_effect`：后置 `libBad.dylib` 坏表，先链接的 `libEarly.dylib` 与根程序的 ctor 全部未运行（loader 在 `validate_tables_and_tls` 先收集全部终止表）。
- `exit_during_init_partial_terms`：链 `E <- L <- M(exit(5)) <- Root`，E、L 完成初始化，M 的 ctor 打印并 `fflush` 后调 `exit(5)`；实测 rc=5 且输出精确为 `IE, IL, EXIT_CTOR, TL2, TL1, TE2, TE1`——已完成初始化的 E、L 按完成逆序跑终止器，未完成 M 与 Root 的终止器不跑。

D9.3 来宾正/负例：
- `d93_selective_dso_finalize`：交错注册 dso 为 `&dso_a_global1`、`&dso_a_global2`（同映像不同 token）、`&dso_b_global1` 与 `NULL` 的 `__cxa_atexit`；`__cxa_finalize(da)` 只按精确指针匹配清理 A 的项（不误清 `da2`），重复 `cxa_finalize(da)` 幂等，非空 `finalize` 不跑静态终止器，最后全量退出清理剩余项并按逆序跑 `TLB, TLA`。
- `d93_two_lib_interleaved_lifo`：双库跨库交错注册 `__cxa_atexit` 与 `atexit`，严格按注册时间全局 LIFO（`Sb, Cb, Sa, Ca`），不局限于按库分组。
- `d93_same_fn_repeat_and_null_reject`：同一函数多次注册（不同 arg 与相同 arg）各自独立执行一次；`__cxa_atexit(0,...)`、`atexit(0)` 与数据段伪函数指针注册均返回非零且不执行。
- `d93_register_inside_callback_lifo`：回调内同时调 `__cxa_atexit` 与 `atexit` 注册新项（返回 0，不死锁证明未持锁），新项立即按 LIFO 在旧项之前执行（`Y1, Y2, Z_STD, Z_CXA, X`），随后静态终止器执行。
- `d93_reentrant_finalize_in_callback`：回调内重入 `__cxa_finalize(NULL)` 执行其余项与静态终止器而不重复当前项（`MAIN, B_IN, A, T_STATIC, B_OUT, AFTER_FIN`），配合 `main` 内显式与重复 finalize 验证无重复。
- `d93_exit42_runs_dtors_and_flush` / `d93_exit43_skips_dtors_and_flush`：共用夹具，stdout 无换行缓冲文本 `BUFFERED_STDOUT_TEXT` 未 flush，析构用 stderr（无缓冲）标记；`exit(42)` 实测 rc=42 且输出 `DTOR_AT, DTOR_CXA, TERM_MAIN, BUFFERED_STDOUT_TEXT`（全部析构跑且 stdio 被 flush），`_exit(43)` 实测 rc=43 且输出文件完全为空（0 字节，既不跑析构也不 flush stdio）。
- `d93_recursive_exit_in_callback`：`__cxa_atexit` 回调内递归调 `exit(77)`，只输出已执行的 `B_START`（stderr 无缓冲），更早注册的回调与静态终止器均未运行，rc=77。
- `d93_nonzero_return_callbacks`：无静态终止器时 main 返回 23，纯 `__cxa_atexit`/`atexit` 回调按 LIFO 执行一次且返回码为 23。

宿主单测 8 个子项（GCC 与 Clang 均全过）：
1. `lifo_and_repeat`：纯宿主函数指针 LIFO、重复注册同函数不同参数、无匹配 dso 的 finalize 不动表、重复 finalize 与 `finish_normal_exit(23)` 幂等、`last_exit_kind`/`last_exit_status` 断言。
2. `null_and_validator`：`nullptr` 拒绝、`code_validator` 过滤、reset 保留 validator 配置与清空 validator 后允许非空宿主指针。
3. `selective_dso_and_atexit_owner`：精确 dso 指针匹配（相近指针不匹配）、模拟 `set_image_base_resolver` 区间归属匹配 `atexit` 项、resolver 为 0 时 `enter_image` 回退归属、非空 dso 选择性清理后剩余项 LIFO。
4. `terminator_tables_order`：模拟多映像终止表，注册顺序与 `mark_image_initialized` 完成顺序不同；验证严格按完成逆序与槽逆序、空表跳过、未 `mark_image_initialized` 映像不跑、非空 `cxa_finalize(dso)` 绝不触发静态终止器、部分初始化完成时的终止范围与幂等。
5. `reentrant_callbacks`：回调内 `pending_count()` 已排除当前项；回调内重入 `cxa_finalize(NULL)` 清理其余项后当前回调继续执行并注册新项、外层循环继续消费新项；纯回调内注册按 LIFO 先执行；全程无死锁、无重复。
6. `exception_safety`：C++ `std::runtime_error` 与 `int` 异常分别从 `cxa` 回调和 `atexit` 回调抛出，验证 `cxa_finalize` 向外传播时锁已释放（其他线程可正常注册查询并 join）、抛异常项已标 `called` 不重跑、后续剩余项正常执行，另测非匹配 dso finalize 不触发异常项。
7. `trace`：开启 trace 后记录注册/执行事件，`call cxa seq=` 序号满足 LIFO 顺序，所有 trace 行不含 `0x` 裸地址，关闭 trace 停止记录，`reset()` 清空 trace。
8. `concurrent_register_and_finalize`：4 线程并发注册 200 项 + 2 线程并发 `cxa_finalize(nullptr)`，验证每个回调恰好执行 1 次、静态终止槽恰好执行 1 次（`std::atomic` 计数断言）。

## 5. 已知边界与未支持项

- **静态终止器不按 `cxa_finalize(nonnull_dso)` 触发**：严格按任务契约，非空 `cxa_finalize(dso)` 仅清理精确匹配的 `__cxa_atexit`/`atexit` 项，不执行该 dso 的 `__mod_term_func`（哨兵只在全量清理路径触发）。没有 `dlclose` 动态卸载语义（loader 本身不支持卸载）。
- **来宾侧 `atexit` 按 dso 选择性清理**：`atexit` 归属取 `image_base_for_address(func)`（`func` 所在映像的加载基址 `image->memory`）。来宾若要对 `atexit` 做选择性 `__cxa_finalize(基址)` 需自行获得该加载基址（Mach-O PIE 无固定首选基址）；按说明书要求，来宾侧覆盖正常全量路径与显式 dso token 路径，`atexit` 的映像基址精确匹配由宿主单测用模拟 resolver 精确断言覆盖。
- **来宾 C++ 异常展开（EH/unwind）**：不在本阶段实现（计划归 D12）。宿主直接调用 `cxa_finalize` 时回调 C++ 异常向外传播但已解锁且该项不重跑；若未来在真实 Mach-O 来宾析构中抛异常跨帧展开需 D12 支持，当前 `guest_exit`/`finish_normal_exit` 会捕获未处理异常继续退出流程，避免未定义终止或死锁。
- **trace 只在内存中**：供宿主测试/调试 introspection 使用，不向 Mach-O 来宾导出新的 libSystem 符号（未改 `libSystem.tbd`/`bindings.cpp`）。
- **失败/预检不执行路径**：loader 在任何构造函数前完成终止表校验与 `register_terminators` 快照；校验失败抛 `LoadFailure`（`macho-run` 返回 126），不会调用 `enter_image`/`mark_image_initialized`，因此不会有任何来宾析构或终止器被执行，也不会进入宿主退出表。`LoadFailure`/`Abnormal` 枚举值由 loader/调用方使用，lifecycle 自身只产生 `None`/`NormalReturn`/`ExplicitExit`/`UnderscoreExit`。
- **未改动默认 runner 与全局回归**：按硬边界未重建仓库默认 `build/compat/macho-run`，未运行或修改 `tests/test_compat.sh`（其中 `grep` 未发现 `mod_term`/`terminator` 断言），也未改 D5 静态预检工具 `tools/compat_startup.py`（该文件第 57/213 行仍把 `terminators` 静态列入 startup issue，属 D9.4 预检语义，留给主集成者决定调整）。

## 6. 给主集成者的合入说明

1. **直接合入文件**：将 `compat/lifecycle.cpp` 放入仓库 `compat/lifecycle.cpp`（接口与现有 `compat/lifecycle.h` 完全匹配，无新增头文件或编译选项依赖，只用 C++17 标准库 + `<unistd.h>`/`<cstdio>`，不依赖 LLVM 头）。`tests/compat/lifecycle/` 与 `reports/d9/d91-d93-notes.md` 原样复制即可。无需改仓库 `Makefile`（已含 `$(OUT)/lifecycle.o`）。
2. **现有调用点已匹配**：当前仓库 `compat/loader.cpp`（884–942 行）与 `compat/macho_run.cpp`（79、90 行附近）调用的 `reset` / `set_image_base_resolver` / `set_code_validator` / `register_terminators` / `enter_image` / `leave_image` / `mark_image_initialized` / `finish_normal_exit` 顺序与本实现契约一致。注意 `macho_run.cpp` 在 `reset()` 之后由 `validate_tables_and_tls` 设置 validator/resolver，且 `finish_normal_exit` 内部已 `fflush(nullptr)`（`macho_run.cpp` 再调一次 `fflush` 幂等无害）。若调用方调整 `macho_run.cpp`（如新增 `--preflight` 分支或异常 catch），请保持非执行预检路径不要执行初始化器/回调；目前 `preflight` 分支不进入 `run_initializers`/`finish_normal_exit`。
3. **`bindings.cpp` 额外 `__Exit` 绑定**：仓库工作树 `compat/bindings.cpp` 相比 Wave-1 快照额外有 `BIND(system_lib, "__Exit", &guest_lifecycle::guest_underscore_exit)`，与本实现兼容（同为立即退出、不跑析构、不 flush）。两套符号语义均正确。若其他代理（如 `libsystem_extra` 或 `posix_abi`）也定义同名 `atexit`/`__cxa_atexit` 包装函数，请确保 libSystem 导入只绑定到 `guest_lifecycle::*`，避免绕过生命周期表（本次实测用私有快照 `bindings.cpp` 无冲突）。
4. **合入后建议复验**：
   - 重新执行 `make -s -C compat OUT=<私有OUT-gcc> -j4 CC=gcc CXX=g++` 与 Clang 版本构建仓库当前合并后的默认/私有 `macho-run`；
   - 运行 `bash tests/compat/lifecycle/run.sh <合并后runner绝对路径>`，预期同样 `passed=34 failed=0`；
   - 检查 D5 静态工具 `tools/compat_startup.py` 中旧有 `terminators` 告警在 D9.4 正例/反例规则下是否需同步区分合法 `S_MOD_TERM_FUNC_POINTERS` 与坏表（不在本任务写权限内，未改动）。
