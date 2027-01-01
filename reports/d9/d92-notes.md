# D9.2 线程局部存储（TLS）实现与验证记录

负责人：Agent B（方案 C，D9.2）
范围：`compat/tls.cpp` 完整替换 scaffold，以及 `tests/compat/tls/**` 自建夹具、补丁工具、宿主驱动与测试脚本。未实现 `__cxa_thread_atexit` / `_tlv_atexit`（留给 D11）。

## 1. 交付文件

- `compat/tls.cpp`：Darwin x86_64 TLV 描述符安装、描述符校验与原子提交、`guest_tlv_thunk` 汇编跳板、按映像每线程块分配/拷贝/线程退出清理、`stats()`、`reset()`。
- `tests/compat/tls/`：
  - `fixture_a.c` / `fixture_b.c`：两个各有 `__thread` 初值、零填充、`aligned(64)` 变量与重定位指针初值的 dylib；B 通过 `extern __thread` 读写 A 导出的 TLS 变量。
  - `fixture_main.c`：同时引用 A/B 并导出 C 探测函数供宿主驱动与 `macho-run` 使用。
  - `fixture_single_main.c`：无外部 TLS 依赖的单主程序 TLS 正例。
  - `fixture_pure_import.c` / `fixture_pure_import_main.c`：纯 `extern __thread` 读写 dylib 及其测试主程序。
  - `fixture_neg_base.c`：带 ctor/main 副作用标记输出的负例基底映像（构造/入口若执行会打印 `TLS_NEG_SIDE_EFFECT_CTOR`/`TLS_NEG_SIDE_EFFECT_MAIN`）。
  - `fixture_regs.c`：模块级内联汇编调用 `desc->thunk`，对本地和跨库导入描述符分别校验 `rdi, rsi, rdx, rcx, r8, r9, r10, r11`、`xmm0..xmm7` 全部保留且 `%rax` 返回正确变量地址。
  - `fixture_atexit_cxa_neg.c` / `fixture_atexit_tlv_neg.c`：强导入 `___cxa_thread_atexit` / `__tlv_atexit` 负例源。
  - `patch_macho.py`：只改测试副本的 Mach-O 64 头部/节/描述符字段工具及 `inspect` 布局检查。
  - `tls_unit_test.cpp`：直接构造 `ImageTlsSpec` 调用 `prepare_images` / `resolve_address` 的宿主单元测试（41 项断言）。
  - `host_driver.cpp`：基于 `guest_macho::LoadedProgram` 的多线程宿主驱动（8 个 `std::thread` + `pthread_barrier_t`，4 轮线程波次及新线程初值复验）。
  - `run.sh`：接受可选 `$1` runner 路径（默认 `$root/build/compat/macho-run`），运行 4 个正例和 12 个负例。
  - `run_host.sh`：编译并运行单元测试、多线程宿主驱动及可选 ASan/UBSan/LSan 版本（`SANITIZE=1`）。

## 2. 实现要点

### 描述符与 ABI

- 描述符 24 字节 `{thunk, key, offset}`：`prepare_images` 把槽 0 覆写为 `reinterpret_cast<uintptr_t>(&guest_tls::guest_tlv_thunk)`，`key` 写为全局映像槽位索引（`uint64_t`），保留磁盘 `offset`（+16 字节）不变。运行时描述符地址为 `image_base_mem + (sec.addr - preferred_base)`（先检查 `sec.addr >= preferred_base`）。
- `guest_tlv_thunk` 使用顶层 `__asm__` 定义（`nm` 确认链接符号为未修饰的 `T guest_tlv_thunk`，与 `tls.h` 中 `namespace guest_tls` 内的 `extern "C"` 声明匹配）：
  - 依次 `pushq %rdi, %rsi, %rdx, %rcx, %r8, %r9, %r10, %r11`（8 次 push 共 64B）；
  - `subq $136, %rsp`：进入 thunk 时 `%rsp ≡ 8 (mod 16)`，8 次 push 后仍为 8，减去 136（`136 % 16 == 8`）后 `%rsp % 16 == 0`，满足 `call` 前的 16B 对齐要求；
  - `movdqu` 保存 `xmm0..xmm7` 到 `0,16,...,112(%rsp)`；
  - `%rdi` 未改动（仍为 `desc`），`call macho_guest_tlv_resolve`（`extern "C"` 包装函数调用 `guest_tls::resolve_address`）；
  - 恢复 `xmm0..xmm7`、`addq $136, %rsp`、逆序 pop 8 个 GPR，完全不碰 `%rax`（返回值），`ret`；
  - 末尾输出 `.section .note.GNU-stack,"",@progbits` 并切回 `.text`。实测 `readelf -lW` 中 runner 的 `GNU_STACK` 段权限为 `RW`（不可执行）。
  - 备注：本机 GNU assembler 对 GCC 在汇编末尾自动追加的第二条 `.section .note.GNU-stack,"",@progbits` 会打印 2 行无害警告（`ignoring incorrect/changed section type`）；Clang 编译无任何警告，生成的 `.note.GNU-stack` 均为 PROGBITS 且无执行标志，不影响构建结果。

