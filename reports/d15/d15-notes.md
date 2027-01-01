# D15 Foundation 基础对象 / D17 CF↔NS 桥接最小原型报告（负责人 N）

## 0. 范围、硬边界与基线

- **交付内容**：在 J 的 ObjC 运行时（`compat/objc_rt.cpp`）与现有独立 CoreFoundation 之上，实现宿主侧 Foundation 包装对象模块 `compat/foundation_min.h`、`compat/foundation_min.cpp`（GCC/Clang `-Wall -Wextra` **零警告**，另用 `-Werror` 单独验证通过），以及 `tests/compat/foundation/` 下的多库 Mach-O Objective-C 来宾（库 A、库 B、主程序）、宿主压测程序、`.tbd`、绑定清单与验收脚本。
- **硬边界遵守**：
  - 仓库内只写入 `compat/foundation_min.h`、`compat/foundation_min.cpp`、`tests/compat/foundation/**`、`reports/d15/d15-notes.md`（以及私有构建日志/快照目录 `logs/agent-N/**`）。
  - **未修改** `compat/Makefile`、`compat/bindings.cpp`、`compat/objc_rt.cpp`、`compat/objc_rt.h`、`compat/loader.*`、`compat/cf*.c`、`compat/cf_internal.h`、根目录 `tests/compat/*.tbd`（合入补丁在私有副本或临时目录验证）。`git status` 中这些文件显示的 `M` 状态/时间戳来自开工前已有的统一集成基线或其他并发代理，非本任务写入。
  - 未扫描或运行真实 Office、`dprefix-*`、Darling；未联网下载或安装系统包；未改 `upstream/`（只读核对 `objc.h` BOOL 定义与 CoreFoundation `CFStringUtilities.c` 字符串编码枚举）；未执行 `git add/commit/checkout/reset/clean`。
  - 未覆盖 `build/compat/macho-run`：所有 runner 构建均在 `logs/agent-N/` 私有快照或 `mktemp -d` 临时目录（`OUT=<全新目录>`、`make -j2`）中完成。
  - 所有来宾与 preflight 进程均在独立 `mktemp -d` 目录中运行，`ulimit -c 0`、`timeout 10`、`< /dev/null`、独立 `HOME`/`TMPDIR`（`run.sh` 的负例 stderr 无 Segmentation/野指针访问字样，只有预期的主动 `abort()` 诊断）。全程无遗留 core 文件。

---

## 1. D15 / D17 计划验收条款逐项对照

D15 原文验收：“中文、组合字符、代理对和空数据有确定结果；容器键复制与值持有符合约定，释放顺序可观测；越界和非法参数不导致任意内存访问。跨库对象传递通过后再接高层框架。”
D17 原文验收：“CF→NS→CF 的值、可变性和可承诺的身份一致；交叉持有释放、嵌套容器、失败分配不泄漏或重复释放。”

| 验收子项 | 结论 | 自建真实执行证据（`tests/compat/foundation/run.sh` 来宾 + 宿主断言） |
|---|---|---|
| 中文与字面量字符串 | 通过 | `@"方案 C：中文与 Office 2016"` 实测 `length == 20`（UTF-16 码元数），`characterAtIndex:0/1/5` 分别为 `0x65B9`（方）、`0x6848`（案）、`0x4E2D`（中），`UTF8String` 与 UTF-8 字节逐字一致；跨库 A→B→main 传递同一字面量读取一致（`foundation_string_unicode`、`foundation_cross_library_objects`）。 |
| 组合字符与代理对 | 通过 | `@"e\u0301"` `length == 2`（`0x65`、`0x0301`），预组 `@"é"` `length == 1`（`0x00E9`）；`@"😀"` `length == 2`（`0xD83D`、`0xDE00` 精确断言），`substringWithRange:(NSRange){8,2}` 切出完整 `"😀"`。 |
| 空字符串与空数据 | 通过 | `@""` `length == 0` 且 `UTF8String` 非空指针指向 NUL；`[NSData dataWithBytes:NULL length:0]` 非 nil 且 `length == 0`；`NSData` 含 `\0`（`{0,0xFF,0,'A',0x7F,0}`）长度与逐字节内容精确比对通过，`isEqualToData:` 相等/不等正确。 |
| 容器键复制与值持有 | 通过 | 自定义 CF 集合 callbacks：字典键 `copy`（生成独立新 `NSString` wrapper + `CFStringCreateCopy`），值 `objc_retain`/`objc_release`。来宾测试把 key 用 `TrackingString`（libA 子类，dealloc 计数器）创建、`setObject:forKey:` 后立即 `release` 原 key 与原 value：原 key 销毁（dealloc +1），值未销毁；用另一个等值临时字符串查找 `objectForKey:` 返回同一 value 指针（按内容 hash/equal，不依赖 key 指针）。替换 value 后旧 value 立即 dealloc（计数再 +1），容器 release 后 copied key 也释放。 |
| 释放顺序可观测 | 通过 | 来宾 `TrackingString`（NSString 子类）覆盖 `-dealloc` 计数并调 `[super dealloc]`（走 `_objc_msgSendSuper2` 链到我们的 `imp_string_dealloc`→`imp_ns_dealloc`）；数组持有元素在外部 release 后仍存活，容器 release 时精确销毁（`fa_tracking_deallocs() == td0 + 1`）；嵌套池内层 drain/release 只销毁内层对象（+2），外层对象完好，跨内层池额外 retain 的对象存活到显式 release（精确累计 +3/+4/+5 断言）。 |
| 越界与非法参数不导致任意内存访问 | 通过 | 策略明确分两类（见 §4 表）：越界索引/范围统一 stderr 明确诊断 + `abort()`（子进程实测 **rc=134**，7 种越界/类型错误模式在 O0/O1 各跑一遍 = 14 次全部 rc=134、stderr 含精确短语、stdout 无 `AFTER_OOB`、无段错误）；可恢复的非法参数（`initWithUTF8String:NULL`、`stringWithUTF8String:NULL`、`stringWithCString:NULL`、`dataWithBytes:NULL length:32`、`initWithString:nil`、非 ASCII 转 ASCII 编码等）返回 nil/NULL（init 失败由 IMP 释放已分配 self，无泄漏），且随后数组/字典访问正常。只读集合发可变 selector 命中 J 的 `unrecognized selector` 保护 abort（测试了 NSString 发 `addObject:`）。 |
| 跨库对象传递 | 通过 | 三 Mach-O 模块（`libA.dylib`、`libB.dylib`、主程序）均用标准 `LC_LOAD_DYLIB` 两层命名空间绑定（无 `-undefined dynamic_lookup`）。libA 提供对象工厂/字面量，libB 引用 libA 的 `TrackingString` 类符号（`_OBJC_CLASS_$_TrackingString` 静态断言存在于 `libB` 未定义符号表）并读取/拼接 A 与 main 的字符串、数组、字典；`ownedA` 外部 release 后存于容器跨库借出读取内容完整无 UAF；`libB` 直接 `[[TrackingString alloc] init...]` 实例 `class_getName` 为 `TrackingString`、父类名 `NSString`。 |
| CF→NS→CF 值与身份一致 | 部分通过（身份与值精确，包装层可变性类名不保留） | 显式桥接 `guest_foundation_wrap_cf_object(cf)` 与 `guest_foundation_get_cf_object(ns)` 往返后 `cf_back == cf`（**底层 CF 对象指针身份完全一致**），`CFGetTypeID` 一致、`length` 一致、CF retain 计数按预期 `1→2→3→2→1` 变化，最终 `CFRelease` 后 `cf_lookup(cf, CF_ANY, false) == NULL` 证明底层 CF 对象确实释放回收（宿主 4000 次循环每次断言）。限制：C 桥接把可变 `CFArray`/`CFDictionary` 包装成 `NSArray`/`NSDictionary` 静态类包装器（底层 CF 可变对象地址保留，但 NS 静态包装类不带 `addObject:`/`setObject:forKey:` 选择子），详见 §5 未支持边界。 |
| 交叉持有释放、嵌套容器、失败分配不泄漏或重复释放 | 通过 | 数组↔字典嵌套（字典存数组+字典、libA 字典嵌套数组）释放后全局实例计数归零；来宾 7 个用例跑完后 `guest_objc_alloc_total() == guest_objc_free_total()`（O0/O1 实测均为 `72/72`）。宿主压测 `alloc=80009 free=80009`、总实例数净零增长、每次循环关键 CF 字符串/外部 CF 均断言 `cf_lookup(...) == NULL`，LSan 在 clang++/g++ ASan 下均零泄漏报告。 |

