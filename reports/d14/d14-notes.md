# D14 Objective-C 运行时隔离原型与验收实验报告（方案 C / 负责人 J）

## 0. 范围、授权与基线

- **工作方式**：自建最小 Apple ABI（x86_64 macOS ObjC 2 非脆弱 ABI）Objective-C 运行时原型，在隔离快照与自建 Clang `.m` 双库夹具上验证，评估是否合入；所有运行与链接只针对自建样本。
- **未做事项**：未扫描或执行真实 Office 或 `dprefix-*`；未运行 Darling 或其 `libobjc`；未联网或安装任何系统包；未修改 `upstream/`；未执行 `git add/commit/checkout/restore/reset/clean`；未覆盖 `build/compat/macho-run`（其 mtime 保持 `2027-01-01 18:31:28`，本任务所有构建输出均在独立临时 OUT 或 `logs/agent-J/`）。
- **仓库共享只读文件确认未改**：`compat/Makefile`、`compat/bindings.cpp`、`compat/loader.*`、`compat/macho_run.cpp`、`compat/preflight.cpp`、`tests/compat/libSystem.tbd`、`reports/BLOCKERS.md`、`reports/PROGRESS.md` 中均无我方写入（`grep objc_rt compat/bindings.cpp compat/Makefile compat/loader.cpp` 无匹配）。
- **Git 与并发工作区基线**：开工时 `HEAD = 96108329a271d4a27baa3496bbffe3b361e3fc06`；工作区本身带有其他 Agent/主集成者的并发改动。交付 `loader-hook.patch` 生成时对应的 `compat/loader.cpp` SHA-256 为 `f34e593a79015b35dec347b27d79a1d7edc04f4e9f898ea04cf03810dd503ffb`（交付前复测一致，`patch --dry-run -p1 --fuzz=0` 通过）。
- **私有快照准备**：执行 `bash logs/prepare-agent.sh J` 生成 `logs/agent-J/compat-src`。由于 `logs/wave1-snapshot/compat` 中 `lifecycle.cpp`/`tls.cpp` 还是临时 scaffold、`macho_exports.cpp` 缺少后续更新，已同步当前 `compat/` 中的真实 `lifecycle.cpp`、`tls.cpp`、`macho_exports.cpp`（`cf_internal.h` 在快照中已与当前 `compat/` 一致）。`tests/compat/objc/run.sh` 默认模式每次从当前 `compat/` **全新复制** 到 `mktemp -d` 临时目录，应用 `loader-hook.patch` 与 `bindings.txt` 到全新 `OUT`，`make -j2` 全量构建，不复用任何陈旧 `.o`。
- **构建命令行怪癖记录**：私有目录曾因手工 `cp -a`（保留 mtime）覆盖源码后对旧 `OUT` 做增量 `make`，导致新旧 `.o` 混链出现 ABI 不一致（preflight 在 `std::map` 迭代处崩溃/死循环）。对**全新 `OUT` 目录全量 `make -j2`** 后问题完全消失，`--preflight` 在自建 ObjC 样本与纯 C 样本上均返回 `rc=0`、`"ok": true`。正式验收一律以 `run.sh` 全新构建结果为准（见 §6）。

---

## 1. D14 验收标准逐项结论

D14 原文：“跨库继承、覆盖和分类生效；不同返回类型按 ABI 取值；重复注册可诊断；初始加载、嵌套池和对象销毁各有次数断言。未知类或不支持的 ABI 不得静默返回伪对象。”

| 验收子项 | 结论 | 自建验证证据（真实执行） |
|---|---|---|
| 跨库继承与跨库类引用绑定 | 通过（自建验证） | `libB.dylib` 的 `SubB : BaseA` 继承 `libA.dylib` 的 `BaseA`；`main` 直接 `[BaseA alloc]`/`[SubB alloc]`（`llvm-nm -u main` 实测含未定义 `_OBJC_CLASS_$_BaseA`、`_OBJC_CLASS_$_SubB`）；`run.sh` 静态断言这些符号以及 `libB.dylib` 的 `_OBJC_IVAR_$_BaseA.iv_base` 存在。跨库继承 `iv_base` 读取经非脆弱 `OBJC_IVAR_$_BaseA.iv_base` 槽值正确（`subExtraPlusBase == 12`）。 |
| 方法覆盖与 `super` 消息 | 通过（自建验证） | `BaseA compute:3 = 20`，`SubB` 覆盖为 `[super compute:x]*2+1 = 41`；`-[SubB big]`（48B 结构体）覆盖调用 `[super big]`（走 `_objc_msgSendSuper2_stret`）；另在 `main.m` 直接用 C 函数指针调用 `_objc_msgSendSuper`（`super_class` 直接为搜索起点）与 `_objc_msgSendSuper2`（起点为 `class->superclass`）区分语义并精确断言。 |
| 分类新增方法、跨库分类与覆盖 | 通过（自建验证） | libA 分类 `ExtraA` 新增 `extraMethod` 并覆盖类方法；libB 分类 `CatFromB`/`SubExtraB` 在跨库类上生效；主程序分类 `MainCat` 覆盖 libA 分类的实现。覆盖顺序：类本体先注册 → 按映像依赖顺序应用 `__objc_catlist` → 同选择子后应用者覆盖先应用者（原地更新持久化 `MethodEntry.imp`）。实测 `categoryOverride`：类实现 `1` → libA 分类 `2` → 主程序分类 `33`。 |
| 不同返回类型按 ABI 取值 | 通过（自建验证） | 覆盖 `int`（含继承/覆盖）、`id`/`void*`/`Class` 指针、`float`（`%xmm0`）、`double`（`%xmm0`）、`long double`（`_objc_msgSend_fpret` / x87 `st(0)`）、16B `{long,long}`（`%rax:%rdx`）、`{double,long}`（`%xmm0`+`%rax`）、48B `struct Big`（sret 内存，经 `_objc_msgSend_stret`）。浮点参数 `%xmm0/%xmm1`（`add:and:`）与 5/7 整数参数（含栈上传参：`sum5` 第 5 参数在栈、`sum7` 第 5–7 参数在栈）全部精确匹配。 |
| 向 `nil` 发消息 | 通过（int/double/float/id/指针/16B 结构体） | `nil` 上 `compute:`=0、`dval`=0.0、`fval`=0.0、`selfObj`=NULL、`ptrVal`=NULL、`pair`=`{0,0}`、`objc_msgSend_fpret` 返回 `0.0L` 均精确断言。**边界**：`_objc_msgSend_stret` 在 `nil` 时仅把 `%rdi`（sret 地址）放入 `%rax` 返回，**不清调用者缓冲区**（与 Apple `ZeroReturnSTRET` 完全一致，见 §3.3）。 |
| 重复注册可诊断 | 通过（自建验证） | 同一 `Class*` 重复注册：幂等跳过、不重复添加方法/分类，打印 stderr 诊断并累加 `duplicate_registration_count()`。两个不同 `Class*` 同名类：`name_conflict_count()`/`duplicate_registration_count()` 增加并打印冲突诊断；`g_by_name` 保持**第一次注册优先**（不静默覆盖），指针 map 仍保留各地址自身 `ClassInfo`。宿主测试两种情形均断言并输出真实 stderr 诊断。 |
| 初始加载 `+load` 次数与顺序 | 通过（自建验证） | 两个库各 1 个类 `+load` 和 1 个分类 `+load`（共 5 个 `+load` 含主程序分类），各自**恰好执行 1 次**，相对顺序符合 dyld 参考：事件流精确等于 `[100,101,1000,200,201,2000,301,3000]`（即 `A类load(100) < A分类load(101) < A构造器(1000) < B类load(200) < B分类load(201) < B构造器(2000) < 主程序分类load(301) < 主程序构造器(3000)`），所有 `+load` 早于 `main`，且在 `__mod_init_func` C 构造器之前（逐映像交错，非全部集中）。`+load` 计数器在 C 构造器内读取断言 `==1` 且构造器内部 flag 为 1。 |
| `+initialize` 次数与继承顺序 | 通过（自建验证） | 首次向 `InitSub` 发 `+alloc` 触发 `InitRoot +initialize`（事件 400）后 `InitSub +initialize`（事件 401），各恰好一次；重复发消息与向未覆盖 `+initialize` 的 `InitGrandChild` 首次发消息均不重复执行。宿主测试 8 线程并发首次查找同一实例方法 + IMP 内重入消息查找：无死锁、IMP 只执行 1 次。 |
| 嵌套池与对象销毁次数断言 | 通过（自建验证） | MRC `retain`/`release`/`autorelease`、C API `objc_retain`/`objc_release`/`objc_autorelease`/`objc_autoreleaseReturnValue`、嵌套自动释放池：内层 pop 只销毁内层对象（外层对象 ivar 值与行为保持完好），外层 pop 销毁外层对象；`retain` 存活跨越池释放。最终 `dealloc` 增量精确等于分配/释放期望（生命周期段 6 次分配、6 次 `-dealloc`）；`root_alloc_calls() == root_dealloc_count()`、`guest_objc_alloc_total() == guest_objc_free_total()`（实测均为 10）。宿主 ASan/UBSan/LeakSanitizer 测试零泄漏、零重复释放、零 UAF。 |
| 未知类不得伪造、未实现 selector 不得静默伪成功 | 通过（自建验证） | `objc_getClass`/`objc_lookUpClass`/`objc_getMetaClass` 对 `"NoSuchClassD14XYZ"` 返回 `NULL`。三个独立负例可执行文件在子进程（`ulimit -c 0`、`timeout 10`、`</dev/null`、独立临时目录）运行：全部以 `SIGABRT` 非零退出（`rc=134`，非 0 且非加载器拒绝的 126），stderr 含精确诊断且不含 `SHOULD_NOT_REACH`：`unrecognized selector 'missingD14Selector:'`、`unregistered isa`、`required class 'NoSuchRequiredClassForD14'`。所有 5 个 dispatcher 汇编入口（含 `objc_msgSend_stret`/`fpret`/`Super`/`Super2`/`Super_stret`/`Super2_stret`）均有真实调用测试。 |

**总体判断**：D14 验收原文列出的各项均已通过自建双库夹具验证；但本阶段交付范围是**最小原型**，不等于完整 D14 全量运行时（协议、弱引用、ARC 全套、异常、Block 捕获对象、`NSObject` 真实桥接、`NSString` 字面量桥接等未实现，详见 §8 未支持清单）。