### 校验与零半初始化

- 两阶段处理：阶段 1 完整校验所有 spec 并收集待写描述符列表、待注册区间和模板范围，期间**不写任何内存**（只读磁盘 `offset`）；阶段 2 在互斥锁下复查与现有注册表重叠、构建新快照并放入进程级持有列表（保证并发读者永不遇到已释放快照、且退出时由静态析构统一释放无 LSan 泄漏），然后一次性写入全部描述符并原子发布 `g_snapshot`。
- 具体校验规则：
  - `0x15`（`S_THREAD_LOCAL_INIT_FUNCTION_POINTERS`）立即拒绝，错误消息精确包含 `thread-local initializer callbacks are unsupported`；非 `0x11..0x14` 类型忽略。
  - 所有 TLS 节：`align <= 16`、`addr + size` 不溢出、`addr >= seg_vmaddr`、`size <= seg_vmsize - (addr - seg_vmaddr)`、`addr >= preferred_base`。
  - `0x11`：`size > 0`、文件后备（`delta <= seg_filesize && size <= seg_filesize - delta`）、`PROT_READ`、无 `PROT_EXEC`、`addr % (1ULL << align) == 0`。
  - `0x12`：`size > 0`、无 `PROT_EXEC`、`addr % (1ULL << align) == 0`。
  - `0x13`：`size > 0` 且 `size % 24 == 0`、`addr % 8 == 0`、文件后备、段 `initprot` 有 `PROT_WRITE`；每个描述符的磁盘 `offset` 必须满足 `template_size > 0` 且 `offset < template_size`，否则报 `TLS descriptor offset outside template`。
  - `0x14`：`size % 8 == 0`、文件后备、`PROT_READ`。纯导入 spec（无 `0x11/0x12/0x13`、只有 `0x14` 或空 `sections`）合法接受。
  - 描述符区间（按 `[start, end)` 判断重叠）与同批其他区间或既有注册表重叠时返回 false，消息为 `duplicate TLS descriptor`。`reset()` 清空注册表后可重新准备。
  - 单元测试验证了“同批第一个 spec 合法、第二个失败”或“同批描述符重叠”时所有描述符字节保持原样（零部分写入）。

### 解析、分配与线程清理

- `resolve_address(desc)` 从原子快照 `std::atomic<const Snapshot*>` 二分查找 `desc` 所属描述符区间并检查 `(desc - start) % 24 == 0`（不盲信可变的描述符 `key` 字段）。未知、空指针、非 24B 对齐或越界指针一律向 stderr 写一行短诊断并 `_exit(126)`，不解引用野指针。
- 通过区间表查到映像槽位后，读取 `desc+16` 的 `offset`（再次防御性检查 `< template_size`）。快速路径只访问 `__thread ThreadState *t_state` 中对应槽位的块指针，不加锁。
- 首次访问某映像：通过 `pthread_once` 创建进程级 `pthread_key_t`，按需 `new ThreadState` 并用 `pthread_setspecific` 挂上；块用 `posix_memalign(&mem, max(16, 本映像最大节对齐字节数), template_size)` 分配并 `memcpy` 自 post-rebase 已映射模板（指针重定位已生效）。`posix_memalign` 非 0、状态分配失败或测试注入开关打开时写 stderr 并 `_exit(126)`（不返回 NULL）。测试注入入口为 `extern "C" void macho_tls_test_fail_alloc(int enable)`。
- 析构回调 `thread_destructor` 释放该线程全部非空块、累加 `total_thread_frees`、`delete` 状态、置 `t_state = nullptr` 并 `pthread_setspecific(key, nullptr)`（glibc 析构循环只执行一次）。
- `stats()` 返回原子累计 `total_thread_allocations` / `total_thread_frees`、调用线程当前非空块数 `live_blocks_current_thread`、已注册 spec 映像数 `image_count` 和描述符总数 `descriptor_count`。
- `reset()` 在 `g_mutex` 下清理当前线程块（释放并置空 TSD/`__thread` 指针）、清空当前快照发布指针并将两个累计计数器归零；不立即释放旧快照以避免与已加载旧指针的读者竞争（旧快照在进程退出时统一释放）。调用前提是没有其他线程并发访问 TLS（loader 在任何来宾代码运行前调用，符合契约）。全程不执行任何来宾代码，也不在任何锁内执行回调。