---

## 2. 桥接模型（所有权、内存布局与生命周期）

### 2.1 对象内存与 `isa` / 引用计数

- 所有 Foundation 类共享一个根类 **`NSObject`**（`superclass = NULL`，`RO_ROOT`），合成 40B `class_t` 与 72B `class_ro_t`（布局严格按 `reports/d14/d14-notes.md` §2.4/§2.5 与 `tests/compat/objc/host_test.cpp` 实测偏移），big `method_list_t`（`entsizeAndFlags = 24`、`count`、`24B {name, types, imp}` 条目）。11 个类各带一个 metaclass（根元类 `superclass` = 根类对象、非根元类 `superclass` = 父元类，与 Apple ABI / J 的 `host_test` 一致）。
- **实例统一由 J 的 `guest_objc_alloc_instance(cls)` 分配**（`+alloc` IMP 即调它），因此：
  - 首 8 字节 `isa = cls`（`Class` 地址），J 的 `lookup_method_for_dispatch` 从 `*(void**)self` 读取并在 `g_by_ptr` 命中；
  - J 的 `g_objects` 表为实例维护引用计数（初值 1），**本模块实例全部计入 J 的 `guest_objc_alloc_total()` / `guest_objc_free_total()`**（实测总分配数 == 总释放数；测试直接断言这两个计数差值净零）。
- **实例内部字段**（不在 wrapper 头部混入 `cf_object`，避免破坏首 8B `isa` 与两套引用计数打架）：

| 偏移 | 大小 | 字段 | 说明 |
|---|---|---|---|
| `+0` | 8 | `Class isa` | J 运行时与 msgSend 读取 |
| `+8` | 8 | `void *cf_obj` | 底层 CF 对象的 **+1 持有引用**（`CFStringRef`/`CFArrayRef`/`CFMutableArrayRef`/`CFDictionaryRef`/`CFMutableDictionaryRef`/`CFNumberRef`/`CFDataRef`/`CFURLRef`）。**例外**：`NSAutoreleasePool` 在 `+8` 存 `objc_autoreleasePoolPush` 返回的 token（非 CF 对象，`-dealloc` 走专用 IMP 不 `CFRelease` 它）。 |
| `+16` | 8 | `char *utf8_cache` | `NSString` 及子类专用（`instanceSize`：NSObject 及非字符串子类 = 16，NSString 及子类 = 24）。首次 `-UTF8String` 时按 `CFStringGetCString(..., UTF8)` 拷入 `malloc` 缓冲（容量 `len*3+4`），随字符串生命周期常驻；`-dealloc` 释放。 |

- **MRC 方法实现与 J 运行时同源**：
  - `NSObject` 的 `-retain`/`-release`/`-autorelease` 分别直接调用 J 的 `objc_retain`/`objc_release`/`objc_autorelease`；`-autorelease` 进入的就是 J 的**同一个 `thread_local` 池栈**（`NSAutoreleasePool -init` 直接调 `objc_autoreleasePoolPush`，`drain`/`release` 调 `objc_autoreleasePoolPop` 后再 `objc_release(self)` 释放池自身），**不存在两套池或两套计数器**。
  - 对象 `release` 减到 0 时由 J 的 `objc_release` 正常派发 `-dealloc`（子类先 `[super dealloc]` 链最终到 `imp_string_dealloc`/`imp_ns_dealloc`）：先释放 `utf8_cache`（若有）、再 `CFRelease(cf_obj)`（集合此时才触发元素 release 回调，形成自然的析构级联），最后 `guest_objc_free_instance(self)`。
  - 每个包装实例只拥有一个 `+1` 底层 CF 引用，闭环干净；`-retain` 只增 wrapper 计数（底层 CF 引用恒为 1），`-dealloc` 一次 `CFRelease` 归零并销毁底层 CF 对象（宿主测试用 `CFGetRetainCount` 与 `cf_lookup` 实测验证）。

### 2.2 MRC 所有权约定（与 Cocoa 命名一致）

- **+1 拥有返回**：`+alloc`（J 的 `objc_alloc`/`objc_alloc_init` 亦走它）、`-init`、`-initWithUTF8String:`、`-initWithString:`、`-copy`（字符串返回独立新 wrapper；数组 `-copy` 返回不可变数组新 wrapper；NSObject 其他类 `-copy` 为浅 retain 返回 self）、C 函数 `guest_foundation_wrap_cf_object`。
- **+0 autoreleased 返回**：所有 `+` 工厂方法（`+stringWithUTF8String:`、`+stringWithCString:encoding:`、`+stringWithString:`、`+array`、`+arrayWithObjects:count:`、`+arrayWithArray:`、`+dictionary`、`+dictionaryWithObjects:forKeys:count:`、`+numberWithInt:` 等、`+dataWithBytes:length:`、`+fileURLWithPath:`）以及非 `copy` 的对象返回实例方法（`-substring...`、`-stringByAppendingString:`、`-path`、`-absoluteString`）都把新 wrapper 经 `objc_autorelease` 放入 J 当前线程池。测试均在显式 `NSAutoreleasePool` 生命周期内使用，池 drain 后总分配 == 总释放。

### 2.3 自定义 CF 集合 callbacks（关键设计选择）

现有 `kCFTypeArrayCallBacks` / `kCFTypeDictionary*CallBacks` / `kCFCopyStringDictionaryKeyCallBacks` 的 `retain`/`release` 回调调用 `CFRetain`/`CFRelease`，而 NS wrapper 不在 `cf_object.c` 注册表中——若直接用它们，CF 集合对 NS wrapper 会 no-op 而不 retain（外部 release 后集合内指针悬空 UAF）。因此本模块**不使用**那组回调，而是在 `foundation_min.cpp` 内定义并使用标准 CF 回调机制的自定义结构体：

