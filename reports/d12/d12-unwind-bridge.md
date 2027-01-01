# D12 攻关报告：Mach-O C++ 跨库异常抛出、展开、捕获与析构桥

- 代理：第二波 M；报告时间：2027-01-01（宿主时钟）。
- 最终结论：**已证明跨库异常可用（有明确支持边界，见第 6 节）**。不是部分假通、不是 `throw` 时随机崩的绑定：支持范围内的路径在多库 20 次新进程、6 线程并发 1200 次抛出、50 次同进程加载/卸载循环（含 ASan/LSan/UBSan）中全部真实通过；不支持的路径在加载期以 `rc=126` 明确拒绝或（对来宾顶层未捕获异常）以非零 `rc=134` 显式终止。
- 严格遵守硬边界：仓库内只新增 `compat/unwind_macho.h`、`compat/unwind_macho.cpp`，新建 `tests/compat/unwind/**` 与本报告；未改仓库 `compat/Makefile`、`compat/loader.*`、`compat/bindings.cpp`、`compat/macho_run.cpp`、根 `.tbd`、`tests/test_compat.sh`；未做 `git add/commit/checkout/restore/reset/clean`；未改 `build/compat/macho-run`（测试期仓库 `build/compat` 由其他并行代理维护，本代理所有构建均在 `logs/agent-M/` 私有目录并使用独立 `OUT`）；未扫描/运行 Office 或 `dprefix-*`、未运行 Darling、未联网或装包，`upstream/` 仅只读查阅头文件。所有来宾执行与异常实验都在独立子进程中带 `ulimit -c 0`、`timeout -k 2 10`（≤10s）、stdin `</dev/null`、独立 cwd/`HOME`/`TMPDIR` 运行。

## 0. 一键复现

主集成者一键验证（不依赖本代理 `logs/` 私有构建）：

```bash
bash tests/compat/unwind/run.sh
# 无参数分支自动把 compat/ 拷到临时私有目录，patch -p1 应用 tests/compat/unwind/integration.patch，
# 用 make -j2、独立 OUT/HOME/TMPDIR 构建私有 macho-run，随后编译夹具并执行全部 19 项测试。
# 预期末行：SUMMARY unwind passed=19 failed=0 skipped=0，脚本退出码 0。
# Clang 自构变体：UNWIND_BUILD_CXX=clang++ UNWIND_BUILD_CC=clang bash tests/compat/unwind/run.sh
```

测试已有私有 runner 或主集成者合入后的 runner：

```bash
bash tests/compat/unwind/run.sh /path/to/macho-run
```

全量回归（合入 `integration.patch` 与 `legacy-cxx-assertion.patch` 后）：

```bash
make -C compat -j2
bash tests/test_compat.sh
```

## 1. 为什么原有路线不行 & 本次关键突破

D9.5（`reports/d9/D9.5-REUSE.md` §3.2/§4.1）已证明：
1. 宿主 `libstdc++` 和 `libc++abi` 底层都用 `libgcc_s` 的 `_Unwind_*`；D12 必须选定**唯一 provider**，本模块选 **`libstdc++.so.6` + `libgcc_s.so.1`**（`nm -D` 实测 `__cxa_throw`、`__cxa_begin_catch`、`__cxa_end_catch`、`__cxa_allocate_exception`、`__cxa_free_exception`、`__cxa_rethrow`、`__gxx_personality_v0` 均在 `libstdc++.so.6`；`_Unwind_Resume`、`__register_frame`、`__deregister_frame` 在 `libgcc_s.so.1`）。全程 **0 个符号绑到 `libc++abi`**。
2. 链接后的 Mach-O 用 `ld64.lld` 默认把展开信息转成 `__TEXT,__unwind_info`（Apple compact unwind），`__eh_frame` 只剩 2 个 CIE、**0 个 FDE**。本代理实测验证 `ld64.lld` 的 `-keep_dwarf_unwind` 和 `-no_compact_unwind` 均为未实现的占位选项（链接器告警 `Option ... is undocumented. Should lld implement it?` 并忽略）。真实 macOS 二进制同样只有 compact unwind，因此桥必须**直接消费 `__unwind_info`**，而不是找 lld 开关或依赖未链接 `.o` 的 FDE。
3. `objdump -R /usr/lib/libgcc_s.so.1 | grep dl_iterate_phdr` 无结果，`nm -D` 只有 `U _dl_find_object@GLIBC_2.35`。反汇编 `_Unwind_Find_FDE`（`0x2e4c0`）确认：它**先检查并搜索 `registered_frames`**（`0x2e4eb` `cmpq $0x0, registered_frames`），未命中后才调用 `_dl_find_object`，失败直接返回 NULL（无 `dl_iterate_phdr` 兜底）。所以覆盖 `dl_iterate_phdr` 在此宿主完全无效。
4. 进一步用最小宿主实验验证 `__register_frame`（内部 `malloc(0x30)` 分配 `struct object` 并调 `__register_frame_info`）+ `__deregister_frame`（内部 `__deregister_frame_info` + `free`）可以直接注册**宿主内存中手写的 DWARF `.eh_frame` CIE/FDE**（只需以 4 字节 `0` 作零长度终止项；CIE 必须有 `length` + 4 字节 `CIE_id=0` + `version=1` + augmentation + aug_data_len + aug_data + 初始 CFI；FDE 的 `CIE_pointer` = `CIE_pointer 字段地址 - CIE 起始地址`）。