## 3. 实跑命令与真实结果

### 3.1 私有源码与独立构建

- 初始私有快照：`bash logs/prepare-agent.sh B` 生成 `logs/agent-B/compat-src`。
- 私有快照中的 `macho_exports.cpp` 与仓库正式版一致（含主集成者加入的 `EXPORT_SYMBOL_FLAGS_KIND_THREAD_LOCAL` = `0x01` 支持）。我们只向私有快照拷贝了 `compat/tls.cpp`（以及同步主集成者正式版 `macho_exports.cpp`），未修改 `macho_exports.cpp` 内容本身。
- 每次构建使用独立 `OUT` 与 `-j2`：

```bash
cp compat/tls.cpp logs/agent-B/compat-src/tls.cpp
make -s -C logs/agent-B/compat-src OUT=$PWD/logs/agent-B/verify-clang -j2 CC=clang CXX=clang++
make -s -C logs/agent-B/compat-src OUT=$PWD/logs/agent-B/verify-gcc   -j2 CC=gcc   CXX=g++
```

结果：两套 runner 均从空目录完整编译链接成功（Clang stderr 0 行；GCC stderr 仅有上述 `tls.o` 的 2 条 GAS `.note.GNU-stack` 提示性警告）。仓库默认 `build/compat/macho-run` 未被覆盖（mtime 未变）。

### 3.2 `run.sh` 来宾正/负例（GCC 与 Clang runner 各一遍）

```bash
bash tests/compat/tls/run.sh $PWD/logs/agent-B/verify-clang/macho-run
bash tests/compat/tls/run.sh $PWD/logs/agent-B/verify-gcc/macho-run
```

两套结果完全一致：`tls summary: passed=16 failed=0`（退出码 0）。

逐项 PASS（每套 16/16）：

```
PASS tls_single_main
PASS tls_two_dylibs_cross_rw
PASS tls_pure_import_tls_flag_dylib
PASS tls_register_preservation
PASS tls_neg_desc_offset_huge
PASS tls_neg_desc_offset_eq_template_size
PASS tls_neg_desc_size_not_24
PASS tls_neg_desc_size_zero
PASS tls_neg_vars_addr_unaligned
PASS tls_neg_data_align_exp20
PASS tls_neg_data_addr_misaligned
PASS tls_neg_vars_initprot_readonly
PASS tls_neg_thread_local_init_0x15
PASS tls_neg_missing_cxa_thread_atexit
PASS tls_neg_missing_tlv_atexit
PASS tls_exports_no_unsupported_tls_atexit
```

说明：
- 所有来宾进程执行都经过独立临时目录（每次运行的独立 `cwd`、`HOME`、`TMPDIR`）、`ulimit -c 0`、`</dev/null`、`timeout 10`。
- 所有 12 个负例均核验：`rc == 126`（非 timeout 124 或信号退出）、合并输出**严格只有一行**且以 `macho-run: ` 开头、无任何 `\r`、无 ctor/main 输出标记 `TLS_NEG_SIDE_EFFECT*` / `TLS_ATEXIT*`。
- 纯导入 dylib 实测说明：x86_64 clang 对纯 `extern __thread` 访问生成 `S_THREAD_LOCAL_VARIABLE_POINTERS`（`0x14`，`__thread_ptrs`），lld 默认只为自有 `__thread_vars` 描述符置 `MH_HAS_TLV_DESCRIPTORS`。测试脚本在 `libtls_pure.dylib` 副本上显式置 `0x00800000` 标志，并用 Python 断言其 `MH_HAS_TLV_DESCRIPTORS` 已置位、`descriptors == 0`、且无 `0x11/0x12/0x13` 自有模板/描述符节，来宾实际执行跨库读写返回 `TLS_PURE_IMPORT_OK`（rc 0）。此外 `tls_unit_test` 的 `unit_pure_import_empty_sections` 直接覆盖了 `sections` 完全为空的 spec。
- 负例代表性真实输出（实测原样单行）：