- **数组 `CFArrayCallBacks`**（`version=0`）：`retain = cb_obj_retain` → 对常量字符串直接返回原指针（immortal），对 `NSObject` 子类实例调 `objc_retain(value)` 并返回 `value`；`release = cb_obj_release` → 对应 `objc_release`（常量字符串安全忽略）；`equal = cb_obj_equal` → `bridge_is_equal`（字符串按 `CFStringCompare` 内容比，数值 `CFNumberCompare`，数据按长度+memcmp）。因此 `-containsObject:`（底层 `CFArrayContainsValue`）也按内容比较字符串元素。
- **字典键 `CFDictionaryKeyCallBacks`**：
  - `retain`（CFDictionary 的键复制回调）= `cb_key_copy_retain`：先用 `string_as_cf` 取键的底层 CFString（支持 NSString wrapper 与常量字符串），`CFStringCreateCopy` 后包成**新的独立 NSString wrapper**（自带 +1 wrapper 引用）返回给 `CFDictionary` 存储——这是真正的键 copy 语义，与 `kCFCopyStringDictionaryKeyCallBacks` 的 `CFStringCreateCopy` 语义对应但作用于 NS wrapper。
  - `release` = `cb_obj_release`（释放该 copied key wrapper）。
  - `equal` = `cb_obj_equal`（字符串内容相等比较），`hash = cb_key_hash`（UTF-16 码元 64 位 FNV-1a；`cfdictionary.c` 内部会把 0 调整为非 0）。
- **字典值 `CFDictionaryValueCallBacks`**：`retain`/`release` 用 `cb_obj_retain`/`cb_obj_release`（值 retain，不 copy），`equal` 同内容比较。
- **配合现有 CF 实现**：`cfdictionary.c` 的 `put` 先 retain value、再 copy key，替换已有槽位时先写新 pair 再 `release_pair(old)`；我们的 copy/retain/release 回调与该所有权约定完全匹配，替换值时旧值释放时机精确可测。`CFDictionaryGetValue` 返回借用指针（`-objectForKey:` 语义）；`CFArrayGetValueAtIndex` 返回借用指针。非可变类方法表**不含** `addObject:`/`setObject:forKey:` 等选择子，从类层面拒绝只读容器修改（不会静默修改或返回伪对象）。
- **分配失败处理**：包装创建若 `guest_objc_alloc_instance` 或底层 CF 创建返回 NULL，辅助函数释放已取得的 CF 引用并返回 NULL（绝不伪造对象）；`-dealloc` 只对非 NULL `cf_obj` 调 `CFRelease`。

### 2.4 D17 CF↔NS 桥接规则（禁止无条件指针强转）

明确**不做**指针强转式 toll-free bridging：NS wrapper 首字段是 ObjC `isa`（类指针），而 `cf_object.c` 的 `struct __CFString` 首字段是 `kind/refs/next/finalize`（32B），两者内存布局根本不同，把 wrapper 指针强转当 `CFTypeRef` 会破坏 CF 结构读取。

- **跨边界 API（显式）**：
  - `void *guest_foundation_get_cf_object(void *obj)`（导出至 Foundation）：对字符串/数组/字典/数值/数据/URL 包装实例返回 `CFRetain(cf_obj)` 后的 **+1 CF 引用**（调用者负责 `CFRelease`）；对常量字符串返回其缓存真实 `CFStringRef` 的 +1 引用；对 NULL、`NSAutoreleasePool`、未初始化 wrapper 或未知非本模块对象返回 NULL（先查 `isa` 所属类链再决定是否读 `+8`，不对未知指针盲读偏移）。返回的 CF 指针就是 wrapper 持有的那个底层 CF 对象指针。
  - `void *guest_foundation_wrap_cf_object(const void *cf_obj)`（导出至 Foundation）：通过 `CFGetTypeID` 判别类型（`CFStringGetTypeID()`/`CFArrayGetTypeID()`/`CFDictionaryGetTypeID()`/`CFDataGetTypeID()`/`CFURLGetTypeID()`/`CFNumberGetTypeID()` 直接 `CFRetain` 后包装；`CFBooleanGetTypeID()` 因 `CFNumberGetValue` 只查 `CF_NUMBER` 类对象而先用 `CFBooleanGetValue` 装箱成 `CFNumber` 再包装），返回 **+1 ObjC wrapper**（调用者负责 `release`/`autorelease`）。对 NULL 或不支持的 CF 类型（测试用 `CFAllocatorGetDefault()`）返回 NULL，绝不强转或伪造。
  - `-cfObject` 实例方法（NSObject 表，选择子）：返回**借用**的底层 CF 指针（无 `CFRetain`，生命周期随 wrapper；常量字符串返回缓存 CFString；池返回 NULL）。
- **对 wrapper 直接调 CF 函数的行为（如实声明）**：本仓库 `CFRetain`/`CFRelease` 对不在 `cf_object.c` 表内的地址是安全 no-op，`CFGetTypeID(wrapper)` 返回 0（测试显式断言了这一点以证明二者不混同）；但这也意味着**直接把 wrapper 传给 `CFRelease` 不会释放它（会泄漏）**。因此所有跨边界都须走上述显式桥接 API，测试与报告均不依赖把 wrapper 直接喂给 `CFRelease`/`CFStringGetLength`。

### 2.5 常量字符串 `@"..."` 的 `__cfstring` 布局与绑定验证证据

1. **符号与重定位实测**（Clang 23，`clang -target x86_64-apple-macos10.15 -fno-objc-arc -c`，并加 `-fconstant-cfstrings`）：
   - 未定义符号为 `___CFConstantStringClassReference`（**3 个前导下划线**；C 变量名本身 `__CFConstantStringClassReference` 加 Mach-O `_` 前缀），归属 CoreFoundation（安装名 `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation`，与 `compat/bindings.cpp` 的 `core_foundation` 常量及 `Word.json` 一致）。
   - `.o` 中 `__cfstring` 节（32B 一条）重定位：偏移 `0`（8B isa 槽）`X86_64_RELOC_UNSIGNED ___CFConstantStringClassReference`，偏移 `16` 指向字符串数据，偏移 `24` 为长度；链接后 `llvm-objdump --macho --bind main` 实测输出（`run.sh` 每次验收打印并静态断言）：
     `__DATA_CONST __cfstring  0x100006058  pointer  0  CoreFoundation  ___CFConstantStringClassReference`
2. **`__cfstring` 内部布局实测**（`llvm-objdump -s` 多组字符串验证）：

| 偏移 | 字段 | `flags = 0x7c8`（纯 ASCII / 空串） | `flags = 0x7d0`（含非 ASCII） |
|---|---|---|---|
| 0 | `isa`（8B） | 绑定后为 `__NSCFConstantString` `Class` 地址 | 同左 |
| 8 | `flags`（u32） | `0x7c8` | `0x7d0`（区分位为 `0x10`：`0x7d0 & 0x10 != 0`） |
| 16 | `str`（指针） | `__cstring` UTF-8/ASCII 字节（带 NUL） | `__ustring` 本机小端 UTF-16 `UniChar` 序列 |
| 24 | `length`（u64） | **UTF-8/ASCII 字节数**（不含 NUL） | **UTF-16 码元数**（如 `😀` 为 2、`e\u0301` 为 2、`图😀 文本` 为 6） |

   本原型在首次用到某常量字符串时按 `flags & 0x10` 分别调 `CFStringCreateWithCharacters`（16 位分支）或 `CFStringCreateWithBytes(..., kCFStringEncodingUTF8, false)`（8 位分支）物化出一个真实注册的 `CFStringRef`，缓存在进程生命周期 `unordered_map<const void*, ConstStringEntry>`（互斥保护、节点地址稳定）中，后续 `length`/`characterAtIndex:`/`UTF8String`/比较/子串全部走统一的 `CFStringRef` 路径——不猜测 `__cfstring` 长度是字节还是字符，两种格式均有实测覆盖。