---

## 2. 元数据侦查：真实节、偏移与格式（Clang 23.1.7 实测 + objc4 源码核实）

本地参考源码根目录：`upstream/darling/src/external/objc4/runtime/`（下文记为 `$OBJC4`），dyld 参考：`upstream/darling/src/external/dyld/src/`（下文记为 `$DYLD`）。

### 2.1 探针编译与链接命令（真实执行）

```bash
clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding \
      -fno-objc-arc -fno-objc-exceptions -O2 -c probe.m -o probe.o
# 提供 tbd-version: 4 的 libobjc.tbd（install-name /usr/lib/libobjc.A.dylib）、
# CoreFoundation.tbd（含 ___CFConstantStringClassReference）和只读引用 tests/compat/libSystem.tbd：
clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -dynamiclib \
      -Wl,-install_name,@rpath/libprobe.dylib probe.o libobjc.tbd cf.tbd libSystem.tbd -o libprobe.dylib
```

- **没有用** `-undefined dynamic_lookup`。每个 Mach-O 都有正确的 `LC_LOAD_DYLIB`（ordinal）与两层符号绑定。`libSystem.tbd` 只读引用仓库现有 `tests/compat/libSystem.tbd`（install-name `/usr/lib/libSystem.B.dylib`，tbd v4 的 `symbols` 字符串即完整 Mach-O 符号含前导下划线，与 `llvm-nm -u` 输出逐字一致——实测确认：tbd 写 `_CFConstantStringClassReference` 会导出 `_CFConstantStringClassReference`，而常量字符串需要的 Mach-O 符号 `___CFConstantStringClassReference` 必须在 tbd 写 3 个下划线）。
- **Clang 23.1.7 对 `-target x86_64-apple-macos10.15` 的真实隐式运行时调用/未定义符号**（`llvm-nm` 实测，非仅凭源码猜测）：
  - `[ProbeSub alloc]` 在 `-O2` 下被编译为尾调用 `_objc_alloc`；`[[SubB alloc] init]` 在 `-O1/-O2` 下进一步被合并为 `_objc_alloc_init`。因此两者都实现并绑定（`objc_alloc` 也走 `+alloc` 正常方法查找以尊重子类覆盖，再返回分配实例；`objc_alloc_init` 先 `objc_alloc` 再对结果派发 `-init` 并返回其结果）。`-O0` 下 `alloc`/`init` 走 `_objc_msgSend`，两条路径均测试通过。
  - `[super ...]` 编译为 `_objc_msgSendSuper2`；非普通 super 调用或 C 直调可触发 `_objc_msgSendSuper`。两者均实现并绑定。
  - 48B 结构体返回调用方使用 `_objc_msgSend_stret`（`caller.o` 未定义符号实测含 `_objc_msgSend`、`_objc_msgSend_stret`、`_objc_msgSend_fpret`）；`long double` 返回使用 `_objc_msgSend_fpret`。
  - 每个 `class_t` 的 `cache` 第一个字（`class_t+16`）在 bind table 中绑定到 **`__objc_empty_cache`**（Mach-O 两个下划线，bind 实测位于 `__DATA,__objc_data` 的 `0x2030, 0x2058, 0x2080, 0x20A8`）。本运行时绑定 `__objc_empty_cache` 到宿主 32 字节零存储 `guest_objc_empty_cache`；分发器从不读取 `class_t` cache 字段（不依赖会失效的 IMP 缓存）。
- **跨库类与 ivar 外部符号**：另一 `.m` 引用他库类 `[Sub alloc]` 产生未定义 `_OBJC_CLASS_$_ProbeSub`（单前导下划线），定义库导出 `S _OBJC_CLASS_$_ProbeSub`；跨库子类 `Sub` 的 `class_t.superclass`（`__DATA,__objc_data` 内偏移 8）经 bind table 绑定到 `_OBJC_CLASS_$_Base`（来自 libBase ordinal），metaclass `class_t.superclass` 绑定到 `_OBJC_METACLASS_$_Base`。子类方法访问父类 ivar `iv_base` 产生未定义 `_OBJC_IVAR_$_BaseA.iv_base`，代码为 `movq OBJC_IVAR...(%rip)`（经 GOT/槽取地址再取槽内整数）后按偏移访问。

### 2.2 `libprobe.dylib` 真实节地址与大小（`llvm-readobj --sections` / `llvm-objdump -s` 实测）

`vmaddr` 在下列非分页零段上与文件偏移相同（已用 Python `struct` 直接读文件字节复核，转储存于 `logs/agent-J/recon-layout-dump.txt`）：

| Segment, Section | vmaddr | 文件偏移 | size (hex) | 实测内容摘要 |
|---|---|---|---|---|
| `__DATA_CONST,__objc_classlist` | `0x1030` | `0x1030` | `0x10` | 2 个 `Class*`：`0x2020`（`ProbeRoot`）、`0x2070`（`ProbeSub`） |
| `__DATA_CONST,__objc_catlist` | `0x1040` | `0x1040` | `0x8` | 1 个 `category_t*`：`0x23f8` |
| `__DATA_CONST,__objc_imageinfo` | `0x1048` | `0x1048` | `0x8` | 原始字节 `00 00 00 00 40 00 00 00`（8 字节，本原型不解释其 flag） |
| `__DATA_CONST,__cfstring` | `0x1010` | `0x1010` | `0x20` | `{ isa 槽(文件0, bind到 ___CFConstantStringClassReference), flags=0x7c8, cstr=0xc37("hello"), length=5 }` |
| `__DATA,__objc_data` | `0x2020` | `0x2020` | `0xa0` | `class_t`（类与 metaclass 本体，4 个 × 40B） |
| `__DATA,__objc_const` | `0x20c0` | `0x20c0` | `0x378` | 方法列表、`class_ro_t`、`ivar_list_t`、`category_t` |
| `__DATA,__objc_ivar` | `0x2438` | `0x2438` | `0x10` | 2 个 8 字节槽，值分别为 `0`、`8` |
| `__DATA,__objc_superrefs` | `0x2448` | `0x2448` | `0x8` | 值 `0x2070`（`ProbeSub` 自身类对象指针，见 §3.3 super2） |
| `__DATA,__objc_selrefs` | `0x2450` | `0x2450` | `0x10` | selector C 字符串指针（rebase 后为 `char*`） |
| `__DATA,__objc_classrefs` | `0x2460` | `0x2460` | `0x10` | 类引用槽（跨库时 bind 到他库 `_OBJC_CLASS_$_...`） |

### 2.3 含 `+load` 的非懒列表：`catlist` 与 `nlcatlist` 是同一 `category_t*` 的别名

用含 `+ (void)load` 的类与分类编译 `catload.o` 实测：

- 同时生成 `__objc_classlist` 与 `__objc_nlclslist`，两个节的 relocation 都指向同一个 `_OBJC_CLASS_$_CatHost`。
- 同时生成 `__objc_catlist` 与 `__objc_nlcatlist`，两个节的 relocation 都指向同一个 `__OBJC_$_CATEGORY_CatHost_$_CL`（`category_t*` 地址完全相同）。

因此本运行时**从 `__objc_classlist` 收集全部类**，**从 `__objc_catlist` 应用全部分类**（仅当映像无 `catlist` 时才回退用 `nlcatlist`）。避免把 `nlcatlist` 再当成独立分类应用一遍（否则会重复应用分类方法/误报重复分类）。`+load` 调用列表独立按“该 `ClassInfo` 自身有无 `+load` IMP”筛选，不依赖 `nlclslist`。

### 2.4 `class_t`（`class` / metaclass 本体）布局

来源：`$OBJC4/objc-runtime-new.h:1703` `struct objc_class : objc_object`（`isa` 在基类 `objc_object` 首字段偏移 0，`:1709` `superclass`、`:1710` `cache`、`:1711` `bits`；`class_data_bits_t` 定义于 `:1592` 起，内含 `uintptr_t bits`）。x86_64 `cache_t` 为 16 字节，实测结构：

| 偏移 | 大小 | 字段 | `libprobe` 实测（`ProbeRoot` @ `0x2020`） |
|---|---|---|---|
| `+0` | 8 | `isa`（对象的类 / 类的 metaclass） | `0x2048`（`ProbeRoot` 的 metaclass） |
| `+8` | 8 | `superclass`（原始 `class_t*`；跨库时经 bind 绑定） | `0x0`（根类） |
| `+16` | 16 | `cache`（`cache[0]` 槽经 bind 写入 `__objc_empty_cache`） | 文件 `0`（绑定后指向空 cache 存储，本运行时不读） |
| `+32` | 8 | `bits`（未 realize 磁盘态直接含 `class_ro_t*` 加低位 flag） | `0x22c8` |
| 合计 | 40 (`0x28`) | — | metaclass 紧随其后位于 `0x2048` |

`bits & FAST_DATA_MASK`：`FAST_DATA_MASK = 0x00007ffffffffff8UL`（`$OBJC4/objc-runtime-new.h:127`，x86_64 LP64 分支）。本原型不做 Apple `realizeClass`，因此 `bits & FAST_DATA_MASK` **直接指向磁盘 `class_ro_t`**，不需要解析 `class_rw_t` 的 `ro_or_rw_ext`（若存在运行后已被外部 realize 为 `class_rw_t` 的类则不在本原型支持范围——本运行时接管映像的所有 ObjC 类且从不执行 Apple realize，保证磁盘 `bits` 指向 `ro`）。

实测 `bits & FAST_DATA_MASK` 指向的 `class_ro_t`（Python `struct.unpack` 验证）：