```
macho-run: TLS descriptor offset outside template            [rc=126]
macho-run: thread-local initializer callbacks are unsupported [rc=126]
macho-run: missing import: /usr/lib/libSystem.B.dylib ___cxa_thread_atexit [rc=126]
macho-run: missing import: /usr/lib/libSystem.B.dylib __tlv_atexit         [rc=126]
```

- 强导入负例通过测试脚本在临时目录生成追加了 `___cxa_thread_atexit, __tlv_atexit` 的 `libSystem.tbd` 副本链接（未改动仓库 `.tbd` 文件），使其保留 `/usr/lib/libSystem.B.dylib` 安装名并在 bind 阶段按内置 libSystem 缺失强符号拒绝。`--exports` 实测不含这些符号。

### 3.3 宿主单元测试与多线程驱动

命令（`TLS_SRC` 指向私有快照中的 `tls.cpp`）：

```bash
export TLS_SRC=$PWD/logs/agent-B/compat-src/tls.cpp
CXX=g++      bash tests/compat/tls/run_host.sh $PWD/logs/agent-B/verify-gcc
CXX=clang++  bash tests/compat/tls/run_host.sh $PWD/logs/agent-B/verify-clang
SANITIZE=1 CXX=clang++ bash tests/compat/tls/run_host.sh $PWD/logs/agent-B/verify-clang
# 交叉组合（宿主驱动编译器与对象编译器交叉）也已实跑通过：
CXX=clang++  bash tests/compat/tls/run_host.sh $PWD/logs/agent-B/verify-gcc
CXX=g++      bash tests/compat/tls/run_host.sh $PWD/logs/agent-B/verify-clang
```

`run_host.sh` 用 `find <build_dir> -maxdepth 1 -name '*.o' ! -name 'macho_run.o'` 收集全部非入口对象（`SANITIZE=1` 时额外把 `tls.cpp` 以 `-fsanitize=address,undefined` 单独编译替换未插桩的 `tls.o`，使 TLS 模块本身也被 ASan/UBSan 插桩），链接 `$(llvm-config --ldflags --libs object --system-libs)`、pkg-config `cairo-pdf libpng icu-i18n icu-uc` 与 `-lm -pthread -fexceptions`。

真实结果（5 种组合全部一致通过）：

- `tls_unit_test`：`TLS unit tests: 41 passed, 0 failed`（每次均有 `PASS host_unit_test`）。覆盖：合法两描述符同块共享与偏移、thunk 槽安装与磁盘 offset 保留、同线程重复取址、6 线程屏障并发隔离与退出释放计数、纯导入空 sections / 仅 `0x14`、忽略非 TLS 节、`0x15` 精确消息、零长度模板带描述符、`offset == template_size` 与巨大 `offset`、section size 非 24 倍数/为 0/非 8 对齐、`addr+size` 溢出、低于 `seg_vmaddr`、超出 `seg_vmsize`/`seg_filesize`、非法 `align=20` 与地址不对齐、`PROT_EXEC`/缺 `PROT_READ`/`0x12` 零长/缺 `PROT_WRITE`/`0x14` 非 8 倍数或不可读、重复初始化与同批重叠拒绝及零部分写入、`reset()` 后再准备成功；子进程 fork 实测未知指针、NULL、区间中间错位指针、末尾后指针及 `guest_tlv_thunk` 野指针调用均退出 `126`，`macho_tls_test_fail_alloc(1)` 注入分配失败子进程退出 `126`。
- `host_driver`：8 项 `PASS host_*` + `HOST_DRIVER_ALL_OK`（每次均有 `PASS host_multithread_driver`）。按契约顺序执行 `discover()` -> `map_rebase_bind(true)` -> `guest_lifecycle::reset(); guest_tls::reset();` -> `validate_tables_and_tls(true)` -> `run_initializers(...)` -> `call_main(...)`；主线程 `call_main` 验证初值/对齐/指针初值/跨库地址一致；4 轮 × 8 个宿主 `std::thread` 经两个 `pthread_barrier_t` 同步进入来宾读写，每个线程跨两次调用验证地址不变并做 200 次并发重复读取；断言初值非零、零初值、`aligned(64)`（`%64==0`）、`__thread int *p = &shared_global_a`（重定位后指向共享全局 777）正确、跨库 A 变量在 main/A 函数/B 函数三处地址相同且读写一致、不同线程 6 个变量地址两两不同、同映像变量偏移差不随线程变化；线程退出后新宿主线程看到恢复初值且 `stats().total_thread_frees` 增长。所有线程 join 后才析构 `LoadedProgram`（析构前先 `guest_tls::reset()` 释放主线程块）。
- `SANITIZE=1`（`-fsanitize=address,undefined`，`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`，`UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`）：单元测试 41/41 与宿主驱动全部通过，`stderr` 中无任何 ASan/UBSan/LSan 报告（包括退出时 LSan 堆检查无泄漏）。

