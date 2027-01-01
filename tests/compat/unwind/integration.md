# D12 Mach-O 跨库异常展开桥：合入说明（主集成者用）

## 结论

**已证明跨库 C++ 异常在 Linux 宿主可用**（在精确边界内）：
单映像、跨 2–3 层 Mach-O dylib 的 `int`、自定义非平凡析构/拷贝类、自定义继承（`Base&` / 多态虚函数）与非二义多重继承非零偏移基类引用捕获、`throw;` 重抛、`__cxa_guard` 构造失败 `abort` 复位与多线程重试、6 线程并发 throw/catch 均已在独立子进程真实运行通过；GCC 与 Clang 私有构建的 `macho-run` 均通过 `run.sh` **19/19**；合入后跑原有全量回归：
- 只打 `integration.patch`：**398/399 PASS**（GCC、Clang 均如此），唯一失败是旧负例断言 `cxx_exception_exports_absent`（它硬性要求运行时不导出任何异常族符号，与开启 D12 异常绑定直接冲突）。
- 同时打 `legacy-cxx-assertion.patch`（把该旧断言改为验证“D12 异常导出符号在预期 install-name 下存在且不含多余 `__Unwind_*`”的正向一致性断言）：**GCC 399/399 PASS、Clang 399/399 PASS（`COMPAT_RESULT PASS`，rc=0）**。`cxx/run.sh` 里原有的 `cxx_exception_throw_unbound`（把 `___cxa_throw` 声明在 `libSystem` tbd 下）仍然因 `libSystem` 下未绑 `___cxa_throw` 而按 rc=126 missing_import 通过，无需改动。

## 文件与合入步骤

在仓库根目录依次执行：

```bash
# 1. 将 compat/unwind_macho.h 与 compat/unwind_macho.cpp 放入 compat/（已由本代理写好）
# 2. 应用 Makefile / loader.cpp / bindings.cpp 最小 diff
patch -p1 < tests/compat/unwind/integration.patch
# 3. 应用旧负例断言更新（否则 399 项里只有 cxx_exception_exports_absent 1 项失败）
patch -p1 < tests/compat/unwind/legacy-cxx-assertion.patch
# 4. 构建并跑全量回归 + 本模块 19 项测试
make -C compat -j2
bash tests/test_compat.sh          # 期望 399 PASS + COMPAT_RESULT PASS
bash tests/compat/unwind/run.sh "$PWD/build/compat/macho-run"   # 期望 19/19
```

可选：主集成者若想把本模块纳入 `tests/test_compat.sh`，在 `bash "$sdk/cxx/run.sh" "$runner"` 后加一行 `bash "$sdk/unwind/run.sh" "$runner"`（本代理按硬边界未改 `tests/test_compat.sh`）。

### 为什么不需要 `-rdynamic` / `LD_PRELOAD` / `dl_iterate_phdr` 覆盖

本机 glibc 2.35+ 下 `libgcc_s.so.1` 的 `_Unwind_Find_FDE` **先查 `registered_frames`**（即 `__register_frame*` 注册的 FDE 树），找不到才调 `_dl_find_object@GLIBC_2.35`，**根本不走 `dl_iterate_phdr` PLT**。因此 `dl_iterate_phdr` interpose 在本宿主无效；本模块直接用 `libgcc_s` 导出的 `__register_frame` / `__deregister_frame` 注册合成的 DWARF `.eh_frame`。
另外 libstdc++/libgcc_s 符号通过 `dlopen("libstdc++.so.6")` / `dlopen("libgcc_s.so.1")` 句柄 `dlsym` 取真实地址（不依赖全局 ELF 符号抢占顺序，绝不碰 `libc++abi`）；FDE/CIE 指针字段全部用 `DW_EH_PE_absptr`（`0x00`），不需要 `-rdynamic` 导出宿主符号。

### `integration.patch` 改动摘要