| 对象 | 地址 | flags | instanceStart | instanceSize | name | baseMethodList | ivars |
|---|---|---|---|---|---|---|---|
| `ProbeRoot` 根类 | `0x22c8` | `2` (`RO_ROOT`) | `0` | `12` | `"ProbeRoot"` @ `0xb8c` | `0x2158` | `0x2280` |
| `ProbeRoot` metaclass | `0x2110` | `3` (`RO_META\|RO_ROOT`) | `40` (`0x28`) | `40` | `"ProbeRoot"` @ `0xb8c` | `0x20c0` | `0` |
| `ProbeSub` 类 | `0x2378` | `0` | `12` | `12` | `"ProbeSub"` @ `0xb96` | `0x2358` | `0` |
| `ProbeSub` metaclass | `0x2310` | `1` (`RO_META`) | `40` | `40` | `"ProbeSub"` @ `0xb96` | `0` | `0` |
| D14 夹具 `Root`（仅 `{ Class isa; }`） | `classlist` 首项 | `RO_ROOT` | `0` | `8` | `"Root"` | 非空 | 含 `isa`（偏移 0） |
| D14 夹具 `BaseA : Root`（`int iv_base; void *vp_box;`） | `0x20b8`（D14 构建） | `0` | `8` | `24` | `"BaseA"` | 非空 | `iv_base` 偏移 8、`vp_box` 偏移 16 |
| D14 夹具 `SubB : BaseA`（`int sub_extra`） | `0x24b8`（D14 构建） | `0` | `24` | `28` | `"SubB"` | 非空 | `sub_extra` 偏移 24 |

注意 `instanceStart` 实测语义：对根类（`isa` 也是其声明的第一个 ivar）`instanceStart = 0`；子类的 `instanceStart` 是其自身首个 ivar 的偏移（等于父类 `instanceSize` 对齐后的起点，如 `BaseA` 为 8）。实例分配统一用 **`class_ro_t.instanceSize`**（`class_getInstanceSize` 返回它，`+alloc` 按 `max(size,16)` 向上取整到 16 字节 `calloc`），不拿 `instanceStart` 当分配大小。

**关键根类 ABI 结论**：若根类接口**不**声明 `Class isa;`（如探针 `@interface R2 { int x; }`），Clang 把 `x` 直接放在**偏移 0**（实测 `-[R2 xval]` 反汇编为 `movl (%rdi), %eax`，`x` 的 ivar offset 值为 0，`instanceSize=4`），实例第 0 字的 `isa` 会被 `x` 覆盖。因此根类夹具必须显式声明 `Class isa;`（本报告所有测试类均如此，`isa` 固定占偏移 `0..8`）。

### 2.5 `class_ro_t` 字段偏移（64 位，`sizeof = 72`）

来源：`$OBJC4/objc-runtime-new.h:1043` `struct class_ro_t`；`RO_META = 1<<0`（`:35`）、`RO_ROOT = 1<<1`（`:37`）。

| 偏移 | 字段 | 类型/大小 |
|---|---|---|
| `0` | `flags` | `uint32_t` |
| `4` | `instanceStart` | `uint32_t` |
| `8` | `instanceSize` | `uint32_t` |
| `12` | `reserved`（仅 `__LP64__`） | `uint32_t` |
| `16` | union `ivarLayout` / `nonMetaclass` | 8 字节指针（本原型 metaclass 实测为 `0`） |
| `24` | `name` | `const char *`（8 字节） |
| `32` | `baseMethodList` | `void *`（8 字节，指向 `method_list_t`） |
| `40` | `baseProtocols` | `protocol_list_t *`（本原型只校验不消费） |
| `48` | `ivars` | `const ivar_list_t *`（8 字节） |
| `56` | `weakIvarLayout` | 8 字节（本原型不支持弱引用，未使用） |
| `64` | `baseProperties` | 8 字节（属性 API 未实现） |

### 2.6 方法列表格式：`method_list_t` / `method_t`

- `entsize_list_tt`（`$OBJC4/objc-runtime-new.h:609`）：`uint32_t entsizeAndFlags`（偏移 0）、`uint32_t count`（偏移 4），元素从 **`+8`** 开始；`entsize = entsizeAndFlags & ~0xffff0003`（`0xffff0003` 为 `method_list_t` 的 `FlagMask`，见 `:905`）。`method_t` 定义在 `:727`；`smallMethodListFlag = 0x80000000`（`:728`）。
- **默认原生格式实测为大方法列表（big）**：Clang 23.1.7 `-target x86_64-apple-macos10.15` 默认输出 `entsizeAndFlags = 0x00000018`（`24`，`smallMethodListFlag` 未置位），条目为 24B `method_t::big`（`:735`）：`{ SEL name (8B, 指向 __objc_methname 的 C 字符串指针); const char *types (8B); IMP imp (8B) }`。`D14 check_metadata.py` 每次验收都对链接后 dylib 断言 `small == false` 且 `entsize == 24`（实测输出 `entsizeAndFlags=0x18 entsize=24`）。
- `method_t::name()`（`:792-804`）在非小列表直接返回 `big().name`（rebase 后为 `const char*`）。注册方法时统一经 `sel_registerName` 转成 interned `SEL` 存入宿主 `MethodEntry.sel`，同时拷贝 `sel_name` 与 `types` 到 `std::string`（方法句柄寿命不依赖 guest 字符串地址，即便临时宿主缓冲销毁也安全）。
- **relative/small 方法列表**：编译辅助选项 `-Xclang -fobjc-relative-method-lists` 在 Clang 23.1.7 实测报错 `error: unknown argument: '-fobjc-relative-method-lists'`，故无法让本机 Clang 产出 small 列表。代码按 `$OBJC4/objc-runtime-new.h:748` `method_t::small` 实现了 12B `{int32 name_off, types_off, imp_off}` 相对偏移解析（非共享缓存分支：`name` 相对地址指向一个 selref 槽，再解引用得到 `const char*`，与 `:797` `*(SEL *)small().name.get()` 一致），但**该分支未经真实 Clang 样本执行验证**，标为“实现未实测”；默认验收目标是已充分验证的 24B big 格式。
- 安全边界：`count > 65536`、`entsize` 越界（big 要求 `24..256`，small 要求 `12..256`）、列表或名称/types/IMP 相关元数据不在已注册映像映射范围内时，`register_images` 返回 false，loader hook 抛出 `LoadFailure`（stage `metadata_runtime`，code `invalid_objc_metadata`），在 `seal` 前、任何来宾代码运行前拒绝加载，不跳入垃圾 IMP。

### 2.7 `ivar_t`、非脆弱偏移与 `category_t`

- `ivar_t`（`$OBJC4/objc-runtime-new.h:869-888`）：`int32_t *offset`（`+0`，8B 指针）、`const char *name`（`+8`）、`const char *type`（`+16`）、`uint32_t alignment_raw`（`+24`）、`uint32_t size`（`+28`），大小 **32B**（`ivar_list_t` `entsize=32`，条目 `+8` 起）。注释（`:870-875`）说明 `*offset` 只读写 32 位；实测 `__DATA,__objc_ivar` 每个槽占 8B（值 `0, 8, 16, 24`）。`ivar_getOffset` 返回解析后的 `ptrdiff_t` 整数值（`*(int32_t*)ivar->offset`），不是槽指针本身；Ivar 句柄为堆上持久化 `IvarEntry*`（`unique_ptr` 分配，地址稳定）。
- `category_t`（`$OBJC4/objc-runtime-new.h:2220`）：`name`（`+0`）、`cls`（`+8`，`classref_t`——运行时是 `Class` 指针值本身，跨库时经 bind 直接绑定到目标类的 `_OBJC_CLASS_$_...` 运行时地址，不是再解一层 `Class*`）、`instanceMethods`（`+16`）、`classMethods`（`+24`）、`protocols`（`+32`）、`instanceProperties`（`+40`）。
- 实测 `libprobe` 的 `category_t` 位于 `0x23f8`：`name="Extra"`，`cls=0x2020`（`_OBJC_CLASS_$_ProbeRoot` 本体地址），`instanceMethods=0x23c0`（`entsizeAndFlags=0x18, count=2`），`classMethods=0`。
  - LLVM 对分类覆盖的记录方式：分类的 `instanceMethods` 是独立方法列表，覆盖方法 `compute:` 作为该列表的普通一项出现（selector 名 `"compute:"` 与类方法同名，IMP 指向独立的 `-[ProbeRoot(Extra) compute:]`（`0xad0`，区别于类本体的 `0x9c0`））。D14 构建 `libA` 的 `__objc_catlist` 含 2 个 `category_t*`（`ExtraA`、`LoadCatA`，`catlist_count=2`）。
- 分类 `+load` 只从 `category_t.classMethods` 自身方法列表查找 `"load"`（对应 `$OBJC4/objc-runtime-new.h:5445` `_category_getLoadMethod`），不从已合并进目标 metaclass 的方法表里找——避免类自身 `+load` 或前一分类 `+load` 被误算成分类 `+load`。

### 2.8 常量字符串 `@"hello"`（已记录，首版不桥接）

- 探针含 `@"hello"` 产生未定义符号 **`___CFConstantStringClassReference`**（3 个前导下划线；bind table 在 `__DATA_CONST,__cfstring+0` 处绑定它）。`__cfstring` 为 32B：`{isa 槽, flags=0x7c8, UTF8 cstr 指针, length(不含 NUL)=5}`。
- 本原型未导出 `___CFConstantStringClassReference`，主测试夹具不使用字符串字面量。因此若直接链接含 `@"..."` 的 dylib 且不链接提供该符号的 dylib，会在绑定阶段因强导入缺失被 loader 拒绝（诚实失败，不伪造 `NSString`）。字符串字面量桥接现有 CFString 属于 stretch goal，**未实现**（见 §8）。

---

## 3. 运行时设计与 ABI 细节

### 3.1 类/元类模型、`isa` 与 superclass 链（全部在宿主侧 side-table，不修改只读元数据）

- 宿主 `ClassInfo` 以 `new`/`unique_ptr` 分配在宿主堆上，地址终身稳定；`g_by_ptr`（`unordered_map<const void*, ClassInfo*>`）同时索引**类对象指针**（`class_t*` 地址）与**metaclass 指针**，各有独立 `ClassInfo`：
  - 非 meta `ClassInfo`：`self_ptr` = 类对象地址 `cls`，`isa` = `cls->isa`（metaclass），`super_raw` = `cls->superclass`（父类对象指针，根类为 0），`nonmeta_super` = 非 meta 父类对象指针，`methods` = 该类 `class_ro_t.baseMethodList`（实例方法），`ivars` = `ivar_list_t`。
  - metaclass `ClassInfo`：`is_meta=true`，`self_ptr` = metaclass 地址，`isa` = `meta->isa`，`super_raw` = `meta->superclass`，`paired_nonmeta` = 对应的非 meta 类 `ClassInfo`（注册链接阶段设置），`methods` = metaclass 的 `class_ro_t.baseMethodList`（类方法）。
