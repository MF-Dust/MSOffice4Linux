# cf_extra（Q 模块）实现、测试与合入说明

## 1. 交付概览

- 新增 2 个实现文件：`compat/cf_extra.h`、`compat/cf_extra.cpp`（C++17，所有导出函数位于 `namespace cf_extra` 内并声明为 `extern "C"`，宿主 ELF 符号无 C++ 名字修饰，`BIND` 使用 `&cf_extra::...`）。
- 未修改仓库 `compat/Makefile`、`compat/bindings.cpp`、`compat/cf_internal.h`、`compat/cf*.c`、`compat/include/*`、根 `tests/compat/CoreFoundation.tbd` 或 `tests/test_compat.sh`（合入片段见第 7 节）。
- **绑定 17 个符号，全部 17 个有行为测试，其中精确命中 Word 当前缺失的 CoreFoundation 强导入 K = 16 个**（第 5 节给出精确计算口径；唯一不命中项 `_CFCharacterSetGetTypeID` 不在 D5 `Word.json` 的 `system_imports` 中，为测试 `CFGetTypeID` 一致性及运行时类型判别而实现）。无任何 `OBJC_CLASS_$_` 符号。

## 2. SDK 原型与常量来源

SDK 头根目录（本地只读参考）：
`upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/System/Library/Frameworks/CoreFoundation.framework/Headers/`

辅助语义参考（上游开源 CF 只读参考）：
- `upstream/darling/src/external/corefoundation/CFURL.c`（`sURLValidCharacters` VALID 表、`CFURLCreateStringByReplacingPercentEscapesUsingEncoding`、`CFURLCreateStringByAddingPercentEscapes`）
- `upstream/darling/src/external/corefoundation/CFString.c`（`CFStringFindCharacterFromSet` 代理对与 `result` 处理）
- `upstream/darling/src/external/corefoundation/CFPropertyList.c`（`CFPropertyListIsValid` 各 format 的对象类型规则、循环容器拒绝）

| 接口 | SDK 头文件与原型要点 | 本模块实现 |
|---|---|---|
| `CFURLCreateStringByAddingPercentEscapes` | `CFURL.h:408`：`CFStringRef (allocator, originalString, charactersToLeaveUnescaped, legalURLCharactersToBeEscaped, encoding)` | 有，已绑已测 |
| `CFURLCreateStringByReplacingPercentEscapesUsingEncoding` | `CFURL.h:393`：`CFStringRef (allocator, origString, charsToLeaveEscaped, encoding)` | 有，已绑已测 |
| `CFURLCreateStringByReplacingPercentEscapes` | `CFURL.h:389`（3 参数 UTF-8 版）：`CFStringRef (allocator, originalString, charactersToLeaveEscaped)` | 有，已绑已测 |
| `CFURLCreateWithBytes` | `CFURL.h:54`：`CFURLRef (allocator, const UInt8 *URLBytes, CFIndex length, CFStringEncoding encoding, CFURLRef baseURL)` | 有，已绑已测 |
| `CFURLCopyStrictPath` | `CFURL.h:216`：`CFStringRef (CFURLRef anURL, Boolean *isAbsolute)`（注意第二参数是 `isAbsolute` 输出指针，不是 `hasDirectory`） | 有，已绑已测 |
| `CFCharacterSetGetTypeID` | `CFCharacterSet.h:85`：`CFTypeID (void)` | 有，已绑已测 |
| `CFCharacterSetCreateWithCharactersInString` | `CFCharacterSet.h:134` | 有，已绑已测 |
| `CFCharacterSetIsCharacterMember` | `CFCharacterSet.h:257`：`(CFCharacterSetRef, UniChar)` | 有，已绑已测 |
| `CFCharacterSetIsLongCharacterMember` | `CFCharacterSet.h:268`：`(CFCharacterSetRef, UTF32Char)`，`UTF32Char` 见 `CFBase.h:115` 为 `UInt32` | 有，已绑已测 |
| `CFCharacterSetCreateInvertedSet` | `CFCharacterSet.h:177` | 有，已绑已测 |
| `CFCharacterSetGetPredefined` | `CFCharacterSet.h:98`，枚举 `CFCharacterSetPredefinedSet` 在 `CFCharacterSet.h:62-78`（注意 `kCFCharacterSetControl=1`，**`kCFCharacterSetWhitespace=2` 而非 0**，`WhitespaceAndNewline=3, DecimalDigit=4, Letter=5, LowercaseLetter=6, UppercaseLetter=7, NonBase=8, Decomposable=9, AlphaNumeric=10, Punctuation=11, Illegal=12, CapitalizedLetter=13, Symbol=14, Newline=15`） | 有，已绑已测 |
| `CFStringFindCharacterFromSet` | `CFString.h:524`：`(CFStringRef, CFCharacterSetRef, CFRange rangeToSearch, CFStringCompareFlags searchOptions, CFRange *result)`；头注释明确 options 为 `kCFCompareBackwards`(4)/`kCFCompareAnchored`(8) | 有，已绑已测 |
| `CFPropertyListCreateWithData` | `CFPropertyList.h:132`：`(allocator, CFDataRef, CFOptionFlags options, CFPropertyListFormat *format, CFErrorRef *error)` | 有，已绑已测 |
| `CFPropertyListCreateFromXMLData` | `CFPropertyList.h:44`：`(allocator, CFDataRef, CFOptionFlags mutabilityOption, CFStringRef *errorString)`（注意第 4 参数是 `CFStringRef *errorString`，不是 `CFErrorRef *`） | 有，已绑已测 |
| `CFPropertyListCreateXMLData` | `CFPropertyList.h:59`：`(allocator, propertyList)` | 有，已绑已测 |
| `CFPropertyListCreateData` | `CFPropertyList.h:149`：`(allocator, propertyList, CFPropertyListFormat format, CFOptionFlags options, CFErrorRef *error)` | 有，已绑已测 |
| `CFPropertyListIsValid` | `CFPropertyList.h:84`：`(CFPropertyListRef, CFPropertyListFormat format)`；常量 `kCFPropertyListOpenStepFormat=1, kCFPropertyListXMLFormat_v1_0=100, kCFPropertyListBinaryFormat_v1_0=200`（`CFPropertyList.h:72-76`），`kCFPropertyListImmutable=0, MutableContainers=1<<0, MutableContainersAndLeaves=1<<1`（`CFPropertyList.h:25-29`） | 有，已绑已测 |

