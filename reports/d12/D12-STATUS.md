# D12 阶段状态记录（C++ ABI、局部静态量、异常展开与标准库边界）

**当前状态：`部分验证`。**
- **已通过自建验证的部分**：局部静态量 guard（多线程单次、abort 失败重试、嵌套不死锁）、operator new/delete 系列、`__cxa_pure_virtual`；以及**跨映像/跨动态库的 C++ 异常抛出、展开、类型匹配捕获、LIFO 局部析构与重抛**（通过第二波 M 的 Mach-O compact-unwind → DWARF FDE 桥接实现，主集成者已在统一集成树与全模块 ASan/LSan 下独立复验）。
- **仍未支持/未闭合的部分（保持未绑定或显式加载拒绝）**：`libc++` 标准库本体（`std::string`/`std::vector`/iostream/locale/regex/`std::exception` 与 `std::runtime_error` 类体系及布局版本差异）、标准库异常类型 RTTI、包含 `UNWIND_X86_64_MODE_DWARF`（`0x04`）紧凑展开条目的映像（加载时显式 `rc=126` 拒绝而非运行到 throw 才崩）、异常越过 `main` 顶穿宿主 `LoadedProgram::call_main` C++ 帧（顶层未捕获异常按 `SIGABRT` 失败处理）、ObjC 异常。

## 1. 核心交付组成

| 部分 | 文件 | 实测 |
|---|---|---|
| 局部静态量 guard / operator new·delete / pure_virtual（子集 I） | `compat/cxx_abi.{h,cpp}`，25 条 libSystem 绑定 | `tests/compat/cxx/run.sh`：GCC/Clang 各 **22/22 PASS**（含宿主 ASan+LSan+UBSan 组与跨库虚表/局部静态并发测试）。详细见 `d12-notes.md` |
| Mach-O 异常展开桥（子集 M，已合入） | `compat/unwind_macho.{h,cpp}` + loader hook（`register_images_hook`/`unregister_image_hook` 弱依赖式函数指针钩子，位于 `loader.o`，未链接 `unwind_macho.o` 的宿主驱动不会 undefined reference） | `tests/compat/unwind/run.sh`：GCC/Clang 各 **19/19 PASS、0 skipped**（含 50 轮宿主加载/执行/卸载循环与 50 轮 ASan+UBSan+LSan 循环） |
| 异常 ABI 绑定 | 28 条 `BIND`（`___cxa_throw`、`___cxa_rethrow`、`___cxa_allocate_exception`、`___cxa_free_exception`、`___cxa_begin_catch`、`___cxa_end_catch`、`___gxx_personality_v0`、`__ZSt9terminatev`、16 个基础类型 `__ZTI*` 与 3 个 `type_info` 类 vtable 在 `/usr/lib/libc++.1.dylib`；`__Unwind_Resume` 在 `/usr/lib/libSystem.B.dylib`） | 27/28 与 D5 `Word.json` 记录的该符号真实安装名一致；`__ZTIe`（`long double` typeinfo）Word 未导入，放在同一安装名下。`libstdc++.so.6`/`libgcc_s.so.1` 由 `dlopen` 句柄 + `dlsym` 精确解析，不依赖 ELF 全局符号抢占顺序，**绝不混用 `libc++abi`** |

M 的设计文档与边界原文见 `reports/d12/d12-unwind-bridge.md`。

## 2. 跨库异常桥为什么能工作（原理与证据）

