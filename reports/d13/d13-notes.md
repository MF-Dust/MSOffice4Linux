# D13 通用库版本化适配清单（zlib / SQLite / libxml2）

本报告对应方案 C 的 D13 隔离模块，仅报告自建 Mach-O 来宾在私有 `macho-run` 上的真实执行结果，未扫描/执行真实 Office 或 `dprefix-*`，未运行 Darling，未联网下载或安装包。所有来宾运行均带 `ulimit -c 0`、`timeout 10`、stdin `</dev/null`，每个用例使用独立的 `mktemp` 子目录并设置独立的 `HOME`/`TMPDIR`；临时数据库、`.gz`、canary 文件和本地 XML 只写入该用例临时目录，测试后由 `run.sh` 清理。

## 1. 总览与方案第 9 节逐库状态

| 安装名（完整名，精确匹配） | D5 加载 / 强导入情况 | 本次绑定总数 | D5 强导入静态覆盖 | D5 强导入在来宾测试中被调用并断言 | 方案第 9 节状态 |
|---|---|---:|---:|---:|---|
| `/usr/lib/libz.1.dylib` | 强加载，15 个强导入符号 | 29 | **15/15** | **15/15** | 强加载、强导入已有行为验证 |
| `/usr/lib/libsqlite3.dylib` | 强加载，55 个强导入符号 | 85 | **55/55** | **55/55**（其中 3 个仅验证受限语义，见 §4.3） | 强加载、强导入已有行为验证（虚拟表实例化等边界见 §4.3） |
| `/usr/lib/libxml2.2.dylib` | 强加载，61 个强导入符号 | 84 | **60/61**（未绑 `_xmlCleanupParser`） | **58/61**（已绑的 60 个中 58 个经来宾行为测试；`_xmlBufContent`/`_xmlBufUse` 仅静态绑定） | 强加载，强导入大部分已有行为验证；1 个未绑定、2 个仅静态覆盖（见 §5） |

合计绑定 **198** 个 Mach-O 符号：195 个 `guest_commonlibs::wrap_*` 包装函数 + 3 个直接绑定的宿主纯 C 可变参数函数（`sqlite3_config`、`sqlite3_db_config`、`sqlite3_mprintf`）。三库 D5 强导入合计 15 + 55 + 61 = **131** 个，静态绑定 **130/131**，来宾测试中实际调用并断言 **128/131**。

`tests/compat/commonlib/run.sh` 每次执行都会自动核验：
- 宿主 `abi_check`（C 程序读取 `sizeof`/`offsetof`）与 Python `ctypes` 按 LP64 建模的 SDK 结构体对比：129 个字段偏移全部相等，结构体尺寸关系符合预期（见 §3）。
- 宿主 `sqlite3_threadsafe() != 0`、宿主 zlib-ng 接受 SDK `"1.2.12"` 版本字符串。
- `min_zlib.h` / `min_sqlite3.h` / `min_xml2.h` 使用的关键宏常量与 SDK `zlib.h`/`zconf.h`/`sqlite3.h`/libxml2 头文件完全一致。
- `bindings.txt` 中每个安装名的符号集合与 `libz.tbd`/`libsqlite3.tbd`/`libxml2.tbd` 的 `symbols:` 完全一致（无多余、无缺失、无重复）。
- 私有 runner `--exports` 输出的三库符号集合与 `bindings.txt` 完全一致（证明私有 `bindings.cpp` 合入的就是文件里这些行）。
- 三个来宾可执行文件（`llvm-nm --undefined-only`）的所有未定义符号均来自三个 `.tbd` 或仓库只读 `tests/compat/libSystem.tbd`。

## 2. 复用决策与安装名绑定方式

三库均属于方案第 9 节的“**优先系统实现加窄适配**”：
- zlib 与 SQLite 使用**直接复用 / 薄包装**（参数或回调签名相同，包装层统一转换 LP64 类型；3 个可变参数入口直接绑定宿主 C 函数地址，避免可变参数转发失真）。
- libxml2 使用**窄适配**：强制 `XML_PARSE_NONET`、进程级拒绝外部实体 loader、`xmlFree` 统一走包装函数、限制 `xmlReadFile`/`xmlNewTextReaderFilename` 的主文档放行范围并拒绝远程 scheme。

所有绑定都写入完整安装名 `/usr/lib/libz.1.dylib`、`/usr/lib/libsqlite3.dylib`、`/usr/lib/libxml2.2.dylib`（不绑定末项别名）。`macho-run` 的 `provides_library` 因 `bindings[]` 中已有这些安装名而返回 `true`，来宾 `LC_LOAD_DYLIB` 对三库全部解析到内置绑定，不访问磁盘 dylib。

## 3. ABI 布局与版本核对

### 3.1 zlib

| 项 | macOS SDK（upstream Darling SDK） | 宿主（本次实测） | 结论 |
|---|---|---|---|
| 头文件版本 | `ZLIB_VERSION "1.2.12"`，`ZLIB_VERNUM 0x12c0` | zlib-ng `1.3.1.zlib-ng`，`ZLIB_VERNUM 0x131f` | 版本号主版本首字符同为 `'1'` |
| `zlibVersion()` | `"1.2.12"` | `"1.3.1.zlib-ng"` | 实测返回值以 `"1"` 开头 |
| `sizeof(z_stream)` | LP64 计算 112 | 112 | 一致 |
| `deflateInit_`/`inflateInit_` 版本参数 | SDK 传 `ZLIB_VERSION` | 传 `"1.2.12"` 或 `zlibVersion()` 均返回 `Z_OK`；传 `"2.0.0"` 或 `stream_size=104` 返回 `Z_VERSION_ERROR`(-6) | 已实测验证（`abi_check` 与来宾 `commonlib_zlib_versions`） |
| `DEF_MEM_LEVEL` | SDK 公开头未定义 | 宿主公开头也未定义 | 测试头给出标准值 `8`，`deflateInit2_` 实测 `Z_OK` |