`cf_extra.h` 自带上述 `CFPropertyListRef`/`CFErrorRef`/`CFCharacterSetRef`/`UTF32Char` typedef 与枚举定义（带 `CF_EXTRA_SUPPLEMENT_TYPES` 防重定义宏），不依赖也不修改公共 `CoreFoundation.h`。

## 3. 语义约定、边界与自定义类型方案

### 3.1 URL 百分号编码与解码

- **AddingPercentEscapes**：默认合法字符表采用上游 `sURLValidCharacters` 中 `VALID` 位集合，即 `[A-Za-z0-9]` 加上 `!$&'()*+,-./:;=?@_~`。空格、`%`、`#`、`"`、`<`、`>`、`[`、`]`、控制字符和非 ASCII 码点默认转义；因此裸 `%` 会被转成 `%25`（不会保留原字符串中的转义序列，与上游一致）。
  - `charactersToLeaveUnescaped` 对非法字符优先豁免；`legalURLCharactersToBeEscaped` 把本合法的字符强制转义（上游分支优先级：先判非法再用 LeaveUnescaped 豁免，否则判 legalURLCharactersToBeEscaped）。
  - 默认合法字符之外的 Unicode 字符按 `encoding` 转成字节后输出大写 `%XX`：UTF-8 下高代理+低代理合并为一个码点编码成 4 字节（测试 `"😀"` 精确得到 `%F0%9F%98%80`）。支持 `kCFStringEncodingUTF8`、`ASCII`、`ISOLatin1`、`MacRoman`、`UTF16`/`UTF16LE`/`UTF16BE`（经现有 `CFStringGetBytes`，`lossByte=0` 无损失转换）。UTF-8 下孤立代理或窄编码下不可映射字符返回 `NULL`（文档化失败，不输出半截乱码）。空字符串返回空 `CFString`。可选集合参数若为非字符串句柄返回 `NULL`。