## 4. 显式拒绝的形式、未支持边界与合入注意事项

1. **合入前置条件（已由主集成者就绪，合入时请保留）**：仓库 `compat/macho_exports.cpp` 必须允许导出 `flags` 中的 `EXPORT_SYMBOL_FLAGS_KIND_THREAD_LOCAL`（LLVM 常量值为 **`0x01`**；任务书初稿误写为 4 并称已支持，实测未放行时任何导出 `__thread` 都在 `parse_id` 阶段报 `unsupported export flags 0x1`）。主集成者已在正式仓库与私有快照中加入 `0x01` 并拒绝 `THREAD_LOCAL|REEXPORT` 组合。`tls.cpp` 本身不依赖该文件以外的改动，对 loader/lifecycle 的现有接口契约完全兼容。
2. **显式继续拒绝的 TLS 相关形式**：
   - `S_THREAD_LOCAL_INIT_FUNCTION_POINTERS`（`0x15`）线程局部初始化回调：`thread-local initializer callbacks are unsupported`（返回 false / `macho-run` 退出 126）。
   - `__cxa_thread_atexit`（Mach-O `___cxa_thread_atexit`）与 `_tlv_atexit`（Mach-O `__tlv_atexit`）线程局部析构注册：**未实现**（归 D11 模块）；`bindings.cpp` 与 `--exports` 均无它们，强导入在 bind 预执行阶段以 `missing import` 拒绝（126），无任何 ctor/main 副作用。`--preflight` 同样会在 `bind`/`tables_tls` 前拒绝而失败（非 0/126）。
   - 所有 `tls.cpp` 节/描述符布局非法（`size`/`addr`/`align`/权限/文件后备/段 vm 范围/溢出/`offset >= template_size`/重复描述符）均返回 false 并由 loader 抛 `LoadFailure`（126）。
   - 未知/未注册/未按 24B 对齐的 `desc` 指针调用 `resolve_address` 或 `guest_tlv_thunk`：stderr 短诊断 + `_exit(126)`（这是运行时防御路径，不是加载期拒绝）。
   - `posix_memalign` 分配失败（或 `macho_tls_test_fail_alloc(1)` 注入）：stderr 短诊断 + `_exit(126)`，不返回空指针。
3. **D11 / D12 复用语义接口**：
   - 线程块生命周期绑定到宿主 `pthread` TSD 析构（`pthread_once` + `pthread_key_create`）。D11 若通过真实 `pthread_create` 桥接来宾线程，来宾线程返回或被 join 时其 TLS 块会自动释放；若 D11 使用自实现线程栈/非 pthread 原生退出路径，需保证线程退出时走 `pthread_exit`（触发 TSD 析构），不要在 `guest_tls` 中另建与 `pthread` 冲突的析构循环。
   - 来宾主线程在 `macho-run` 正常 `return` 路径下不会触发 `pthread` TSD 析构：其堆块会保留到进程退出由内核回收（不影响来宾正确性；宿主测试与 ASan 测试显式调用 `guest_tls::reset()` 释放主线程块）。若后续需要 `macho-run` 主线程块在 LSan 下也主动释放，可在退出前调用 `guest_tls::reset()`（但注意当前契约 `reset()` 同时会清空注册表和统计计数）。
   - `guest_tls::reset()` 只在没有其他线程并发使用 TLS 时安全（loader 在任何来宾代码运行前调用，符合）。不要在来宾线程仍存活时调用。
   - `stats()` 的 `image_count` 统计传给 `prepare_images` 的全部 spec 数（包含纯导入无模板/无描述符的 spec），`tls.h` 注释允许该口径。