`z_stream` 字段偏移对比（`abi_check` 与 SDK ctypes LP64 模型逐项核对一致，`common_libs.cpp` 有全部 `static_assert`）：

| 字段 | SDK LP64 `offsetof` | 宿主 `offsetof` | 字段 | SDK LP64 `offsetof` | 宿主 `offsetof` |
|---|---:|---:|---|---:|---:|
| `next_in` | 0 | 0 | `zalloc` | 64 | 64 |
| `avail_in` | 8 | 8 | `zfree` | 72 | 72 |
| `total_in` | 16 | 16 | `opaque` | 80 | 80 |
| `next_out` | 24 | 24 | `data_type` | 88 | 88 |
| `avail_out` | 32 | 32 | `adler` | 96 | 96 |
| `total_out` | 40 | 40 | `reserved` | 104 | 104 |
| `msg` | 48 | 48 | `state` | 56 | 56 |

其他 zlib ABI 事实（取自宿主 `/usr/include/zlib.h` 并实测）：`uInt`/`unsigned int` 为 4 字节，`uLong`/`unsigned long` 为 8 字节（LP64 两边一致）；`gzFile` 为不透明指针；`gzread`/`gzwrite` 长度参数为 `unsigned int`；`gzseek` 偏移与返回类型 `z_off_t` 为 8 字节（包装层用 `long`）；`gzopen` 返回的句柄只能配对 `gzclose`。

测试头 `min_zlib.h` 的 `ZLIB_VERSION` 宏取 SDK 值 `"1.2.12"`（同时验证跨小版本 `deflateInit_` 兼容），fixture 也测试 `zlibVersion()` 返回值传给 `deflateInit2_`/`inflateInit2_` 和 `inflateInit_`/`deflateInit_`。

### 3.2 SQLite

| 项 | SDK | 宿主实测 | 结论 |
|---|---|---|---|
| 版本 | `"3.32.3"`（`3032003`） | `"3.55.0"`（`3055000`） | SQLite 保证向前 ABI 兼容，未调用已移除接口 |
| 线程安全 | — | `sqlite3_threadsafe() == 1` | 非 0，宿主默认串行保护可用 |
| UTF-16 | x86_64 macOS 小端，`SQLITE_UTF16=4`（本机字节序） | x86_64 Linux 小端，`SQLITE_UTF16=4` | UTF-16LE 布局一致；`open16`/`prepare16_v2`/`bind_text16`/`column_text16` 等已在来宾实测中文往返 |

`SQLITE_*` 常量核对：`min_sqlite3.h` 中 54 个常量（`SQLITE_OK=0`、`SQLITE_ERROR=1`、`SQLITE_BUSY=5`、`SQLITE_CONSTRAINT=19`、`SQLITE_MISUSE=21`、`SQLITE_NOTFOUND=12`、`SQLITE_ROW=100`、`SQLITE_DONE=101`、数据类型 1/2/3/4/5、`SQLITE_OPEN_*`（`READONLY=1`/`READWRITE=2`/`CREATE=4`/`FULLMUTEX=65536`）、`SQLITE_UTF8=1`/`UTF16=4` 等）由生成脚本逐一求值并与 SDK `sqlite3.h` 比对，全部相等；`abi_check` 再对宿主运行时宏值与 SDK 做二次核对。`SQLITE_TRANSIENT` 定义为 `((void (*)(void *))-1)`、`SQLITE_STATIC` 为 `((void (*)(void *))0)`，与宿主语义一致（测试中 `bind_text` 后立即覆写源栈缓冲区验证 `SQLITE_TRANSIENT` 已复制数据）。

`common_libs.cpp` 内 `static_assert` 钉死 `SQLITE_OK == 0 && SQLITE_CONSTRAINT == 19 && SQLITE_ROW == 100 && SQLITE_DONE == 101`。

### 3.3 libxml2

版本：SDK 为 libxml2 **2.9.4**（`LIBXML_VERSION 20904`），宿主为 **2.15.4**（`LIBXML_VERSION 21504`，导出库 `/usr/lib/libxml2.so.16`）。

`common_libs.cpp` 用 `static_assert` 钉死关键偏移和 `sizeof`，`abi_check` + Python LP64 `ctypes` 对全部字段逐项比对结果如下（`ABI_OK offsets_checked=129`）：

**`xmlNode`（`sizeof` SDK = 120，宿主 = 120）**

| 字段 | SDK | 宿主 | 字段 | SDK | 宿主 |
|---|---:|---:|---|---:|---:|
| `_private` | 0 | 0 | `doc` | 64 | 64 |
| `type` | 8 | 8 | `ns` | 72 | 72 |
| `name` | 16 | 16 | `content` | 80 | 80 |
| `children` | 24 | 24 | `properties` | 88 | 88 |
| `last` | 32 | 32 | `nsDef` | 96 | 96 |
| `parent` | 40 | 40 | `psvi` | 104 | 104 |
| `next` | 48 | 48 | `line` | 112 | 112 |
| `prev` | 56 | 56 | `extra` | 114 | 114 |

**`xmlNs`（`sizeof` = 48 / 48）**：`next=0`、`type=8`、`href=16`、`prefix=24`、`_private=32`、`context=40`，两边全部一致。

**`xmlDoc`（`sizeof` = 176 / 176）**：`_private=0`、`type=8`、`name=16`、`children=24`、`last=32`、`parent=40`、`next=48`、`prev=56`、`doc=64`、`compression=72`、`standalone=76`、`intSubset=80`、`extSubset=88`、`oldNs=96`、`version=104`、`encoding=112`、`ids=120`、`refs=128`、`URL=136`、`charset=144`、`dict=152`、`psvi=160`、`parseFlags=168`、`properties=172`，两边全部一致（仅 `const` 限定与弃用标注差异，不改变布局）。

