# 自建 OOXML 样例生成器与结构校验器说明（D13 基础 / D28–D32 夹具）

本文档对应并行任务 E 的交付：纯 Python 标准库实现的确定性 OOXML 正反例生成器、只读结构校验器与规范化语义摘要提取器，以及自包含 `unittest` 测试。**本报告只证明宿主机静态/语义结构检查通过，不代表真实 Word、Excel 或 PowerPoint 已完成打开、编辑、重算、渲染或放映。**

## 1. 交付文件与运行命令

仅新增以下 4 个文件（未改 `tools/README.md`，未做任何 `git add/commit`）：

- `tools/ooxml_check.py`：只读 OPC/OOXML 校验器与语义摘要提取器（纯标准库）。
- `tests/compat/ooxml_gen.py`：确定性无宏离线样例生成器（纯标准库）。
- `tests/test_ooxml_check.py`：`unittest` 测试，全部输入/输出在 `tempfile.TemporaryDirectory()` 内生成，不依赖外部目录、网络或已安装应用。
- `reports/d9/ooxml-notes.md`：本报告。

### 已实际运行的命令与真实结果

在仓库根目录执行：

```bash
python3 -B tests/test_ooxml_check.py -v
```

真实结果：**Ran 15 tests，`OK`（15/15 通过，0 失败、0 错误）**，耗时约 7–15 秒（随机器负载波动）。15 个测试方法覆盖正例语义、确定性、CLI、生成器负例、ZIP/CRC/加密位负例、Content_Types/主部件负例、关系与 XXE 负例、公式/共享字符串负例、关系页序、源文件保护和跨重压缩语义摘要稳定性。

另验证了从仓库外工作目录运行，证明路径自包含：

```bash
(cd /tmp && python3 -B /home/mf/MSOffice4Linux/tests/test_ooxml_check.py)
# 结果：Ran 15 tests ... OK
```

并用 `timeout 30`、`ulimit -c 0`、stdin `</dev/null` 对生成器 CLI 和校验器 CLI 做了命令行冒烟验证（退出码 0/1/2 均符合契约）。测试内部所有子进程均设置 `stdin=subprocess.DEVNULL` 与 `timeout=30`，并传 `-B` 与 `PYTHONDONTWRITEBYTECODE=1` 避免在仓库内写 `.pyc`。

> 本任务全部代码为 Python 标准库，不需要 C 兼容层构建，因此未运行 `logs/prepare-agent.sh` 或任何 `make`，避免在“仅 4 个路径可写”的硬边界外产生快照文件或干扰并行代理。全程未访问真实 Office、`dprefix-*`、Darling、网络或 `upstream/`。

## 2. 生成器用法与样例清单

### CLI 与 Python API

```bash
# 生成全部正例与负例（默认），stdout 输出 JSON：{键: 绝对路径}
python3 -B tests/compat/ooxml_gen.py /tmp/ooxml-out

# 只生成部分样例
python3 -B tests/compat/ooxml_gen.py /tmp/ooxml-sub --only W0,W1,E2,P3
```

```python
paths = ooxml_gen.generate_all(out_dir, cases=None, marker=None) -> dict[str, str]
blob = ooxml_gen.build_docx("W1", marker="可选自定义标记种子")
blob = ooxml_gen.build_xlsx("E2", a1_value=2, a2_value=7)   # A2=7 的重算对照输入
blob = ooxml_gen.build_pptx("P1", slide_order_mode="shuffled")
blob = ooxml_gen.build_presentation("P1", slide_order=[3, 1, 2])
path = ooxml_gen.generate_pptx_with_slide_order(path, case="P1", slide_order_mode="shuffled")
png  = ooxml_gen.make_png(width=4, height=3)
```

`cases` 选择规则：

- `cases=None`：返回全部 **13 个正例键 + 11 个负例键**（共 24 个文件）。
- 传入精确键（列表或逗号分隔字符串）则只生成这些键；`"E4"`、`"P4"` 分别展开为各自的 `E4_*` / `P4_*` 负例组；`"W4"` 只指 W4 正例长路径文档，W4 负例用 `"W4_*"` 或精确负例键选择。
- 非法样例键在生成器 CLI 中退出码为 **2**。