## 2. 原理：compact unwind → 合成 DWARF `.eh_frame` → `__register_frame`

### 2.1 `__unwind_info` 解析（不猜偏移，逐字节按边界校验）

格式依据 SDK `compact_unwind_encoding.h` 和只读参考 `upstream/darling/src/external/libunwind/libunwind/src/UnwindCursor.hpp`、`CompactUnwinder.hpp` 核对并在真实 lld 产物上实测：

- 头 7 个 `uint32_t`：`version` 必须为 1（`UNWIND_SECTION_VERSION`），commonEncodings 数组、personality 数组（`int32_t` delta 数组）、一级索引（`indexCount` 个 12B 项，**含末尾哨兵项**，所以真实页遍历 `k = 0 .. indexCount-2`）。所有数组范围做 `off + count*size <= section_size` 防溢出检查。
- 一级项 `functionOffset`、二级页条目偏移、LSDA 索引里的 `functionOffset/lsdaOffset`、personality 的 `delta` 全部相对于 `dso_base`（Mach-O `mach_header` 运行时地址，即 `image->memory`）——已从 `UnwindCursor.hpp:1681`（`funcStart = ... + sects.dso_base`）、`:1811`（`lsda = lsdaIndex.lsdaOffset(mid) + sects.dso_base`）、`:1841`（`personalityPointer = sects.dso_base + personalityDelta`）核对并与 `libmulti.dylib` 实际节地址比对一致。
- 二级页支持 `kind=2`（regular：每项 `(functionOffset, encoding)` 8B，`functionOffset` 是 `dso_base` 相对全偏移）与 `kind=3`（compressed：`entry = (encodingIndex<<24)|pageRelFuncOffset`，`funcOffset = firstLevelFunctionOffset + pageRelFuncOffset`；`encodingIndex < commonEncodingsArrayCount` 取公共数组，否则取页内编码数组的 `encodingIndex - commonEncodingsArrayCount`）。
- 范围取相邻条目的 `[funcStart, nextFuncStart)`（末条到下一一级页 `functionOffset`），校验单调递增、`image->in_exec_segment(start)` 与 `start+range-1` 均在可执行段内；`encoding == 0` 显式跳过（无 unwind 信息条目）。
- 若 `UNWIND_HAS_LSDA`（`0x40000000`）置位：在该页对应的 LSDA 索引区间（本一级项 `lsdaIndexArraySectionOffset` 到下一项的差值，8 字节一个 `(functionOffset, lsdaOffset)` 项）精确匹配 `funcStart` 偏移取得 `lsdaOffset`，运行时 LSDA 指针 = `image->memory + lsdaOffset`。**LSDA 字节原地不复制、不修改**。
- personality 索引 `(encoding & 0x30000000) >> 28`：为 0 表示无 personality；非 0 时减 1 查 personality 数组得 `delta`，从 `image->memory + delta`（已 rebase/bind 好的 GOT 槽）读出 8 字节函数指针，非空校验。

### 2.2 x86_64 三种 compact 模式 → DWARF CFI 指令（FDE 级）

CIE 初始规则统一写：`DW_CFA_def_cfa` RSP(7)+8、`DW_CFA_offset` RIP(16) factor 1（即 `[CFA-8]`），`code_alignment_factor=1`、`data_alignment_factor=-8`、返回地址寄存器 16（RIP）。