**`xmlAttr`（`sizeof`：SDK = 96，宿主 = 104）**：
SDK 12 个字段 `_private=0, type=8, name=16, children=24, last=32, parent=40, next=48, prev=56, doc=64, ns=72, atype=80, psvi=88` 在宿主偏移完全相同；宿主在偏移 96 额外追加了尾部字段 `id`（libxml2 后续版本新增）。
因此：`xmlAttr` 字段前缀布局兼容，来宾只读 `name`/`children`/`ns`/`atype` 等偏移 ≤ 95 的字段，**从不按值分配 `xmlAttr`**；测试头 `min_xml2.h` 只声明这 12 个字段并 `_Static_assert(offsetof(psvi)==88)`。宿主释放仍由宿主 `xmlFreeDoc`/`xmlFreeNode` 完成，来宾绝不自行释放 `xmlAttr`。

**`xmlError`（`sizeof` = 88 / 88）**：`domain=0, code=4, message=8, level=16, file=24, line=32, str1=40, str2=48, str3=56, int1=64, int2=68, ctxt=72, node=80`，两边全部一致；`xmlGetLastError()` 返回的借用指针按此布局读取（实测 `code`/`message`/`line` 正确）。

其他核对过的公开结构/枚举：
- `xmlSAXHandler`：32 个槽位顺序与类型完全一致，`sizeof` = 256/256，`startElement=112`、`endElement=120`、`characters=136`、`initialized=216`、`_private=224`、`serror=248`（`static_assert` 钉死）。测试中纯 SAX1（清零 `xmlSAXHandler` 后设 `startElement`/`endElement`/`characters`）回调计数与文本长度准确。
  - 边界提醒：`xmlSAX2InitDefaultSAXHandler` 会填入默认 SAX2 `startElementNs` 等回调（`initialized = XML_SAX2_MAGIC`），**不要把它的输出与自定义 SAX1 回调混用在同一 handler 上**（宿主原生行为下这也会崩溃）；测试只验证其初始化结果本身。
- `xmlXPathObject`：`sizeof` = 72/72，`type=0, nodesetval=8, boolval=16, floatval=24, stringval=32`（余下 `user/index/user2/index2` 亦一致）；`xmlNodeSet`：`sizeof` = 16/16，`nodeNr=0, nodeMax=4, nodeTab=8`。
- 枚举：`xmlElementType` 公共值相同（`XML_ELEMENT_NODE=1` 等；SDK 末尾多 `XML_DOCB_DOCUMENT_NODE=21` 不影响其它值），`xmlErrorLevel`、`xmlErrorDomain`、`xmlAttributeType` 相同，`xmlXPathObjectType` 的 `0..4` 相同（宿主去掉 SDK 的 XPointer 专有值 `5..7`，不影响常用 XPath 结果）。`xmlCharEncoding` 的 `UTF8=1` 等常用值相同（宿主在尾部新增编码项）。`XML_PARSE_*` 所有共享宏数值与 SDK 完全一致（`XML_PARSE_NONET=2048`、`NOENT=2`、`NOERROR=32`、`NOWARNING=64`）。

## 4. 内存释放方、回调与受限语义规则

### 4.1 libxml2 释放方规则表

| 来源接口 | 返回内容 | 必须由谁释放 / 正确释放函数 | 禁止做法 |
|---|---|---|---|
| `xmlReadMemory` / `xmlReadFile` / `xmlReadDoc` / `xmlParseMemory` | `xmlDoc*`（拥有） | `xmlFreeDoc`（绑 `wrap_xmlFreeDoc`） | 直接 `free()` 或用 `xmlFree` |
| `xmlNewDoc` | `xmlDoc*`（拥有） | `xmlFreeDoc` | 同上 |
| `xmlNewNode` / `xmlNewChild`（挂到树上） | 子节点归树所有 | 随 `xmlFreeDoc` 释放 | 重复单独释放 |
| `xmlFreeNode` / `xmlCopyNode`（未挂树副本） | `xmlNode*` | 未挂树副本用 `xmlFreeNode` | 对已随文档释放的节点二次释放 |
| `xmlNodeGetContent` / `xmlGetProp` / `xmlGetNsProp` / `xmlNodeListGetString` | `xmlChar*`（新分配） | **`xmlFree`**（`wrap_xmlFree`） | `free()` 或不释放 |
| `xmlStrdup` / `xmlStrndup` / `xmlBuildQName` / `xmlEncodeSpecialChars` / `xmlStringDecodeEntities` | `xmlChar*`（新分配） | `xmlFree` | `free()` |
| `xmlTextReaderGetAttribute` | `xmlChar*`（新分配） | `xmlFree` | `free()` |
| `xmlDocDumpMemory` / `xmlDocDumpMemoryEnc` | `xmlChar*` 出参 | `xmlFree` | `free()` |
| `xmlGetNsList` | NULL 结尾 `xmlNs**` 数组 | 只 `xmlFree` 数组本身（数组元素为借用） | 释放数组元素或 `free()` |
| `xmlBufferCreate` | `xmlBuffer*` | `xmlBufferFree` | `xmlFree` |
| `xmlAllocOutputBuffer` | `xmlOutputBuffer*` | `xmlOutputBufferClose`（flush + close + 释放，返回 0） | 混当 `xmlBuf*` 用 |
| `xmlNewTextReader` / `xmlNewTextReaderFilename` | `xmlTextReader*`（接管其输入缓冲） | `xmlFreeTextReader`（内部输入由 reader 释放） | 再对同一 `xmlParserInputBuffer` 调 `xmlFreeParserInputBuffer`（双重释放） |
| 未交给 reader 的 `xmlParserInputBufferCreateMem` | `xmlParserInputBuffer*` | `xmlFreeParserInputBuffer` | — |
| `xmlXPathNewContext` / `xmlXPathEvalExpression` | `xmlXPathContext*` / `xmlXPathObject*` | `xmlXPathFreeContext` / `xmlXPathFreeObject` | — |
| `xmlRegexpCompile` | `xmlRegexp*` | `xmlRegFreeRegexp` | — |
| `xmlNewParserCtxt` / `xmlCreatePushParserCtxt` | `xmlParserCtxt*` | `xmlFreeParserCtxt` | — |
| `xmlGetLastError`、`xmlTextReaderConstName`、`xmlTextReaderConstValue`、`xmlTextReaderCurrentNode`、`xmlBufferContent` | 借用指针 | **不释放**（随所属对象/下次调用失效） | 调用 `xmlFree` 或 `free` |

