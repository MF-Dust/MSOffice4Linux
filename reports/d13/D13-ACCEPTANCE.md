# D13 阶段验收记录（通用库、数据库和 XML）

**状态：`通过`（范围限定为自建本地输入与首版本地离线场景；对个别库的特定扩展接口有明确未绑定/受限边界，见第 4 节，不外推为完整 zlib/SQLite/libxml2 全功能认证）。**

## 1. 交付与验收对应
- 模块：`compat/common_libs.h`、`compat/common_libs.cpp`（195 个 `wrap_*` 包装 + 3 个直接绑定的宿主纯 C 可变参数函数），共 **198 条**精确安装名绑定（`libz` 29、`libsqlite3` 85、`libxml2` 84）。
- 配套 OOXML 结构检查基础（由并行代理 E 交付，提前覆盖 D28–D32 夹具）：
  - 生成器 `tests/compat/ooxml_gen.py`（纯标准库、字节级确定性 ZIP）：Word `W0–W4`、Excel `E0–E4`、PowerPoint `P0–P4` 正例及 11 个负例（含 PPTX 非文件名页序变体、跨表公式、OMML 公式、内嵌 PNG、图片/表格/主题/备注/切换）。
  - 只读校验器 `tools/ooxml_check.py`：执行 ZIP CRC/重复/加密标志检查、`[Content_Types].xml` 与主部件匹配、OPC 关系源目录解析与内部目标存在/越界检查/外部 `file://` 与悬空 `r:id` 拒绝、XML 解析与 XXE 外部实体拒绝、`sharedStrings` 越界检查、按 `p:sldIdLst` 关系解析 PPTX 真实页序，输出 `source_sha256`（验证源文件未改）与 `semantic_summary`（与 ZIP 压缩级别/时间戳/XML 缩进变化无关的语义摘要）。
- 测试结果：
  - `tests/compat/commonlib/run.sh`（已接入 `tests/test_compat.sh`）：GCC 与 Clang 集成 runner 各 **16/16 PASS**（含本机回环 TCP 监听连接计数 **0**、本地随机 canary 文件零泄漏断言）。
  - `python3 -B tests/test_ooxml_check.py`：**15 项测试全部 `OK`**（含两次生成字节 sha256 一致、重打包语义摘要稳定、页序关系解析、源文件前后 sha256 不变、11+ 类损坏负例拒绝）。
  - 正式全量回归 GCC/Clang 各 **399/399 PASS**（`logs/word-plan-oqDHtUHG/formal-wave1-final/`）。

## 2. 对照计划 D13 验收标准

| 验收点 | 结论与证据 |
|---|---|
| 压缩解压字节一致，截断数据报错 | 通过：含中文/UTF-8、NUL、随机字节 64 KiB 往返逐字节 `memcmp` 一致，`crc32` 一致；流式 `deflate`/`inflate` 多块拼接字节一致（按 zlib 契约容忍非致命 `Z_BUF_ERROR` 以最终 `Z_STREAM_END` 与字节相等判成功）；截断一半压缩流与篡改字节均返回非成功错误码不崩溃；非 ASCII 路径 `.gz` 文件 `gzopen/gzread/gzwrite` 往返一致 |
| 提交数据重开可读，回滚后未提交的修改不可见 | 通过：内存库 `BEGIN/COMMIT` 与 `BEGIN/ROLLBACK` 断言；中文 `bind_text`（`SQLITE_TRANSIENT` 与 `SQLITE_STATIC`）、int/int64/double/NULL 绑定与 `column_*` 读取精确；非 ASCII 路径临时 `.sqlite` 文件提交关闭重开后数据持久化；`UNIQUE` 约束冲突返回 `SQLITE_CONSTRAINT` 且 `sqlite3_errmsg` 非空；`sqlite3_exec` 回调参数与列名值核对；释放方严格分离（`sqlite3_malloc`/`mprintf` 配对 `sqlite3_free`，借用指针不 free） |
| XML 保留命名空间和文本，格式错误可定位 | 通过：默认与带前缀命名空间、中文文本、`&amp;` 实体展开、属性读取与释放、兄弟/子节点遍历、`xmlBuffer`/`xmlNodeDump` 与内存序列化后重解析一致；第 3 行构造的坏 XML 返回 `NULL` 且 `xmlGetLastError` 非空、`code != 0`、`line` 正确反映位置 |
| 仅使用自建本地输入，不加载任意远程资源 | 通过：`xmlSetExternalEntityLoader` 安装进程级拒绝 loader（本地文件主文档采用线程局部单次精确 URL 预算放行一次，外部 DTD/实体一律拒绝）；所有解析包装强制 `XML_PARSE_NONET` 且拒绝非 `file://` 远程 scheme 的 `xmlReadFile`/TextReader 文件名；强制 `NOENT` 与 `xmlSubstituteEntitiesDefault(1)` 下对 loopback HTTP URL 与本地随机 canary 文件的 XXE 测试中：**TCP accept 连接计数 == 0**，且节点文本、序列化、stdout/stderr 均不含 canary 内容 |
| 形成 D28–D32 共用的 OOXML 结构检查基础 | 已交付并自测通过（`tools/ooxml_check.py`、`tests/compat/ooxml_gen.py`，13 正例 + 11 负例，语义摘要与源文件保护分开） |