FDE 覆盖各自 compact 条目的精确 `[funcStart, funcEnd)` 区间，FDE 内 CFI 如下（寄存器映射 compact `1..6`（RBX,R12,R13,R14,R15,RBP）→ DWARF `3,12,13,14,15,6`）：

- `RBP_FRAME`（`0x01000000`）：
  - CFA = RBP(6) + 16；RBP 在 `CFA - 16`；RIP 在 `CFA - 8`。
  - 5 个 3-bit 寄存器槽（`rloc = enc & 0x7fff`），槽 `i` 地址 = `RBP - 8*off_units + 8*i`（其中 `off_units = (enc>>16)&0xff`），转为相对 CFA 的 `DW_CFA_offset_extended_sf`（`0x11`，因子 = `2 + off_units - i`，乘 `data_alignment_factor=-8`）。槽内若出现非法寄存器编码或 RBP 则拒绝该映像。
- `STACK_IMMD`（`0x02000000`）与 `STACK_IND`（`0x03000000`）：
  - `STACK_IMMD`：`stackSize = encoded_off * 8`。
  - `STACK_IND`：`encoded_off` 是从函数起点到 `sub rsp, imm32` 的 **imm32 字段字节偏移**（已用 `fl_big` 实测：`41 56` push r14 后 `48 81 ec` 在偏移 2，imm32 在偏移 5，编码 `stackSizeEncoded=5`）。读取前严格核对 `p[-3..-1] == 48 81 ec` 且 `imm32 >= 0`，再算 `stackSize = imm32 + 8*stack_adjust`（`stack_adjust = (enc>>13)&7`）。`stackSize` 须在 `(0, 64MB]` 内。
  - CFA = RSP(7) + `stackSize`；RIP 在 `CFA - 8`；保存寄存器按 Lehmer code 10-bit permutation 解压（算法与 `CompactUnwinder_x86_64` 一致），槽 `i`（`0 <= i < regCount`）在 `CFA - 8*(regCount + 1 - i)`。`regCount > 6` 或 permutation 非法则拒绝。
- `MODE_DWARF`（`0x04000000`）：显式报错拒绝注册该映像（加载期 `rc=126`），见第 6 节理由。

CFI 指令偏移均用带符号 `DW_CFA_offset_extended_sf`（sleb128 因子），规避负偏移编码错误；CIE/FDE 总长填充到 8 字节对齐（填充字节 `DW_CFA_nop`）。

### 2.3 为什么 `R=0x00`、`L=0x00`、`P=0x00`（absptr）与原地 LSDA 都成立

- CIE augmentation 按是否存在 personality / LSDA 组合为 `"zPLR"` / `"zPR"` / `"zLR"` / `"zR"`（按 key 去重，每个 key 一个 CIE，所有 FDE 放其后）：
  - `'P'` 编码 `0x00`（`DW_EH_PE_absptr`）后跟 8 字节绝对 personality 函数地址（从已绑定 GOT 槽读出，即指向 `bindings.cpp` 绑定的 `guest_unwind::abi::gxx_personality_v0` 包装函数，再转调 `libstdc++` 的 `__gxx_personality_v0`）。
  - `'L'` 编码 `0x00`（absptr）→ FDE augmentation data 在有 LSDA 时写 `uleb(8) + u64(lsda_runtime)`，无 LSDA 时写 `uleb(0)`（该 FDE 属无 LSDA CIE）。
  - `'R'` 编码 `0x00`（absptr，格式宽度 = `sizeof(void*)` = 8）→ FDE `initial_location` 与 `address_range` 各写 8 字节绝对值/长度，**完全不依赖 pcrel 或 `tbase/dbase`**。libgcc `get_cie_encoding` 和 `linear_search_fdes` 原生支持 `0x00`。
