# D15 阶段状态记录（Foundation 基础对象最小桥接原型）

**当前状态：`部分验证`（自建最小桥接原型通过计划 D15 原文验收子项与多库传递/生命周期/越界测试，但类与方法面有限，Word 的 Foundation 强导入在 `Foundation` 安装名下仅 4/189 命中，且前置 D14 未整体通过，不标记 D15 全量通过）。**

## 1. 交付与实测
- 模块：`compat/foundation_min.h`、`compat/foundation_min.cpp`；基于 J 的 ObjC 运行时（`objc_rt`）与现有独立 CoreFoundation（CFString/CFArray/CFDictionary/CFNumber/CFData/CFURL）构建 **11 个合成 Apple ABI 类**：公开 10 个类 `NSObject`、`NSString`、`NSArray`、`NSMutableArray`、`NSDictionary`、`NSMutableDictionary`、`NSNumber`、`NSData`、`NSURL`、`NSAutoreleasePool`，另加常量字符串类 `__NSCFConstantString`（供 `@"..."` 字面量 `isa` 使用）。
- 绑定 24 条 `BIND`：
  - 23 条在 `/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation`（20 个 `_OBJC_CLASS_$_*`/`_OBJC_METACLASS_$_*` 类/元类符号 + 3 个显式 CF 桥接辅助函数 `_guest_foundation_get_cf_object`、`_guest_foundation_wrap_cf_object`、`_guest_foundation_register_classes`）；`Foundation` 安装名因此被 `provides_library` 认可。
  - 1 条在 CoreFoundation 安装名：`___CFConstantStringClassReference`（指向常量字符串类的 `class_t` 地址，使 `__cfstring.isa` 正确指向类）。
  - 主集成者另在 `/usr/lib/libobjc.A.dylib` 安装名下补绑 `_OBJC_CLASS_$_NSObject` 与 `_OBJC_METACLASS_$_NSObject` 指向**同一个** `NSObject` class/metaclass 地址（与 Foundation ordinal 共享同一类对象身份，符合真实 ObjC 运行时单类语义；使 Word 从 `libobjc` 的这 2 个强导入也真实命中，`libobjc` 静态命中由 37/93 升至 **39/93**）。
- 类注册时序修复（主集成者实施并验证）：
  - N 原实现用 `FdAutoRegister` 全局 C++ 静态构造函数依赖 `foundation_min.o` 排在 `objc_rt.o` 后初始化。主集成者全模块 ASan/UBSan 测试按字母序链接 `.o` 时触发 `std::unordered_set` 尚未构造的除零 UB（`bucket_count=0`）。
  - 修复：**移除 `FdAutoRegister` 的 `.init_array` 自启动**，改由 `loader.cpp` 在 `validate_tables_and_tls(allow_execution=true)` 中通过弱符号钩子 `guest_foundation_register_classes` 调用——此时所有宿主 C++ 静态构造已完成，且**在来宾 ObjC 类 `register_images` 之前**注册 Foundation 类（来宾子类可继承 `NSObject`）；N 的 `host_test.cpp` 亦在 `main` 开头显式调用。函数内部有互斥锁保护且幂等。
  - 验证：按字母序链接 `.o` 的全模块 ASan+UBSan+LSan 测试全部通过（0 UB、0 泄漏），`foundation` 套件在正式 GCC/Clang runner 各 **38/38 PASS**，全量回归 **507/507**（GCC/Clang）通过。
- 详细设计与逐项证据见 `reports/d15/d15-notes.md`（其中 §2.6/§9 描述的 `.init_array` 顺序问题已由上述 loader 弱钩子方案根治）。