3. **为什么 BIND 地址直接是 `class_t` 地址而不是“存 Class 变量的地址”**：
   - `compat/loader.cpp` 的 `write_bind` 执行 `memcpy(target, &address, 8)`，把 `BIND` 解析出的地址直接写入 `__cfstring.isa` 槽。
   - J 的 `objc_msgSend` 读取 `self_obj+0` 作为 `isa` 并在 `g_by_ptr` 查 `ClassInfo`。因此 `BIND(CoreFoundation, "___CFConstantStringClassReference", guest_fd_cls_NSConstantString)` 让 `__cfstring.isa` **直接等于**已注册的 `__NSCFConstantString` 类对象地址；同时注册内部类 `__NSCFConstantString` 为 `NSString` 的子类（`instanceSize=24`），继承全部 NSString 方法，无需对 `self` 再做一层解引用。
   - 同理 `_OBJC_CLASS_$_<Name>` 绑定到对应 `guest_fd_cls_<Name>` 40B `class_t` 对象地址，`_OBJC_METACLASS_$_<Name>` 绑定到对应 `guest_fd_meta_<Name>` metaclass 地址（来宾子类编译会产生 `_OBJC_METACLASS_$_NSString`、`_OBJC_METACLASS_$_NSObject` 强引用，已全部提供）。所有类数据数组 `alignas(8)`，地址在静态链接期确定，无动态初始化时序问题。
4. **常量字符串生命周期**：常量字符串不经过 `+alloc`、不在 J 的 `g_objects` 表内，因此 `-retain`/`-autorelease` IMP 检测 `is_const_string` 直接返回 `self`、`-release` 为安全 no-op（同时 `bridge_objc_retain/release` 在集合 callbacks 中也对常量字符串做同样特判——所以常量字符串放进数组/字典再释放容器也绝对安全，本测试覆盖了 `addObject:@"..."` 与键查找）。如果常量字符串未经特判直接进 `objc_release` 会因“unmanaged object”触发 J 的保护 abort，本模块避免了这一点。

### 2.6 类注册时机（实测发现并解决的关键静态初始化顺序坑）

- 初始尝试用 `__attribute__((constructor(200)))` 和普通 `__attribute__((constructor))` 在宿主 `main` 前调 `guest_objc::register_images`：两者进入链接器 `.ctors` 段（或早于默认优先级 C++ 全局构造），实测在 `macho-run --exports` 阶段即触发 **SIGFPE（整数除零，`std::__detail::_Mod_range_hashing` `__num % __den` 中 `__den == 0`）**。gdb 回溯确认是在 `g_seen_image_keys`（`objc_rt.cpp` 全局 `std::unordered_set`）上 insert——**`objc_rt.cpp` 的全局 `unordered_map`/`mutex` 构造函数还没执行**。这修正了任务提示中“constructor(200) 时 J 的静态全局表已初始化”的假设：对非平凡 C++ STL 全局容器该假设不成立。
- **最终方案**：`foundation_min.cpp` 使用默认优先级的 C++ 全局对象构造 `FdAutoRegister`（落入 `.init_array` 默认 65535 段，不使用 `.ctors`），并在 Makefile 中把 `$(OUT)/foundation_min.o` **紧挨放在 `$(OUT)/objc_rt.o` 之后**（`apply_integration.py` 与 `integration.patch` 均保证此顺序；独立宿主测试命令也把 `objc_rt.cpp` 排在 `foundation_min.cpp` 之前）。实测 `readelf -x .init_array` 顺序与 `--exports`、正常执行、`--preflight` 三种模式全部正常。
- 注册参数：`image_key = &g_image_cookie`（唯一宿主地址），`image_begin = image_end = 0`（`register_images` 不会把宿主范围塞进 `g_image_ranges`，避免影响后续来宾元数据 `ptr_in_ranges` 校验）；注册时 J 会把方法名/types 拷贝进宿主 `std::string`、方法表项存入 `MethodEntry` 堆对象，因此后续来宾段 `seal` 为只读不影响本模块方法表。`g_registered` 幂等标志保证只注册一次（不会产生 duplicate 警告；测试连调两次 `guest_foundation_register_classes()` 验证幂等）。`--preflight` 加载宿主 ELF 时同样执行该注册（只动宿主内存、不执行任何来宾代码、不调 `+load`/`+initialize`），来宾 preflight 实测 `ok: true` 且 stderr 为 0 字节。

---

## 3. 实现的类与精确方法清单

共注册 **11 个类**（10 个公开类 + 内部常量字符串子类 `__NSCFConstantString`）与对应 metaclass。所有类方法表显式含 `+alloc`（根/子类表内均含），实例方法表显式含 `-retain`/`-release`/`-autorelease`（`NSAutoreleasePool` 用自定义 `-release`）；`__NSCFConstantString` 另有 3 个同名生命周期项显式列出，其余全部经继承链获得。下表“实例/类方法数”为该类**自身方法表条目数**（不含继承）：

| 类（`superclass`） | `instanceSize` | 自身实例方法数 | 自身类方法数 | 选择子（* 表示子类/根类继承补充说明见下） |
|---|---:|---:|---:|---|
| `NSObject`（根，`NULL`） | 16 | 11 | 1 | 实例：`init`, `retain`, `release`, `autorelease`, `dealloc`, `copy`*, `isEqual:`*, `hash`, `class`, `description`*, `cfObject`；类：`alloc` |
| `NSString`（NSObject） | 24 | 20 | 4 | 自身：`init`, `initWithUTF8String:`, `initWithString:`, `length`, `characterAtIndex:`, `UTF8String`, `cStringUsingEncoding:`, `isEqualToString:`, `isEqual:`, `hash`, `compare:`, `substringFromIndex:`, `substringToIndex:`, `substringWithRange:`, `stringByAppendingString:`, `copy`, `dealloc`, `retain`, `release`, `autorelease`；类：`alloc`, `stringWithUTF8String:`, `stringWithCString:encoding:`, `stringWithString:` |
| `NSArray`（NSObject） | 16 | 8 | 4 | 自身：`init`, `count`, `objectAtIndex:`, `containsObject:`, `copy` + 3 生命周期；类：`alloc`, `array`, `arrayWithObjects:count:`, `arrayWithArray:` |
| `NSMutableArray`（NSArray） | 16 | 5 | 1 | 自身：`addObject:`, `removeLastObject` + 3 生命周期（继承 `count`/`objectAtIndex:`/`init` 等）；类：`alloc`（继承 `array`/`arrayWithObjects:count:`/`arrayWithArray:`，按接收类生成可变底层数组） |
| `NSDictionary`（NSObject） | 16 | 6 | 3 | 自身：`init`, `count`, `objectForKey:` + 3 生命周期（继承 `copy` 为浅 retain）；类：`alloc`, `dictionary`, `dictionaryWithObjects:forKeys:count:` |
| `NSMutableDictionary`（NSDictionary） | 16 | 4 | 1 | 自身：`setObject:forKey:` + 3 生命周期（继承 `init`/`count`/`objectForKey:`，`init` 按类建可变 CF 字典）；类：`alloc`（继承 `dictionary` 等，按类建可变字典） |
| `NSNumber`（NSObject） | 16 | 11 | 5 | 自身：`init`, `intValue`, `integerValue`, `doubleValue`, `floatValue`, `boolValue`, `isEqualToNumber:`, `isEqual:` + 3 生命周期；类：`alloc`, `numberWithInt:`, `numberWithInteger:`, `numberWithBool:`, `numberWithDouble:` |
| `NSData`（NSObject） | 16 | 8 | 2 | 自身：`init`, `bytes`, `length`, `isEqualToData:`, `isEqual:` + 3 生命周期；类：`alloc`, `dataWithBytes:length:` |
| `NSURL`（NSObject） | 16 | 5 | 2 | 自身：`path`, `absoluteString` + 3 生命周期；类：`alloc`, `fileURLWithPath:` |
| `NSAutoreleasePool`（NSObject） | 16 | 6 | 1 | 实例：`init`, `release`, `drain`, `dealloc`, `retain`, `autorelease`；类：`alloc` |
| `__NSCFConstantString`（NSString，内部） | 24 | 3 | 1 | 自身：`retain`, `release`, `autorelease`（常量字符串空实现）；其余全部继承 `NSString`/`NSObject`；类：`alloc`（仅元数据完整，常量字符串不经 alloc） |