- **LSDA 原地寻址有效的原因**：LSDA 位于映射映像 `__gcc_except_tab` 内且从未被搬动，其内部指针编码相对自身地址或函数区起点计算。实测 lld 输出 LSDA 头为 `ff 9b ...`（LPStart `0xff` omit → 默认 region start = FDE `initial_location` 即函数起点；TType `0x9b` = `pcrel|sdata4|indirect`，32 位 PC 相对偏移指向 GOT/已 rebase 的 typeinfo 指针槽，loader 已完成 bind/rebase）或 `ff ff`（无 catch 类型表需匹配时 TType omit，重抛/析构 landing pad）。调用点表若用 `uleb128`（`0x01`）偏移也是相对函数起点 `region_start` —— 与 FDE `initial_location` 完全一致。`__gxx_personality_v0` 直接读取这套标准 Itanium LSDA 即可正确执行 landing pad 偏移与类型匹配。
- **typeinfo 跨运行时兼容**：自定义类 typeinfo 由 Clang 在来宾发出，其 vptr 通过 Mach-O bind 项（`addend=+16`，已解析 bind stream 实测确认）指向我们绑定的宿主 `libstdc++.so.6` 导出的 `_ZTVN10__cxxabiv1{17__class_type_info,20__si_class_type_info,21__vmi_class_type_info}E` 符号起始地址（`+16` 后恰为 Itanium vtable address point）。这两套运行时的 `type_info` 对象布局（vptr+`name`）与 `__class_type_info`/`__si_class_type_info`/`__vmi_class_type_info` Itanium 虚函数表项遵循同一 Itanium ABI 规范，因此宿主 `libstdc++` 的 `__gxx_personality_v0` 调 `type_info` 虚方法 `__do_catch` 做继承匹配和指针调整（含多重继承非零偏移）全部真实工作；`int` 等基础类型 `__ZTI*` 直接指向 `libstdc++.so.6` 自身的 `_ZTI*`，与 `__cxa_throw` 使用的 typeinfo 同一对象。跨 dylib 导入的类 typeinfo（`__ZTI7BaseErr` 由 libB 定义、main 经 loader 跨库查找绑定）也已验证可用。
- 唯一 Itanium provider：所有异常生命周期调用（`__cxa_allocate_exception`、`__cxa_throw`、`__cxa_rethrow`、`__cxa_begin_catch`、`__cxa_end_catch`）都转调 `libstdc++.so.6` 中对应实现，`_Unwind_Resume` 转调 `libgcc_s.so.1` 的 `_Unwind_Resume`。`__cxa_throw` 抛出的 `__cxa_exception` 头、`exceptionClass` 和紧急缓冲池全部由 `libstdc++` 自己管理，`__cxa_free_exception`/析构由 `__cxa_end_catch` 在 `libstdc++` 内闭环。

### 2.4 内存安全与 P0 卸载注销

- 合成 `.eh_frame` 存放在宿主 `malloc` 块中（生命周期与注册表项绑定），`__register_frame` 前后用互斥保护全局 `Image* -> {block, fde_count}` 映射，重复注册幂等。
- `Image::~Image()` **在 `munmap` 之前**调 `unregister_image`：`__deregister_frame(begin)` 把对象从 libgcc `registered_frames` / `registered_objects` btree 移除并释放 libgcc 内部 `struct object`，随后才 `free(block)`。每个 `begin` 只注册一次、注销一次（libgcc 对重复注销未找到节点会走 cold abort，本模块通过 map 移除保证精确一次）。映像内指针指向的 FDE 被注销后才允许 `munmap`，不会留悬空 FDE。
- 加载中途失败（某映像解析失败抛 `LoadFailure`）：`LoadedProgram` 析构逐映像触发 `Image::~Image`，已注册的映像正常注销、未注册的查表为空安全跳过，进程干净返回 `rc=126`。

## 3. 实测证据（全部在隔离子进程，非 shell 主进程内 throw）

### 3.1 全量回归对比（GCC 16.2.1 与 Clang 23.1.7 各跑一次私有树）

私有树位于 `logs/agent-M/reg2-gcc` 与 `logs/agent-M/reg2-clang`（均含当前 `compat/` 快照 + `integration.patch`，各自独立 `build/compat` 与 `HOME`/`TMPDIR`，`-j2` 构建退出码均 0；`unwind_macho.cpp` 用 `-Wall -Wextra -Werror` 在 `g++` 与 `clang++` 下也均 0 告警通过）：

| 场景 | GCC | Clang | 说明 |
|---|---|---|---|
| 只合入 `integration.patch` 跑原有 `test_compat.sh` | **398/399 PASS** | **398/399 PASS** | 唯一失败 `cxx_exception_exports_absent`（旧负例断言禁止任何异常符号导出）。因 `test_compat.sh` 带 `set -e` 在 `cxx/run.sh` 处提前停，实测 `test_compat` 内 350 PASS + 剩余 4 个子套件单独跑 48 PASS（rc=0）= 398 PASS；`cxx_exception_throw_unbound`、`cxx_driver_build` 等均通过 |
| 加合入 `legacy-cxx-assertion.patch` 后完整跑 `test_compat.sh` | **399/399 PASS，`COMPAT_RESULT PASS`，rc=0** | **399/399 PASS，`COMPAT_RESULT PASS`，rc=0** | 日志：`logs/agent-M/final-399-gcc.log`、`final-399-clang.log` |