- **ReplacingPercentEscapesUsingEncoding**：
  - `charsToLeaveEscaped == NULL`：按 SDK 头注释“no percent-escapes be replaced”返回原串拷贝（不校验 `%` 是否成对）。
  - `charsToLeaveEscaped` 为空串：全部解码；非空时解码后的码点若出现在 `charsToLeaveEscaped` 中，则重新以**大写** `%XX` 输出转义形式。
  - UTF-8 解码使用本文件内严格 RFC 3629 校验（拒绝过长编码、`%C0%80`、`%FF`、UTF-8 编码的代理 `%ED%A0%80`、超出 `0x10FFFF`、截断的多字节序列），并避免 `CFStringCreateWithBytes` 的 BOM 剥离副作用（`%EF%BB%BF` 正确还原为 U+FEFF）。
  - **非法 `%` 序列（孤立 `%`、`%2`、非 hex `%GG`）以及无效 UTF-8 转义序列均返回 `NULL`**——与 SDK `CFURL.h` 注释“Returns NULL on failure (if an invalid percent-escape sequence is encountered)”及上游实现一致。非 UTF-8 编码按连续 `%XX` 字节段调用 `CFStringCreateWithBytes` 解码，失败返回 `NULL`。
- **`CFURLCreateWithBytes`**：用 `CFStringCreateWithBytes(..., encoding, false)` 转 `CFString`，调用现有已实现的 `CFURLCreateWithString(allocator, str, baseURL)`，随后 `CFRelease` 中间串。因此它继承仓库 `cfurl.c` 的 URL 语法边界（仅接受 `file:` 本地 URL 或带 base 的相对引用；字符串中的原始字节必须是合法的 URL 语法，`?`/`#` 会被 `cfurl.c` 的 `parse_path` 拒绝）。测试覆盖带 base 的相对字节 URL `"sub/a%20b.txt"` 解析成绝对文件系统路径 `"/tmp/base/sub/a b.txt"`，以及绝对 `file:///tmp/a%20b`。
- **`CFURLCopyStrictPath`**：基于现有 `CFURLCopyPath`（保留 `%20` 百分号转义，不去 query 的极端情况下防御性截断 `?`/`#`），返回去掉前导 `/` 的严格路径，并通过 `Boolean *isAbsolute` 返回是否以 `/` 开头（`isAbsolute` 可为 NULL）。若 `CFURLCopyPath` 为 NULL 或长度为 0 返回 NULL 且 `*isAbsolute=false`；对 `file:///`（path 为 `"/"`）返回空串 `""` 且 `isAbsolute=true`。非法 URL 句柄返回 NULL 并置 `*isAbsolute=false`。
- **未绑定的 URL 组件接口（宁缺毋滥）**：`CFURLCopyHostName`/`CFURLCopyQueryString`/`CFURLCopyResourceSpecifier` 未绑定。原因：根 `compat/cfurl.c` 当前只能构造 `file:///...`（或 `localhost`）和相对本地引用，不能构造带非空远端 host 或 `?query`/`#fragment` 的 `CFURLRef`；在本仓库内这三个接口的正向非平凡结果无法通过公开构造器产生和测试，只有负向 NULL 测试，按“未做扎实行为测试不绑”原则不绑，而不是用猜的结果充数。

### 3.2 CFCharacterSet 自定义 CF 对象