1. **FDE 注册机制**：本机 glibc 2.35+ 下 `libgcc_s` 查找 FDE 先查 `__register_frame` 注册的帧表（再查 `_dl_find_object`），不走 `dl_iterate_phdr` PLT。本模块从 Mach-O `__TEXT,__unwind_info`（compact unwind）解析 `RBP_FRAME`、`STACK_IMMD`、`STACK_IND` 条目，合成带 `DW_EH_PE_absptr`（`0x00`）指针的 DWARF `.eh_frame` CIE/FDE（避免拷贝时 pcrel 相对偏移失效），LSDA 地址指向**已完成 rebase/bind 的原地已重定位 LSDA**。
2. **生命周期安全（P0）**：合成 `.eh_frame` 缓冲由 `malloc` 分配，`__register_frame` 注册后按 `Image*` 记入 `g_regs`；`Image::~Image()` 在 `munmap` **之前**先调 `__deregister_frame` 再 `free`。注册在 `map_rebase_bind(true)` 完成绑定后、任何构造函数运行前执行；部分失败抛 `LoadFailure`（`rc=126`）并在析构时注销已注册部分；非执行预检（`allow_execution=false`）完全不调用 `__register_frame`。
3. **主集成者独立验证结果**（不只看子代理自报）：
   - `tests/compat/unwind/run.sh` 在集成后 GCC/Clang runner 各 **19/19、skipped=0**：覆盖单映像、跨 2–3 层 dylib 的 `int&`、自定义非平凡析构/拷贝类、`Base&` 多态、非二义多重继承**非零偏移基类引用**捕获、`throw;` 重抛、`__cxa_guard` 构造失败 `abort` 复位并多线程重试、6 线程并发 throw/catch、`STACK_IMMD`/`STACK_IND` 帧、未捕获异常 `SIGABRT` 非零退出负例、以及 **50 轮加载/卸载循环 + 50 轮 ASan/UBSan/LSan 循环（0 泄漏、0 报告）**。
   - 主集成者另在链接全部模块的 ASan+UBSan+LSan 驱动（`tests/compat/host/run_asan.sh` 生成）中做了**同一宿主进程连续 3 轮完整加载→执行含真实 C++ `throw`/4 个局部析构的 Mach-O 程序→`finish_normal_exit`→析构并 `munmap`→宿主再 `throw 12345`/`catch` 遍历 libgcc 全局 FDE 树**，结果为 `HOST_EXEC_ASAN_OK`、`POST_UNLOAD_HOST_THROW_OK`、`ASAN_LOADER_RUNS_OK`（`detect_leaks=1`，零报告）。
   - 负例与命名空间边界仍生效：`libSystem` 安装名下**没有**绑定 `___cxa_throw`（两层命名空间精确性反例 `cxx_exception_throw_unbound` 继续以 `rc=126 missing import` 通过）；旧用例 `cxx_exception_exports_absent` 按 D12 支持变更更新为 `cxx_exception_exports_consistent`（检查预期符号在预期安装名下存在，且 `libSystem` 下除 `__Unwind_Resume` 外不多余绑 `__Unwind_*`——用例总数不变，仍计 22 项，理由在此记录）。

## 3. 局部静态量与 guard 验收核对（D12 原文相关项）
- 多线程初始化只完成一次：8 线程屏障并发首访局部 `static` 恰好初始化一次；guard 三函数同属一个实现（不与宿主 libstdc++/libc++abi guard 混用字节 1..7 内部格式）。
- 构造失败按规则重试：`__cxa_guard_abort` 清除 pending 唤醒等待线程重试；M 的桥接还验证了**真实 C++ 构造函数抛异常时来宾 landing pad 自动调用 `__cxa_guard_abort` 复位并在后续重试成功**的端到端路径。
- 跨库捕获类型正确、析构次数和顺序正确：由 `unwind` 套件上述类型/继承偏移与 LIFO 析构断言实测通过。
- 正常退出不重复析构：D9.3 `lifecycle` 与 `unwind` 退出用例联合通过（未抛穿宿主边界）。
- 未支持路径明确诊断：不支持的模式在加载期拒绝或链接期缺符号拒绝，未捕获异常 `SIGABRT`，不静默吞掉。

## 4. 仍未支持项（明确边界，不冒充 D12 全量通过）

1. **libc++ 标准库未适配**：Word 对 `/usr/lib/libc++.1.dylib` 的 406 个强导入，本轮静态命中仅 **26/406**（主要是上述异常/RTTI 符号；`历史静态推断`），其余 380 个未绑定。即使这些 `__cxa_*` 函数在宿主 `libstdc++` 实现，它们与 macOS libc++abi 的异常头差异未验证；且 `libc++` 对象本身未开放。根据 D9.5 证据，Darwin `mbstate_t` 为 **128B**、glibc 为 **8B**，且 toolchain libc++ 头 `_LIBCPP_VERSION=5000` 与宿主 LLVM 23（`230107`）跨度大，`codecvt`/`locale`/`regex` 等不能凭符号同名直绑。
2. **标准库异常对象**：`std::exception`/`std::runtime_error`/`std::logic_error` 的构造器与 `__ZTISt*` 未绑定；自定义继承自 `std::exception` 的类需自行避免这些导入。`catch (...)` 在来宾栈内可捕获未匹配类型。
3. **`UNWIND_X86_64_MODE_DWARF`（`0x04`）条目**：紧凑展开表中遇到 `MODE_DWARF` 条目时，桥接不转换也不冒险注册残缺表，而是**整个映像拒绝加载（`rc=126`，`unwind bridge: ... MODE_DWARF ...`）**并在任何初始化器前失败。普通 Clang `-fexceptions` 自建函数未触发该模式；复杂手写 `.cfi_*` 汇编或特定编译参数产物可能触发。macOS 未链接紧凑展开（若存在纯 `__eh_frame` 而缺 `__unwind_info`）的映像支持边界见 `d12-unwind-bridge.md`。
4. **展开越界约束**：必须保证异常在来宾栈内被 catch（不得 throw 穿过无 FDE 的宿主函数或 J 的 ObjC 消息汇编跳板）；穿越宿主 `main` 帧顶到宿主 C++ 栈不被支持（进入 `std::terminate` → `SIGABRT`）。
5. 因此 D12 保持 `部分验证`：跨库异常本体在自建非标准库类型范围内**已被证明可用**，但计划 D12 的“标准库对象布局 / libc++ 适配清单与异常展开全量支持”尚未完成。真实 Office 未授权、未执行。