`wrap_xmlFree(void *p)` 说明：宿主 `xmlFree` 是 `XMLPUBVAR xmlFreeFunc xmlFree` 全局函数指针变量（非函数符号，`nm -D` 为 `D` 类型；宏路径为 `(*__xmlFree())`），不能直接把数据地址当函数地址 `BIND`。`wrap_xmlFree` 内 `#undef xmlFree` 后通过函数指针 `xmlFree(p)` 调用，NULL 安全，guest 端所有 `xmlFree` 调用都走它。`xmlFreeDoc` 等为宿主真实函数，包装层直接调用。

### 4.2 SQLite 释放方规则表

| 来源 | 释放规则 |
|---|---|
| `sqlite3_malloc` / `sqlite3_malloc64` / `sqlite3_realloc` / `sqlite3_realloc64` / `sqlite3_mprintf` | **只能**用 `sqlite3_free`（绝不用 libc `free`）；已测数据完整性与 `%s\|%d\|%lld` 格式化 |
| `sqlite3_exec` 的 `char **errmsg` 出参 | 由 SQLite 分配，非 NULL 时必须 `sqlite3_free`（错误 SQL 负例已测） |
| `sqlite3_column_text` / `column_text16` / `column_blob` / `column_name` / `column_name16` / `sqlite3_errmsg` / `errmsg16` / `sqlite3_sql` / `sqlite3_db_filename` / `sqlite3_value_text` / `errstr` | 借用指针，**绝不 free**；结果集推进或 finalize/close 后失效 |
| `SQLITE_TRANSIENT` vs `SQLITE_STATIC` | `TRANSIENT` 让 SQLite 立即拷贝（测试用覆写源缓冲区验证）；`STATIC` 要求源在语句存活期有效（测试用静态字面量） |
| 关闭前清理 | 先 `sqlite3_finalize` 所有语句再 `sqlite3_close`（测试验证返回 `SQLITE_OK`；另测了 `sqlite3_close_v2`） |

### 4.3 回调、可变参数与受限覆盖说明（精确边界）

- `sqlite3_exec` 回调：签名 `int (*)(void*, int, char**, char**)` 在 x86_64 SysV 下宿主与来宾一致，测试中回调读取并断言 `argc==2`、`colname` 为 `"k"`/`"v"`、行值正确并拼接结果。
- SQLite 回调 / 可变参数直接绑定：`sqlite3_mprintf`、`sqlite3_config`、`sqlite3_db_config` 以 `extern "C"` 纯 C 函数地址直接绑定（x86_64 Darwin 与 Linux 同为 SysV AMD64 可变参数 ABI）。`sqlite3_create_function` 注册的 SQL 标量函数回调在宿主 SQLite 内被执行，来宾回调里调用 `sqlite3_value_*`/`sqlite3_result_*` 并验证 SQL 返回值。
- `sqlite3_reset` 的真实语义：`sqlite3_reset` 在重置成功时返回**上一次 `step` 的结果码**（约束冲突后为 `SQLITE_CONSTRAINT` 或扩展约束码），不是恒 `SQLITE_OK`；测试按此真实语义断言并随后重新绑定插入成功。开启 `extended_result_codes(db, 1)` 后 `sqlite3_errcode` 同样返回扩展码（测试断言 `(errcode & 0xFF) == SQLITE_CONSTRAINT`）。
- SQLite D5 中有 3 个接口仅验证了受限但确定的真实语义，未做完整领域覆盖：
  1. `_sqlite3_create_module`：仅验证用合法静态 `sqlite3_module` 描述符注册模块返回 `SQLITE_OK`（模块被登记，**未实例化任何虚拟表**，虚拟表生命周期未覆盖）。
  2. `_sqlite3_declare_vtab`：仅验证在非 `xCreate`/`xConnect` 上下文调用返回 `SQLITE_MISUSE`（21）；未实现完整虚拟表声明回调。
  3. `_sqlite3_file_control`：仅验证未知 opcode `0x7fffffff` 返回 `SQLITE_NOTFOUND`（12）；具体 `SQLITE_FCNTL_*` 操作未逐个测试。
- `zlib` 的 `Z_BUF_ERROR`：流式 `inflate` 在输入小块耗尽且当次无进展时可返回非致命 `Z_BUF_ERROR`（表示需要更多输入），测试按 zlib 契约只对真实错误（`Z_DATA_ERROR` 等）失败，并以最终 `Z_STREAM_END`、总字节数和 `memcmp` 全部相等作为成功条件。

## 5. 网络与外部实体安全机制（P0）及 `xmlCleanupParser`

### 5.1 机制设计（`common_libs.cpp`）

