# D17 阶段状态记录（CoreFoundation 补齐与显式 CF/NS 桥接）

**当前状态：`部分验证`（CF 核心集合通过 Q、R 模块新增了 PropertyList XML 读写、CharacterSet、URL 百分号编解码、RunLoop 与本地通知等经过行为测试的接口；NS↔CF 采用显式桥接函数而非无条件指针强转并通过自建桥接测试；但 CF 强导入仍缺 387 个/Word 596 中（当前命中 209/596），桥接也不是完整 toll-free 指针等价，不标记 D17 全量通过）。**

## 1. 本轮新增的 CF 补齐（已合入并通过）
1. **Q 模块（`compat/cf_extra.h`、`compat/cf_extra.cpp`，17 条 CoreFoundation 绑定）**：
   - 全部 17 个绑定符号都有来宾行为测试，其中 **16 个**精确命中 Word 当前未绑定的 CoreFoundation 强导入（`_CFCharacterSetGetTypeID` 不在 Word 导入列表中，仅为类型一致性接口提供）：
     - **URL 百分号编码/解码与构造**：`CFURLCreateStringByAddingPercentEscapes`、`CFURLCreateStringByReplacingPercentEscapesUsingEncoding`、`CFURLCreateWithBytes` 等（含中文、空格、保留字符与代理对 UTF-8 字节编码与往返测试）；
     - **CFCharacterSet**：类型 ID、由字符串创建集合、反转集合、预定义集合（经 ICU Unicode 属性构建区间）、成员判定与 `CFStringFindCharacterFromSet`；
     - **XML PropertyList**：内存 XML plist 解析与生成（`CFPropertyListCreateWithData`/`CreateFromXMLData`/`CreateXMLData`/`CreateData`/`IsValid` 等实际绑定清单见 `tests/compat/cfextra/bindings.txt` 与 `reports/cf/cf-extra-notes.md`）。拒绝 `<!ENTITY` 外部实体声明与外部加载（实测 `external_entity_loads=0`），支持嵌套 dict/array、字符串、整数、浮点、布尔、base64 data、日期往返，错误输入干净返回 NULL。
   - 宿主内存检查 `tests/compat/cfextra/run_host_asan.sh`：GCC 与 Clang 下各 `HOST_STRESS_OK iterations=600 external_entity_loads=0`，`PASS cfextra_host_asan`（ASan+UBSan+LSan 零泄漏零报告）。
2. **R 模块（CFRunLoop 与本地通知，54 条绑定）**：见 `reports/d16/D16-STATUS.md`，对应大量 `CFRunLoop*`/`CFNotificationCenter*`/`CFRunLoopTimer*` 强导入（Host ASan 与 TSan 均通过）。
3. **N 模块的 CF 桥接口与常量字符串**：`___CFConstantStringClassReference`（CoreFoundation 安装名）已绑定并测试 `@"..."` 字面量桥接；桥接辅助函数 `_guest_foundation_get_cf_object` 与 `_guest_foundation_wrap_cf_object`（放在 Foundation 安装名下导出）。

## 2. CF↔NS 桥接规则（遵守“禁止无条件指针强转”）
- **显式转换，禁止裸强转**：ObjC wrapper 实例与底层 CF 对象内存布局不同（wrapper 持有 `cf_obj` 槽与自定义 CF 集合 callbacks）。向 CF C 函数传递 NS 对象必须先调用 `guest_foundation_get_cf_object(obj)`（获得 `CFRetain` 后的底层 CF 对象，调用者持有并在用后 `CFRelease`）；由 CF 转 NS 用 `guest_foundation_wrap_cf_object(cf)`（按 CF 类型选择对应 NS wrapper 类）。
- 正向再反向（`CF → NS → CF`）与反向再正向（`NS → CF → NS`）在本模块支持的类型子集（CFString/CFArray/CFDictionary/CFNumber/CFBoolean/CFData/CFURL）上通过了 `foundation_cf_bridge_identity` 用例（值与内容一致性核对）。
- 交叉持有与生命周期：自定义集合 callbacks 调用 wrapper 的 retain/release，保证交叉持有释放不重复释放也不提前释放；宿主 ASan/LSan 测试零泄漏零 UAF（`PASS foundation_host_asan_ubsan_gcc`、`PASS foundation_host_asan_ubsan_clang` 已并入正式回归）。

## 3. 未支持边界（诚实记录）
- **非完全 toll-free 指针等价**：`@"..."` 字面量地址直接当 `CFStringRef` 传给现有 `CFStringGetLength` 不会被 `cf_lookup` 识别（返回 0 而非正确值），必须桥接或走 ObjC 消息；这与 macOS 任意指针直接混用不等价，已在报告公开声明而不把测试伪装成纯强转通过。
- **可变性桥接缺口**：`wrap_cf_object` 将可变 CFArray/Dictionary 包装为静态 `NSArray`/`NSDictionary` 外壳，对包装层发可变方法会诊断拒绝；CFSet/CFDate/CFTimeZone/CFUUID/CFAttributedString 等类型未桥接。
- **大量 CF 接口仍缺**：Word 的 CoreFoundation 强导入当前静态命中 **209/596**（基线 156 → 209），仍缺 **387** 个（`历史静态推断`），主要包括大量 RunLoop 高级项、Stream（`CFReadStream`/`CFWriteStream`）、`CFBundle*`、`CFDateFormatter`/`CFNumberFormatter`、`CFCalendar`/`CFLocale`/`CFTimeZone` 扩展、字符串可变接口（`CFStringAppend`/`Delete`/`Replace` 等可变字符串 API 未绑）与更多 URL 资源属性接口。未实现项一律未绑定，不返回假对象/假成功。
- 结果：D17 记 `部分验证`。48 个系统安装名逐项状态见 `reports/d9/D5-METADATA-DELTA.md` 与 `reports/PROGRESS.md`。