### 正例（13 个，全部 `validate()` 通过且无警告）

| 键 | 文件/位置 | 内容与结构要点 |
|---|---|---|
| `W0` | `W0.docx` | 单空段落 + `sectPr`，`styles.xml`（Normal/Heading1/Hyperlink） |
| `W1` | `W1.docx` | 4 段中英文段落，默认标记 `UNIQUE-W1-中文-0001`…`-0004`，含中文标点与多 run 段落；支持 `marker` 参数 |
| `W2` | `W2.docx` | `Heading1` 样式标题、`w:b`/`w:i` run、3×3 表格（含 `12`、`34`、`中文甲` 等已知文本）、`w:br w:type="page"` 分页 |
| `W3` | `W3.docx` | `word/media/image1.png`（用 `zlib`+`struct` 生成、CRC 正确的 **4×3 RGB PNG**）、`header1.xml`/`footer1.xml` 及 `sectPr` 中的 `headerReference`/`footerReference`、`w:hyperlink r:id="rId5"` 外部超链接、OMML `m:oMath`（分数 `m:f` + `x` 的上标 `m:sSup`） |
| `W4` | `out/W4/长 路径 子目录层级 01/.../W4_long_path.docx` | 放在 20 层含中文与空格的外层目录下（全路径长度 > 260 字符），内容为合法 W3 级结构并含 `W4 长路径正例标记 LONG-PATH-OK-中文`；zip 内部 entry 名仍为简单 ASCII |
| `E0` | `E0.xlsx` | 单空工作表最小工作簿（含 `styles.xml`） |
| `E1` | `E1.xlsx` | int `42`、float `3.1415`、共享字符串 `t="s"` 中文、inlineStr、`numFmtId="14"` 日期（serial `45292`）、自定义 `numFmtId="164"` 货币 `¥#,##0.00`、显式空单元格 `D1` 与缺省单元格 `D2` |
| `E2` | `E2.xlsx` | 两个工作表 `数据` 与 `汇总`（另有共享字符串单元格）：`数据!A1=2`、`A2=3`、`B1` 为 `<f>SUM(A1:A2)</f><v>5</v>`；`汇总!A1` 为 `<f>数据!B1</f><v>5</v>`；`calcPr fullCalcOnLoad="1"` |
| `E3` | `E3.xlsx` | `汇总`/`Data` 两表，共享字符串；合并 `A1:C1`、`autoFilter ref="A3:C6"`、冻结窗格 `xSplit="1" ySplit="1" state="frozen"`；完整链路 `worksheet -> drawing -> (media image + chart)`，最小 `barChart` 引用 `Data!$A$2:$A$4` 等区域 |
| `P0` | `P0.pptx` | 1 张空白幻灯片；完整闭合链 `presentation -> slideMaster1 -> slideLayout1`、master -> theme1、layout -> master（回指）、slide -> layout |
| `P1` | `P1.pptx` | 3 页标题依次为 `第一页 标题 A`、`Slide Two 标题 B`、`第三页 中文 C`，各页含中英文正文 |
| `P2` | `P2.pptx` | 在 3 页基础上第 1 页含图片 `p:pic`/`a:blip r:embed`（`ppt/media/image1.png`）、`p:graphicFrame/a:tbl` 表格、坐标不同的多个形状（`移动形状 A`、`移动形状 B` 等）、母版主题引用、备注页链 `slide1 -> notesSlide1 -> notesMaster1 -> theme2`（备注含 `Notes-Alpha-001` 已知文本，且 `presentation` 含 `notesMasterIdLst`） |
| `P3` | `P3.pptx` | 含 P2 全部结构，并在第 1 页 `p:clrMapOvr` 之后带 `<p:transition spd="med"><p:fade/></p:transition>` |

### 负例（11 个，位于 `OUT_DIR/negative/`，全部 `validate()` 返回 `ok=False`）