- 方法查找完全按 `objc-runtime-new.h:1703` 的真实 `class_t` 字段链走：
  - **普通 `objc_msgSend(obj, sel)`**：起始方法表所在类指针 = `self_obj->isa`（`read_ptr(self_obj, 0)`）。对实例是类对象 `Class`（查实例方法表）；对类对象 `Root` 是 `Root` 的 metaclass（查类方法表）——一条规则同时覆盖实例方法与类方法。
  - 之后逐级沿 `class_t.superclass`（`+8` 原始字段，链上每个指针都在 `g_by_ptr` 查找其 `ClassInfo` 并搜索其自身方法向量）向上走，与 Apple `lookUpImpOrForward` 的 `curClass = curClass->getSuperclass()`（`$OBJC4/objc-runtime-new.mm:6771`）一致。带环防护（上限 1024 级，找不到环即安全退出循环，实际环中未命中会报未识别 selector）。
  - **根元类 `superclass` 规则**：按 Apple ABI 实测与源码，`meta->superclass`（`:7918` 非根元类指向 `superclass->ISA()`；`:7924` 根元类执行 `meta->setSuperclass(cls)` 指向**根类对象本身**）。D14 实测 `ProbeRoot meta` 的 `superclass = 0x2020`（根类）完全吻合。因此沿 `super_raw` 从根元类再向上一步会走到根类对象的方法表（Apple `lookUpImpOrForward` 也如此走原始 `superclass`）。测试夹具类方法与实例方法选择子不冲突。
- 两遍（实际三遍）注册保证跨库乱序安全：
  1. **Pass 1**：先扫完所有映像 `__objc_classlist`，为全部类对象和各自 metaclass 建 `ClassInfo` 并链接 `super_raw`/`paired_nonmeta`/`nonmeta_super`；检查同名冲突和重复 `Class*`。跨库 `Sub` 的 `super_raw`（指向他库 `Base` 类对象地址）因此一定能解析，找不到父类 `ClassInfo` 则报错拒绝（绝不伪造父类）。
  2. **Pass 2**：读 `ro` 拷贝 `instanceSize`/`instanceStart`、解析 `baseMethodList` 和 `ivars`（读入宿主 `unique_ptr` 向量，后续查找不受映像 `__DATA` 只读 seal 影响），记录 metaclass 自身的 `load_imp` 到非 meta 类的 `ClassInfo::load_imp`。
  3. **Pass 3**：按映像列表顺序（loader 传入 `graph_->images` 的 Tarjan 自底向上顺序）应用 `__objc_catlist` 分类方法到目标类与目标 metaclass。
- **不依赖 `__DATA`/`__DATA_CONST` 页可写**：类、方法、ivar、选择子表、初始化状态全部在宿主 `ClassInfo` 中；seal 后元数据页只读也不影响运行。

### 3.2 `SEL` 统一 intern 与 `__objc_selrefs` 原地改写

- `sel_registerName(const char*)`（与别名 `sel_getUid`）在互斥锁保护下把名字 intern 到 **4 MiB 静态 BSS 字符 arena**（bump 分配，不释放，地址终身固定），返回的 `SEL` 就是持久化 `const char*` 字符串指针：**interned 值之间指针相等当且仅当字符串相等**，且 `sel_getName` 就是直接返回该 `const char*`（O(1)）。`sel_isEqual` 先比指针再比字符串（非空时）。
- 仅仅 intern `method_t.name` 不够：Clang 发来的消息中 `%rsi`（`_cmd`）来自 `__DATA,__objc_selrefs` 槽，loader `map_and_rebase` 只把它 rebase 到原始 `__objc_methname` 字符串地址，而不是 interned 地址。
  - 参照 dyld 行为：dyld 在 `dyld_image_state_bound` 批量通知 ObjC（`$DYLD/dyld2.cpp:1468` 判断 `state == dyld_image_state_bound` 且 `sNotifyObjCMapped` 非空，`:1510` 调 `(*sNotifyObjCMapped)` 即 libobjc `map_images`；`:1498` 源码注释明确写到 `objc's map_images rewrites selrefs/protorefs/classrefs`）。
  - 本原型在私有 loader hook 的 `LoadedProgram::validate_tables_and_tls` 中、`image->seal()` **之前**（此时所有段页均为 `PROT_READ|PROT_WRITE` 可写）调用 `guest_objc::register_images`，把 `__DATA,__objc_selrefs` 每个槽的原值（`char*`）经 `sel_registerName` 转换后写回槽内。无需 `mprotect`、无需临时解开 `SG_READ_ONLY`，也不会在 preflight（`allow_execution == false`）写任何来宾页（整个 ObjC hook 包在 `if (allow_execution)` 中）。
  - 直接证据测试：夹具 `-[BaseA currentSel] { return _cmd; }` 返回隐式参数 `_cmd`（来自 `__objc_selrefs` 槽加载传给 `objc_msgSend`），`main` 断言 `(void*)[b currentSel] == sel_registerName("currentSel")`（**指针相等**而非字符串相等），GCC/Clang、`-O0`/`-O1` 全通过——证明 selref 槽确实已被原地改写为 interned `SEL`。
  - 双保险：方法派发按 `MethodEntry.sel == sel || MethodEntry.sel_name == sel字符串` 匹配（后者仅在两者指针不等时比较字符串），即使宿主测试直接传字符串字面量给查找 API 也能命中。`selrefs_writable == false` 的只读段不会写槽，只靠该回退匹配（`__DATA,__objc_selrefs` 实测为 RW）。

### 3.3 消息派发汇编跳板与返回值/参数 ABI（尾跳 `jmp *%r11`）

实现位置：`compat/objc_rt.cpp` 顶层 `__asm__`（不加额外 `.S` 文件）。宿主 ELF 符号名就是 `objc_msgSend` 等（在 C++ 中用 `extern "C" void objc_msgSend();` 声明避免 mangling），Mach-O 导入 `_objc_msgSend` 绑定到 `&objc_msgSend`。

- **核心思想**：不把参数转发给 `call *imp` 的包装函数，而是：
  1. 保存全部参数寄存器到自有栈帧，调用宿主 C 辅助函数拿到 IMP（辅助函数内部可做锁保护查表和 `+initialize`，返回时**绝不持锁**）；
  2. 用 `%r11` 保存 IMP，恢复**全部参数寄存器、`al` 和原始 `%rsp`**（使栈参数、隐藏 sret 指针、返回地址与调用者调用 `objc_msgSend` 时一模一样）；
  3. `jmp *%r11` **尾跳**到 IMP。IMP 的 `ret` 直接返回给原始调用者，因此 `%rax`（int/指针/16B 首八位字节）、`%rdx`（16B `{long,long}` 第二字段）、`%xmm0/%xmm1`（float/double/混合结构体）、sret 内存写入等**所有返回类型 ABI 零包装自然成立**。
- **栈帧与寄存器保存（所有非 nil 路径统一 184 字节帧）**：入口 `%rsp ≡ 8 (mod 16)`，减去 184（`184 % 16 = 8`）后 `%rsp` 严格 16 字节对齐满足 SysV `call` 要求。帧布局：`0` = 槽 A、`8` = 槽 B、`16` = `%rdx`、`24` = `%rcx`、`32` = `%r8`、`40` = `%r9`、`48..175` = `xmm0..xmm7`（`movdqu` 16B 无对齐要求存储）、`176` = `is_super2` 暂存（int）、`180` = 保存的 `%al`。返回辅助函数前只动 `%rdi/%rsi`（或保持 `%rdi/%rsi`）传参，恢复时把 IMP 放 `%r11`（caller-clobbered 临时寄存器，参数不用它）再统一恢复其余寄存器。
- **各入口寄存器约定**（与 `$OBJC4/runtime/Messengers.subproj/objc-msg-x86_64.S` 逐行核对）：

| 入口符号（ELF C 名 / Mach-O 名加 `_`） | 入口参数寄存器 | nil 测试寄存器 | 传给 lookup 的参数 | 尾跳前 `%rdi/%rsi/%rdx` 恢复 | nil 返回动作 |
|---|---|---|---|---|---|
| `objc_msgSend` (`:470` `MethodTableLookup` NORMAL 用 `%rdi/%rsi`) | `%rdi`=self, `%rsi`=sel | `%rdi` | `guest_objc_lookup_normal(self, sel)` | `%rdi`=self, `%rsi`=sel（其余来自保存槽） | 清 `%rax, %rdx, %xmm0, %xmm1` 后 `ret` |
| `objc_msgSend_fpret`（x86_64 仅 `long double` 用，`:869`） | `%rdi`=self, `%rsi`=sel | `%rdi` | 同上（跳共用非 nil 代码体） | 同 `objc_msgSend` | `fldz`（压入 x87 `0.0L`）再走普通清零 `ret` |
| `objc_msgSend_stret`（`:995` `NilTest` 用 `%a2=%rsi`） | `%rdi`=sret 地址, `%rsi`=self, `%rdx`=sel | `%rsi` | 调 helper 时 `%rdi=self(%rsi原值)`, `%rsi=sel(%rdx)` | `%rdi`=sret 地址（`0(%rsp)`），`%rsi`=self，`%rdx`=sel（sret IMP 期望原始三参数位置） | `movq %rdi, %rax` 后 `ret`（**不写缓冲区**） |
| `objc_msgSendSuper`（`:790-804`：`%r10 = class(%rdi)` 直接作为搜索类） | `%rdi`=`struct objc_super*`, `%rsi`=sel | `(%rdi)`（receiver） | `guest_objc_lookup_super(super_ptr, sel, is_super2=0)` | `%rdi`=`receiver = 0(%r10)`，`%rsi`=sel | 同普通清零 `ret` |
| `objc_msgSendSuper2`（`:811-828`：`:819` `movq 8(%r10), %r10` 取 `class->superclass`） | `%rdi`=`struct objc_super*`, `%rsi`=sel | `(%rdi)` | `guest_objc_lookup_super(super_ptr, sel, is_super2=1)`（C 内从 `cls_field` 再读 `+8` 的 superclass） | `%rdi`=`receiver`，`%rsi`=sel | 同普通清零 `ret` |
| `objc_msgSendSuper_stret`（`:1067`） | `%rdi`=sret, `%rsi`=`super_ptr`, `%rdx`=sel | `0(%rsi)` | `guest_objc_lookup_super(super_ptr, sel, 0)` | `%rdi`=sret，`%rsi`=receiver，`%rdx`=sel | `movq %rdi, %rax` 后 `ret` |
| `objc_msgSendSuper2_stret`（`:1088-1103`） | 同上 | `0(%rsi)` | `guest_objc_lookup_super(super_ptr, sel, 1)` | 同 `Super_stret` | 同 STRET nil |