- **自定义 kind 值**：选用 `(enum cf_kind)29`，而不是 9001。原因：`cf_internal.h` 的 `enum cf_kind` 已命名值是 `0..28`（`CG_LAYER=28`），Clang C++ 认定其有效枚举值域为 `[0,31]`；`9001` 超出该域，Clang 拒绝作为 `constexpr` 初始化且运行时触发 UBSan `-fsanitize=enum` 风险。`29` 未被任何已命名枚举占用、在合法枚举值域内，`cf_object.c` 的 `cf_lookup`/`cf_release`/`CFGetTypeID` 只做整数比较和存储，因此完全兼容。`CFCharacterSetGetTypeID()` 返回 `(CFTypeID)29`，与 `CFGetTypeID(set)` 一致（已有来宾断言验证）。`CFRetain`/`CFRelease`/`CFGetRetainCount` 正常工作；`CFEqual`/`CFHash` 对该 kind 走上游 `default`（identity 相等与指针 hash），本模块测试均通过成员查询验证集合相等性而不依赖 `CFEqual`。
- 对象内存经 `CFAllocatorAllocate` 分配（与 `cf_release` 内的 `free(obj)` 匹配），区间 `std::vector` 由 `finalize` 释放；区间排序、去重并合并相邻值。`CFCharacterSetCreateWithCharactersInString` 把高代理+低代理合并为补充平面码点，孤立代理按原 16 位值存入。
- 预定义集用 ICU `u_charType`/`U_GET_GC_MASK`（NFD `unorm2_getDecomposition` 用于 `Decomposable=9`）扫描 `0..0x10FFFF` 一次生成静态区间表，互斥锁保护一次性惰性初始化。缓存实例额外持有 1 次引用以贯穿进程生命周期（静态根可达，LSan 不报泄漏）；测试确认返回同一指针且释放调用者引用后仍可用。支持 1–11、13–15；`kCFCharacterSetIllegal`(12) 返回 `NULL`（明确不支持，不猜规则）。
- 无效或伪造句柄（`NULL`、`(CFCharacterSetRef)0x12345`）经 `cf_lookup` 地址桶比较安全返回 `NULL`，成员查询返回 `false`、反转集返回 `NULL`，不解引用未知地址。
- **`CFStringFindCharacterFromSet`**：正确合并代理对并把 `result.length` 写成 UTF-16 码元数（emoji 为 2，BMP 为 1），`result.location` 为起始 UTF-16 下标。支持 `kCFCompareBackwards` 与 `kCFCompareAnchored`（向前 anchored 只查 `location` 处码点，向后 anchored 只查区间末尾处码点/代理对），拒绝其他未支持 flag 位、负 range、越界 range、空 range。未命中返回 `false` 且**不修改 `*result`**（与仓库 `CFStringFindWithOptions` 及上游 `CFString.c` 一致，已用 `{777,888}` 哨兵值测试）。

### 3.3 XML PropertyList

- 返回的全部是现有标准 CF 对象（`CFDictionary`/`CFArray`/`CFString`/`CFNumber`/`CFBoolean`/`CFData`/`CFDate`），无伪造类型。
- **错误指针策略**：
  - `CreateWithData` 和 `CreateData` 的 `error` 是 `CFErrorRef *`：本模块不构造 CFError 对象，凡传入非 NULL `error` 指针一律写入 `*error = NULL`（绝不写垃圾或非 CF 对象地址，也绝不在成功时残留调用者哨兵值）。测试用 `0x5555`/`0x999` 哨兵验证写后确为 NULL。
  - `CreateFromXMLData` 第 4 参数按 SDK 是 `CFStringRef *errorString`：成功时写 `NULL`；失败时创建**真实 CFString** 错误描述（调用者 `CFRelease`，测试验证 `CFGetTypeID(errstr) == CFStringGetTypeID()`），绝不伪造指针。