- Word（W4 负例键）：`W4_corrupt_zip`（`not_zip`）、`W4_missing_part`（删 `word/media/image1.png` -> `unresolved_target`）、`W4_bad_xml`（`malformed_xml`）、`W4_traversal_rel`（`../../escape.xml` -> `unsafe_target`）、`W4_missing_ct`（`missing_content_types`）。
- Excel（E4 负例键）：`E4_corrupt_zip`（`not_zip`）、`E4_bad_sheet_xml`（`malformed_xml`）、`E4_traversal_rel`（`../../../outside.xml` 从 `xl/worksheets` 越出包根 -> `unsafe_target`）。
- PowerPoint（P4 负例键）：`P4_corrupt_zip`（`not_zip`）、`P4_bad_slide_xml`（`malformed_xml`）、`P4_missing_slide`（`missing_slide_part`、`unresolved_target`）。

注意 OPC 相对解析的精确语义：源部件 `xl/worksheets/sheet1.xml` 的目录是 `xl/worksheets/`，所以 `../../outside.xml` 规范化后是包根内的 `outside.xml`（不会越出包根，但目标不存在会报 `unresolved_target`）；从 `word/document.xml` 目录出发 `../../escape.xml` 则越出根目录（`unsafe_target`）。测试同时覆盖了这两种情形。

### 字节级确定性

- 所有 entry 使用固定 `ZipInfo(filename, date_time=(2020, 1, 1, 0, 0, 0))`、`compress_type=ZIP_DEFLATED`、固定 entry 顺序、固定 XML 声明 `<?xml version="1.0" encoding="UTF-8" standalone="yes"?>` 与固定关系 ID。
- 测试对两个不同父路径下的全部 **24 个文件**（含负例）比较 SHA-256，全部一致。外层中文/长路径不影响 zip 内 entry 名或字节。

## 3. 校验器用法、判定规则与错误码

### CLI 与退出码

```bash
python3 tools/ooxml_check.py FILE [--expect-type docx|xlsx|pptx] [--expect-kind KIND] [--json]
```

- 退出码：`0` 全部通过；`1` 结构/完整性失败（非 JSON 模式在 stdout 打印中文原因与错误码列表；`--json` 输出 JSON 到 stdout）；`2` 参数错误（argparse 参数非法、`--expect-type` 与 `--expect-kind` 冲突、`--expect-kind` 非已知值）。
- `--expect-kind` 支持 `docx/xlsx/pptx`、`word/excel/powerpoint`、`ppt` 以及 `W0`–`W4` / `E0`–`E4` / `P0`–`P4`（映射为对应期望主类型，用于 CLI 快速指定家族）。

JSON 结果字段：

- `ok`：布尔值。
- `kind`：`"docx" | "xlsx" | "pptx" | None`（由主部件 ContentType 推断，主部件缺失时回退路径前缀）。
- `source_sha256`：校验开始前磁盘文件 SHA-256（只用于证明校验前后源文件未被改动）。
- `zip_entries`：排序后的非目录 entry 名列表；另附 `zip_entry_count` 整数计数。
- `errors`：`[{"code": ..., "message": 中文原因, "part": ...}]`；另附 `error_codes`（去重排序的字符串码列表）和 `warnings`。
- `external_relationships`：记录所有 `TargetMode="External"` 关系的 `source/id/type/target`，只记录不访问。
- `summary` 与 `semantic_summary`：同一规范化语义摘要对象。

### Python API

- `validate(path, expected_type=None) -> dict`：不抛异常（非字符串 path 也返回 `bad_parameter`）。全程只读 `'rb'` 打开；记录磁盘前后 SHA-256、内存字节 SHA-256 并互相核对，不一致报 `source_modified`。
- `extract_summary(path) -> dict`：返回 `semantic_summary`（基于 `validate` 的只读解析结果，不修改输入文件）。

### 已覆盖的四组校验与错误码