- `struct objc_super` 布局（`$OBJC4/runtime/message.h:34-48`）：`{ id receiver (+0); Class super_class (+8); }`。Clang 在 `super` 调用点传的是**指向栈上 `objc_super` 的指针**（`leaq` 到 `%rdi` 或 sret 情况的 `%rsi`）且 `class` 槽装的是**当前类对象**（`__objc_superrefs` 内容，如 `ProbeSub` 类本身）配合 `msgSendSuper2` 再取一层 `superclass`——均用 `llvm-objdump -d` 实测确认（`leaq -0x10(%rbp), %rdi` 和 `l_OBJC_CLASSLIST_SUP_REFS_$_` 内容 `0x2070`）。
- `msgSendSuper`/`msgSendSuper2` 查找方法时从计算出的 `search_start_cls`（本身可以是普通类或 metaclass 指针）起沿其 `class_t.superclass` 链搜索方法表，**绝不从 `self->isa` 开始**，避免子类覆盖方法自调递归。`super` 路径不重复触发 `+initialize`（接收者 `+initialize` 已在其首次普通消息或 `alloc` 时完成）。
- **未知类 / 未知 selector 不伪造 IMP**：`guest_objc_lookup_normal` 若发现 `self->isa` 不在注册表 `g_by_ptr` 中，打印 `unregistered isa` 及对象/isa 地址到 stderr 并 `std::abort()`；若类已注册但继承链找不到 selector，打印 `unrecognized selector '<name>' sent to class '<name>'` 到 stderr 并 `std::abort()`。辅助函数永不返回 NULL 给跳板。

### 3.4 `+load` 与 `+initialize` 时序及源码依据

#### `+load`（与 C `__mod_init_func` 逐映像交错，依据 dyld 源码）

- **dyld 源码依据**（行号均已本地复核）：
  1. `$DYLD/ImageLoader.cpp:1626` `ImageLoader::recursiveInitialization`：先递归初始化依赖映像（`:1649` 附近），然后在 `:1662` 调 `context.notifySingle(dyld_image_state_dependents_initialized, this, &timingInfo)`，在 `:1665` 才调用 `this->doInitialization(context)`。
  2. `$DYLD/dyld2.cpp:1250` `notifySingle` 中 `:1281-1284`：`state == dyld_image_state_dependents_initialized` 时调用 `(*sNotifyObjCInit)(image->getRealPath(), image->machHeader())`（`sNotifyObjCInit` 是 libobjc 注册的 `load_images` 回调，见 `objc-os.mm:947` `_dyld_objc_notify_register`）。
  3. `$DYLD/ImageLoaderMachO.cpp:2490-2496` `doInitialization` 顺序调用 `doImageInit(context)` 与 `doModInitFunctions(context)`；`doModInitFunctions`（`:2363`）遍历 `S_MOD_INIT_FUNC_POINTERS` 执行 `__mod_init_func` 函数。
  4. libobjc 侧顺序：`$OBJC4/objc-runtime-new.mm:3875` `schedule_class_load` 先递归 `schedule_class_load(cls->getSuperclass())` 保证 **superclass `+load` 先于子类 `+load`**；`$OBJC4/objc-loadmethod.mm:337` `call_load_methods` 循环先调 `call_class_loads`（`:184` 起，`:204` `(*load_method)(cls, @selector(load))`，`self` 传类对象 `cls` 本身）再调 `call_category_loads`（`:224` 起，`:251` 同样以父类 `cls` 作为 `self` 传参，在父类 `+load` 之后）。类 `+load` 查找只查 metaclass 自身 `baseMethods`（`$OBJC4/objc-runtime-new.mm:5370` `objc_class::getLoadMethod`），因此子类未实现 `+load` 不会重复执行父类 `+load`。
  5. 补充：dyld 在 `initializeMainExecutable` 前还有 `runRuntimeInitializersFirst`（`$DYLD/dyld2.cpp:1961-1964`）单独先跑 `libSystem` 和 `/usr/lib/libobjc.A.dylib` 自身的 C 初始化器——因为真实 `libSystem`/`libobjc` 在本架构是宿主 builtin 函数而非加载的 Mach-O 映像，该特例子步骤不适用，不影响“逐映像 `+load` → 本映像 `__mod_init_func`、依赖自底向上”的规则。
- **本原型 hook 位置**：`loader.cpp` 的 `LoadedProgram::run_initializers` 原循环内，在 `guest_lifecycle::enter_image(image->memory)` 之后、遍历 `image_inits_[i]` 之前插入 `guest_objc::run_load_methods_for_image(image->memory)`。其中：
  - 用 `schedule_class_load` 等价逻辑递归先排未 `+load` 的非 meta 父类（即便父类在另一个映像中），调用前在锁内把 `load_called` 置 `true`，然后把 `(cls, imp)` 收集到数组、**释放锁后**逐个调用 `imp(cls, sel_load)`（可重入安全，绝不重复执行）。
  - 随后对该 `image_key` 尚未执行的分类 `+load`（先确保目标父类 `+load` 已安排执行）在锁外调用 `imp(target_cls, sel_load)`。同一 `category_t` 的 `+load` 全局最多一次。
- **实测精确顺序断言**：夹具 `libA` 的 `BaseA +load` 记 100、`BaseA(LoadCatA) +load` 记 101、C 构造器记 1000；`libB` 的 `SubB +load` 记 200、`SubB(LoadCatB) +load` 记 201、C 构造器记 2000；主程序分类 `MainCat +load` 记 301、C 构造器记 3000。在 `main` 入口断言 `event_count() == 8` 且数组严格等于 `[100,101,1000,200,201,2000,301,3000]`（每个事件恰好一次），并验证 `load(A) < init(A)`、`init(dep A) < load(user B)`、`init(B) < load(main) < init(main)`。`run.sh` 两套编译器、`-O0`/`-O1` 均通过。

#### `+initialize`

- 触发点：普通非 super 消息查找（含 `objc_alloc` 经 `+alloc` 查找、`objc_alloc_init`）中，当 selector 不是 `"initialize"`/`"load"` 时，对**接收者对应的非 meta 类**执行 `ensure_initialized_nonmeta`（实例的 `isa` 直接对应非 meta `ClassInfo`；类对象的 `isa` 是 metaclass，经 `paired_nonmeta` 找到对应非 meta 类）。`super` 路径与 `+load` 直接调用不触发 `+initialize`，所以 `+load` 一定先于 `+initialize`。
- 规则与线程安全（`g_init_mutex` + `condition_variable` 状态位，不在 `ClassInfo` 的 `g_mutex` 内调用任何来宾代码）：
  1. 先递归确保非 meta `nonmeta_super` 完成初始化（父类先于子类）。
  2. 锁内若 `initialized` 直接返回；若 `initializing` 且属于**当前线程**（`+initialize` 内重入向自己/同类发消息）直接返回（不死锁、不重入）；若是其他线程则 `condition_variable` 等待（不持任何 runtime 锁睡眠）。
  3. 首个到达线程在锁内把 `initializing=true`、记下 `init_thread`，查找**该类 metaclass 自身的 `initialize` 方法**（不查继承方法）的 IMP，释放锁后调用 `imp(cls_ptr, sel_initialize)`，再锁内标记 `initialized=true` 并 `notify_all`。
  4. **与 Apple objc4 的有意差异（按任务说明书指定规则实现）**：Apple `objc-initialize.mm:557` 注释写明若子类不实现 `+initialize` 会向子类再发一次父类的 `+initialize`（继承调用）；任务说明书明确要求简化规则“各类自身的 `+initialize` IMP 最多执行一次，若子类没实现 `+initialize` 就不重复调父类的”。本实现按说明书执行：未实现自身 `+initialize` 的类标记已初始化但不调用父类 IMP。已在夹具 `InitGrandChild` 实测断言 `init_root_count == 1 && init_sub_count == 1` 不增。若 `+initialize` 抛 Objective-C 异常，本运行时无异常展开支持（不支持）。
  5. 多线程验证：宿主测试 8 个 `std::thread` 同时对同一实例调 `guest_objc_lookup_normal`，`+initialize` IMP 内睡眠 10ms 并做重入 lookup；断言 8 线程全部拿到正确目标 IMP、`g_host_init_exec == 1` 且重入查找结果正确。在 GCC 普通版、Clang ASan/UBSan 版下均通过。

### 3.5 生命周期（MRC）、自动释放池与根类方法

- 夹具根类 `Root`（`@interface Root { Class isa; }`）在 `lib_a.m` 用 ObjC 方法体实现：
  - `+alloc` 调 `guest_objc_alloc_instance(self)`；`guest_objc_alloc_instance` 查非 meta `ClassInfo.instanceSize`，`calloc` 零初始化并首 8 字节写 `cls`（`isa`），在宿主 `g_objects` side-table 记 `refs=1, deallocating=false`。
  - `-init` 返回 `self`；`-class` 用 `object_getClass(self)` 返回 `isa`（不触发 Clang `-Wdeprecated-objc-isa-usage`）。
  - `-retain`/`-release`/`-autorelease` 转调宿主 `objc_retain`/`objc_release`/`objc_autorelease`（同时绑定为 libobjc 导出函数，支持测试直接调 C API）。
- `objc_release` 引用计数减到 0：在 `g_obj_mutex` 锁内标记 `deallocating=true`（并发重复 release 直接诊断 abort），**释放锁后**通过正常方法查找（不触发 `+initialize`）找到 `-dealloc` 的 IMP 调用，使子类 `dealloc` 覆盖及 `[super dealloc]` 链按 ObjC 规则执行。根类 `Root -dealloc` 调 `guest_objc_free_instance` 从 `g_objects` 移除并 `free`，记录释放计数。重分配时清掉旧释放记录（修复了同地址块重用被误判 double-free 的真实 bug，见 §7）。夹具 `SubB` 覆盖 `-dealloc` 自增子类计数器后再 `[super dealloc]`，精确验证析构链与最终只 `free` 一次。
- 自动释放池：`thread_local` 池栈，底部保留一个永不由显式 Pop 弹出的 base pool（depth 1）；`objc_autoreleasePoolPush` push 新向量并返回 `depth`（作为不透明 token）；`objc_autoreleasePoolPop` 严格校验 `token == pools.size() && depth >= 2`（错配 pop 打印诊断并 abort，绝不静默成功），弹出该池后对其中对象按 LIFO 逆序调 `objc_release`（池容器为线程本地，释放时无需持锁）。`objc_autoreleaseReturnValue` 语义等价于 autorelease（不做 Apple 专用的 caller/callee 寄存器握手优化）。