- **读取支持**：`CFPropertyListCreateWithData` 与 `CFPropertyListCreateFromXMLData` 均只支持 XML plist（`format` 成功时写 `kCFPropertyListXMLFormat_v1_0`，失败时不改 `format`），要求 `<plist version="1.0">` 根且内部恰好 1 个顶层值（有且仅允许标准无命名空间元素）。支持元素：`<dict>`、`<array>`、`<string>`、`<integer>`（十进制严格语法，拒绝溢出与尾随垃圾）、`<real>`（十进制浮点语法 `[+-]?(\d+(\.\d*)?|\.\d+)([eE][+-]?\d+)?`，拒绝 hex/nan/inf 与非有限值）、`<true/>`/`<false/>`（不允许子内容）、`<data>`（自写严格 base64，忽略空白，校验长度 4 倍数、padding 位置和末尾未用位必须为 0，非法返回 NULL）、`<date>`（ISO-8601 `YYYY-MM-DDTHH:MM:SS`，支持 `.fraction` 小数秒和 `Z` 或 `±HH:MM` 偏移，`timegm` 后回验年月日时分秒字段拒绝 `2024-02-30` 这类自动进位日期）。
- **字典键查找**：使用 `kCFTypeDictionaryKeyCallBacks`/`kCFTypeDictionaryValueCallBacks`（内部 `CFEqual`/`CFHash` 按内容匹配字符串）。测试用不同指针的 `"名称"` 字符串查询 `CFDictionaryGetValue` 确认按内容命中。
- **可变性映射**：注意 `kCFPropertyListMutableContainersAndLeaves = 2`（独立位，不是 3）。因此容器可变性按 `options != kCFPropertyListImmutable` 判定（options 1 和 2 都产生可变 `CFMutableDictionary`/`CFMutableArray`；options 0 用 `CFDictionaryCreateCopy`/`CFArrayCreateCopy` 生成不可变容器）。`AndLeaves` 下 `<data>` 叶子创建为可增长 `CFDataCreateMutable(alloc, 0)`（注意仓库 `CFDataCreateMutable` 非 0 capacity 是 FIXED 模式，传 0 才是 GROWABLE——已由行为测试发现并修正）；字符串叶子保持不可变（仓库没有 `CFMutableString` 实现），number/date/bool 本身不可变。`options` 含其他位返回 NULL。
- **限制与安全边界**：
  - 输入上限 64 MiB，嵌套深度上限 100 层（超过干净返回 NULL，已测 120 层 `<array>`）；输入含 NUL 字节直接拒绝；拒绝含 `<!ENTITY`（ASCII 大小写不敏感预扫描）的输入，并拒绝 `doc->intSubset->children` 非空的内部 DTD 声明。因此自己的输出可以带标准单行 Apple DOCTYPE 头（`<!DOCTYPE plist PUBLIC ...>`，无内部子集）直接往返解析，同时任何实体定义都无法进入解析器。
  - `xmlReadMemory(bytes, size, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING)`：**URL 参数传 NULL**（不给相对外部引用基准路径），不传 `DTDLOAD`、`NOENT`、`DTDATTR` 或 `HUGE`。字符串文本只接受 `XML_TEXT_NODE`/`XML_CDATA_SECTION_NODE` 子节点（拒绝 `XML_ENTITY_REF_NODE` 和嵌套元素）；`dict`/`array`/`plist` 中只允许空白文本、注释和 PI 作间隔。全部临时 CF 对象和 `xmlDocPtr`/`xmlChar*` 用 RAII 管理，所有失败分支零泄漏释放。`CFData` 句柄参数用 `cf_lookup(..., CF_DATA, false)` 校验，传 `CFString` 冒充 `CFData` 返回 NULL。
  - 宿主测试 `main` 安装了计数型拒绝外部实体 loader（`xmlSetExternalEntityLoader`）：600 次循环加外部 `DOCTYPE SYSTEM "file:///etc/passwd"` 测试后 **`external_entity_load_calls == 0`**，证明外部 DTD/实体从未触发文件或网络加载。来宾进程中另有 G 在 `common_libs` 安装的进程级拒绝 loader 作为第二道防线。
- **写出**：只支持 `kCFPropertyListXMLFormat_v1_0`；OpenStep(1) 和 Binary(200) 格式明确返回 NULL（不假称支持二进制/OpenStep 序列化）。输出固定带标准 XML 声明与 Apple DOCTYPE 文本、`%.17g`（C locale `uselocale` 保护）浮点、`PRId64` 整数、UTC `YYYY-MM-DDTHH:MM:SSZ` 日期（按 Unix 秒向下取整到整秒精度，测试用整秒 CFDate 保证 `CFEqual` 完全一致）、连续标准 base64。字符串转义 `& < > "` 并校验 XML 1.0 合法字符：内嵌 NUL、`0x01` 控制字符、孤立代理等一律使 `CreateXMLData`/`CreateData` 返回 NULL，绝不生成非法 XML。非有限 `CFNumber`（如 `kCFNumberNaN`）返回 NULL。
- **`CFPropertyListIsValid`**：接受 format 1/100/200（其他 format 值返回 false）。递归检查顶层及所有嵌套值均为合法 CF 类型、数组值非 NULL、字典键均为 CFString 且键值非 NULL、无循环引用（祖先栈检测循环数组/字典，已测自引用数组并释放清理），深度上限 100。与上游一致：OpenStep format 1 下 `CFBoolean`/`CFNumber`/`CFDate` 不算合法，而 `CFString`/`CFData`/`CFArray`/`CFDictionary`（string key）合法。注意 `IsValid` 校验的是对象图合法性（SDK 定义），不替代表达字符层面的 XML 1.0 合法性检查（后者由序列化器负责）。

## 4. 测试项与真实结果

### 4.1 私有构建

通过 `bash logs/prepare-agent2.sh Q` 建立私有快照 `/home/mf/MSOffice4Linux/logs/agent-Q/compat-src`，拷入 `cf_extra.h/.cpp`、合入 17 行 `BIND` 到私有 `bindings.cpp`，私有 `Makefile` 加 `OBJS += $(OUT)/cf_extra.o`（在 `$(OUT)/macho-run: $(OBJS)` 之前）与 libxml2/ICU cflags。链接行已有 `-lxml2` 和 `$(ICU_LIBS)`。