### 3.2 本模块 19 项测试（`tests/compat/unwind/run.sh`）

在以下 4 种 runner 获取方式上各跑一遍，结果全部 **`SUMMARY unwind passed=19 failed=0 skipped=0`，脚本 rc=0**：
1. `run.sh` 传入 GCC 私有 runner（`out-gcc/macho-run`）→ 19/19（日志 `logs/agent-M/unwind-run-gcc.log` 以及最终树复跑 `final-unwind-gcc.log`）。
2. `run.sh` 传入 Clang 私有 runner（`out-clang/macho-run`）→ 19/19（`unwind-run-clang.log` 及 `final-unwind-clang.log`）。
3. `run.sh` 无参数默认自建私有 runner（`g++`，自动应用 `integration.patch`、`make -j2`）→ 19/19（`logs/agent-M/unwind-run-selfbuild-gcc.log`）。
4. `run.sh` 无参数 `UNWIND_BUILD_CXX=clang++ UNWIND_BUILD_CC=clang` → 19/19（`logs/agent-M/unwind-run-selfbuild-clang.log`）。

19 项明细（GCC 与 Clang 全同）：

```
PASS unwind_zero_warnings_gcc
PASS unwind_zero_warnings_clang
PASS unwind_libsystem_tbd_merge
PASS unwind_frameless_fixtures_build
PASS unwind_guest_fixtures_build
PASS unwind_guest_macho_symbols
PASS unwind_runner_exports_match_bindings
PASS unwind_stage1_int_catch
PASS unwind_preflight_nonexec_ok
PASS unwind_stage2_cross_lib_types_dtor_rethrow
PASS unwind_stage2_20_processes_stable
PASS unwind_stage3_guard_retry_and_deep_chain
PASS unwind_multithread_concurrent_throw_catch
PASS unwind_uncaught_exception_fails_nonzero_rc134
PASS unwind_malformed_unwind_info_rejected_126
PASS unwind_compact_modes_stack_immd_ind_present
PASS unwind_frameless_immd_ind_throw_catch
PASS unwind_host_50_load_unload_cycles
PASS unwind_bridge_asan_ubsan_50_cycles_clean
SUMMARY unwind passed=19 failed=0 skipped=0
```

关键子项实际输出摘要：
- Stage 1（单模块 `throw 42`/`catch(int)`）：`STAGE1_CAUGHT=42 steps=11`（局部对象构造+1、析构+10 恰好一次），rc=0。
- Stage 2（跨 dylib `main -> libA -> libB -> libC` 图）：
  - `CASE1 caught int=321`：`catch (int&)` 跨 libA/libB 帧接住，`expect_events` 严格逐元素比对 `{1251,1252,401,1141,410,201,1031,310,2031,2141,2252}`（构造/析构 LIFO 顺序与恰好一次全部匹配）。
  - `CASE2 caught payload code=5 check=1`、`alive=0 copies=1 dtors=2`：非平凡拷贝构造与析构的自定义类抛值对象，捕获后字段逐一校验通过，拷贝 1 次、析构恰好 2 次（局部原对象 1 + 异常对象 1）、存活计数归 0、无重复析构、非 `catch(...)` 误接。
  - `CASE3 inner caught BaseErr base_code=77 tag=22`：抛 `SubErr` 由外层 `catch (const BaseErr&)` 接住，`base_code=77` 正确且虚函数 `tag()` 返回派生类 `22`（vtable/对象布局完好），跨库 `__ZTI7BaseErr` 导入绑定正常。
  - `CASE4 caught BPart b=0xbbbb`：多继承 `MultiErr` 抛出来宾后 `catch (const BPart&)`（非零偏移 8/4 处非二义基类）指针调整准确，值 `0xbbbb` 精确；`catch(APart&)` 与 `catch(...)` 均不误匹配。
  - `CASE5 caught rethrow int=654`：libA `catch (int&)` 后 `throw;` 重抛，被 main 外层接住一次，重抛路径局部对象析构序列 `{206,402,401,1141,410,201,1031,310,2031,2141,420,1142,403,2142,650}` 逐元素相等。
  - 20 个全新独立进程连跑 Stage 2：20/20 rc=0、stdout 含 `STAGE2_GUEST_OK`、stderr 为空（无 terminate、无 126）。