1. **进程级拒绝 loader**：`ensure_xml_security()` 用 `std::call_once` 保证在每个进程只执行一次：`xmlInitParser()`，保存原默认 loader `g_saved_loader = xmlGetExternalEntityLoader()`，然后 `xmlSetExternalEntityLoader(deny_external_entity_loader)`。所有解析相关包装（`wrap_xmlInitParser`、`wrap_xmlReadMemory`、`wrap_xmlReadFile`、`wrap_xmlReadDoc`、`wrap_xmlParseMemory`、`wrap_xmlSAXUserParseMemory`、`wrap_xmlParseChunk`、`wrap_xmlCreatePushParserCtxt`、`wrap_xmlNewParserCtxt`、`wrap_xmlNewTextReader`、`wrap_xmlNewTextReaderFilename`、`wrap_xmlTextReaderSetup`、`wrap_xmlCtxtUseOptions`、`wrap_xmlSubstituteEntitiesDefault`、`wrap_xmlXPathNewContext` 等）都先调用 `ensure_xml_security()`，来宾即使不显式调用 `xmlInitParser` 也会安装拒绝 loader。
2. **关键实测发现（libxml2 2.15 行为）**：宿主 libxml2 2.15 的 `xmlReadFile` **加载主文档输入也会经过 external entity loader**（raw 路径第一次回调，随后还有一次 `file://...` URI 回调）。如果一律返回 `NULL`，正常本地 `xmlReadFile` 也会被拒绝。
   - 因此 `deny_external_entity_loader` 采用**线程局部单次主文档放行预算**：仅当 `wrap_xmlReadFile`（或本地 `wrap_xmlNewTextReaderFilename`）正在调用的同步栈内（`thread_local t_main_doc_url` 且 `t_main_doc_budget == 1`）且回调 `url` 与主文档 URL 完全字符串相等时，递减预算并委托 `g_saved_loader` 打开该主文档一次；其余一切回调（包括外部 DTD、`SYSTEM` 外部一般实体/参数实体、同一作用域内的后续 loader 回调）一律返回 `NULL`。
   - 这样 XXE 外部实体（`file://` 秘密文件或 `http://` URL）即使与文档同进程也无法经 loader 读取；同时 `xmlReadFile` 对本地 XML 文件正常工作（正对照用例 `commonlib_xml_local_file` 通过）。
3. **`XML_PARSE_NONET` 与远程 scheme 双重拒绝**：所有带 options 的解析包装强制 `options | XML_PARSE_NONET`（保留来宾 `NOENT` 等其它位，不额外加 `NOERROR`/`NOWARNING` 吞错误，保留错误定位能力）。`wrap_xmlReadFile` 与 `wrap_xmlNewTextReaderFilename` 在进入宿主前还用 `is_remote_scheme` 拒绝任何非 `file://` 的 `://` URL（`http:`/`https:`/`ftp:` 等直接返回 `NULL`）。`wrap_xmlParseMemory`（无 options 参数）包装成 `xmlReadMemory(..., XML_PARSE_NONET)`。
4. **全局实体替换开关**：即使来宾调用 `xmlSubstituteEntitiesDefault(1)`，外部实体仍被拒绝 loader 拦截（来宾 `xxe_deny` 第 3 组场景专门测试并恢复默认值）。

### 5.2 零网络 / 零本地 canary 泄漏的强证据

- `run.sh` 在 `127.0.0.1` 临时端口（ephemeral port）启动 Python TCP 监听进程，实时把 `accept` 连接计数写入文件（初始为 `0`）。
- 来宾 `xxe_deny` 解析以下输入：
  - `<!DOCTYPE r [ <!ENTITY xxe SYSTEM "http://127.0.0.1:PORT/xxe"> ]><r>&xxe;</r>`（强制带 `NOENT`）；
  - 指向 `<tmp>/secret_canary.txt`（`run.sh` 用 `secrets.token_hex(24)` 生成 ≥ 53 字符随机 canary 写入）的 `SYSTEM "file://..."` 外部实体，覆盖 `xmlReadMemory`（`NOENT` 开/关）、`xmlParseMemory`、`xmlReadDoc` 及 `xmlSubstituteEntitiesDefault(1)` 全局开关；
  - `xmlReadFile("http://127.0.0.1:PORT/main.xml")` 和 `xmlNewTextReaderFilename("http://...")` 远程主文档负例（断言返回 NULL）。
- 对任何非 NULL 结果文档，同时用 `xmlNodeGetContent` + `xmlDocDumpMemory` + `xmlNodeDump` 三种路径检查**不含 canary 字符串**；`run.sh` 还额外检查来宾 `stdout` 与 `stderr` 均不含 canary。
- 全部用例结束后停止监听并读取连接计数文件：`commonlib_xml_zero_network_connections` 断言 TCP `accept` 计数 **== 0**，两套编译器均通过。
- 按说明书要求，`xmlCleanupParser` **不绑定**：它是进程级全局字典/实体表清理接口，若在来宾退出前或其它解析之后被调用会释放全局状态，后续解析存在风险。首版不在退出流程调用它，也不提供伪无操作桩（不伪造接口）。后果：D5 `libxml2` 强导入静态覆盖为 **60/61**，主集成者合入时需注意 Word 仍有 `_xmlCleanupParser` 强导入未满足（若未来需要支持 Word 完整加载，建议在生命周期/退出协调层决定是绑定“仅正常退出路径执行的安全清理”还是显式登记为未满足阻塞，不能用空桩冒充）。

## 6. D5 强导入覆盖与未测接口精确清单

数据源（只读）：`logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports`（含逐符号 `library`/`symbol`/`weak`/`bound` 字段；三库非弱导入分别为 15、55、61 个）。`check_sdk_abi.py` 每次运行直接从该 JSON 计算静态覆盖数并输出，同时扫描来宾测试源码输出被调用的符号数：