使用独立 OUT、`-j2` 构建出两套私有 runner（`cf_extra.cpp` 在 GCC 与 Clang 下均无 warning）：
- GCC：`make -C logs/agent-Q/compat-src -j2 OUT=$PWD/logs/agent-Q/compat-src/build-gcc CC=gcc CXX=g++`
- Clang：`make -C logs/agent-Q/compat-src -j2 OUT=$PWD/logs/agent-Q/compat-src/build-clang CC=clang CXX=clang++`

两套私有 runner `--exports` 均为 1073 行，`--exports | sort | uniq -d` 均为 **0 行**，我们的 17 个符号全部以完整 CoreFoundation 安装名导出。测试 `run.sh` 动态合并根 `CoreFoundation.tbd`（164 个符号）+ 本模块 17 个新符号 = **181 个符号**写入临时 `$work/CoreFoundationExtra.tbd`（不依赖静态超集过时问题）。

### 4.2 来宾测试（`tests/compat/cfextra/run.sh [runner]`）

每项运行在独立子目录中，`ulimit -c 0`、`timeout 20`、`stdin </dev/null`、隔离 `HOME`/`TMPDIR`。输出项共 **14 项**（`exports`、`tbd_merge`、`guest_compile` 加 11 组行为测试）：

| 输出 PASS 项 | 覆盖内容 |
|---|---|
| `cfextra_exports` | 17 个新符号全在 `--exports` 且全表无重复导出 |
| `cfextra_tbd_merge` | 动态合并 `.tbd` 并去重 |
| `cfextra_guest_compile` | `clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -Wall -Wextra -Werror` 编译通过 |
| `cfextra_url_escape` | 中文、空格、保留字符、`%`、`#`、emoji 代理对 UTF-8 `%F0%9F%98%80`、自定义 LeaveUnescaped/ForceEscape、Latin-1 `%E9%20`、空串、孤立代理 NULL、NULL 输入 |
| `cfextra_url_decode` | encode→decode 往返相等、3 参数 UTF-8 版、`LeaveEscaped=NULL` 原样拷贝、`LeaveEscaped="%"` 保留 `%25`、小写 hex、Latin-1 解码、6 类非法 `%`/UTF-8 输入返回 NULL |
| `cfextra_url_bytes_strict` | 相对字节 URL + baseURL 绝对路径解析精确等于 `/tmp/base/sub/a b.txt`、strict path 保留 `%20` 且去前导 `/`、绝对/相对/root 路径及 `isAbsolute`、NULL/非法字节负例 |
| `cfextra_charset_basic` | 自定义 type ID 与 `CFGetTypeID` 一致、引用计数增减、BMP/补充平面码点成员关系、反转集、双重反转、无效/伪造句柄安全 false/NULL |
| `cfextra_charset_predef` | Letter/DecimalDigit(含阿拉伯数字 0x0661)/AlphaNumeric/Whitespace(含 tab 不含换行)/WhitespaceAndNewline/Lowercase/Uppercase 精确成员断言、缓存指针一致、12/0/99 返回 NULL |
| `cfextra_charset_find` | 前向/后向 emoji 命中 `{1,2}`、BMP `{loc,1}`、未命中不改 `result` 哨兵、空 range、Anchored 前向与向后、越界 range、无效句柄、`result=NULL` |
| `cfextra_plist_roundtrip` | 含中文 key/value、XML 特殊字符、SInt64/Float64/Int 负数、true/false、含 0 字节二进制 data、空 data、固定 CFDate、嵌套 array 的复杂 dict 两种写出接口往返 `CFEqual`、不同指针字符串 key 查找命中、5 种非容器顶层类型往返、带时区偏移和小数秒日期精确值 |
| `cfextra_plist_mutability` | Immutable/MutableContainers/MutableContainersAndLeaves 下 dict/array/data 叶子实际可变或不可变断言 |
| `cfextra_plist_valid` | XML/Binary/OpenStep format 差异、非 string key 拒绝、非 plist 对象拒绝、循环自引用 array 检出并清理 |
| `cfextra_plist_negative` | 27 组坏 XML/XXE 内部实体/结构错误/base64 错误/日期闰日错误/整数浮点溢出非数/嵌套元素/控制字符引用等负例全部返回 NULL 且错误槽干净，外部 `file://` DTD 不被读取、错误句柄类型、120 层深度、内嵌 NUL/控制字符/`kCFNumberNaN` 序列化拒绝 |
| `cfextra_plist_stress` | 200 次来宾内往返、字符集、URL 编解码循环 |