ABI 类型细节：
- `BOOL` 实测为 `signed char`（Clang `-target x86_64-apple-macos10.15` 预定义宏 `__OBJC_BOOL_IS_BOOL 0` 与 upstream `objc4/runtime/objc.h` 一致），`boolValue` 与 `numberWithBool:` 参数、`isEqualToString:` 等 BOOL 返回 IMP 均用 `signed char`（返回 0/1，宿主 UBSan function 类型检查全部通过）。
- `UniChar` 返回 `unsigned short`（`characterAtIndex:` 精确返回 16 位码元）；`length`/`count` 返回 `unsigned long`；`integerValue`/`compare:` 返回 `long`（`NSComparisonResult` = `NSInteger`）；`doubleValue` 返回 `double`（`%xmm0`），`floatValue` 返回 `float`。
- `NSRange` 定义在 `foundation_min.h`（`typedef struct NSRange { unsigned long location; unsigned long length; } NSRange;`，16B），`-substringWithRange:` IMP 按值参数接收——Clang Mach-O 调用方与 GCC/Clang 宿主 IMP 在 SysV ABI 下一致使用 `%rdx/%rcx` 两个整数寄存器（实测 O0/O1 子串内容精确）。宿主测试传 `NSRange` 与模块内部类型完全相同（无 `-fsanitize=function` 类型不符问题）。
- 类型编码字符串填入 `method_t.types`（如 `Q16@0:8`、`c24@0:8@16`、`@40@0:8{NSRange=QQ}16`），J 仅存储不解析；IMP 全部为 `extern "C"` 固定原型 C++ 函数，尾跳 `objc_msgSend` 保留全部寄存器直达 IMP。

---

## 4. 越界、非法参数与错误处理策略（统一且已实测）

| 情形 | 策略 | 实测结果 |
|---|---|---|
| `-objectAtIndex:` 越界（含索引 >= count） | stderr `foundation_min: NSArray objectAtIndex: index ... out of bounds ...` + `abort()` | 子进程 rc=134，stdout 无 `AFTER_OOB`（O0/O1 均验） |
| `-characterAtIndex:` 越界 | stderr `foundation_min: NSString characterAtIndex: index ... out of bounds ...` + `abort()` | 子进程 rc=134 |
| `-substringWithRange:` / `-substringFromIndex:` / `-substringToIndex:` 越界（含 `range.location + length` 无符号溢出绕过——采用 `loc > total \|\| len > total - loc` 防溢出检查） | stderr `substring... out of bounds` + `abort()` | 4 个模式（含 `len = ULONG_MAX` 溢出构造）全部 rc=134 |
| 类型不匹配 selector（如 NSString 发 `addObject:`；只读 NSArray 发 `addObject:` 等） | 交给 J 运行时 `unrecognized selector` 诊断 + `abort()` | rc=134，stderr 含 `unrecognized selector 'addObject:'` |
| `-initWithUTF8String:NULL`、无效 UTF-8、`initWithString:nil` 或非字符串 | stderr 警告 + 释放 `self`（通过 `objc_release` 正常析构）+ 返回 nil | `bad == nil` 且该次 alloc 增量 == free 增量（宿主与来宾双重断言，无泄漏） |
| `+stringWithUTF8String:NULL`、`+stringWithCString:NULL...`、不支持编码（非 1/4）、非 ASCII 字符串用 `NSASCIIStringEncoding`（lossless） | 返回 nil / NULL（不伪造字节；非 ASCII 纯 ASCII 返回 NULL） | 来宾断言通过 |
| `+dataWithBytes:NULL length:N(N>0)` | stderr 警告 + 返回 nil | 来宾断言通过 |
| `stringByAppendingString:nil`/非字符串、`fileURLWithPath:` 非字符串 | stderr 警告 + 返回 nil | 来宾断言通过 |
| `setObject:forKey:` 遇到 nil object/nil key/非字符串 key，或 `arrayWithObjects:` 含 nil 元素 | stderr 明确诊断 + `abort()`（对齐 Cocoa 不允许容器存 nil 的语义，绝不静默丢数据） | 代码路径清晰（未在正常测试中触发） |
| 向 `nil` 发任何消息（含越界参数） | J 的 `objc_msgSend` nil 快路径返回 0/NULL | 来宾 `nilStr`/`nilArr` 断言通过 |

字符串编码枚举已按 upstream CoreFoundation `CFStringUtilities.c` 核对：`NSASCIIStringEncoding=1`、`NSUTF8StringEncoding=4`（`NSUnicodeStringEncoding=10`、`NSISOLatin1StringEncoding=5`、`NSMacOSRomanStringEncoding=30` 已核对但**未实现转换**，调用 `cStringUsingEncoding:` 会返回 NULL 而非假字节）。`compare:` 用 `CFStringCompare(..., 0)`（选项 0）返回 `-1/0/1`；`stringWithUTF8String:`/`initWithUTF8String:` 走 `CFStringCreateWithCString(..., kCFStringEncodingUTF8)`（NUL 终止 C 串语义，遇首个 NUL 截止）。

---

## 5. 未实现 / 不支持清单与已知边界（明确不伪造）