```
D5_COVERAGE /usr/lib/libsqlite3.dylib 55/55 missing=-
GUEST_CALLED /usr/lib/libsqlite3.dylib called=85/85 uncalled=-
D5_COVERAGE /usr/lib/libxml2.2.dylib 60/61 missing=_xmlCleanupParser
GUEST_CALLED /usr/lib/libxml2.2.dylib called=82/84 uncalled=_xmlBufContent,_xmlBufUse
D5_COVERAGE /usr/lib/libz.1.dylib 15/15 missing=-
GUEST_CALLED /usr/lib/libz.1.dylib called=29/29 uncalled=-
```

### 6.1 各库精确数字与未覆盖明细

1. **`/usr/lib/libz.1.dylib`**
   - D5 静态覆盖：**15/15**；D5 来宾行为测试：**15/15**。
     （`_adler32`、`_crc32`、`_deflate`、`_deflateBound`、`_deflateEnd`、`_deflateInit2_`、`_deflateInit_`、`_deflateParams`、`_deflateReset`、`_deflateTune`、`_inflate`、`_inflateEnd`、`_inflateInit2_`、`_inflateInit_`、`_inflateReset` 全部在往返、损坏、流式/重置用例中验证返回值与数据。）
   - 扩展绑定 14 个（`compress`、`compress2`、`uncompress`、`compressBound`、`zlibVersion`、`zlibCompileFlags`、`gzopen`、`gzread`、`gzwrite`、`gzclose`、`gzerror`、`gzflush`、`gzeof`、`gzseek`）也全部在来宾测试中被调用验证（总绑定 29/29 被调用）。

2. **`/usr/lib/libsqlite3.dylib`**
   - D5 静态覆盖：**55/55**；D5 符号在来宾测试中被调用并断言返回/回调行为：**55/55**。
   - 其中 **52 个验证常规语义**；另外 **3 个仅验证受限语义**（`_sqlite3_create_module` 只测注册成功未建虚拟表，`_sqlite3_declare_vtab` 只测非声明上下文返回 `MISUSE`，`_sqlite3_file_control` 只测未知 opcode 返回 `NOTFOUND`），已在 §4.3 明确列出。
   - 扩展绑定 30 个，全部被来宾测试调用验证（总绑定 85/85 被调用）。

3. **`/usr/lib/libxml2.2.dylib`**
   - D5 静态覆盖：**60/61**；D5 来宾行为测试：**58/61**（即已绑 60 个中的 58 个）。
   - 未绑定的 D5 符号（1 个）：`_xmlCleanupParser`（原因见 §5.2）。
   - 已绑定但**未做来宾行为测试**的 D5 符号（2 个）：`_xmlBufContent`、`_xmlBufUse`。
     - 原因：宿主 `libxml2.so.16` 导出这两个 `xmlBuf*` 读取函数（且符号签名与 SDK 一致），因此可真实静态绑定；但宿主 2.15 已**不再导出** `xmlBufCreate`/`xmlBufAdd`/`xmlBufFree`（已用头文件与 `nm` 核实），当前绑定面中没有任何能创建独立 `xmlBuf*` 的函数；把 `xmlBufferCreate()` 返回的旧式 `xmlBuffer*` 传给 `xmlBuf*` 属于未验证指针混用，故不做伪测试。这两个符号只进入 `.tbd` 和 `bindings.txt` 提供真实宿主符号地址，不计入行为测试数。
   - 扩展绑定（非 D5）共 24 个，**全部在来宾测试中被调用验证**（总绑定 84 个中 82 个被调用，未调用的恰好就是上述两个 D5 `xmlBuf*` 函数）。

### 6.2 其它未绑定的接口族（非 D5 强导入，本阶段不纳入）

- libxml2：`xmlMemSetup`/`xmlGcMemSetup`/`xmlMemGet`（全局分配器替换会干扰宿主 libxml2 内存配对，风险高）、`xmlSetExternalEntityLoader`（防止来宾覆盖安全 loader）、`xmlRegisterInputCallbacks`/`xmlRegisterOutputCallbacks`（全局 IO 回调覆盖风险）、XInclude（`xmlXIncludeProcess` 等，可能主动拉取文件/网络）、XPointer（宿主 2.15 已裁剪相关枚举/部分接口）、HTML 解析器（`html*` 独立安装语义）、XML Schema / RelaxNG（`xmlSchema*`/`xmlRelaxNG*`，加载 schema 涉及外部资源解析）以及高级 `xmlParserCtxt` 结构体直接字段访问接口。测试头 `.tbd` 只列了实际绑定的符号。
- SQLite：完整虚拟表方法执行、自定义排序规则（`sqlite3_create_collation`）、`sqlite3_blob_*` 增量 blob、WAL 钩子、备份 API（`sqlite3_backup_*`）等非 D5 核心 API 本次未绑定（绑定面聚焦 D5 55 个 + 常见核心 30 个接口）。
- zlib：`deflateSetDictionary`/`inflateSetDictionary`、`deflatePrime`/`inflatePrime`、自定义 `zalloc`/`zfree` 回调与 `gzgetc`/`gzputc` 等非 D5 非核心接口未在本次绑定清单内（已绑 29 个覆盖 D5 全部 15 个及常用 `compress*`/`gz*` 闭环）。

## 7. 测试与真实结果

测试目录 `tests/compat/commonlib/`：
- `include/min_zlib.h`、`include/min_sqlite3.h`、`include/min_xml2.h`、`include/min_libc.h`：完全由本模块编写，未改 `compat/include` 或 `tests/compat/include`；`min_zlib.h`/`min_xml2.h` 内嵌 `_Static_assert` 核对结构偏移。
- `libz.tbd`、`libsqlite3.tbd`、`libxml2.tbd`：`tbd-version: 4`，install-name 分别为三个完整路径，只列实际绑定的带下划线符号；链接时连同仓库只读 `tests/compat/libSystem.tbd`（经 `-L tests/compat -lSystem`）传给 clang/lld。
- `abi_check.c` + `check_sdk_abi.py`：宿主 ABI/常量核对、SDK ctypes LP64 模型偏移对比、`.tbd`/`bindings.txt`/`--exports` 三方一致性、`llvm-nm` 来宾未定义符号核对。
- `guest_zlib.c`、`guest_sqlite.c`、`guest_xml.c`：编译参数 `clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fno-builtin -fstack-protector-strong -O2 -Wall -Wextra -Wno-unused-function`，三个文件编译零警告。
- `run.sh`：接受可选 `$1`（私有 runner 绝对路径；默认 `$root/build/compat/macho-run`）。