1. **ZIP 完整性**
   - 非普通文件：`not_file`；无法作为 ZIP 打开：`not_zip`。
   - `ZipFile.testzip()` 与逐条目读取校验 CRC-32/解压流：`bad_crc`。
   - 精确重复 entry 名或规范化后重名：`duplicate_entry`。
   - entry 以 `/`、`\` 开头、含反斜杠、含 `.`/`..` 异常路径段或越出包根：`unsafe_target`。
   - 非目录 entry `flag_bits & 0x1` 或读取时需要密码：`encrypted_entry`（测试用二进制补丁真实设置 local/central header 的 bit 0 验证）。
2. **内容类型与主部件**
   - 缺 `[Content_Types].xml`：`missing_content_types`；XML 坏或根/字段非法：`bad_content_types`（同时报 `malformed_xml` 若 XML 不可解析）；`ContentType`/`Extension`/`PartName` 为空或越界均拒绝。
   - 缺 `_rels/.rels`：`missing_root_rel`；缺 `officeDocument` 内部关系或主部件文件缺失：`missing_main_part`（关系目标不存在同时报 `unresolved_target`）。
   - 主部件路径**从 `_rels/.rels` 的 `officeDocument` 关系解析**，不写死 `word/document.xml` 等文件名（测试将主部件移动到 `word/alt/main-renamed.xml` 并同步移动其 `.rels` 验证通过）。
   - 主部件有效 ContentType（Override 优先，Default 兜底）必须等于该类型对应的 main+xml，且 Override 与主类型一致：`wrong_content_type`；`--expect-type` / `expected_type` 不匹配同码。
3. **关系目标与 `r:id`**
   - 解析根 `_rels/.rels` 和包内全部 `.rels`：校验 `Relationships` 根命名空间、`Id` 非空且单文件唯一、`Type`/`Target` 非空、`TargetMode` 合法（`bad_relationships`）。
   - 内部 Target 按**源部件所在目录**用 POSIX 规则解析（支持 `Target="../customXml/item1.xml"` 解析为 `customXml/item1.xml`、`media/image1.png` 解析为 `word/media/image1.png`），最多做 4 轮百分号解码（覆盖 `%20`、`%2e%2e`、双重编码 `%252e%252e`），忽略 `#fragment`。
   - 反斜杠、URI scheme 混入内部 Target、控制字符、`..` 越出包根：`unsafe_target`。
   - 规范化后目标必须真实存在于 ZIP 非目录条目中（首版严格要求所有内部关系目标存在，无隐式白名单）：`unresolved_target`。
   - 非根 `.rels` 对应的源部件也必须存在（否则 `unresolved_target`）。
   - 所有非 rels XML 部件中的 `{.../relationships}id`、`embed`、`link` 属性（覆盖 `document.xml`、header/footer、worksheet、drawing、slide、`presentation.xml`、chart 等）必须在对应源部件 `.rels` 的 `Id` 集合中，否则报 `unresolved_rid`。因此即使负例新增了未被 XML 引用的坏关系 Target，也会因 Target 本身缺失/越界被拒绝。
4. **XML、XXE 防护与语义约束**
   - 所有 `.xml`、`.rels` 及 `[Content_Types].xml` 都用 `xml.etree.ElementTree` 解析；解析失败报 `malformed_xml`。
   - XML 原始字节含 `<!ENTITY`（含 `<! ENTITY` 空白变体，兼容 UTF-16 BOM）一律拒绝并报 `xml_entity_forbidden`，不做任何实体展开，不读取本地文件或网络资源（测试断言返回结果中不含 `/etc/passwd` 内容）。
   - 主部件根标签与命名空间：`w:document`、`s:workbook`、`p:presentation`，不符报 `bad_main_root`。
   - Excel：`t="s"` 单元格的 `<v>` 必须是有效整数且 `0 <= idx < len(sharedStrings)`（无共享字符串表时报错），否则 `invalid_shared_string_index`；`<f>` 存在但文本为空（`t="shared"` 的从属共享公式单元格除外）报 `empty_formula`；工作表 `r:id` 目标缺失额外报 `missing_xml`。
   - PowerPoint：按 `p:sldIdLst/p:sldId` 的 `r:id` 顺序解析 slide 目标；rId 缺失或目标不存在报 `missing_slide_part`，slide 根标签非 `p:sld` 报 `bad_slide_part`。不依赖 `slideN.xml` 文件名排序。

## 4. 外部超链接与离线策略