### 3.6 方法句柄、类查询 API 语义

- `Method` 句柄 = 指向 `MethodEntry` 的 `unique_ptr` 管理的堆对象地址（永不因 `vector` 扩容而搬动）。分类覆盖某选择子时在原 `MethodEntry` 上原地更新 `imp`/`types` 字段，使先前拿到的句柄仍有效并反映当前实现；新增分类方法追加新 `MethodEntry`。本原型无方法 IMP 缓存，查找始终读最新 `ClassInfo.methods`，因此加载期分类覆盖不存在缓存失效问题（运行期 `method_setImplementation`/`method_exchangeImplementations` 未实现）。
- `Ivar` 句柄 = 持久化 `IvarEntry*`。`class_getInstanceVariable` 沿非 meta `super_raw` 链查父类（实测 `SubB` 上查到继承的 `iv_base`，`ivar_getOffset == 8`）。
- `class_getClassMethod` 从 `cls->isa`（metaclass）沿 metaclass 方法链查；`class_getInstanceMethod` 沿传入类的方法链查（与 `objc4` `lookUpImpOrNil` 从传入 `cls` 开始的语义一致，`class_getMethodImplementation` 同此起始）。**有意差异**：Apple `class_getMethodImplementation`（`$OBJC4/objc-class.mm:684`）在找不到时返回 `_objc_msgForward` 转发 IMP；本原型对未实现 selector 返回 `NULL`（不伪造 IMP），并在测试中明确断言 `== NULL`。
- `object_getIvar`/`object_setIvar` 为原始 8 字节读写（`object_setIvar` **不做** Apple 的 strong retain 写屏障语义），文档与测试中只用于非拥有的指针槽测试。

---

## 4. Loader hook patch、绑定与 Makefile 合入说明

交付物中对应文件：

- `tests/compat/objc/loader-hook.patch`：`diff -u`（`--- a/compat/loader.cpp`、`+++ b/compat/loader.cpp`）对照仓库当前 `compat/loader.cpp`。只涉及 `compat/loader.cpp` 一个文件（`macho_run.cpp` 无需改动，因为 `macho_run.cpp` 已按顺序调用 `validate_tables_and_tls(true)` → `run_initializers` → `call_main`）。`run.sh` 默认模式已在全新副本上多次用 `patch -p1` 实际应用并构建验证。
  - Hook 1：`#include "objc_rt.h"`（第 5 行附近）。
  - Hook 2：`LoadedProgram::validate_tables_and_tls` 中 `for (auto *image : graph_->images) image->seal(allow_execution);` **之前**，当 `allow_execution` 为 true 时，从 `graph_->images` 收集各映像的 `__objc_classlist`、`__objc_catlist`（及 `__objc_nlcatlist` 备援）、`__objc_selrefs`（仅当 `sec.initprot & PROT_WRITE`），传入 `guest_objc::ImageSections`（含 `image_key = image->memory` 与映射范围 `[memory, memory + (end-base))` 供指针范围校验），调用 `guest_objc::register_images`。失败通过现有 `fail_code("invalid_objc_metadata", LoadStage::MetadataRuntime, ...)` 在任何来宾代码执行前拒绝。
  - Hook 3：`LoadedProgram::run_initializers` 每映像循环中 `enter_image` 后、`image_inits_[i]` 前调用 `guest_objc::run_load_methods_for_image(image->memory)`。
- `tests/compat/objc/bindings.txt`：含给主集成者的注释说明和 **47 行**精确 `BIND("/usr/lib/libobjc.A.dylib", "<Mach-O 符号>", ...)` 行。合入方式：
  1. `compat/bindings.cpp` 顶部加入 `#include "objc_rt.h"`；
  2. 将 `bindings.txt` 中 47 行 `BIND(...)` 粘贴到 `const Binding bindings[] = { ... };` 数组内；
  3. `provides_library`（`compat/bindings.cpp:304`）遍历 `bindings` 自动对 `/usr/lib/libobjc.A.dylib` 返回 true，使该库成为 builtin 依赖（不会去找物理 `libobjc.A.dylib` 文件，也不会因非 `@loader_path` 路径在 `loader.cpp:182` 被拒绝），`resolve` 按安装名+精确 Mach-O 符号名解析。
  - 另有一个非 Apple 标准别名 `_method_getSelector` 的辅助映射未写入 `bindings.txt`（`bindings.txt` 只含 Apple 真实 API 名；标准方法选择子查询名为 `_method_getName`）。
- `tests/compat/objc/Makefile-snippet.txt`：在 `compat/Makefile` 的 `OBJS` 中加入 `$(OUT)/objc_rt.o`（紧挨 `$(OUT)/macho_exports.o` 添加）。`objc_rt.cpp`/`objc_rt.h` 放在 `compat/` 根目录，现有 `$(OUT)/%.o: %.cpp | $(OUT)` 模式规则自动编译并带 `WARN = -Wall -Wextra` 和 `LLVM_CXXFLAGS` 链接进 `macho-run`，无需额外链接库（只用 `stdc++`/`pthread`，均在现有链接项中）。
- `tests/compat/objc/libobjc.tbd`：`tbd-version: 4`，`install-name: '/usr/lib/libobjc.A.dylib'`，导出符号为测试运行时绑定的全部 47 个 Mach-O 符号（按字典序排列）。测试链接命令直接传 `libobjc.tbd` 和仓库现有 `tests/compat/libSystem.tbd`（以及构建出的 `libA.dylib`/`libB.dylib` 路径），`ld64.lld` 生成标准 `LC_LOAD_DYLIB` 依赖 ordinal 与两级命名空间绑定；不使用 `-undefined dynamic_lookup`。`tests/compat/libSystem.tbd` 全程只读未改。
- 对主集成者的合入步骤建议：
  1. 复制 `compat/objc_rt.h` 与 `compat/objc_rt.cpp`（若期间并发合并其他模块，注意保持 `loader.cpp` 补丁上下文；可先 `patch -p1 < tests/compat/objc/loader-hook.patch`，冲突时手工按上述三个锚点插入）。
  2. 按 `bindings.txt` 和 `Makefile-snippet.txt` 修改 `compat/bindings.cpp` 与 `compat/Makefile`。
  3. 用 `make -C compat OUT=<全新目录>/gcc -j2 CC=gcc CXX=g++` 和 Clang 全新全量构建（不要复用旧 OUT 做跨头文件改动增量）。
  4. 运行 `bash tests/compat/objc/run.sh <新runner绝对路径>`（会验证给定 runner 的 ObjC 行为及宿主单测）。

---

## 5. D5 Word `libobjc.A.dylib` 强导入符号覆盖（仅静态导出覆盖，非 Office 行为验证）

- 输入：只读 `logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports`（筛选 `library == "/usr/lib/libobjc.A.dylib"`），以及本原型实际构建运行器的 `macho-run --exports` 输出（TSV，首列库安装名，第二列精确 Mach-O 符号）。
- 计算规则：`strong = {symbol | entry.library == "/usr/lib/libobjc.A.dylib" and not entry.weak}`；`exported = {symbol | --exports 行库名匹配}`；求集合交集 `strong & exported` 的真实长度。脚本输出保存于 `logs/agent-J/word-libobjc-coverage.json`。

| 指标 | 实测数值 |
|---|---|
| Word `libobjc.A.dylib` 强导入总数 | **93** |
| Word `libobjc.A.dylib` 弱导入总数 | **3**（本原型覆盖其中 **0** 个） |
| 本原型导出到 `/usr/lib/libobjc.A.dylib` 的符号数 | **47**（与 `bindings.txt` 的 47 行集合完全相等，`--exports` 实测） |
| 覆盖的 Word 强导入符号数 | **37 / 93** |

37 个覆盖的 Word 强导入符号（完整精确名）：
`__objc_empty_cache`, `_class_copyMethodList`, `_class_getClassMethod`, `_class_getInstanceMethod`, `_class_getInstanceSize`, `_class_getInstanceVariable`, `_class_getMethodImplementation`, `_class_getName`, `_class_getSuperclass`, `_class_isMetaClass`, `_class_respondsToSelector`, `_ivar_getName`, `_ivar_getOffset`, `_method_getImplementation`, `_method_getName`, `_method_getTypeEncoding`, `_objc_autorelease`, `_objc_autoreleasePoolPop`, `_objc_autoreleasePoolPush`, `_objc_autoreleaseReturnValue`, `_objc_getClass`, `_objc_getMetaClass`, `_objc_getRequiredClass`, `_objc_lookUpClass`, `_objc_msgSend`, `_objc_msgSendSuper`, `_objc_msgSendSuper2`, `_objc_msgSendSuper2_stret`, `_objc_msgSend_stret`, `_objc_release`, `_objc_retain`, `_object_getClass`, `_object_getIvar`, `_object_setIvar`, `_sel_getName`, `_sel_getUid`, `_sel_isEqual`。

另外 10 个导出但不在 Word 这 93 个强导入中的符号（多由自建夹具或 Clang 优化产生）：`_guest_objc_alloc_instance`, `_guest_objc_alloc_total`, `_guest_objc_free_instance`, `_guest_objc_free_total`（原型辅助/计数查询函数），`_objc_alloc`, `_objc_alloc_init`, `_objc_msgSend_fpret`, `_objc_msgSendSuper_stret`, `_object_getClassName`, `_sel_registerName`。

剩余 56 个未覆盖的 Word 强导入符号（未在 `bindings.txt` 绑定，含这些符号强导入的来宾映像会被 loader 以 `missing_import` 在绑定阶段明确拒绝，绝不提供空桩；完整精确列表如下，共 56 个）：