1. **CF/NS 桥接非指针强转 toll-free**：wrapper 不能直接传给 CF API；必须用 `guest_foundation_get_cf_object` / `guest_foundation_wrap_cf_object` / `-cfObject`。`CFAutorelease` 不支持 NS wrapper（用 `-autorelease`）。CFString 的 CF 函数不能直接作用于 `@"..."`（`cf_lookup` 不认 `__cfstring` 地址，`CFStringGetLength` 直接喂 `@"..."` 会返回 0；请走 NS 消息或 `guest_foundation_get_cf_object` 桥接）。
2. **`wrap_cf_object` 的可变性静态包装限制**：`guest_foundation_wrap_cf_object` 对可变 CFArray/CFDictionary 生成 `NSArray`/`NSDictionary` 类包装器（底层可变 CF 对象指针和值保持，但对包装器发 `addObject:`/`setObject:forKey:` 会因静态类选择子不存在而 abort）。因此 D17 验收中的“可变性一致”仅在**本模块可变类直接创建**的对象（`NSMutableArray`/`NSMutableDictionary` 工厂或 `alloc init`）上完整成立；反向桥接包装层的 ObjC 静态可变子类区分列为已知缺口。
3. **CF 类型桥接子集**：`wrap_cf_object` 支持 CFString/CFArray/CFDictionary/CFNumber/CFBoolean/CFData/CFURL；不支持 CFSet、CFDate、CFTimeZone、CFUUID、CFAttributedString、CFDictionary 直接映射等（返回 NULL）。字典键要求 NSString（非 NSString key 返回拒绝/abort，不支持 NSNumber 等非字符串键字典）。
4. **Objective-C 生态未实现**：协议注册与查询（`@protocol`、`conformsToProtocol:`、协议元数据——J 运行时本身也未实现）、ARC 运行时函数（`objc_storeStrong`/`objc_loadWeak` 等，来宾须 `-fno-objc-arc`）、弱引用、`@try/@catch` ObjC 异常与 `NSException`（`-fno-objc-exceptions`）、KVO/KVC（`valueForKey:` 等）、`NSCopying` 协议协议化处理（`-copy` 只是普通方法）、`NSError`（说明书标可选，本版未做）、`NSMutableString`、`NSSet`、`NSPredicate`、日期/时区/格式化器类。
5. **常用便捷 API 未实现**：`stringWithFormat:`/`appendFormat:`/所有 `printf` 格式化字符串、`descriptionWithLocale:`、数组 `-objectEnumerator`/`-keyEnumerator`/`-allKeys`/`-removeObjectAtIndex:`/`-replaceObjectAtIndex:withObject:`、字典 `-allKeys`/`-removeObjectForKey:`、fast enumeration（`for (id x in ...)` 所需的 `countByEnumeratingWithState:objects:count:` 未实现——遍历请用 `count` + `objectAtIndex:` 循环）、`-indexOfObject:`（未单列选择子）、`-retainCount`（按说明书可省，未实现；计数验证用 dealloc 计数与 J 的 alloc/free 总数）。`NSArray`/`NSDictionary` 的 `isEqual:` 按内容比较未实现（`bridge_is_equal` 对两个不同容器指针返回 NO；`NSArray` 的 `-containsObject:` 对元素按内容比较）。`cStringUsingEncoding:` 的 ASCII 分支只支持无损 ASCII（非 ASCII 返回 NULL，不执行 lossy 替换）。
6. **继承 `-init` 对字符串/集合的初始化**：`-init` 对各类会建立空底层 CF 对象（若已初始化则不重复）；重复 `init`（对已初始化对象二次 `init`）在数组/字典上会替换为新空 CF 容器并释放旧 CF 引用（`replace_cf_slot`），建议按正常 ObjC 单次 `init` 习惯使用。

---

## 6. 导出符号、`BIND` 安装名、`.tbd` 与 D5 Word 导入覆盖

### 6.1 本模块新增 `BIND`（共 24 条，`tests/compat/foundation/bindings.txt`，每行 4 空格缩进 `BIND(...),`）

- **23 条在 `/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation`**：
  - 20 个类对象/元类数据符号（每个 10 个公开类的 `_OBJC_CLASS_$_<Name>` 与 `_OBJC_METACLASS_$_<Name>`，**1 个前导下划线**，与 `llvm-nm -u` 实测一致；地址指向宿主 `class_t` / metaclass 40B 结构本体）：
    `NSObject`, `NSString`, `NSArray`, `NSMutableArray`, `NSDictionary`, `NSMutableDictionary`, `NSNumber`, `NSData`, `NSURL`, `NSAutoreleasePool`。
  - 3 个原型辅助 C 函数（Mach-O 1 个下划线）：`_guest_foundation_get_cf_object`、`_guest_foundation_wrap_cf_object`、`_guest_foundation_register_classes`。
- **1 条在 `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation`**：
  - `___CFConstantStringClassReference`（3 下划线）→ `guest_fd_cls_NSConstantString`（`__NSCFConstantString` `class_t` 地址）。仓库原有 `bindings.cpp` 和 `tests/compat/CoreFoundation.tbd` **均未**提供它（实测 grep=0、`--exports` 基线无此符号）。
- **验证**：合并后的私有 runner `--exports` 返回 1080 行（基线 runner 1056 + 新增 24 = 1080），`(library, symbol)` 排序后 `uniq -d` **为 0**；与基线导出键求交集新增部分重叠为 **0**（`comm -13` = 24 行全部为本模块新增）。`run.sh` 每次运行都自动断言 `--exports` 0 重复键且 `bindings.txt` 全部 24 项存在。
- **不提供/未实现的 Word 运行时函数**（如 `_NSLog`、`_NSClassFromString` 等 C 函数）一律不绑定空桩；一旦来宾强导入它们会在 bind 阶段收到明确 `missing_import` 失败。

### 6.2 测试用 `.tbd`（位于 `tests/compat/foundation/`，根 `.tbd` 只读未动）

- `libobjcFoundation.tbd`：`install-name: '/usr/lib/libobjc.A.dylib'`，完整包含 J `libobjc.tbd` 的全部 47 个符号（以 `...` 结尾，满足 lld TAPI 解析）。
- `Foundation.tbd`：`install-name: '/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation'`，导出 20 个 `_OBJC_CLASS_$_`/`_OBJC_METACLASS_$_` 符号 + 2 个桥接 C 函数（`_guest_foundation_register_classes` 未放入 tbd，仅供宿主或未来导出使用；`bindings.txt` 中仍绑定，未在来宾引用的符号不影响）。
- 局部 CF tbd 由 `run.sh` 在临时构建目录从只读 `tests/compat/CoreFoundation.tbd` 生成（保留原全部符号与 `...` 结束标记，追加 `___CFConstantStringClassReference`），避免修改根 `.tbd`。
- **为什么类符号放在 `Foundation.tbd` 而不混入 `libobjcFoundation.tbd`**：Mach-O 两层命名空间下，lld 根据 tbd 的 ordinal 把符号归属到对应安装名的 `LC_LOAD_DYLIB`；loader 的 `lookup` 从对应 ordinal 库（builtin 时按该库安装名）查找 `BIND`。若 tbd 在 libobjc 下导出 `_OBJC_CLASS_$_NSString` 而 `BIND` 在 Foundation 下，`lookup` 在 libobjc 中找不到就会 `missing_import`。因此 tbd 归属必须与 `BIND` 安装名一致（最终链接后的 `main` 实测 `llvm-objdump --macho --dylibs-used` 含 `@loader_path/libA.dylib`、`@loader_path/libB.dylib`、`.../Foundation.framework/Versions/C/Foundation`、`/usr/lib/libobjc.A.dylib`、`.../CoreFoundation.framework/Versions/A/CoreFoundation`、`/usr/lib/libSystem.B.dylib`）。

### 6.3 D5 `Word.json` 中 Foundation 强导入覆盖说明（静态符号集合分析，非 Office 运行验证）

数据源：只读 `logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports`。

- 库安装名 `/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation`：共 **190** 条导入（**189 强 + 1 弱**）。189 个强导入中：`_OBJC_CLASS_$_*` **87** 个、`_OBJC_METACLASS_$_*` **12** 个、其他 C 符号/数据符号 **90** 个（如 `_NSLog`、`_NSClassFromString`、`_NSArgumentDomain` 等）。
- 本原型在 Foundation 安装名下的 23 个 BIND 中，**覆盖 Word 的 Foundation 强导入为 4 个**（精确名单）：`_OBJC_CLASS_$_NSAutoreleasePool`、`_OBJC_CLASS_$_NSNumber`、`_OBJC_CLASS_$_NSString`、`_OBJC_METACLASS_$_NSString`。
  - 我们导出的 `_OBJC_CLASS_$_NSArray`、`_OBJC_CLASS_$_NSMutableArray`、`_OBJC_CLASS_$_NSDictionary`、`_OBJC_CLASS_$_NSMutableDictionary`、`_OBJC_CLASS_$_NSData`、`_OBJC_CLASS_$_NSURL`、`_OBJC_CLASS_$_NSObject` 及对应其余元类符号**不在** Word 的 Foundation 强导入列表中（Word 对 NSArray/NSMutableArray 等可能从其他框架或二进制直接内联/未导入这些具体类——以 `Word.json` 实测为准）；3 个 `_guest_foundation_*` 是本原型自有桥接辅助函数（非 Apple 公开符号，Word 自然不导入）。因此 Foundation 强导入总覆盖数为 **4 / 189**，其余 **185 个**强导入**不覆盖**（含全部 90 个非类 C 函数/数据符号、其余 83 个 `_OBJC_CLASS_$_` 等）。