### 7.1 两套私有 runner 结果

私有 runner 由 `bash logs/prepare-agent.sh G` 创建的 `logs/agent-G/compat-src` 构建（Clang 用 `CC=clang CXX=clang++`，GCC 用 `CC=gcc CXX=g++`，各自独立 `OUT`、`-j2`，全量干净重建均退出码 0 且构建日志 **0 行警告**；`common_libs.cpp` 单独使用 `-Wno-deprecated-declarations` 仅针对该文件，`-Wall -Wextra` 下无其它任何警告）。

| 编译器 | 私有 runner 路径 | 结果 | 来宾 PASS 数 |
|---|---|---|---|
| Clang | `logs/agent-G/build-clang/macho-run` | `commonlib fixtures: 16 passed, 0 failed`，退出码 0 | 16 |
| GCC | `logs/agent-G/build-gcc/macho-run` | `commonlib fixtures: 16 passed, 0 failed`，退出码 0 | 16 |

两套 runner 输出的 `PASS` 名称集合经 `diff` 比对**完全一致**（16 项）：
`PASS commonlib_zlib_roundtrip`、`PASS commonlib_zlib_corrupt`、`PASS commonlib_zlib_stream_gz`、`PASS commonlib_zlib_versions`、`PASS commonlib_sqlite_memory_tx`、`PASS commonlib_sqlite_file_reopen`、`PASS commonlib_sqlite_utf16_misc`、`PASS commonlib_sqlite_config_trace_vtab`、`PASS commonlib_xml_ns_text`、`PASS commonlib_xml_bad_syntax`、`PASS commonlib_xml_xxe_deny`、`PASS commonlib_xml_local_file`、`PASS commonlib_xml_reader_xpath_regexp`、`PASS commonlib_xml_push_sax`、`PASS commonlib_xml_error_cb`、`PASS commonlib_xml_zero_network_connections`。

必测场景覆盖对照：
1. 64 KiB 含中文 UTF-8、NUL 区段、伪随机字节 `compress2`→`uncompress` 逐字节一致、`crc32`/`adler32` 前后与分段一致；空输入压缩/解压边界（`commonlib_zlib_roundtrip`）。
2. 截断一半（`uncompress` 与流式 `inflate` 均非 `Z_OK`）、篡改末尾校验字节精确返回 `Z_DATA_ERROR`、篡改中段多字节均非 `Z_OK` 且不崩溃（`commonlib_zlib_corrupt`）。
3. 小块流式 `deflateInit_`/`deflateInit2_`/`deflate`/`deflateEnd` 与 `inflateInit2_`/`inflate`/`inflateEnd`，另测 `deflateTune`/`deflateBound`/`deflateParams`/`deflateReset`/`inflateReset`；`gzopen`/`gzwrite`/`gzflush`/`gzclose` 与 `gzopen`/`gzread`/`gzeof`/`gzerror`/`gzseek` 在非 ASCII 路径 `<tmp>/压缩 测试.gz` 往返一致（`commonlib_zlib_stream_gz`）；SDK 宏与 `zlibVersion()` 及版本拒绝负例（`commonlib_zlib_versions`）。
4. SQLite 内存库 `sqlite3_open(":memory:")`、`exec` 建表、中文 `bind_text`（`SQLITE_TRANSIENT` 源覆写 + `SQLITE_STATIC` 各测）、`int`/`int64`/`double`/`NULL`/`blob`，`BEGIN`/`COMMIT` 与 `BEGIN` 改删后 `ROLLBACK` 不可见，`prepare_v2`+`bind_*`+`step` 循环与 `column_*` 精确核对，`UNIQUE` 冲突返回 `SQLITE_CONSTRAINT`(19) 与 `errmsg` 非空（`commonlib_sqlite_memory_tx`）。
5. `<tmp>/数据 子目录/` 非 ASCII 路径 `.sqlite` 文件提交后全部 finalize、`sqlite3_close` 返回 `SQLITE_OK`，重开确认已提交数据在而回滚数据不在；`sqlite3_exec` 回调核对 `argc`/`argv`/`colname`（`commonlib_sqlite_file_reopen`）。
6. XML 默认命名空间与 `office` 前缀命名空间中文 XML，root `name`/`type`/`ns->prefix`/`ns->href`，`xmlNodeGetContent`（`&amp;` 展开为 `&`）、`xmlFirstElementChild`/`xmlNextElementSibling`/`xmlChildElementCount` 遍历、`xmlGetProp`/`xmlGetNsProp` 读取后 `xmlFree`，`xmlBuffer`+`xmlNodeDump` 与 `xmlDocDumpMemory` 序列化再 `xmlReadMemory` 验证一致，`xmlNewDoc`/`xmlNewNode`/`xmlNewChild`/`xmlNewProp`/`xmlCopyNode` 建树与释放（`commonlib_xml_ns_text`）。
7. 第 3 行不闭合 XML 用 `XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING` 解析返回 `NULL`，`xmlGetLastError()` 非 NULL、`code != 0`、`line == 3`；另有截断、`xmlParseMemory`、`xmlReadDoc` 测试（`commonlib_xml_bad_syntax`）。
8. 零网络/本地外部实体拒绝（`commonlib_xml_xxe_deny` + `commonlib_xml_zero_network_connections`），并有本地 XML 正常读取正对照（`commonlib_xml_local_file`）。
9. 未依赖 Agent E 的 `tools/ooxml_check.py` 或 `tests/compat/ooxml_gen.py`（不耦合、不修改其文件）；三库闭环独立成立，为 D28–D32 的 OOXML XML/ZIP 解压结构处理提供已验证基础。与 D10 的关系：D10（libSystem 文件/目录接口）由并行模块负责，本模块来宾文件 I/O 验证均通过宿主 zlib/SQLite/libxml2 自身文件接口完成，测试前需要的子目录和种子文件由 `run.sh` 在宿主临时目录内准备好。