```
_OBJC_CLASS_$_NSObject, _OBJC_EHTYPE_id, _OBJC_METACLASS_$_NSObject, ___objc_personality_v0, __objc_empty_vtable
_class_addMethod, _class_addProtocol, _class_copyPropertyList, _class_getIvarLayout, _class_replaceMethod
_imp_implementationWithBlock, _method_exchangeImplementations, _method_setImplementation, _objc_allocateClassPair, _objc_begin_catch
_objc_collectingEnabled, _objc_constructInstance, _objc_copyClassList, _objc_copyClassNamesForImage, _objc_copyCppObjectAtomic
_objc_copyStruct, _objc_copyWeak, _objc_destroyWeak, _objc_end_catch, _objc_enumerationMutation
_objc_exception_rethrow, _objc_exception_throw, _objc_getAssociatedObject, _objc_getProperty, _objc_getProtocol
_objc_initWeak, _objc_initializeClassPair, _objc_loadWeak, _objc_loadWeakRetained, _objc_moveWeak
_objc_registerClassPair, _objc_retainAutorelease, _objc_retainAutoreleaseReturnValue, _objc_retainAutoreleasedReturnValue, _objc_retainBlock
_objc_setAssociatedObject, _objc_setProperty_atomic, _objc_setProperty_atomic_copy, _objc_setProperty_nonatomic, _objc_setProperty_nonatomic_copy
_objc_storeStrong, _objc_storeWeak, _objc_sync_enter, _objc_sync_exit, _objc_terminate
_object_getIndexedIvars, _object_setClass, _property_copyAttributeValue, _property_getName, _protocol_getMethodDescription
_protocol_getName
```

按功能归类概览（仅作概览，精确数以以上 56 项差集数组 `logs/agent-J/word-libobjc-coverage.json` 的 `not_covered_strong` 为准）：`NSObject` 真实类对象/元类与异常类型/ personality（`_OBJC_CLASS_$_NSObject` 等）；动态类与方法注册/交换 API（`objc_allocateClassPair`、`class_addMethod`、`method_exchangeImplementations` 等）；协议与属性反射 API；ARC 专用 strong/autorelease 返回握手与 `retainBlock` 入口；弱引用 API；ObjC 异常捕获/抛出/终止 API；关联对象与 `objc_sync_enter/exit`；Block `imp_implementationWithBlock`；属性 setter/getter 运行时封装、`object_getIndexedIvars`/`object_setClass` 及若干结构/C++ 对象拷贝辅助函数。

**重要声明**：`37/93` **只是静态符号导出交集数量**（证明若 Word 链接 Mach-O 强导入，这些符号在 `macho-run` 的 builtin 表中非零可解析；其中部分基础函数如 `objc_autoreleaseReturnValue` 不含优化握手语义）。这**不是** Word 对 `libobjc` 的行为验证，**未授权也未执行任何 Office 二进制或真实 `libobjc.A.dylib`**；Word 的 93 个强导入全部真实可调用且语义正确还相差很远（尤其协议、ARC strong/weak、异常、属性与关联对象）。

---

## 6. 测试命令与 GCC / Clang 实测 PASS 结果

所有测试真实执行并记录。环境版本：`gcc/g++ 16.2.1`、`clang/clang++ 23.1.7`、`llvm-nm/llvm-readobj/llvm-objdump 23.1.7`、`ld64.lld`（随 Clang 23）、`python3`。

### 6.1 默认模式（私有快照全新构建 runner，`make -j2`）

命令（仓库根目录执行；每条独立全新临时 `OUT`、`HOME`/`TMPDIR` 隔离、`make -j2`，不在命令行手工复用旧 OUT）：

```bash
# GCC 宿主与私有 runner 构建（OUT 在 run.sh 内 mktemp 临时目录）
HOST_CC=gcc HOME="$PWD/logs/agent-J/home-gcc" TMPDIR="$PWD/logs/agent-J/tmp-gcc" \
  bash tests/compat/objc/run.sh > logs/agent-J/final-gcc.log 2>&1

# Clang 宿主与私有 runner 构建
HOST_CC=clang HOST_CXX=clang++ HOME="$PWD/logs/agent-J/home-clang" TMPDIR="$PWD/logs/agent-J/tmp-clang" \
  bash tests/compat/objc/run.sh > logs/agent-J/final-clang.log 2>&1
```

日志文件：`logs/agent-J/final-gcc.log`、`logs/agent-J/final-clang.log`。两套均返回 shell 退出码 **0**：
- `D14_RUN_SUMMARY host_cxx=g++ passed=11 failed=0`
- `D14_RUN_SUMMARY host_cxx=clang++ passed=11 failed=0`

每套包含的 **11 个 PASS 用例**（全部实测打印 `PASS ...`，无预填数字）：

| # | 用例 | GCC 结果 | Clang 结果 | 内容/实测输出 |
|---|---|---|---|---|
| 1 | `metadata_static_layout` | PASS | PASS | `check_metadata.py` 离线解析链接后的 `libA.dylib`/`libB.dylib`：`__objc_classlist`、`__objc_catlist`、`class_ro_t`（`flags`/`instanceStart`/`instanceSize`/`name`）、全部方法列表 `entsize=24` 非 small、`ivar_t` `entsize=32` 与槽值，打印 `D14_METADATA_PASS` |
| 2 | `guest_main_o0` | PASS | PASS | `-O0` 双库 + 主程序（`alloc`/`init` 走 `objc_msgSend`）：退出码 0，输出 `STARTUP events ... [100,101,1000,200,201,2000,301,3000]`、`META instancesize root=8 base=24 sub=28`、`D14_GUEST_PASS`，`GUEST_METRICS assertions=126` |
| 3 | `guest_main_o1` | PASS | PASS | `-O1` 双库 + 主程序（Clang 优化走 `_objc_alloc` 和 `_objc_alloc_init`）：退出码 0，`D14_GUEST_PASS`，`assertions=126` |
| 4 | `neg_neg_sel_o0` | PASS | PASS | `rc=134`（SIGABRT），stderr `objc_rt: unrecognized selector 'missingD14Selector:' sent to class 'BaseA'`，无 `SHOULD_NOT_REACH` |
| 5 | `neg_neg_isa_o0` | PASS | PASS | `rc=134`，stderr `objc_rt: message 'init' to object ... with unregistered isa ...` |
| 6 | `neg_neg_req_o0` | PASS | PASS | `rc=134`，stderr `objc_rt: required class 'NoSuchRequiredClassForD14' is not registered` |
| 7 | `neg_neg_sel_o1` | PASS | PASS | 同上，`rc=134` |
| 8 | `neg_neg_isa_o1` | PASS | PASS | 同上，`rc=134` |
| 9 | `neg_neg_req_o1` | PASS | PASS | 同上，`rc=134` |
| 10 | `host_unit_plain_<cxx>` | PASS | PASS | 宿主单测 `g++`/`clang++` `-Wall -Wextra -Werror`：输出 `D14_HOST_PASS all checks passed`；覆盖选择子 intern、合成 Apple 结构注册、分类覆盖、重复注册/同名冲突诊断、`+load` 次数与顺序、MRC/嵌套池、8 线程并发 `+initialize`+重入 |
| 11 | `host_unit_asan_ubsan_<cxx>` | PASS | PASS | 同上单测加 `-fsanitize=address,undefined` 与 `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1`、`UBSAN_OPTIONS=halt_on_error=1`：退出码 0，零 ASan/UBSan/LeakSanitizer 报告 |

额外统计：每个编译器每套测试中，来宾正向 `main` 在两个优化级别各执行 **126** 个 `CHECK` 断言（共 `126 × 2 = 252` 个来宾断言/编译器），外加离线元数据静态断言、6 个子进程负例（每个都检查非零 rc、非 126、非 timeout、stderr 短语匹配）和宿主单测的数十个 `HCHECK` 断言。

### 6.2 显式 `$1` 预构建 runner 模式与干净全量构建

用私有快照 `logs/agent-J/compat-src`（由 `prepare-agent.sh J` 加同步真实生命周期/TLS/导出文件组成）对全新目录 `clean-out-gcc`/`clean-out-clang` 全量 `make -j2`（日志 `logs/agent-J/clean-gcc.log` / `clean-clang.log`，退出码均 0），再测可选 `$1` 参数：

```bash
HOST_CXX=g++    bash tests/compat/objc/run.sh "$PWD/logs/agent-J/clean-out-gcc/macho-run"
HOST_CXX=clang++ bash tests/compat/objc/run.sh "$PWD/logs/agent-J/clean-out-clang/macho-run"
```

- 结果日志：`logs/agent-J/clean-explicit-gcc.log`、`logs/agent-J/clean-explicit-clang.log`（以及最后用最新源码再做一次全新 `final-out-gcc`/`final-out-clang` 全量 `make -j2` 后的 `logs/agent-J/final-explicit-gcc.log`、`logs/agent-J/final-explicit-clang.log`，亦全部退出码 0、`passed=11 failed=0`）。
- 实测均为退出码 **0**：`passed=11 failed=0`，两个优化级别来宾 `assertions=126`。
- `macho-run --exports` 实测导出 `/usr/lib/libobjc.A.dylib` 行数 = **47**（去重 47），与 `bindings.txt` 的 47 个符号完全一致（也直接用 `--exports` 复核了 §5 的 37/93 计算）。
- 干净全量构建的 runner 对夹具 `main` 运行 `--preflight --json <file>` 实测返回 **rc = 0**，JSON 含 `"mode": "preflight"`、`"ok": true`（preflight 路径 `allow_execution=false` 跳过 ObjC hook，无任何来宾类注册或 `+load`/构造器副作用）。注：早期对陈旧增量 `out-gcc` 跑 preflight 出现的崩溃是 `.o` 新旧 ABI 混链所致，已在 §0 说明，干净全量构建不复现。

### 6.3 零警告检查（GCC 与 Clang `-Wall -Wextra`）

- `run.sh` 私有构建日志显式 grep `objc_rt` 编译警告，若出现 `warning` 即判失败——两套均未触发。
- 另用与 `compat/Makefile` 完全相同的参数做单独编译验证：
  `$(llvm-config --cxxflags) -O2 -g -Wall -Wextra -c compat/objc_rt.cpp`：
  - `g++` 标准错误输出 **0 字节**；
  - `clang++` 标准错误输出 **0 字节**。
- `objc_rt.cpp`/`objc_rt.h` 无 TODO、无 scaffold、无假成功桩；唯一“placeholder”字样是注释说明 `class_t` cache 槽绑定到不使用的空缓存存储（语义已在 §3.1 解释）。