## 2. 对照计划 D15 原文验收（自建对象范围内全部通过，见 `d15-notes.md` §1）
- **中文、组合字符、代理对和空数据**：`@"方案 C：中文与 Office 2016"` `length == 20`（UTF-16 码元）与 `characterAtIndex:` 码元精确；`@"e\u0301"` `length == 2`；emoji 代理对 UTF-16 长度为 2、拆高低代理码元正确；空串/空 data 行为确定。
- **容器键复制与值持有、释放顺序可观测**：自定义 `CFDictionary`/`CFArray` callbacks（不用 CF 默认的 `CFRetain` 回调去作用于 ObjC wrapper，而是调 wrapper 的 retain/release/copy 逻辑）确保容器持有对象生命周期；外部释放 key/value 后字典仍能取出，容器释放后对象才销毁，`dealloc` 次数精确。
- **越界与非法参数不导致任意内存访问**：数组下标越界、字符串越界、NULL UTF8 参数等显式安全拒绝（返回 `nil` 或带固定诊断的主动 `abort`，子进程负例测试 `foundation_neg_array_oob`/`neg_char_oob`/`invalid_args` 验证，无野指针访问）。
- **跨库对象传递**：库 A 创建、库 B 处理、主程序读取并释放 `NSString`/容器对象，`foundation_cross_library_objects` 等用例通过；与 J 的 D14 测试同 runner 共存无冲突（J 的 `objc` 11/11 在集成回归中同步通过）。

## 3. 未实现与边界（明确清单，不伪造）
- **显式 CF 桥接而非强转 toll-free**：wrapper 不是裸 CF 对象，不可直接喂给 CFString/CFArray API；须用 `guest_foundation_get_cf_object`（返回 `CFRetain` 后的底层 CF 对象，调用者负责 `CFRelease`）/`guest_foundation_wrap_cf_object` 或 `-cfObject`。`@"..."` 字面量对象同理不能直接把地址当 `CFStringRef` 调 CF C 函数（须桥接或走 ObjC 消息）。
- **`wrap_cf_object` 可变静态类型限制**：反向把可变 `CFArray`/`CFDictionary` 包装成 NS 对象时外层静态类仍是 `NSArray`/`NSDictionary`，对其发 `addObject:`/`setObject:forKey:` 会因选择子不存在而诊断中止；可变性完整一致仅在本模块可变类直接创建的对象上成立。`wrap_cf_object` 支持 CFString/Array/Dictionary/Number/Boolean/Data/URL；不支持 CFSet、CFDate、CFTimeZone、CFUUID、CFAttributedString 等。
- **类与方法范围**：无 `NSError`（未做）、`NSMutableString`、`NSSet`、`NSPredicate`、日期/日历/格式化器/KVC/KVO/`NSCopying` 协议化、`NSException`；无协议、ARC、弱引用、ObjC 异常。字典 key 仅支持 NSString；容器内容 `isEqual:` 未做深比较（`NSArray`/`NSDictionary` 两不同容器指针 `isEqual:` 返回 NO）；无 fast enumeration、格式化 `stringWithFormat:`、`-allKeys`/`-removeObjectForKey:`/`-objectEnumerator` 等便捷 API（遍历用 `count` + `objectAtIndex:`）。重复 `-init` 对数组/字典会替换空容器（按正常单次 `init` 使用）。ASCII `cStringUsingEncoding:` 不做有损替换（非 ASCII 返回 NULL）。
- **D5 Word 强导入覆盖（`历史静态推断`）**：
  - `Foundation` 安装名下 189 个强导入：本模块精确命中 **4/189**（`_OBJC_CLASS_$_NSAutoreleasePool`、`_OBJC_CLASS_$_NSNumber`、`_OBJC_CLASS_$_NSString`、`_OBJC_METACLASS_$_NSString`），其余 **185** 个未覆盖（含 90 个 C 函数/数据如 `_NSLog`、`_NSClassFromString` 等未绑定，未提供假桩）。
  - Word 另有部分 `_OBJC_CLASS_$_NS*` 类导入的 ordinal 指向 **CoreFoundation** 或 `libobjc`（本模块除 `NSObject` 已在 libobjc 同地址补绑与 `___CFConstantStringClassReference` 在 CF 外，未把 NSArray 等类对象绑到 CoreFoundation ordinal——避免让未验证的 CF 裸对象与 NS wrapper 混用导致布局错读）。
  - `Foundation` 已进 `provides_library`，真实 Word 加载若走到它会在未覆盖强导入处以 `missing_import` 显式拒绝，绝不静默给假对象。真实 Office 未执行、未授权。