结果：
- GCC 私有 runner：`CFEXTRA_SUMMARY passed=14 failed=0`，退出码 0（日志 `/home/mf/MSOffice4Linux/logs/agent-Q/final-guest-gcc.log`）。
- Clang 私有 runner：`CFEXTRA_SUMMARY passed=14 failed=0`，退出码 0（日志 `/home/mf/MSOffice4Linux/logs/agent-Q/final-guest-clang.log`）。

### 4.3 宿主 ASan+UBSan+LSan（`tests/compat/cfextra/run_host_asan.sh [all|gcc|clang]`）

从仓库源码用 `-fsanitize=address,undefined -fno-sanitize-recover=all` 编译全部所需 CF/CG C 源、`cf_extra.cpp` 和 `host_stress.cpp`（C++ 部分 `-Wall -Wextra -Werror`），以 `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1` 运行。

结果（两个编译器均真实执行通过，输出 `PASS cfextra_host_asan`）：
- `gcc/g++`：`HOST_STRESS_OK iterations=600 external_entity_loads=0`，0 泄漏、0 UAF、0 UBSan 报告（含 4 线程并发 `GetPredefined` 初始化竞争测试）。
- `clang/clang++`：`HOST_STRESS_OK iterations=600 external_entity_loads=0`，同上。

## 5. 精确命中 D5 Word 缺失 CF 强导入数 K

计算口径（脚本实测输出）：
1. 数据源取包含 `system_imports` 字段的 D5 产物 `logs/loader-d5-wsvGuvoU/Word.json`（`logs/agent-C/d5-evidence/Word.json` 为另一套无 `system_imports` 字段的 preflight JSON）。
2. 筛选 `library == "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation"`、`weak == false`、`bound == false` 的条目：D5 原始共 **440** 个。
3. 排除当前基线已绑定项（以 `logs/wave2-snapshot/compat/bindings.cpp` 的 `"_..."` 符号集交叉核对；与根 `compat/bindings.cpp` 当前已绑集合交叉核对结果一致）：剩余 **437** 个当前仍缺失的 CoreFoundation 强导入。
4. 本模块 `bindings.txt` 的 17 个 `_` 符号与该 437 集合取交集，排除 `OBJC_CLASS_$_`（本模块不含）：命中 **K = 16**。

命中的 16 个符号：
`_CFURLCreateStringByAddingPercentEscapes`、`_CFURLCreateStringByReplacingPercentEscapesUsingEncoding`、`_CFURLCreateStringByReplacingPercentEscapes`、`_CFURLCreateWithBytes`、`_CFURLCopyStrictPath`、`_CFCharacterSetCreateWithCharactersInString`、`_CFCharacterSetIsCharacterMember`、`_CFCharacterSetIsLongCharacterMember`、`_CFCharacterSetCreateInvertedSet`、`_CFCharacterSetGetPredefined`、`_CFStringFindCharacterFromSet`、`_CFPropertyListCreateWithData`、`_CFPropertyListCreateFromXMLData`、`_CFPropertyListCreateXMLData`、`_CFPropertyListCreateData`、`_CFPropertyListIsValid`。

唯一未计入 K 的绑定是 `_CFCharacterSetGetTypeID`（Word 的 `system_imports` 中没有该符号，仅作本模块类型 ID 一致性接口提供，有行为测试）。

## 6. 未实现 / 未绑定项清单