---

## 7. 原型开发与测试中真实发现并修复的问题（保留记录）

1. **类 `+load` 漏调用**：初版把 `load_imp` 只写在 metaclass 的 `ClassInfo` 上，而 `schedule_class_load` 在非 meta `ClassInfo` 上查 `ci->load_imp`（类 `+load` 在 metaclass 方法表里但归属非 meta 类调度）——宿主单测首跑就抓到 `loads: root=0 sub=0 cat=1`。修复：Pass 2 同时写入 `pc.ci->load_imp`，随后宿主与来宾测试均确认 `+load` 次数精确。
2. **同地址重分配误判 double-free**：`g_freed_objects` 集合记录过释放地址但分配时未清除；glibc `calloc` 复用之前已释放 `SubB` 的地址给新池内对象时触发误报。通过 gdb 跟踪 `REL`/`FREE` 序列定位（4 个早期 `release` 与后续 `autorelease` 复用地址）后修复：分配进 `g_objects` 时同时从 `g_freed_objects` 擦除该地址。
3. **夹具构造器被 LLVM GlobalOpt 编译期折叠**：初版 `lib_a.m` 的 `static` 计数器与 `static rec_event` 调用全部可内联求值，Clang `-O2` 把 `__attribute__((constructor))` 静态求值成 `@g_events` 初值 `[i32 1000, ...]` 并把 `@llvm.global_ctors` 置空，导致 `g_events[0]` 在运行任何代码前就有 `1000`。修复：把事件日志与 `rec_event` 移到独立 C 翻译单元 `tests/compat/objc/event_log.c` 并把相关全局改为非 `static`（跨 TU 外部函数调用阻止逐 TU 折叠），随后三个镜像均真实产生 `__mod_init_func` 节（用 `llvm-readobj --sections` 断言过）。
4. **`cp -a` 保 mtime + 增量 `make` 导致假 preflight 故障**：手工调试用 `cp -a` 覆盖 `compat-src` 源码保留旧 mtime 后对旧 `OUT` 跑增量 `make`，造成部分 `.o` 未重编译而结构布局混用，出现 preflight 在 `std::_Rb_tree_increment` 崩溃/死循环。改用全新 `OUT` 全量 `make -j2` 后，普通运行与 `--preflight` 全部正常（preflight rc=0、`"ok": true`）。教训已落实到 `run.sh`（每次全新临时目录构建）。

---

## 8. 尚未支持与未验证边界清单（明确不支持，不静默降级为伪成功）

以下接口**未实现或有意排除**，未绑定的符号在来宾链接期/加载绑定阶段会以缺失强导入明确失败（除非对方用弱导入，弱缺失按 loader 规则置 NULL）；不会返回假对象或假 IMP：

1. **协议（Protocols）**：`__objc_protolist` / `protocol_list_t` 不注册；`objc_getProtocol`、`_protocol_getName`、`protocol_getMethodDescription`、`class_addProtocol` 未导出；`category_t.protocols`、`class_ro_t.baseProtocols` 忽略。
2. **ARC（自动引用计数）与 strong 语义**：未编译也未验证 `-fobjc-arc` 类（`class_ro_t.flags & RO_IS_ARC` 未特殊处理，不会按 ARC 布局/weak 槽处理）；未导出 `objc_storeStrong`、`objc_retainAutoreleasedReturnValue`、`_objc_retainAutorelease(ReturnValue)` 等 ARC 专用入口（`bindings.txt` 也未绑定它们）。`objc_autoreleaseReturnValue` 仅做语义 autorelease，不做 Apple 的 autorelease-return-value 握手优化。`object_setIvar` 是原始 8 字节写入，非 strong retain。
3. **弱引用（`__weak` / weak ivar）**：`weakIvarLayout` 与 `RO_HAS_WEAK_WITHOUT_ARC` 不处理，`objc_loadWeak`/`objc_storeWeak`/`objc_initWeak`/`objc_destroyWeak` 等全部未实现。
4. **Objective-C 异常**：`@try/@catch/@finally/@throw`、`objc_begin_catch`/`end_catch`、`objc_exception_throw`、`___objc_personality_v0`、`_OBJC_EHTYPE_...`、LSDA personality 展开均未实现；`+initialize` 不支持抛异常（异常路径在测试夹具中已用 `-fno-objc-exceptions` 关闭）。未知 selector 采用明确 stderr 诊断 + `abort()` 而非 `doesNotRecognizeSelector:` 转发（转发 `_objc_msgForward` 未实现）。
5. **Block 捕获 ObjC 对象**：`Block_copy`/`Block_release`、`_Block_object_assign`/`_Block_object_dispose`、`imp_implementationWithBlock`、`objc_retainBlock` 均未实现；`_Block` 捕获的强引用/对象拷贝所有权规则未验证。
6. **真实 `NSObject` / Foundation / CoreFoundation 桥接与 `@"..."` 字符串**：不导出 `__OBJC_CLASS_$_NSObject`（类名不叫 `NSObject`）；测试用根类 `Root` 自带 `Class isa` 和 MRC 方法。`__cfstring` 已侦查记录，但 `___CFConstantStringClassReference` 未绑定，字符串字面量不桥接到 CFString（Stretch goal 未做）。也不支持从别的真实运行时混入的类或 metaclass（不在 `g_by_ptr` 的 `isa` 一律诊断 abort）。
7. **Tagged pointer / 非指针 `isa` 编码对象**：不做 tagged pointer 识别与 `ISA_MASK` 位掩码解码；所有 `isa` 读取按裸指针 `*(void**)obj`（小指针可正常工作的 x86_64 裸 `isa` ABI）。
8. **动态类创建与运行期修改 API**：`objc_allocateClassPair`/`objc_initializeClassPair`/`objc_registerClassPair`、`class_addMethod`/`class_replaceMethod`、`method_setImplementation`/`method_exchangeImplementations` 均未实现；因此加载完成后分类方法表不再变更。本运行时无 IMP 缓存，若未来合入动态 swizzle API 也不存在缓存残留问题，但目前未导出这些 API。
9. **关联对象、同步、`@property` 运行时存取、`dlopen` 动态装载新 ObjC 映像**：`_objc_get/setAssociatedObject`、`_objc_sync_enter/exit`、`_objc_getProperty`/`_objc_setProperty_*`、`_property_*` 未实现。ObjC 注册只覆盖 loader 初次加载的映像（`LoadedProgram` 图内映像），不支持运行中 `dlopen` 新映像触发 ObjC 类追加注册。
10. **Small/relative 方法列表与已 realize 的 `class_rw_t`**：small 方法列表分支按头文件实现但未实测（Clang 23.1.7 默认及本机可用选项无法生成，见 §2.6）；假定所有映像磁盘 `class_t.bits & FAST_DATA_MASK` 直接指向 `class_ro_t`（Apple realize 未发生，符合本运行时独占 ObjC 初始化的设计）。`class_ro_t.flags & RO_HAS_CXX_STRUCTORS` 对应的 `.cxx_construct`/`.cxx_destruct` 不会由 `+alloc` 自动调用——若类含 C++ ivar 需要构造，本原型未自动调用（夹具只用 POD 类型）。
11. **nil 消息 sret 缓冲区**：`nil` 非 stret 返回清 `%rax/%rdx/%xmm0/%xmm1`（与 Apple `ZeroReturn` 一致）；`nil` 的 `objc_msgSend_stret`/`Super_stret` 只把 sret 地址放入 `%rax` 返回，**不写调用者结构体缓冲区**（与 Apple `ZeroReturnSTRET` 一致）。测试夹具未对 nil 断言大结构体内存内容。
12. **根类含自身 `+initialize` 且被不同类继承、或 `+initialize` 内跨线程同步的复杂拓扑**：`+initialize` 的父类顺序递归与单线程重入、8 线程并发同目标已测；更多交叉依赖死锁拓扑或 fork 后 `+initialize` 状态（`pthread_atfork`）未处理。`+load` 假定按 loader 单线程串行初始化阶段执行（本 loader 当前就是单线程跑 initializers）。
13. **Word 全量导入与真实 Office**：仅 37/93 Word `libobjc` 强导入有静态导出（其中 `objc_*` 语义为本原型最小语义，非 Apple libobjc 全语义），且 Word 还依赖大量其他系统框架（D10–D18 等）与 ARC/ObjC 运行时行为。Word 真实执行未授权、未执行；上述通过项全部仅基于**自建 Clang Mach-O 夹具与宿主单测**。

---

## 9. 交付文件清单与复现入口

- 运行时：`compat/objc_rt.h`、`compat/objc_rt.cpp`（内部类管理接口在 `namespace guest_objc`，供来宾绑定与汇编调用的函数均为全局 `extern "C"` 或 ELF 全局汇编符号）。
- 测试目录 `tests/compat/objc/`：
  - 构建与运行入口：`run.sh`（接受可选 `$1` 绝对 runner 路径；默认用 `HOST_CC`/`HOST_CXX` 在全新临时目录构建私有 runner，`make -j2`）。
  - 绑定与构建补丁：`bindings.txt`（47 行精确 `BIND` 及 include 说明）、`loader-hook.patch`（对 `compat/loader.cpp` 的 `diff -u`）、`Makefile-snippet.txt`、`libobjc.tbd`。
  - 离线元数据校验：`check_metadata.py`（纯 Python `struct` 解析 Mach-O，不执行来宾代码）。
  - 夹具源文件：`objc_abi.h`、`base_a.h`、`sub_b.h`、`event_log.c`、`lib_a.m`、`lib_b.m`、`main.m`。
  - 负例来宾源：`neg_sel.m`、`neg_isa.m`、`neg_req.m`。
  - 宿主测试：`host_test.cpp`（含合成 Apple 元数据、重复/冲突诊断、MRC/嵌套池、多线程 `+initialize` 与 ASan/UBSan 路径）。
- 报告：`reports/d14/d14-notes.md`（本文件）。
- 复现命令：
  - GCC：`HOST_CC=gcc bash tests/compat/objc/run.sh`（默认 `HOST_CXX=g++`）
  - Clang：`HOST_CC=clang HOST_CXX=clang++ bash tests/compat/objc/run.sh`
  - 已预构建 runner：`bash tests/compat/objc/run.sh /abs/path/to/macho-run`