- 重要影响说明：一旦加入 Foundation 的 `BIND`，`compat/bindings.cpp` 的 `provides_library` 会对 `.../Foundation` 返回 true（loader 把 Foundation 当作内置库，不再尝试解析物理 Foundation Mach-O 文件）。自建夹具只引用我们已绑定的符号所以正常加载运行；但真实 Word 若带有上述未覆盖的 Foundation 强导入，会在绑定期被 `missing_import` **明确诚实拒绝**（不会静默返回伪对象，也不会找物理框架）。这正是本原型作为最小自建验证原型的预期边界。
- 另注意 Word 从 `/usr/lib/libobjc.A.dylib` 强导入了 `_OBJC_CLASS_$_NSObject` 与 `_OBJC_METACLASS_$_NSObject` 两个符号（macOS 上 libobjc 对 NSObject 类符号的导出归属与 Foundation 并存）。J 原有 47 个 libobjc BIND 未含它们，本模块按说明书把 Foundation 类对象统一绑定在 Foundation 安装名下，**未**在 libobjc 安装名重复绑定这两个符号（避免跨安装名多源歧义）；若主集成者后续想让 Word 该 libobjc 导入也命中本模块类，只需在 `bindings.txt` 追加 2 条同地址（`guest_fd_cls_NSObject` / `guest_fd_meta_NSObject`）但安装名为 `/usr/lib/libobjc.A.dylib` 的 BIND（不与其他现有 BIND 冲突，但需同步加进测试 tbd 才可静态链接）。
- CoreFoundation 安装名 `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation` 在 Word 中有 **596** 个强导入，其中包含 `___CFConstantStringClassReference`（基线未绑定）；本原型新增该 1 个符号绑定，将其纳入覆盖（其余 CF 强导入覆盖数由基线决定，本模块未改基线 CF 绑定）。

---

## 7. 实测构建与测试命令、GCC/Clang 通过数与 ASan 结果

### 7.1 执行命令（全部为真实执行，私有构建 `-j2`、独立 OUT）

```bash
# 私有兼容快照（开工第一步）
bash logs/prepare-agent2.sh N   # 输出 /home/mf/MSOffice4Linux/logs/agent-N/compat-src

# 1. run.sh 无参模式：每次把仓库 compat/ 全新复制到 mktemp 目录，
#    应用 apply_integration.py（插入 #include "foundation_min.h"、24 行 BIND、Makefile OBJS），
#    用 HOST_CC/HOST_CXX -j2 全新 OUT 全量构建 runner，再跑全部来宾 + preflight + 宿主测试。
bash tests/compat/foundation/run.sh                                       # GCC runner (gcc/g++)，日志 logs/agent-N/run-gcc-final.log
HOST_CC=clang HOST_CXX=clang++ bash tests/compat/foundation/run.sh        # Clang runner (clang/clang++)，日志 logs/agent-N/run-clang.log

# 2. run.sh $1 模式（主集成者合入后传入正式 runner 的方式）：
#    另外用仓库 compat/ 全新复制到 logs/agent-N/priv-{gcc,clang}/src 全量 make -j2 出独立 runner 验证。
bash tests/compat/foundation/run.sh /home/mf/MSOffice4Linux/logs/agent-N/priv-gcc/out/macho-run
bash tests/compat/foundation/run.sh /home/mf/MSOffice4Linux/logs/agent-N/priv-clang/out/macho-run

# 3. 与 J 的 D14 ObjC 验收回归兼容（同一集成了 foundation_min 的 runner 跑 D14 全部用例）
bash tests/compat/objc/run.sh /home/mf/MSOffice4Linux/logs/agent-N/priv-gcc/out/macho-run
bash tests/compat/objc/run.sh /home/mf/MSOffice4Linux/logs/agent-N/priv-clang/out/macho-run
```

### 7.2 结果汇总

| 运行 | 结果 | 精确通过数与退出码 |
|---|---|---|
| `run.sh`（默认自建 GCC runner） | 全部通过，rc=0 | **`passed=38 failed=0`**；`foundation_min.cpp` 零编译警告 |
| `HOST_CC=clang HOST_CXX=clang++ run.sh`（默认自建 Clang runner） | 全部通过，rc=0 | **`passed=38 failed=0`**；`foundation_min.cpp` 零编译警告 |
| `run.sh <priv-gcc runner>`（`$1` 模式） | 全部通过，rc=0 | `passed=38 failed=0` |
| `run.sh <priv-clang runner>`（`$1` 模式） | 全部通过，rc=0 | `passed=38 failed=0` |
| D14 `tests/compat/objc/run.sh` 在上述 GCC / Clang 集成 runner 上的回归 | 全部通过，rc=0 | 各 **`D14_RUN_SUMMARY ... passed=11 failed=0`**（证明加 Foundation 不影响 J 既有类注册、`+load`、分类、`super`、池、负例等 11 项验收） |

`run.sh` 的 38 项 PASS 构成（每轮）：exports 唯一且完整（1）+ O0/O1 各 17 项（34）+ 宿主测试 3 项（3）= 38：
- 每套优化级别 O0、O1（Clang `-target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fconstant-cfstrings -fno-objc-arc -fno-objc-exceptions -Wall -Wextra -Werror`）：
  - 静态元数据/符号/`__cfstring` bind/`LC_LOAD_DYLIB` 检查 PASS；
  - 7 个内部用例各输出 `PASS foundation_<name>`（run.sh 计为 `PASS foundation_<name>_o0` 等）：`string_unicode`、`cross_library_objects`、`collections_ownership`、`number_data_url`、`cf_bridge_identity`、`lifecycle_pools`、`invalid_args_safe`；内部汇总 `FOUNDATION_GUEST_SUMMARY passed=7 failed=0 alloc=72 free=72`，run.sh 额外断言 `alloc == free`（再记 1 项 PASS）；
  - 7 个负例子进程全部 rc=134、stderr 精确短语匹配、stdout 空（无 `AFTER_OOB`）：`neg_array_oob`, `neg_char_oob`, `neg_subrange_oob`, `neg_subrange_wrap`（`length=ULONG_MAX` 溢出）, `neg_fromindex_oob`, `neg_toindex_oob`, `neg_bad_selector`；
  - `--preflight`：`rc=0`、Python `json.loads` 断言 `"ok": true`、stderr 0 字节、JSON 中无任何来宾 PASS/summary 输出字样。