- 正例中**只有** `W3`（及基于 W3 的 `W4`）包含一条外部超链接关系：`Type=.../hyperlink`、`Target="https://example.invalid/"`、`TargetMode="External"`，正文 `w:hyperlink` 文字仅作展示。
- 生成器和校验器**从不发起任何网络连接或 DNS 请求**。校验器只检查 `TargetMode="External"` 属性并把外部目标记入 `external_relationships`；`https://` 超链接在首版视为用户主动点击才触发的可接受链接。
- 外部目标若以 `file:`（含 `file://`、`file:///` 和大小写变体）开头，报 `unsafe_target` 使 `ok=False` 并记录 warning，防止通过外部关系引用本地敏感文件。
- 正例不包含外部图片、外部图表数据、外部 OLE、宏（`vbaProject.bin`）、自定义自动拉取部件或加密。

## 5. 日期/货币/公式约定与语义摘要结构

### Excel 日期与 E2/E3 重算对照约定

- 工作簿 `workbookPr date1904="0"`，采用 Excel 1900 日期系统，epoch 为 **`1899-12-30`**（已计入 Excel/Lotus 1900 闰年偏移）。serial **`45292` = `2024-01-01`**。摘要中日历日期给出 `"2024-01-01"`，同时保留 `date_serial`（`45292`）与原始 `raw` 字符串。
- 货币自定义格式在 `xl/styles.xml` `numFmts` 定义：`numFmtId="164"`，`formatCode="¥#,##0.00"`；内建 `numFmtId="14"` 识别为日期。单元格摘要的 `type` 区分为 `number`、`text`、`date`、`currency`、`blank`、`boolean`、`error`。
- E2 精确语义：`数据!A1=2`、`A2=3`、`B1` `<f>SUM(A1:A2)</f><v>5</v>`，`汇总!A1` `<f>数据!B1</f><v>5</v>`。
- 重算对照：调用 `gen.build_xlsx("E2", a2_value=7)` 生成修改输入后的新文件（`A2=7`，两处缓存值均为 `9`，`<f>` 不变）。测试另构造了只把 `A2` `<v>` 改成 `7`、保留旧缓存 `<v>5</v>` 的文件，验证校验器仍通过且摘要同时报告 `formula="SUM(A1:A2)"`、`cached="5"`——**校验器绝不把 `<v>` 当公式、不根据 `<v>` 推断公式文本，也不执行公式计算**。

### `semantic_summary` 主要内容

- 通用：`kind`、`main_part`、`images`（按 part 排序的 `{part, size, sha256[, width, height]}`，基于媒体原始字节而非 ZIP 压缩字节）。
- DOCX：`paragraphs`（body 顶层段落 `w:t` 拼接）、`all_paragraphs`（含表格内段落）、`paragraph_styles`、`headings`、`tables`（三维列表 `table -> row -> cell`）、`bold_runs`、`italic_runs`、`page_breaks`、`hyperlinks`、`headers`/`footers`（按部件路径排序的 dict）与 `header_texts`/`footer_texts`、`math`（各 `m:oMath` 的 `m:t` 拼接，如 `12+x2`）、`math_fractions`、`formulas`/`formula_texts`（DOCX 下为 OMML 文本列表）。
- XLSX：`sheets`（按 `workbook.xml` 中 sheet 顺序；每项含 `name/part/cells/merges/auto_filter/freeze/drawings/charts/images`；`cells` 以坐标如 `"B1"` 为键，值含 `type/value/raw/formula/cached/numFmtId/numFmt/raw_type`）、`formulas`（`{sheet, cell, formula, cached, ...}` 列表）、`formula_texts`、`shared_strings`、`drawings`、`charts`（含 `c:f` 引用列表与 `bar_charts` 计数）。
- PPTX：`slides`（严格按 `p:sldIdLst` 关系顺序；每项含 `part/title/texts/text/shapes/pictures/tables/layout/notes/transition/has_transition`，`shapes` 含 `x/y/cx/cy` 整数坐标）、`slide_parts`、`titles`、`slide_count`、`masters/layouts/themes`、`notes`。

### `source_sha256` 与 `semantic_summary` 的区别