## 8. 主集成者合入说明

### 8.1 文件合入

以下文件已在仓库指定位置就位（均为新增，不需要覆盖任何现有文件）：
- `compat/common_libs.h`、`compat/common_libs.cpp`（复制或提交即可）
- `tests/compat/commonlib/**`（整目录新增）

主集成者还需修改仓库级共享文件（本任务未改动它们）：

1. **`compat/Makefile`**（合入以下精确片段，不改动其它编译选项）：
   - 在 `OBJS` 列表末尾追加 `$(OUT)/common_libs.o`（注意行尾续行反斜杠）。
   - 在链接规则中把 `-lz -lsqlite3 $(shell $(PKG_CONFIG) --libs libxml-2.0)` 放在 **`$(LLVM_LIBS)` 之后**（避免静态库链接顺序问题）：
     ```make
     $(OUT)/macho-run: $(OBJS)
     	$(CXX) $(LDFLAGS) -o $@ $^ $(LLVM_LIBS) -lz -lsqlite3 $(shell $(PKG_CONFIG) --libs libxml-2.0) $(PDF_LIBS) $(PNG_LIBS) $(ICU_LIBS) -lm -pthread
     ```
   - 为 `common_libs.o` 添加 libxml2 头路径和仅针对该文件的 deprecation 豁免：
     ```make
     $(OUT)/common_libs.o: CPPFLAGS += $(shell $(PKG_CONFIG) --cflags libxml-2.0)
     $(OUT)/common_libs.o: CXXFLAGS += -Wno-deprecated-declarations
     ```
     对象名是 `$(OUT)/common_libs.o`（源文件 `compat/common_libs.cpp` 由现有通用规则 `$(OUT)/%.o: %.cpp` 编译，自动链接进 `macho-run`）。
     注：私有快照合入 `llvm-config` 生成的 `LLVM_LIBS` 已含 `-lz` 等系统库依赖，把 `-lz -lsqlite3 -lxml2` 放在 `$(LLVM_LIBS)` 后已用 Clang 和 GCC 全量链接验证成功。
2. **`compat/bindings.cpp`**：
   - 顶部加入 `#include "common_libs.h"`（**不需要再加任何其它头文件**，因为 `bindings.txt` 所有地址都在 `namespace guest_commonlibs` 下，3 个 `extern "C"` 声明也已在该命名空间头文件中给出）。
   - 将 `tests/compat/commonlib/bindings.txt` 中全部 **198 行**以 `BIND(` 开头、以 `,` 结尾的行原样粘贴到 `const Binding bindings[] = {` 数组内部（本模块的私有 `bindings.cpp` 正是这样做的，并通过了 `--exports` 逐符号一致性校验）。
   - `bindings.txt` 中用注释行明确分块标出 `=== libz (/usr/lib/libz.1.dylib) ===`（29 行）、`=== libsqlite3 (/usr/lib/libsqlite3.dylib) ===`（85 行）、`=== libxml2 (/usr/lib/libxml2.2.dylib) ===`（84 行）。若仓库当前 `bindings[]` 已有其它阶段合入的符号，请避免同名 `(安装名, 符号)` 重复条目。

### 8.2 合入后复验命令（不覆盖默认 runner 的私有方式）

```bash
# 在独立临时源副本合入仓库 bindings.cpp/Makefile 后，用独立 OUT 构建并运行：
bash tests/compat/commonlib/run.sh /absolute/path/to/private/macho-run
# 或直接复验本任务已验证的私有 runner：
bash tests/compat/commonlib/run.sh "$PWD/logs/agent-G/build-clang/macho-run"
bash tests/compat/commonlib/run.sh "$PWD/logs/agent-G/build-gcc/macho-run"
```

### 8.3 剩余风险 / 合入注意点

- `_xmlCleanupParser`（D5 libxml2 强导入）未绑定：若只合入本模块而不补充退出策略，Word 对 `libxml2.2.dylib` 的完整静态绑定仍会在 `_xmlCleanupParser` 处报告未解析（本任务按说明书明确要求首版不绑）。其它 60 个 D5 libxml2 强导入均可静态解析。
- `_xmlBufContent`/`_xmlBufUse` 仅静态绑定、未行为测试；若真实应用调用路径涉及它们，需先确认其 `xmlBuf*` 来源再补测。
- SQLite 可变参数接口（`sqlite3_config`/`sqlite3_db_config`/`sqlite3_mprintf`）依赖 x86_64 SysV ABI；本任务只覆盖 x86_64，不支持 arm64 或其它 ABI。
- `deny_external_entity_loader` 是进程级全局状态（`macho-run` 每个来宾独立进程内安全）；宿主进程内若还有其它代码依赖 libxml2 外部实体加载，会与该拒绝策略冲突（当前 `macho-run` 宿主侧只有来宾解析用到 libxml2）。
- `xmlSAXHandler`/`xmlNode`/`xmlDoc` 等公开结构偏移按 x86_64 LP64 钉死；来宾代码不应混用 SAX1 与 `xmlSAX2InitDefaultSAXHandler` 产生的默认 SAX2 回调槽位（§3.3 已说明，宿主原生同样不安全）。