宿主测试结果（每轮 `run.sh` 都同时跑了全部 3 项宿主检查）：
- **普通版**：GCC run.sh 轮用 `g++ -O2 -Wall -Wextra -Werror`（`foundation_host_plain_g++`），Clang run.sh 轮用 `clang++ -O2 -Wall -Wextra -Werror`（`foundation_host_plain_clang++`），两者均 PASS。
- **ASan + UBSan + LeakSanitizer**：每轮**同时**编译运行两份独立 sanitizer 宿主测试——`clang++ -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer`（配套 C 文件也用 `clang` 同样 ASan 编译）和 `g++` 同参数（配套 C 文件用 `gcc` 同样 ASan 编译）。运行环境 `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1`、`UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`。
  - 两份 ASan/UBSan 及两份普通宿主测试输出完全一致的真实指标：`FOUNDATION_HOST_PASS checks=104049 failures=0 alloc=80009 free=80009`（即 **104049 次 HCHECK 断言、0 失败、80009 次实例分配 == 80009 次实例释放**，LSan 零泄漏、UBSan 零报告——stderr 仅有 6 行来自故意传入 NULL 参数测试的预期 `foundation_min:` 警告文字）。
  - 宿主测试链接的是**真实编译**的 21 个 CF 与最小 CG 支撑 C 源文件（`cfarray.c`、`cfdata.c`、`cfdate.c`、`cfdictionary.c`、`cfnumber.c`、`cf_object.c`、`cfstring.c`、`cfstring_find.c`、`cftimezone.c`、`cf_type.c`、`cfurl.c`、`cfuuid.c`、`cgcolor.c`、`coregraphics.c`、`cgpath.c`、`cgaffine.c`、`cggeometry.c`、`cgcontext.c`、`cgcontext_path.c`、`cgcontext_clip.c`、`cgbitmap.c`），**没有任何假成功桩或伪造 CF 对象**；且 `host_test` 用 `class_getMethodImplementation` 等价的 `guest_objc_lookup_normal` 查到 IMP 后直接以精确类型函数指针调用（所有调用签名与 IMP 定义逐项核对，通过 Clang UBSan `-fsanitize=function` 检查）。
  - 宿主测试还对 `c16`/`c8` 两种手工合成 `__cfstring` 布局直接跑了 IMP 消息（覆盖宿主直接调用常量字符串 IMP 的 ASan 路径），对 J 全局计数器验证常量字符串 retain/release/autorelease 零副作用。

---

## 8. 精确合入说明（供主集成者）

交付了三种等价方式（任选其一，都在当前仓库 `compat/` 上实测/干跑通过）：

1. **补丁方式**：`patch -p1 < tests/compat/foundation/integration.patch`
   - 仅改 `compat/Makefile` 与 `compat/bindings.cpp` 两个文件（`--- a/compat/...`、`+++ b/compat/...`），已在 `mktemp` 中用 `patch --dry-run -p1 --fuzz=0` 验证通过。因 `bindings.cpp` 上下文行号可能随其他并发合并漂移，若冲突建议改用方式 2（幂等脚本）。
2. **幂等脚本方式（推荐，抗上下文漂移）**：
   `python3 tests/compat/foundation/apply_integration.py compat tests/compat/foundation`
   （幂等：重复执行不会重复插入 BIND 或 OBJS；先把 `compat/foundation_min.h`、`compat/foundation_min.cpp` 保留在 `compat/` 下即可。）
3. **手工精确片段**：
   - `compat/Makefile` 中把：
     ```make
     $(OUT)/objc_rt.o 
     ```
     替换为（紧挨放在 `objc_rt.o` 后，保证 `.init_array` 在 objc_rt 全局 STL 容器之后初始化）：
     ```make
     $(OUT)/objc_rt.o $(OUT)/foundation_min.o 
     ```
     现有 `$(OUT)/%.o: %.cpp | $(OUT)` 模式规则自动编译 `foundation_min.cpp`（自带 `$(WARN) = -Wall -Wextra`），链接无需新增库。
   - `compat/bindings.cpp` 顶部 `#include "objc_rt.h"` 后加一行：
     ```cpp
     #include "foundation_min.h"
     ```
   - 在 `const Binding bindings[] = { ... };` 数组内加入 `tests/compat/foundation/bindings.txt` 中全部 **24 行**（去掉缩进或保留均可，行格式为 `BIND("安装名", "Mach-O符号", 表达式),`）：
     ```cpp
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSObject", guest_fd_cls_NSObject),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSString", guest_fd_cls_NSString),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSArray", guest_fd_cls_NSArray),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSMutableArray", guest_fd_cls_NSMutableArray),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSDictionary", guest_fd_cls_NSDictionary),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSMutableDictionary", guest_fd_cls_NSMutableDictionary),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSNumber", guest_fd_cls_NSNumber),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSData", guest_fd_cls_NSData),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSURL", guest_fd_cls_NSURL),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_CLASS_$_NSAutoreleasePool", guest_fd_cls_NSAutoreleasePool),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSObject", guest_fd_meta_NSObject),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSString", guest_fd_meta_NSString),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSArray", guest_fd_meta_NSArray),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSMutableArray", guest_fd_meta_NSMutableArray),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSDictionary", guest_fd_meta_NSDictionary),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSMutableDictionary", guest_fd_meta_NSMutableDictionary),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSNumber", guest_fd_meta_NSNumber),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSData", guest_fd_meta_NSData),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSURL", guest_fd_meta_NSURL),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_OBJC_METACLASS_$_NSAutoreleasePool", guest_fd_meta_NSAutoreleasePool),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_guest_foundation_get_cf_object", &guest_foundation_get_cf_object),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_guest_foundation_wrap_cf_object", &guest_foundation_wrap_cf_object),
     BIND("/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation", "_guest_foundation_register_classes", &guest_foundation_register_classes),
     BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "___CFConstantStringClassReference", guest_fd_cls_NSConstantString),
     ```
   - **无需修改 `loader.cpp` 或 `objc_rt.cpp`/`objc_rt.h`/`cf*`/`Makefile` 链接库**：J 现有的 `loader.cpp` ObjC hook（`validate_tables_and_tls` 中 `register_images`、`run_initializers` 中 `run_load_methods_for_image`）原样使用。
   - 合入后请用**全新 `OUT` 全量 `make -j2`** 分别构建 GCC/Clang（不要混用旧 `.o` 增量），先跑 `<runner> --exports | awk -F'\t' '{print $1"\t"$2}' | sort | uniq -d`（应为空），再运行 `bash tests/compat/foundation/run.sh <新runner路径>`（`$1` 模式已实测两套 runner 各 38/38 通过）。

## 9. 剩余风险与建议下一步

- **顺序耦合风险（可控）**：`foundation_min.cpp` 的静态自动注册依赖 `objc_rt.cpp` 的全局容器先构造。已在 Makefile 把 `foundation_min.o` 放在 `objc_rt.o` 之后保证；若未来主集成者大幅重排链接对象顺序使 `foundation_min.o` 先于 `objc_rt.o`，需同步调整或改为在 `loader.cpp` hook 首次注册前调 `guest_foundation_register_classes()`（本原型为遵守“不改 loader/objc_rt”未做该 hook）。
- **类符号多库共享一致性**：若未来其他模块（如更完整 D15）也注册同名 `NSObject`/`NSString` 类，J 的 `register_images` 同名冲突策略是“第一个注册优先 `objc_getClass`、打印冲突计数”。由于本模块在宿主 ELF 静态初始化期就先注册，`g_by_name` 中 Foundation 类固定指向本模块的 `Class`；与其他完整 Foundation 实现合入时应二选一，不要并存两套 NSString。
- **下一步扩展优先级**：先补 `NSMutableString`/`CFString` 可变桥接、`wrap_cf_object` 保留可变子类包装（可通过底层 `CFArray` 可变性查询接口扩展）、字典非字符串键支持、数组内容 `isEqual:`/`-indexOfObject:`/`-removeObjectForKey:` 与 fast enumeration，再接 D16（文件/通知/RunLoop）时按 Word 实际需要的 `NSFileManager` 等类逐步扩充，未实现的 Word 强导入继续保持诚实拒绝。