- `source_sha256` 只用于校验器自证“读取过程中源文件未被改动”（D29 另存/取消/只读场景也应在外层脚本独立记录原件哈希核对），**绝不能用作两次另存往返文件一致性的判据**。
- `semantic_summary` 用于 D29/D31/D32 重开内容比对，不受以下合理变化影响（测试中已逐项真实重打包验证三种类型均仍 `validate ok=True` 且摘要完全相等）：
  - `ZIP_STORED` vs `ZIP_DEFLATED`（不同压缩级别）、entry 物理顺序打乱/反转、`ZipInfo.date_time` 改为 1998/2024 年；
  - XML 元素间增加缩进空白、尾部换行、XML 声明内空白变化（只提取 `w:t`/`a:t`/`m:t`/`<f>` 文本和属性值，忽略元素间缩进 `.tail`）。

## 6. 未做的验证与已知边界（后续集成必须注意）

1. **未做完整 OOXML XSD schema 校验**：检查了 OPC 关键规则、关系闭合、关键根命名空间、主要父子结构与 Worksheet/Presentation 常见子元素顺序，但未引入 XSD 引擎，不能替代完整 schema 校验。
2. **不计算/重算公式**：不判断 `<v>` 缓存值是否正确，也不证明 `SUM(A1:A2)` 在 Excel 内重算结果为 5 或 9；D31.3 的真实重算必须由 Excel 在来宾内完成后再用本工具对比 `<f>` 与缓存 `<v>`。
3. **不做排版、渲染或显示效果验证**：分页后的实际页数、字体替换、图片显示尺寸/位置视觉效果、图表绘制效果、公式渲染效果、幻灯片母版视觉效果、切换动画和放映行为均不在静态结构检查范围内；截图/可见文本核对仍需 D28/D29/D30/D31/D32 在真实应用中完成。
4. **不支持范围外格式**：首版仅验证 Transitional 命名空间下的非宏、未加密 `.docx/.xlsx/.pptx` 主 ContentType（宏启用主类型、加密 OOXML 包、Strict OOXML 命名空间不在支持范围）；不解析 OLE 嵌入对象、ActiveX、SmartArt 复杂图形或外部数据源。
5. **严格关系目标策略**：首版要求所有内部关系 Target 都存在于 ZIP 中、所有非空 `r:id`/`r:embed`/`r:link` 都有对应关系。若未来 Office 另存文件出现冗余元数据关系指向已清理部件而被拒，需要结合 Office 实际输出评估是否调整白名单，目前按任务说明书从严执行。
6. **W4 只读/取消与 E4/P4 只读行为**：生成器只生成内容正例和损坏负例；对临时副本做 `chmod` 只读测试、取消对话框测试、错误目标写入恢复测试由外层 D28/D31/D32 测试脚本负责。本测试仅验证对只读/负例源文件调用 `validate()`/`extract_summary()` 前后字节与 SHA-256 完全不变（未在仓库内做 chmod 持久改动）。
7. **跨模块与真实 Office 集成项（待集成复验，本任务未执行）**：Word/Excel/PowerPoint 真实打开 W0–W3/E0–E3/P0–P3、Office 另存后的文件能否通过本校验器（Office 可能新增 docProps、theme、shared-formula 属性或重排关系 ID）、E2 改 A2=7 后真实重算缓存是否变为 9、PPTX 非文件名页序在真实 PPT 中编辑重排后的保持、外部超链接是否仅在点击时触发。本生成器针对 Office 常见 schema 结构编写，但最终以真实 Office 往返验证为准。

## 7. 留给主集成者的 `tools/README.md` 索引建议（本任务未修改该文件）

建议在 `tools/README.md` 的工具一览表中添加一行（放在 `macho_scan.py` 或静态分析工具附近）：

```markdown
| `ooxml_check.py` | 只读校验自建 OOXML（docx/xlsx/pptx）ZIP、Content_Types、关系闭合与 XML，提取与压缩/序列化无关的语义摘要 | `python3 -B tools/ooxml_check.py fixture.docx --expect-type docx --json`（自建正反例生成器：`python3 -B tests/compat/ooxml_gen.py /tmp/ooxml-cases`，说明见 [`reports/d9/ooxml-notes.md`](../reports/d9/ooxml-notes.md)） |
```
