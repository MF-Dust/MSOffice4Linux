# D14 阶段状态记录（Objective-C 运行时原型）

**当前状态：`部分验证`（自建最小原型已通过计划 D14 原文列出的全部验收子项，但正式前置 D12 未整体通过，且完整运行时必需的协议、ARC、弱引用、ObjC 异常、系统 `NSObject`/`NSString` 桥接等未实现，Office 的 `libobjc` 静态覆盖仅 37/93，不能标记整个 D14 全量通过）。**

## 1. 自建验收结果（J 交付，主集成者已合入并复验）
- 模块：`compat/objc_rt.h`、`compat/objc_rt.cpp`（自包含最小 Apple ABI ObjC 运行时，宿主侧 `ClassInfo` side-table 不改只读 `__DATA_CONST` 类结构、选择子统一 intern 并在 seal 前改写可写 `__objc_selrefs`、汇编 tail-jmp `objc_msgSend` 系列跳板保留全部整数/浮点/栈参数寄存器并支持任意返回类型 ABI）。
- Loader 集成：J 的 `loader-hook.patch` 已合入 `compat/loader.cpp`（在 `seal` 前、页仍可写时收集 `__objc_classlist`/`__objc_catlist`/`__objc_nlcatlist` 并调 `guest_objc::register_images` 注册；`run_initializers` 中对每个镜像在 `__mod_init_func` 之前调 `run_load_methods_for_image`）。两个 hook 符号声明为 `weak`：未链接 `objc_rt.o` 的宿主单元驱动不会断链，含 ObjC 元数据却未链接运行时时显式报错不静默跳过；非执行预检（`allow_execution == false`）不执行类注册与 `+load`。
- 绑定：`/usr/lib/libobjc.A.dylib` **47 条** `BIND`（使 `provides_library` 识别该安装名为内置库）。
- 测试结果：`tests/compat/objc/run.sh`（已接入 `tests/test_compat.sh`）在集成后 GCC 与 Clang runner 上各 **11/11 PASS**（含 `o0` 与 `o1` 两组优化级别的跨库主程序、3 个负例子进程测试、元数据静态布局核对、普通宿主单测与 ASan+UBSan 宿主测试）；全量回归 GCC/Clang 各 **399/399 PASS**。

## 2. 对照计划 D14 验收原文（自建双库夹具实测全部通过，见 `reports/d14/d14-notes.md` §1 详表）
| D14 原文子项 | 自建验证结论与关键证据 |
|---|---|
| 跨库继承、覆盖和分类生效 | 通过：`libB` 的 `SubB : BaseA` 跨库继承与 `OBJC_IVAR_$_` 非脆弱 ivar 偏移正确；`super` 调用与 `_objc_msgSendSuper`/`Super2`（起点差异实测）正确；`__objc_catlist`/`__objc_nlcatlist` 分类新增/覆盖生效，顺序为类本体 → 依赖序分类 → 后应用分类覆盖（用 `1 → 2 → 33` 数值链断言） |
| 不同返回类型按 ABI 取值 | 通过：`int`、指针/`id`/`Class`、`float`/`double`（xmm0）、`long double`（x87 `st(0)` `_fpret`）、16B `{long,long}`（`rax:rdx`）、混合 `{double,long}`（xmm0+rax）、48B 大结构体（sret 隐藏指针）全部精确取值；浮点与 5/7 个整数栈参数全部保留 |
| 向 nil 发消息 | 通过：`nil` 上 int/double/float/id/指针/16B 结构体/fpret 均返回 0（与 Apple ZeroReturn 一致；nil 的 stret 只返回目标地址不清调用者缓冲区，与 `ZeroReturnSTRET` 一致并明确记录边界） |
| 重复注册可诊断 | 通过：同 `Class*` 重复注册幂等并打印 stderr 诊断计数；两个不同 `Class*` 同名类输出冲突诊断、`g_by_name` 保留首个不静默覆盖 |
| 初始加载、`+load` 时序 | 通过：逐映像交错顺序精确为 `[A类load, A分类load, A构造器, B类load, B分类load, B构造器, 主分类load, 主构造器]`（事件序列 `[100,101,1000,200,201,2000,301,3000]`），与 dyld `notifySingle(dependents_initialized)` 在 `doInitialization` 之前的源码依据一致（`ImageLoader.cpp:1662` vs `1665`、`dyld2.cpp:1284`） |
| `+initialize` 时序 | 通过：首次向子类发消息先父后子各一次，不重复继承触发；宿主 8 线程并发首次查找同目标无死锁且 IMP 仅执行一次 |
| 嵌套池与对象销毁次数断言 | 通过：MRC `retain/release/autorelease`、C API 与嵌套 pool：内层 pop 只释放内层，外层池后对象存活，`dealloc` 总次数与分配总次数精确相等（`alloc_total == free_total`），宿主 ASan/UBSan/LSan 零泄漏零 UAF |
| 未知类或不支持 ABI 不得静默返回伪对象 | 通过：未注册类查询返回 `NULL`；未实现 selector、未注册 `isa`、`_objc_getRequiredClass` 不存在类三个负例子进程均快速 `SIGABRT`（rc=134）并输出精确 stderr 诊断，不返回伪对象/假 IMP |

## 3. 为什么不把 D14 标记为整体“通过”
1. **前置依赖未闭合**：计划 D14 前置为 D12 与 D9.5；D9.5 已完成，但 **D12 异常展开与 C++ ABI 仍为部分验证/阻塞**。按方案 3.1/10.4，前置未满足时本阶段只记 `部分验证`（或自建验收子项证据）。
2. **运行时特性范围是原型子集**（全部未绑定假实现，保持显式失败或强导入缺失）：
   - **协议（Protocols）**：未注册 `__objc_protolist`，未导出 `objc_getProtocol` 等协议 API；
   - **ARC 与弱引用**：未绑定 `objc_storeStrong`/`objc_retainAutoreleasedReturnValue` 等 ARC 专用入口、`objc_loadWeak`/`objc_storeWeak` 等弱引用入口；未验证 `-fobjc-arc` 类；
   - **Objective-C 异常**：`@try/@catch/@finally/@throw`、`objc_exception_throw`、`___objc_personality_v0` 未实现；
   - **Block 捕获 ObjC 对象 / `imp_implementationWithBlock`**：未实现（D11 的 C Blocks 已验证，但与 ObjC 对象所有权未联测）；
   - **系统 `NSObject` 与 `NSString` 字面量桥接**：原型使用自建根类 `Root`，未导出 `__OBJC_CLASS_$_NSObject`，`___CFConstantStringClassReference` 未绑定（`@"..."` 字面量未桥接到 CFString——代理 N 正在基于本运行时做 Foundation 桥接攻关，结果另报）；
   - **其他边界**：tagged pointer / non-pointer `isa` 不解码；动态 `objc_allocateClassPair`/`class_addMethod`/`method_exchangeImplementations` 未实现；关联对象、`@synchronized`、`_objc_getProperty` 等未实现；`dlopen` 动态加载新 ObjC 映像不支持；`small/relative` 方法列表代码分支存在但 Clang 23 默认未生成未实测；`RO_HAS_CXX_STRUCTORS` 的 C++ ivar 构造未自动调用；`doesNotRecognizeSelector:` 消息转发未实现（直接明确 `abort`）。
3. **与真实 Office 的距离**：D5 `libobjc.A.dylib` 93 个 Word 强导入中本原型静态命中 **37/93**（`历史静态推断`），且 Office 二进制使用真实 `NSObject`/`Foundation`、ARC/弱引用/协议/分类方法缓存行为等，未验证。真实 Office 未授权未执行。