- Stage 3：
  - `__cxa_guard` 构造抛自定义 `GuardFail` → landing pad 调 `wrap_cxa_guard_abort` 复位：顺序重试 `caught=77 after_retry=0x1234 attempts=2`（第 3 次不再重跑构造）。
  - 主线程失败、另一 `pthread` 重试成功；失败后 6 线程并发抢初始化 `attempts=2`（1 次失败 + 仅 1 次成功）；冷启动 6 线程并发无失败 `attempts=1`（构造只执行一次）。无死锁（10s 超时限制内全部正常退出）。
  - 深链 main→libA→libB→libC 抛 `ErrPayload` 跨 4 映像捕获：事件序列 12 个元素精确（含 libC 局部对象析构、libB/libA 帧析构、main catch 记录、退出 catch 时 `__cxa_end_catch` 触发异常对象最后析构 1 次），`alive=0 copies=1 dtors=2`。
  - 无 RBP 帧（`-fomit-frame-pointer`）的 `STACK_IMMD`（含 6 个非易失寄存器保存 permutation）与 `STACK_IND`（96KB 栈帧，`sub rsp, imm32` 偏移非零）各抛接 30 轮：60/60 全部捕获值正确、局部析构 `dtors==1`，输出 `FRAMELESS_STACK_IMMD_IND_OK`。
- 并发压力：6 个 guest `pthread` 各自在栈上循环 200 次（共 1200 次）交替抛 `int` / `SubErr` 并捕获校验值与析构次数 1，输出 `MT_THROW_STRESS_OK threads=6 iters_each=200 total=1200`，rc=0，stderr 空。
- 负例：
  - 来宾 `main` 抛 `UncaughtErr` 只写 `catch(int)`：进程 `rc=134`（`SIGABRT`，`stderr: terminate called after throwing an instance of 'UncaughtErr'`），非零明确失败（绝非 0 或静默成功）。测试脚本断言 `rc != 0 && rc != 126 && stderr 含 'terminate called'`。
  - 损坏 `__unwind_info` 三例（`version=99`、越界 `indexCount=0xfffffff0`、非法模式 `0x0f`）：全部 **rc=126**，stderr 分别为：
    - `macho-run: unwind bridge: unsupported __unwind_info version (expected 1)`
    - `macho-run: unwind bridge: out-of-bounds __unwind_info header array range`
    - `macho-run: unwind bridge: libUnwindC.dylib: unsupported compact unwind mode in __unwind_info`
    均无 `CASE1` 等来宾 main 输出，进程正常退出无段错误，部分已注册映像安全清理。
  - 非执行 `--preflight`：rc=0、`"ok": true` 且不执行来宾 main（`map_rebase_bind(false)` 不注册 FDE，由 host_driver 断言 `registered_fde_count==0`）。
- P0 宿主加载/卸载与内存检查：
  - `host_driver`（链接 loader.o 等宿主对象）在**同一进程**内先非执行 `map_rebase_bind(false)` 断言 0 FDE 注册，再交替加载两个不同 Mach-O 可执行文件做 **50 次 `LoadedProgram` 创建→初始化→`call_main`→正常退出析构→销毁 `LoadedProgram`（munmap）** 循环，每次循环后立刻做一次宿主 C++ `throw 12345/catch` 验证 libgcc btree 完好。普通版与 `unwind_macho.cpp` 单独以 `-fsanitize=address,undefined` 编译并链入 ASan/UBSan 的版本（开启 `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`、`UBSAN_OPTIONS=halt_on_error=1`）均 rc=0、输出 `HOSTDRV load_unload_50_cycles_ok` / `HOSTDRV_OK`，无任何 ASan/LSan/UBSan 报告。

## 4. 路线选择说明（试过与排除的路线）