- `CFPropertyList` binary(200) 与 OpenStep(1) 格式的实际序列化/解析（明确返回 NULL，仅 XML 格式序列化/解析支持 XML 生成与往返）；`CFPropertyListIsValid` 可对这三种 format 做对象图校验。
- `CFPropertyListWrite`（`CFWriteStreamRef` 生命周期与流写入语义未核实）和 `CFPropertyListCreateWithStream`（未绑定）。
- `CFURLCopyHostName`、`CFURLCopyQueryString`、`CFURLCopyResourceSpecifier`（根 `cfurl.c` 无法构造对应非平凡正向 URL 对象，为坚持行为测试原则未绑）。
- `CFCharacterSet` 的 `kCFCharacterSetIllegal`(12) 预定义选择子（`GetPredefined` 返回 NULL）；其余可变字符集/位图接口未在清单内，未实现。
- 可选加分项 `CFPreferences` 子集按说明书允许省略以保持前 3 项扎实；`CFMutableString` 相关的 `CFStringUppercase`/`Lowercase`/`Trim`（SDK 参数为 `CFMutableStringRef`，本仓库无 CFMutableString 对象模型）以及 `NoCopy` 字符串接口均按说明书提示跳过。

## 7. 主集成者精确合入片段

### 7.1 `compat/Makefile`（合入片段同 `tests/compat/cfextra/Makefile-snippet.txt`）

```make
# 放在 $(OUT)/macho-run: $(OBJS) 规则之前（或另加一行 $(OUT)/macho-run: $(OUT)/cf_extra.o 保证与顺序无关）
OBJS += $(OUT)/cf_extra.o
$(OUT)/cf_extra.o: CPPFLAGS += $(shell $(PKG_CONFIG) --cflags libxml-2.0) $(ICU_CFLAGS)
```

根 `Makefile` 链接行已含 `$(shell $(PKG_CONFIG) --libs libxml-2.0)`（即 `-lxml2`）和 `$(ICU_LIBS)`，无需改链接行；通用 `%.o: %.cpp` 规则已带 `-fexceptions`。

### 7.2 `compat/bindings.cpp`

顶部加：
```cpp
#include "cf_extra.h"
```

在 `const Binding bindings[] = {` 内原样粘贴（`tests/compat/cfextra/bindings.txt` 第 2–18 行，共 17 行）：

```cpp
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFURLCreateStringByAddingPercentEscapes", &cf_extra::CFURLCreateStringByAddingPercentEscapes),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFURLCreateStringByReplacingPercentEscapesUsingEncoding", &cf_extra::CFURLCreateStringByReplacingPercentEscapesUsingEncoding),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFURLCreateStringByReplacingPercentEscapes", &cf_extra::CFURLCreateStringByReplacingPercentEscapes),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFURLCreateWithBytes", &cf_extra::CFURLCreateWithBytes),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFURLCopyStrictPath", &cf_extra::CFURLCopyStrictPath),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFCharacterSetGetTypeID", &cf_extra::CFCharacterSetGetTypeID),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFCharacterSetCreateWithCharactersInString", &cf_extra::CFCharacterSetCreateWithCharactersInString),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFCharacterSetIsCharacterMember", &cf_extra::CFCharacterSetIsCharacterMember),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFCharacterSetIsLongCharacterMember", &cf_extra::CFCharacterSetIsLongCharacterMember),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFCharacterSetCreateInvertedSet", &cf_extra::CFCharacterSetCreateInvertedSet),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFCharacterSetGetPredefined", &cf_extra::CFCharacterSetGetPredefined),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFStringFindCharacterFromSet", &cf_extra::CFStringFindCharacterFromSet),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFPropertyListCreateWithData", &cf_extra::CFPropertyListCreateWithData),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFPropertyListCreateFromXMLData", &cf_extra::CFPropertyListCreateFromXMLData),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFPropertyListCreateXMLData", &cf_extra::CFPropertyListCreateXMLData),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFPropertyListCreateData", &cf_extra::CFPropertyListCreateData),
    BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_CFPropertyListIsValid", &cf_extra::CFPropertyListIsValid),
```

### 7.3 根 `.tbd` 同步

主集成者需把上述 17 个 `_` 符号同步进根 `tests/compat/CoreFoundation.tbd`（本任务按硬边界未改根 `.tbd`；测试脚本会自行合并临时 `.tbd`，合入根 `.tbd` 后也可直接跑默认 `$root/build/compat/macho-run` 的 `tests/compat/cfextra/run.sh`）。

## 8. 复现命令汇总

```bash
# 来宾测试（替换为集成后的正式 runner 亦可）
bash tests/compat/cfextra/run.sh logs/agent-Q/compat-src/build-gcc/macho-run
bash tests/compat/cfextra/run.sh logs/agent-Q/compat-src/build-clang/macho-run
# 宿主 ASan+UBSan+LSan（gcc + clang）
bash tests/compat/cfextra/run_host_asan.sh all
```