1. `compat/Makefile`：`OBJS += $(OUT)/unwind_macho.o`。
2. `compat/loader.cpp`：
   - 在 `loader.cpp` 内定义 `guest_unwind::register_images_hook` 与 `guest_unwind::unregister_image_hook` 两个函数指针变量，初值 `nullptr`。
   - 为什么 hook 变量定义在 `loader.cpp`：像 `tests/compat/cxx/run.sh` 的 `host_driver` 会显式列出一串 `.o` 链接而不含 `unwind_macho.o`。把 hook 存储放在 `loader.o` 里让这种宿主驱动**零 undefined reference 直接链接通过**（hook 为 `nullptr` 时不注册 FDE，D9 的无异常宿主驱动行为完全不变）。`unwind_macho.o` 内链入时由静态初始化器自动安装两个 hook；也可由宿主显式赋值。
   - `Image::~Image()` 在 `munmap` **之前**调用 `unregister_image_hook(this)`（P0：先注销 FDE 再释放映射，避免悬空 FDE）。
   - `LoadedProgram::map_rebase_bind` 在 `graph_->bind()` 之后且 `allow_execution == true` 时调用 `register_images_hook(graph_->images, uerr)`：此时所有 rebase/bind（personality GOT 槽、LSDA TType 类型信息指针槽）已修复完毕；若解析或编码失败抛 `LoadFailure(LoadStage::Bind, "unwind_register_failed", ...)`，runner 在**任何来宾初始化器/main 运行之前**以 `rc=126` 明确失败。部分映像已注册、后续映像失败时，`LoadedProgram` 析构逐 `Image::~Image` 注销已注册部分（已用 3 组损坏 `__unwind_info` 实测无崩溃、无泄漏）。
3. `compat/bindings.cpp`：`#include "unwind_macho.h"` 与 `bindings.txt` 中 28 条 `BIND`。install-name 依据 D5 `Word.json` 真实记录：
   - `/usr/lib/libc++.1.dylib`：`___cxa_throw`, `___cxa_rethrow`, `___cxa_allocate_exception`, `___cxa_free_exception`, `___cxa_begin_catch`, `___cxa_end_catch`, `___gxx_personality_v0`, `__ZSt9terminatev`，基础类型 `__ZTI*`（16 个）与 Itanium RTTI vtable `__ZTVN10__cxxabiv117__class_type_infoE` / `20__si_class_type_infoE` / `21__vmi_class_type_infoE`（全部来自宿主 `libstdc++.so.6`，**不是 libc++abi**）。
   - `/usr/lib/libSystem.B.dylib`：`__Unwind_Resume`（Mach-O 两个下划线，对应 libgcc `_Unwind_Resume`；D5 `Word.json` 中 Word 从 `libSystem.B.dylib` 导入它）。
   - `___cxa_guard_*` 与 `operator new/delete` 维持 D12-basic 现有 `cxx_abi` 绑定不变：异常对象内存由 libstdc++ `__cxa_allocate_exception` / `__cxa_free_exception` 内部分配释放，自成闭环；guard abort 由来宾 landing pad 调 `wrap_cxa_guard_abort` 复位，已实测跨线程/并发重试正确。

## 未支持边界（显式拒绝，绝不静默跑飞）

- `__unwind_info` 中 `UNWIND_X86_64_MODE_DWARF`（`0x04`）条目：本版不转换、也不对无零终止符的原地 `__eh_frame` 直接 `__register_frame`，而是**拒绝注册该整个映像并在加载期以 `rc=126` 报 `unwind bridge: ... MODE_DWARF ...`**（宁可拒载，也不留下缺 FDE 导致 throw 时 `std::terminate` 的隐患）。自研普通 C++ `-fexceptions` 函数实测全是 RBP/STACK_IMMD/STACK_IND；手写复杂 `.cfi` 汇编函数可能触发 `MODE_DWARF`。
- `std::runtime_error` / `std::exception` / `std::string` 等 `libc++` 标准库异常类未绑定构造器或 `__ZTISt*`：来宾若导入这些符号会按 missing import `rc=126` 在加载期失败，不会跨运行时传对象。`catch (...)` 可接任意未匹配类型（但它位于来宾栈内才安全）。
- ObjC 异常（`_objc_exception_throw`、`___objc_personality_v0`）未绑定、不与 C++ personality 混用。
- 来宾 `main` 顶层未捕获异常穿越宿主 `LoadedProgram::call_main` C++ 帧**不作为受支持路径**：实测进入 `std::terminate` -> `SIGABRT`（`rc=134`，非零失败、绝不静默返回 0）。所有正常用例必须保证异常在来宾栈内 catch 完成。
- `__ZTIP*` 指针类型 typeinfo（如 `const char*`）暂未绑（如测试需要可后续按同法验证后加入）；已绑定 `__ZTIi` 等 16 个基础类型。