1. **默认 `dl_iterate_phdr` interposition**：本机 `libgcc_s` 未导入 `dl_iterate_phdr`（只用 `_dl_find_object@GLIBC_2.35` 且先查 `registered_frames`）→ 此路在 glibc 2.35+ 结构上不适用，排除（无需测试假过）。
2. **lld 链接保留 `__eh_frame` FDE**（`-keep_dwarf_unwind` / `-no_compact_unwind`）：本机 `ld64.lld` 把这两个选项当未实现占位项忽略，`__eh_frame` 仍为 0 FDE → 排除，改为解析所有 Mach-O 通用的 `__unwind_info`。
3. **覆盖/直绑默认 libgcc 路径而不注册 FDE**：D9.5 已实测无 FDE 帧导致 `std::terminate`/`SIGABRT` → 明确不采用，所有注册 FDE 均来自精确 compact unwind 转换。
4. **采用路线**：`libstdc++` + `libgcc_s` 单一 provider，`__unwind_info` → 内存 `absptr` `.eh_frame` → `__register_frame` / `__deregister_frame`（先注销后 `munmap`），钩子指针放 `loader.o`（默认 `nullptr`）保证旧宿主驱动显式 `.o` 列表链接不受影响。

## 5. 交付物清单

- 桥模块（仓库已就位、未进 Makefile 除非应用 patch）：`compat/unwind_macho.h`、`compat/unwind_macho.cpp`。
- `tests/compat/unwind/`：
  - `run.sh`（可选 `$1` runner；无参自建私有 runner）、`integration.md`、`integration.patch`、`legacy-cxx-assertion.patch`
  - `bindings.txt`（28 条已验证 `BIND` 行）、`libcxx.tbd`（`/usr/lib/libc++.1.dylib` 接口桩）
  - 来宾夹具：`eh_fixture.h`、`lib_c.cpp`、`lib_b.cpp`、`lib_a.cpp`、`guest_main.cpp`、`stage1_main.cpp`、`stage3_main.cpp`、`mt_throw_main.cpp`、`uncaught_main.cpp`、`frameless_lib.cpp`、`frameless_main.cpp`
  - 宿主驱动：`host_driver.cpp`
- 本报告：`reports/d12/d12-unwind-bridge.md`。
- 私有实验与日志（不进仓库源码树）：`logs/agent-M/**`。

## 6. 未支持边界与给主集成者的建议

1. **`MODE_DWARF` 条目**：若映像 `__unwind_info` 含 `UNWIND_X86_64_MODE_DWARF`（`0x04`）条目，本版拒绝注册整个映像（加载期 rc=126 + 明确诊断），而不是只跳过该函数——因为漏注册一个会被异常穿过的函数就会在运行到 throw 时才 `std::terminate`（正是本任务禁止的行为）。后续若要支持真实大型 App 中可能出现的少量 `MODE_DWARF` 函数，可对这些 FDE 做“复制 FDE+CIE 字节并按块位移修正 pcrel `initial_location`/LSDA/personality 偏移后合入同一缓冲（或原地起映射处补齐 8 字节零空间再 `__register_frame`）”，需另开专项验证；本版先保证普通 Clang C++ 函数（全部走 0x01/0x02/0x03 三种 compact 模式）100% 稳定。
2. **标准库异常对象（`std::runtime_error` 等）与 `__ZTISt*`、指针 typeinfo（`__ZTI...P*`）未绑**：来宾若引用则加载期 missing import rc=126（确定性拒绝）。如后续需要 `std::runtime_error`，必须统一使用宿主 `libstdc++` 的一套类定义/构造器/typeinfo，不能和 macOS `libc++` 头布局混用，需单独核对头文件版本或改为完全由兼容层工厂构造。
3. **ObjC 异常不混用**：`_objc_exception_throw`、`___objc_personality_v0` 未绑定；LSDA personality 不会跨到 ObjC 展开器。
4. **异常不得越过来宾 `main` 进入宿主 `macho_run` C++ 帧求正常捕获**：未捕获时按 `std::terminate` → `SIGABRT`（rc=134）明确终止。若未来需要跨宿主 C++ 帧传播，宿主中间 C++ 帧自身 ELF FDE 与两阶段展开语义需单独论证（当前两阶段搜索一旦在来宾 landing pad 命中即停，正例不触达宿主帧）。
5. **合入后必做**：先跑全量 `tests/test_compat.sh`（预期合入两个 patch 后 GCC/Clang 各 399/399）防影响 D9–D11 及 D13/D14 既有代码；`tests/compat/cxx/bindings.txt` 顶部“Deliberately NOT bound”注释在合入异常绑定后可由主集成者顺手更新为指向本桥（纯注释，不影响测试通过）。