## 3. ABI 与版本核验
- `z_stream` 112B 布局与 SDK `zlib.h`（`ZLIB_VERSION "1.2.12"`）字段偏移一致；宿主 zlib-ng `1.3.1.zlib-ng` 的 `deflateInit_`/`inflateInit_` 同时接受 SDK `"1.2.12"` 版本串与 `zlibVersion()`（均返回 `Z_OK`，错误版本/尺寸返回 `Z_VERSION_ERROR=-6`）。
- `sqlite3_threadsafe() != 0`；核心常量与 SDK `sqlite3.h` 一致。
- libxml2 公开结构核对 129 个字段偏移（`xmlNs`、`xmlNode`、`xmlDoc`、`xmlError`、`xmlSAXHandler`、`xmlXPathObject`、`xmlNodeSet` 及 `xmlAttr` 前 12 字段偏移一致、尾部 host 多一个 `id` 指针使 `sizeof` 由 96 变 104——已在适配与测试中精确处理）；58 个 SDK 常量/枚举值核对一致。
- 每次 `run.sh` 运行自动核对 `bindings.txt`、`libz/libsqlite3/libxml2.tbd`、runner `--exports` 三者集合完全相等无重复；无 `upstream/` 时用 `sdk_constants_snapshot.json`（现场 SDK 存在时会比对快照一致性）并如实输出 `sdk_source=snapshot`。

## 4. 静态覆盖、行为覆盖与明确边界（不混同）
以下 D5 覆盖为 **`历史静态推断`**（按 `Word.json` 已存 `system_imports` 列表对当前绑定集合计算，非 Office 运行实测）：

| 库（完整安装名） | 本模块绑定符号数 | D5 Word 强导入静态命中 | 经来宾行为测试的 D5 强导入 | 未覆盖/受限明细 |
|---|---:|---:|---:|---|
| `/usr/lib/libz.1.dylib` | 29 | **15/15** | **15/15** | 自定义 `zalloc/zfree` 非默认回调等未逐一组测 |
| `/usr/lib/libsqlite3.dylib` | 85 | **55/55** | **55/55 中 52 个常规语义 + 3 个受限语义** | 受限 3 项：`_sqlite3_create_module` 仅验证注册返回 OK（未实例化虚拟表）；`_sqlite3_declare_vtab` 仅验证非声明上下文返回 `SQLITE_MISUSE`；`_sqlite3_file_control` 仅验证未知 opcode 返回 `SQLITE_NOTFOUND` |
| `/usr/lib/libxml2.2.dylib` | 84 | **60/61** | **58/61** | `_xmlCleanupParser` 有意**未绑定**（进程级全局状态清理，在来宾退出协调未就绪前绑定会影响后续解析，不伪造空桩；因此 Word 此强导入仍未满足）；`_xmlBufContent`/`_xmlBufUse` 绑定真实宿主地址但**仅静态覆盖未做行为测试**（宿主 2.15 不导出 `xmlBufCreate`，无合法构造 `xmlBuf*` 接口用于测试，拒绝混用旧式 `xmlBuffer*` 指针） |

- 合计三库 D5 131 个强导入：**静态绑定 130/131，行为验证 128/131（其中 3 个为受限语义）**。
- 其他未覆盖项：SAX1/SAX2 回调槽混用不支持；`xmlXPathContext` 等复杂私有布局未做完整覆盖；SQLite 虚表完整生命周期、多进程 `SQLITE_BUSY` 锁竞争未做完整领域覆盖。
- OOXML 校验器**不做**完整 XSD 校验、**不计算** Excel 公式（不拿 `<v>` 缓存值代替重算验证）、**不做**排版渲染；真实 Office 打开/另存/放映均未授权未执行，D28–D32 不能据夹具就绪宣称通过。
