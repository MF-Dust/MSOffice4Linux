# D20 CoreText、字体与排版原型模块（方案 C）实现与验证记录

## 0. 结论摘要

本任务在硬边界内交付了一个**真实可验证的 CoreText 原型子集**（方案 C 隔离模块）：基于宿主 Fontconfig → FreeType → HarfBuzz（`hb-ft`）→ ICU，加上仓库已有的 CFString/CFArray/CFDictionary/CFNumber/CFData/CGContext/CGBitmapContext/CGPDFContext 实现。没有空字体、固定假宽度、假对象或伪造像素；所有测试均真实构建 Mach-O 来宾并在私有 `macho-run` 上运行，另在宿主用 ASan + LSan + UBSan 跑了 1000 次循环与多线程压力测试。

- GCC 私有 runner 自建来宾回归：**11 PASS / 0 FAIL**（`CORETEXT_SUMMARY passed=11 failed=0`）。
- Clang 私有 runner 自建来宾回归：**11 PASS / 0 FAIL**（`CORETEXT_SUMMARY passed=11 failed=0`）。
- 宿主 ASan + LSan + UBSan 压力测试（1000 次创建/属性修改/排版/位图绘制/定期 PDF 矢量绘制/释放 + 4 线程共享 `CTFont` 并发排版绘制 200 次 + 伪句柄安全测试）：**GCC 与 Clang 均通过，0 泄漏、0 UB**（`HOST_STRESS_OK iterations=1000 threads=4`）。
- 未改动任何受限仓库文件（`compat/Makefile`、`compat/bindings.cpp`、`compat/cf_internal.h`、`cf*.c`、`cg*.c`、`compat/include/*`、`tests/compat/*.tbd`、`build/compat/macho-run`、`upstream/` 均未改），未 stage/commit，未扫描或运行真实 Office/`dprefix-*`，未运行 Darling，未联网/装包，未捆绑任何字体文件。`git diff --cached` 为空。
- 未宣称完整 D20 阶段通过：这是原型模块，部分高级能力明确未实现/未绑定（见第 11、12 节逐条自评）。

## 1. 授权范围、独占写入路径与基线记录

- 开工记录：Git HEAD = `96108329a271d4a27baa3496bbffe3b361e3fc06`；开工前工作区已有其他任务的未提交/未跟踪改动（如 `compat/Makefile`、`compat/bindings.cpp`、`compat/loader.cpp` 等），本任务未修改、未恢复、未覆盖它们；`build/compat/macho-run` 保持原状（mtime 未变）。
- 仓库内新增/写入文件（全部在说明书允许路径内）：
  - `compat/coretext_min.h`（宿主公开声明，C/C++ 兼容，`extern "C"`）
  - `compat/coretext_min.cpp`（单文件完整实现；`coretext_layout.cpp` 未需要）
  - `tests/compat/coretext/include/CoreText/CoreText.h`（来宾测试头，签名对照本地 SDK CoreText Headers）
  - `tests/compat/coretext/include/CoreFoundation/CFAttributedString.h`（来宾 `CFAttributedString` 头，不动 `compat/include/`）
  - `tests/compat/coretext/CoreText.tbd`（install-name `/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText`，75 个导出符号）
  - `tests/compat/coretext/CoreFoundationExtra.tbd`（完整复制根目录 `CoreFoundation.tbd` 的全部 symbols 后追加 17 个 `CFAttributedString...` 符号并去重；测试只链接它而不再链接 `CoreFoundation.tbd`）
  - `tests/compat/coretext/bindings.txt`（92 行可直接粘贴进 `bindings[]` 的 `BIND("完整安装名", "_符号", &函数)`，CoreText 75 条 + CoreFoundation `CFAttributedString` 17 条）
  - `tests/compat/coretext/Makefile-snippet.txt`（Makefile 与 `bindings.cpp` 精确合入说明、链接顺序、静态常量说明）
  - `tests/compat/coretext/coretext_test.c`（Mach-O 来宾测试程序）
  - `tests/compat/coretext/check_render.py`（纯 stdlib 位图/PGM 对比脚本）
  - `tests/compat/coretext/run.sh`（来宾测试入口，接受可选 `$1` runner，默认 `build/compat/macho-run`）
  - `tests/compat/coretext/host_stress.cpp`、`tests/compat/coretext/host_asan.sh`（宿主 ASan/LSan/UBSan 压测）
  - `reports/d20/d20-notes.md`（本报告）
- 私有构建目录（仓库忽略区 `logs/` 下）：`logs/agent-L/compat-src`（由 `bash logs/prepare-agent.sh L` 生成；额外把仓库最新 `compat/cf_internal.h`、`compat/cf_type.c`、`compat/macho_exports.cpp` 同步进去，因为初始快照的 `macho_exports.cpp` 缺少 THREAD_LOCAL 导出标志支持，与说明书提示一致），以及独立输出目录 `logs/agent-L/out-gcc` 和 `logs/agent-L/out-clang`（均 `make -j2`）。
  - 私有快照 `bindings.cpp` 加入了 `#include "coretext_min.h"` 并原样加入 `bindings.txt` 的全部 92 行 `BIND`；私有 `Makefile` 加入 `coretext_min.o`、`pkg-config` cflags/libs。
  - GCC 与 Clang 两个私有 runner 的 `--exports` **逐字节完全一致**，共 523 行；其中本模块贡献 CoreText 75 行、`CFAttributedString` 17 行（合计 92 行；快照原有其余导出为 431 行）。
- `bindings.txt` 中 CoreText 符号集合与 `CoreText.tbd` 的 75 个符号**完全一致**；`CFAttributedString` 17 个绑定符号与 `CoreFoundationExtra.tbd` 相对 `CoreFoundation.tbd` 的新增符号完全一致（脚本核验 `equal: True`）。

## 2. 依赖库、工具链版本与字体环境

依赖版本（`pkg-config --modversion`，实测）：

| 依赖 | 版本 |
|---|---|
| fontconfig | 2.19.0 |
| freetype2 | 26.7.20（pkg-config 字符串；`freetype2` 26.7.x 分支） |
| harfbuzz | 15.2.0（`/usr/include/harfbuzz/hb-ft.h` 存在，`hb_ft_font_create_referenced` 在 HB 15 为 1 参数签名） |
| icu-i18n / icu-uc | 78.3 / 78.3 |
| cairo-ft（cairo-pdf 同样 1.18.x） | 1.18.6 |

工具链：GCC `16.2.1 20261122`、Clang `23.1.7`；`llvm-nm` 可用于符号核对；Poppler `pdfinfo`、`pdftoppm` 均可用。

测试字体（全部通过 Fontconfig 运行时解析路径，未复制进仓库）：

| 角色 | family / fullname / PS | 文件路径 | face index (`FC_INDEX`) | `fontversion` | upem | 说明 |
|---|---|---|---|---|---|---|
| Latin 主字体（测试主用） | `Liberation Sans` | `/usr/share/fonts/liberation/LiberationSans-Regular.ttf` | 0 | 137625 | 2048 | `fc-match "Liberation Sans"` 动态解析；`fc-list "Liberation Sans:charset=4e2d"` 为空，确实缺汉字 |
| 备选 Latin 主字体 | `DejaVu Sans` (`DejaVuSans`) | `/usr/share/fonts/TTF/DejaVuSans.ttf` | 0 | 155320 | 2048 | `run.sh` 在首选字体含中文时自动改选该字体；同样经 `fc-list :charset=4e2d` 校验缺汉字 |
| 本次测试实际选中的中文回退字体 | `MS Gothic`（`MS-Gothic`） | `/usr/share/fonts/win10fonts-auto/msgothic.ttc`（`.ttc` 集合，按 `FC_INDEX=0` 打开） | 0 | 348652 | 256 | 来宾 `CTFontCopyFamilyName`/`PostScriptName` 实测打印 `family=MS Gothic ps=MS-Gothic upem=256`；`CTFontGetGlyphsForCharacters` 对 `中文世界` 4 字全部返回 true 且 glyph 非 0 |
| 缺字/组合 emoji `U+1F600` 回退字体 | `DejaVu Sans` | `/usr/share/fonts/TTF/DejaVuSans.ttf` | 0 | 155320 | 2048 | 本机 `DejaVuSans.ttf` 含 `U+1F600` 字形（`FT_Get_Char_Index=5857`），HarfBuzz 把代理对整体聚为 1 个簇 |
| 未传 `kCTFontAttributeName` 时的默认字体（Fontconfig 对 `Helvetica` 的匹配） | `Microsoft YaHei` | `/usr/share/fonts/win10fonts-auto/msyh.ttc` | 0 | 412877 | 2048 | 仅作为无字体属性 span 的默认字体；由于默认字体匹配到系统 YaHei，本模块的 `default_font` 只在属性缺失时使用，测试主路径均显式传 Latin 字体 |

重要环境记录：**字体集固定为本机当前系统字体集，未做任何字体打包或锁定字体文件副本**。字体回退顺序受 Fontconfig locale 影响：本报告 `run.sh` 为可复现性设置了 `LC_ALL=C`，此时 `FcFontSort` 对 `U+4E2D` 的首个候选为 `MS Gothic`；而 shell 默认 locale `zh_CN.UTF-8` 下 `FcFontSort`/`fc-match` 的首个候选为 `Microsoft YaHei`（`msyh.ttc`, index 0, fontversion 412877）。两者都经 Fontconfig `FC_CHARSET` 与 FreeType `FT_Get_Char_Index` 双重校验后才被采用，字体集或 locale 变化会改变具体回退到哪个中文字体，但行为契约（回退字体真正含该字形）不变。

## 3. Fontconfig → FreeType → HarfBuzz → ICU 职责划分与关键实现细节

- **Fontconfig（字体匹配与回退候选）**
  - `CTFontCreateWithName`：把 `CFString` 经 `CFStringGetCharacters` 取出 UTF-16 码元后用 ICU `u_strToUTF8` 转为 UTF-8，构造 `FcPattern`（`FC_FAMILY` + `FC_SIZE`），执行 `FcConfigSubstitute` + `FcDefaultSubstitute` + `FcFontMatch`。若匹配结果的 family/fullname/PS 名与请求名互不包含（Fontconfig 找不到特定字体时会静默替换），仍返回该有效替代字体并在 `FontImpl` 记录 `matched_fallback = true`，**不返回未加载字体、不崩溃**。未知字体名 `"NoSuchFont-DefinitelyMissing-XYZ123"` 已有来宾断言覆盖。
  - `FC_INDEX`：打开 `.ttc` 集合字体时把 `FcPatternGetInteger(..., FC_INDEX, ...)` 传给 `FT_New_Face` 的第 3 个参数，不会永远只取集合第一个 face。测试中 `MS Gothic` 与微软雅黑均为 `.ttc`（upem 256 的 MS Gothic 被正确打开并映射汉字，证明 face 加载与索引链路真实生效）。
  - 回退字体选择：对主字体 `FT_Get_Char_Index` 为 0 的非控制字符（`U+0020` 等空格有非零字形）按 `FcCharSet`（仅含该 codepoint）构造 pattern 做 `FcFontSort` 排序，**遍历前最多 16 个候选**，先查 Fontconfig `FC_CHARSET` 含该 codepoint，再 `FT_New_Face` 后用 `FT_Get_Char_Index` 二次验证非零字形。同一排版调用内按 `(codepoint, size_key)` 缓存回退 `CTFontRef`，统一由 `LayoutScratch` 持有并在析构时 `CFRelease`（无全局字体缓存泄漏）。
- **FreeType（face 生命周期、字形映射、度量与轮廓包围盒）**
  - 单例 `FT_Library`（`pthread_once` 初始化，进程生命周期持有，LSan 视为根对象不报错）。
  - 所有 `FT_New_Face` 和 `FT_Done_Face` 用进程级互斥锁 `ft_lib_lock` 串行化（FreeType 官方要求同一 `FT_Library` 的库级操作不能无锁并发——本模块在 4 线程 ASan 压测中曾凭 LSan 抓到未加此锁时的 3 个 face 内部块泄漏，加锁后两套编译器 LSan 0 泄漏）；每个 `FontImpl` 内嵌独立的 `pthread_mutex_t lock` 保护 `FT_Set_Char_Size`/`FT_Load_Glyph`/`FT_Get_Char_Index`/`hb_shape`/Cairo 绘制中的 `FT_Face` 访问。
  - 度量基准：固定以 font units 计算 advance 再乘 `size / units_per_em` 转 double point 值。为保证 `hb-ft` 输出精确 font-unit advance（`x_scale = upem`），每次 `hb_shape` 前在锁内执行 `FT_Set_Char_Size(face, 0, upem*64, 72, 72)`，并把 HarfBuzz load flags 设为 `FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP`（不调用 `FT_LOAD_NO_SCALE` 传给 hb-ft）。
    - **实现踩坑记录（对后续维护者重要）**：`hb-ft` 的 advance 缩放比例取决于 face 当前 char size 与 `hb_font` scale 的比值；且 **`hb_ft_font_changed(hb)` 会把 `hb_font` 的 scale 重置回 face size（26.6 像素尺度）**。若先 `hb_font_set_scale(hb, upem, upem)` 再调用 `hb_ft_font_changed`，所有 advance 会变成 `size` 对应的 26.6 像素尺度（一行宽度虚高 ~64 倍）。正确顺序是：设置 `FT_Set_Char_Size` → 创建 `hb_font` → `hb_font_set_scale(upem, upem)` → `hb_ft_font_set_load_flags(FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)`（不再调用 `hb_ft_font_changed`），实测 DejaVu/Liberation 输出精确 font units（如 `AV` kerning 后 A advance=1270 font units，与 FreeType 非 scale 模式一致）。本模块已在代码注释与测试中固定该顺序，并对行宽设合理上限断言防止未来回归。
  - `CTFontGetAscent` = `ascender * scale`（正）；`CTFontGetDescent` = `-descender * scale`（正数，Darwin 约定）；`CTFontGetLeading` = `max(0, height - asc - |desc|) * scale`；`UnderlinePosition` 按 font units 缩放（常为负）；`UnderlineThickness` 非负（若字体表值缩放为 0 则退化为 `size/16` 保底正厚度）；`CapHeight`/`XHeight` 用 `'H'`/`'x'` 字形 `FT_Outline_Get_CBox` 高度测量，不依赖 OS/2 表；`CTFontGetBoundingBox` 用 `face->bbox` 缩放。
  - `CTFontGetAdvancesForGlyphs` 返回 **`double`** 总宽（与 `CTLine` 内的 glyph advance 共用同一 `font_scale` 换算；孤立 glyph advance 不含 pair kerning，符合 `CTFontGetAdvancesForGlyphs` 语义）；`advances == NULL` 合法只算总宽；支持 `kCTFontOrientationDefault=0` 和 `kCTFontOrientationHorizontal=1`，其它朝向（如 vertical=2）返回 0 并清零输出数组。
  - **`CTFontGetBoundingRectsForGlyphs` 的返回类型按 SDK 修正为 `CGRect`**：说明书草稿里写“返回 `double` 总宽”，但本地 SDK `CTFont.h` 明确声明 `CGRect CTFontGetBoundingRectsForGlyphs(CTFontRef, CTFontOrientation, const CGGlyph *, CGRect *, CFIndex)`。本模块严格按 SDK 签名实现，返回所有非空 glyph 外框的**并集 `CGRect`**（测试断言非空、单 glyph 宽与 advance 同量级）。
- **HarfBuzz（塑形与 UTF-16 簇）**
  - 每个字体分段独立 `hb_buffer_create` → `hb_buffer_add_utf16(buf, text, text_len, item_offset, item_length)` → `hb_buffer_guess_segment_properties(buf)`（自动识别 script/direction）→ `hb_shape(hb, buf, NULL, 0)`（默认开启 kern/liga/ccmp 等 OpenType 通用特性）。
  - `item_offset`、`item_length` 均以 **UTF-16 code unit** 计，返回的 `hb_glyph_info_t.cluster` 是相对传入 buffer 起点的**绝对 UTF-16 码元索引**（已用 `item_offset=1` 实测验证：簇值仍为 `1`、`3`、`5` 而非从 0 重编），无需从 UTF-8 字节偏移做二次换算。
- **ICU（断行规则）**
  - `ubrk_open(UBRK_LINE, "zh_CN", UChar* 指向 UTF-16 子串首址, length, &err)`，断点直接是 **UTF-16 索引**（加子串 `start` 偏移后成为原串绝对 UTF-16 索引）。ICU 内建中文避头尾规则保证行首不为 `，`、`。`（另有代码层兜底检查）。检查 `U_SUCCESS(err)`（ICU 负值为 warning，不当作失败）。

## 4. UTF-16 cluster、字符串索引与光标命中约定

1. **`CTRunGetStringIndices`**：每个 glyph 记录其所属 HarfBuzz 簇的 UTF-16 起始码元索引（相对整串起点的绝对索引）。同一簇若产生多个 glyph，它们的 `indices` 相同，光标区间合并为一个 box。`CTRunGetStringRange` 返回本 run 对应字符串分段 `[seg_start, seg_end)` 的 `{location, length}`（LTR 连续覆盖，测试验证 run range 与字符位置对应）。`CTLineGetStringRange` 为 `{start, end - start}`（frame 内为该行精确 UTF-16 跨度，含行尾空格，因此**相邻行 range 严格首尾相接、拼接与原文逐码元 `memcmp` 相等**，无丢字、无重复、无乱序）。
2. **组合序列与代理对**（测试固定串 UTF-16 码元数组 `{'x','e',0x0301,0xD83D,0xDE00,'y'}`，长 6）：
   - HarfBuzz 实测簇划分为 `x→cl 0`、`e\u0301→cl 1`（1 个 glyph）、`emoji→cl 3`（代理对合成 1 个 glyph，不拆成两个码元）、`y→cl 5`，行末为 `6`。
   - 合法光标边界集合 = `{0, 1, 3, 5, 6}`（簇起始索引 ∪ 行末索引）。
3. **`CTLineGetStringIndexForPosition`**：内部 `clusters` 按 `x0` 升序排列，遍历求 `(x0+x1)/2` 中点，只可能返回某个簇的 `b.index` 或行末 `range.location + range.length`——**从数据结构上不可能返回 `2`（`e_index+1`）或 `4`（`emoji_index+1`）**。`position.x` 非有限值或线首前落首簇，线尾后落行末。
   - 来宾密集扫描测试：全行 `-20` 到 `w+20` 每 **0.5pt** 扫描一次，断言返回值属于 `{0,1,3,5,6}` 且 LTR 下随 x 非递减、5 个合法边界全部出现；再在 `e\u0301` 覆盖的 x 区间 `[e_x0, e_x1]` 以 **0.25pt** 步长扫描，断言返回值只在 `{1, 3}`（`e_index` 或 `e_index+2`）中；在 emoji 覆盖区间 `[emoji_x0, emoji_x1]` 以 0.25pt 扫描，断言返回值只在 `{3, 5}`（`emoji_index` 或 `emoji_index+2`）中。全部通过。
4. **`CTLineGetOffsetForStringIndex`**：精确命中簇起始返回该簇 `x0`；落在簇内中间索引（如 `2` 或 `4`）吸附到所在簇起始偏移（测试断言 `off(2)==off(1)`、`off(4)==off(3)`）；`charIndex >= 行末` 返回总宽 `w`；`secondaryOffset` 非空时写 `0`。
5. **`CTFontGetGlyphsForCharacters` 的 `UniChar` 槽位约定**：输入输出都是 `count` 个 16 位 `UniChar` 槽一一对应。BMP 字符一一对应；遇到高代理+紧跟低代理时合并为码点查 `FT_Get_Char_Index`，高代理槽写该 glyph、低代理槽显式写 `0`（低代理槽不再计入缺字失败，并跳过 `i++`）；任一应映射字符缺字（glyph 为 0）则整体返回 `false`，但**所有其它槽尽力写入非零 glyph，缺字槽写 0**（来宾测试用 `{'A', 0xE000, 'B'}` 断言 `{非零, 0, 非零}` 且返回 `false`）。测试只对该函数断言 BMP 语义，补充平面排版由 `CTLine` 的 HarfBuzz cluster 覆盖。

## 5. CF 类型 ID 与引用计数设计

`enum cf_kind` 已由仓库主集成者扩展到对应值（只读核对，未修改 `cf_internal.h`/`cf_type.c`）：

| 类型 | kind 枚举值（即 `CFTypeID` 数值） |
|---|---|
| `CFAttributedString` | `CF_ATTR_STRING` = 20 |
| `CTFont` | `CT_FONT` = 21 |
| `CTLine` | `CT_LINE` = 23 |
| `CTRun` | `CT_RUN` = 24 |
| `CTFramesetter` | `CT_FRAMESETTER` = 25 |
| `CTFrame` | `CT_FRAME` = 26 |
| `CTParagraphStyle` | `CT_PARA_STYLE` = 27 |

各 `...GetTypeID()` 返回上述常量，来宾测试断言 `CFGetTypeID(obj) == XXXGetTypeID(obj)` 且不同类型 TypeID 互不相等。

- 对象布局：外层 C 结构 `struct XxxObj { struct cf_object base; XxxImpl *impl; }` 用 `calloc(1, ...)` 分配；`XxxImpl` 为 C++ 对象用 `new (std::nothrow)` 构造（内部可安全用 `std::vector`/`std::string`），通过 `cf_publish(&o->base, KIND, finalize_fn)` 发布。
- `finalize_fn` 只释放内部资源（`delete impl`、关闭成员 `CFRelease`、FT_Face/vector 由 `~FontImpl` 析构关闭和释放），**绝不 `free(o)` 本身**——`cf_object.c` 的 `cf_release` 在 `finalize` 返回后执行 `free(obj)`。
- 所有公开函数通过 `cf_lookup(handle, EXPECTED_KIND, false/true)` 校验句柄类型：`cf_lookup` 在哈希表中只比较地址、不认得就返回 NULL，因此**伪造指针句柄**（如 `0x12345`）或**错误 CF 类型句柄**（如把 `CFString`/`kCFBooleanTrue` 强转为 `CTFontRef`）都不会被解引用而崩溃。已加 `cf_lookup` 校验的路径返回 `0`/`NULL`/`false`/空 rect。
- 引用计数遵循 Apple 命名规则（与 `CFAttributedString.h`/CoreText Get/Copy 规则一致）：
  - **Create/Copy 规则（返回 +1 已拥有引用）**：所有 `CFAttributedStringCreate*`（含 Copy/WithSubstring/MutableCopy）、`CTFontCreateWithName`、`CTFontCopyFamilyName`/`PostScriptName`/`FullName`/`DisplayName`、`CTLineCreateWithAttributedString`、`CTFramesetterCreateWithAttributedString`、`CTFramesetterCreateFrame`、`CTParagraphStyleCreate`/`CreateCopy`。测试断言新建对象 `CFGetRetainCount == 1`、`CFRetain`/`CFRelease` 计数增减正确，并在释放全部对象后由 ASan/LSan 确认无泄漏。
  - **Get 规则（返回借用引用，不 +1）**：`CTLineGetGlyphRuns`、`CTFrameGetLines`、`CTRunGetAttributes`、`CTFrameGetPath`、`CTFrameGetFrameAttributes`、`CFAttributedStringGetString`、`CFAttributedStringGetAttributes`、`CFAttributedStringGetAttribute` 等。数组/字典缓存在拥有者对象内部（如 `LineImpl.runs_array`、`FrameImpl.lines_array`、`RunImpl.attrs`、`AttrImpl.cached_str`），随拥有者 `finalize` 释放一次，**缓存 `CFArray` 由创建它的 `CFArrayCreate(..., &kCFTypeArrayCallBacks)` 对各元素各持 +1，run 列表局部引用在数组创建后即 `CFRelease`**——引用计数恰好平衡（LSan 实证 1000 次迭代 0 泄漏，且无 over-release 崩溃）。来宾测试验证重复调用 `CTLineGetGlyphRuns` 返回同一指针且 `CFGetRetainCount` 不变。
- `CTRunGetAttributes` 返回的不可变字典合并了原始 span 属性并**强制将 `kCTFontAttributeName` 设为该 run 实际使用的字体**（对自动回退的中文段而言，字典里的 font 就是回退中文字体而非主 Latin 字体），因此来宾无需私有钩子即可通过 `CTRunGetAttributes` + `CTFontGetGlyphsForCharacters` 验证回退字体真实含汉字字形。注意 `create_run_from_segment` 中过滤了 span 原有的 `kCTFontAttributeName` 再追加实际 run 字体，避免字典出现重复 key。

## 6. 静态 `kCT...` 常量初始化方案（已验证）

导出的 10 个 `CFStringRef` 常量全局变量：`kCTFontAttributeName`、`kCTForegroundColorAttributeName`、`kCTForegroundColorFromContextAttributeName`、`kCTBackgroundColorAttributeName`、`kCTParagraphStyleAttributeName`、`kCTKernAttributeName`、`kCTTrackingAttributeName`、`kCTUnderlineStyleAttributeName`、`kCTLigatureAttributeName`、`kCTLanguageAttributeName`。

- **为什么不用 `cgcolor.c` 的 `COLOR_NAME` 静态 `struct __CFString` 方案**：那种静态对象只有地址和内容，没有进入 `cf_object.c` 的 `objects[]` 注册表；它的 `CFGetTypeID` 之所以为 `CF_STRING`，是因为 `cgcolor.c` 里的 `cg_constant_kind()` 硬编码认那几个特定指针。`cgcolor.c` 属于禁改文件，若照搬做静态 `__CFString` 常量，`CFGetTypeID` 会返回 0（`CF_ANY`），进而使 `CFEqual` 在函数首行 `if (!kind ...) return false;` 就失败、`CFHash` 返回 0、`kCFTypeDictionaryKeyCallBacks`/`kCFCopyStringDictionaryKeyCallBacks` 字典键比较失效。因此**不能**对未注册静态 `__CFString` 直接用 CF 字典键回调。
- **本模块方案**：`coretext_min.cpp` 在 `extern "C"` 中定义非 const 的全局 `CFStringRef kCT... = nullptr;` 变量，并用 `__attribute__((constructor)) static void init_coretext_constants(void)` 在 **宿主 ELF `.init_array` 阶段**为每个变量赋 `CFStringCreateWithCString(NULL, "...", kCFStringEncodingUTF8)`（真实注册进 `cf_object.c` 的普通 CFString，拥有正确的 `CF_STRING` TypeID、`CFHash`、`CFEqual`、`CFRetain` 行为）。
- **与 `bindings.cpp` 静态表的时序关系（说明书中强调的核心点）**：`BIND(lib, "_kCTFontAttributeName", &kCTFontAttributeName)` 展开后存入 `bindings[]` 的是**变量的地址 `&kCT...`**（编译期常量非零地址，静态表初始化时拿到的就是这个地址，而不是全局变量的值 `NULL`）。宿主动态加载器在调用 `macho-run` 的 `main()` 之前必然已经执行完 `coretext_min.cpp` 的 ELF constructor，而来宾代码又在 `macho-run` 的 `main()` 里才开始执行，因此**来宾在任何时刻读取 `_kCT...` 槽位（即 `&kCT...` 指向的 8 字节）时，读到的都已是有效 `CFStringRef` 指针**。需要坦诚说明：若严格在“宿主进程 ELF constructor 尚未执行的瞬间”去读该 8 字节存储内容，此时它尚未被赋值；但 `bindings[]` 表和 macho-run 加载器在该时刻只取地址 `&kCT...`、从不读值，行为完全正确。
- **验证结果**：来宾断言 `kCTFontAttributeName != NULL && CFGetTypeID(kCTFontAttributeName) == CFStringGetTypeID()`；用 `kCTFontAttributeName`、`kCTKernAttributeName`、`kCTParagraphStyleAttributeName` 作为 `CFDictionaryCreate`（`kCFTypeDictionaryKeyCallBacks`）和 `CFDictionarySetValue`/`GetValue` 的键，增查全部通过；ASan/LSan 下这些全局指针被 LSan 视为根对象，不产生泄漏报告。

## 7. 排版、断行、行位置与坐标系约定

- **Quartz 用户坐标系**：原点左下、y 向上（与 compat `CGContext` 的 `state.ctm` 及 Cairo 后端矩阵 `{1,0,0,-1,0,height}` 一致）。
  - `CTLine` 内每个 glyph 的 `positions` 相对 **line 基线原点 `(0, 0)`**：`x` 从 0 沿 +x 方向累加 advance（包含 pair kerning 与 `kCTKernAttributeName` 额外间距），`y` 一般为 0（加 HarfBuzz `y_offset`）。`CTLineGetTypographicBounds` 的宽度为各 glyph `adv.width` 之和；`ascent`/`descent`/`leading` 取各 run 最大值（均为正或 0 的非负量）。
  - 度量与绘制一致性：所有位置在 line 构建时统一由 `shape_segment` 累加，所以 `CTRunGetPositionsPtr`、`CTRunGetAdvances` 与 `CTLineGetTypographicBounds` 严格自洽；`CTLineGetBoundsWithOptions(line, 0)` 返回 `{0, -descent, width, ascent+descent}`（宽度与 typographic width **实测差为 0**，断言 `< 1e-6`）；`options & kCTLineBoundsUseGlyphPathBounds` 返回按各 glyph FreeType CBox 缩放到 line 坐标计算的 ink bounds。`CTLineGetImageBounds` 同样返回确定性高的轮廓 ink union（空 ink 时回退 typographic rect）。
- **分段与字形映射回退**：先按 `CFAttributedString` 的属性 span 分段，再在 span 内按主字体是否有字形及回退字体指针切分连续子段，每个子段独立 `hb_shape` 生成一个 `CTRun`（一个 run 只含一个 `CTFont` 和一组属性，因此 `CTRunGetAttributes` 的 font 精确、run 内 positions 单调 LTR）。
  - `kCTKernAttributeName` 从 `CFNumberGetValue(..., kCFNumberDoubleType, &k)` 解析，作为额外 point 间距加在相邻 glyph advance 上（本实现对每个 glyph 的 advance 加 `k`，因此相邻位置差增加恰好 `k`、总宽增加 `k * glyph_count`；已在报告和测试注明此明确约定）。
  - 缺字处理：找不到任何含该 codepoint 的回退字体时，用主字体（或最后回退 face）交给 HarfBuzz 排成 **`.notdef`（glyph id = 0）**，绝不崩溃也不伪造非零 glyph。来宾用 `U+FFFF`（Unicode noncharacter，任何 cmap 均不映射；对比 PUA `U+E000` 在本机某个 PUA 字体里有真实字形，故不能用 PUA 断言 glyph 0）断言 line 内字符串索引 1 对应 glyph 确为 `0`。
- **断行与 `CTFrame` 坐标**：
  - `CTFramesetterCreateFrame(fs, stringRange, path, frameAttributes)`：`path == NULL` 或非 `CG_PATH`、路径非矩形时按 `CGPathGetBoundingBox(path)` 取外接矩形（首版只支持矩形框宽度，非矩形 path 的 bounding-box 近似已记录边界）；`width <= 0`、`height <= 0` 或 `stringRange` 越界返回 `NULL`。
  - `stringRange.length == 0` 遵循 CoreText 惯例表示从 `stringRange.location` 到串末（`CFRangeMake(0, 0)` 表示整串）。内部断行用 ICU 断点做贪心填充，选择能放进框宽 `width_limit` 的最大断点；若单词/字簇本身超宽，在码点边界强制断开（保护代理对不拆半，并额外跳过紧跟的避头标点防止标点开新行）。
  - `FrameImpl` 内行基线位置（在 **path bounds 坐标系**，如 `CGRectMake(0,0,W,H)` 时即左下角原点）：第一行 baseline `y0 = bounds.origin.y + bounds.size.height - first_line.ascent`（线框顶贴框顶），后续每行 `y_i = y0 - i * step`，其中 `step` 为所有行 `ascent+descent+leading`（含 paragraph `line_spacing`/`line_height_multiple`）的**统一最大值**（行间基线差严格均匀、且 `step > ascent`）。按此基线公式从上往下放，直到下一行 `baseline - descent < bounds.origin.y` 放不进框为止（框高装不下的行留给后续 frame；本测试给足高度使整串一次装下）。
  - `CTFrameGetLineOrigins(frame, range, origins)` 按 CoreText 惯例支持 `range.length == 0` 表示从 `range.location` 起剩余全部行；`CTFrameGetStringRange`/`GetVisibleStringRange` 返回覆盖跨度 `{first_start, last_end - first_start}`。`CTParagraphStyle` 支持 `Alignment`（Left/Right/Center 对 `origin.x` 偏移）、`LineBreakMode`（`WordWrapping` 用 ICU、`CharWrapping` 用码点边界）、`LineSpacing`/`LineHeightMultiple`（参与行距计算），来宾测试验证了中心对齐 `origin.x > 1.0`、属性值读取与 `CreateCopy`。
  - `CTFramesetterSuggestFrameSizeWithConstraints`：在 `constraints.width` 下排所有行，`constraints.height` 有限且 >0 时也按高度裁剪；返回 `{max_line_width, first_ascent + (n-1)*step + last_descent}`，`*fitRange` 写实际覆盖范围。
- **绘制（cairo-ft + Cairo `cairo_show_glyphs`，字形轮廓进 PDF，屏幕与 PDF 同一渲染路径）**
  - compat `CGContext` 没有独立 text matrix/text position API，本原型约定 `CTLineDraw` 把 line 画在 **context 当前 CTM 原点（用户空间 `(0,0)` 经 `CTM` 变换后的位置）**，调用方用 `CGContextTranslateCTM` 指定基线位置（`CTFrameDraw` 内部即 `CGContextSaveGState` → `CGContextTranslateCTM(origin.x, origin.y)` → `CTLineDraw` → `CGContextRestoreGState`）。非对角旋转 CTM 下字形轮廓不随旋转变换（已知边界）。
  - 用 `cairo_ft_font_face_create_for_ft_face(face, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)` 包装 FreeType face（draw 结束即 `cairo_font_face_destroy` 释放本地引用，`FT_Face` 由 `CTFont` 持有，生命周期严格更长）。
  - **Cairo 字形朝向关键处理**：compat 位图与 PDF 页的 Cairo matrix 都是 `{1,0,0,-1,0,height}`（y 向上翻转到表面 y 向下）。经实测对比 3 种矩阵组合，设置 **`cairo_font_matrix = {size * ctm.a, 0, 0, -size * ctm.d, 0, 0}`**（纯平移 CTM 时即 `{size,0,0,-size,0,0}`）并把 `cairo_glyph_t` 的 `(x, y)` 填为 `CGPointApplyAffineTransform(glyph_pos, ctm)` 的 Quartz 基坐标，字形渲染**直立且 baseline 精确落在指定 y**（曾用探针验证 `'H'` 墨迹像素行 `[32,49]` 位于基线 `y=50` 上方）。同时设置 `CAIRO_HINT_METRICS_OFF` 关闭 hint metrics，颜色取 `ctx->state.fill`（fill RGBA × state alpha）。
  - 位图缓存同步：绘制前对变换后外框调 `cg_bitmap_area` 计算裁剪区域并 `cg_bitmap_transfer(ctx, &area, true)`，绘制 `cairo_restore` 后用 `cg_finish_draw` 刷回 guest 像素缓冲并检查 Cairo 错误状态；有进行中的 path 时用 `cairo_copy_path`/`cairo_new_path`/`cairo_append_path` 保护调用者 path 不被 glyph 绘制破坏。

## 8. 屏幕位图与 PDF 一致性测试方法与实测数值

- 同一 `CTFrame`（两行中英混排 `u"First 中文行 baseline check 第二行 mixed English"`，15pt，frame path `CGRectMake(0, 0, 250, 110)`，来宾断言 `CFArrayGetCount(CTFrameGetLines(frame)) == 2`）：
  - **屏幕位图**：`CGBitmapContextCreate`（`250×110`，bpc 8，32-bit little-endian premultiplied-first ARGB，直接 backing buffer），白色 `CGContextFillRect` 背景 + 黑色 fill 调 `CTFrameDraw`。来宾先断言暗像素（G 通道 `<200`）数 > 800，然后把 `GRAY 250 110\n` + 250×110 字节灰度值写到 stdout。
  - **PDF**：`CGPDFContextCreate`（mediaBox `250×110`）→ `CGPDFContextBeginPage` → 白底黑字 `CTFrameDraw` → `CGPDFContextEndPage` → `CGPDFContextClose`，输出 `%PDF-` 字节到独立文件。`pdfinfo` 验证 `Pages: 1`、`Page size: 250 x 110 pts`（1 页），PDF 含 Cairo 嵌入的矢量字体字形（PDF 文件约 30 KB，不是把屏幕位图贴进 PDF——PDF 用的是 Cairo PDF 矢量字形绘制路径，由 `pdftoppm` 重新栅格化）。
- Python 校验（`check_render.py`，`pdftoppm -r 72 -gray -f 1 -l 1 -singlefile` 生成 PGM 并用纯 stdlib 解析）：
  - 尺寸一致性：PDF 栅格化后 `(250, 110)` 与屏幕位图 `(250, 110)` 完全一致。
  - 墨行带（阈值 `<200`、行墨像素 ≥2 计入、桥接 ≤2 个空隙行）：**屏幕墨行带数 = 2，PDF 墨行带数 = 2**。
  - 实测数值（GCC 与 Clang 私有 runner 的最终运行结果**完全相同**）：
    - 屏幕行带范围 `[[1, 14], [20, 33]]`，PDF 行带范围 `[[1, 14], [19, 32]]`。
    - 行带墨重心 y：屏幕 `[8.055, 26.059]`，PDF `[7.467, 25.034]`；**行带重心差 `[0.588, 1.025]` px（均 ≤ 2px 约定容差）**。
    - 行带行墨 profile 交叉相关最佳整数位移：**`[-1, -1]` px（绝对值 ≤ 2px）**。
    - 墨像素数：屏幕 `1492`、PDF `1433`；**覆盖率比值 `ink_pdf / ink_screen = 0.9605`**（在 0.5–2.0 合理范围内，实测偏差 4%）。
- **排版确定性/可复现性**：
  - 同一进程内两次独立 `CTLineCreateWithAttributedString` 比较所有 run 的 glyphs、string indices（精确相等）及 positions/advances（`≤1e-6`，实测完全相等）。
  - `run.sh` 连续两次独立调用 `macho-run` 跑 `repeat` 并 `cmp` 输出字节，完全一致（`PASS coretext_repeat_run`）。
  - GCC 与 Clang 两个不同编译器构建的 runner 输出也完全相同：
    `repeat glyphruns=4 checksum=17377695253277896925 width=85.378417969`。

## 9. 测试结果汇总与复现命令

### 9.1 私有 GCC / Clang 运行器全量自建回归

`run.sh` 每次在 `/tmp/coretext-test-XXXXXXXX` 独立临时目录运行来宾，执行前 `ulimit -c 0`，每个来宾命令均带 `timeout 10` 且 stdin `</dev/null`，单项超时/崩溃即记 FAIL 并打印 stderr。单次各逻辑来宾模式实测运行耗时仅 **0.04–0.10 秒**（远低于 10s 上限）。来宾本身用 `clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fstack-protector-strong -std=c11 -Wall -Wextra -Werror` 编译，零警告链接。

最终两套结果（退出码均为 0）：

```
PASS coretext_exports
PASS coretext_font
PASS coretext_metrics
PASS coretext_fallback
PASS coretext_clusters
PASS coretext_breaks
PASS coretext_attrs
PASS coretext_repeat
PASS coretext_repeat_run
PASS coretext_bitmap
RENDER_METRICS {"band_center_diffs_px": [0.588, 1.025], ... "coverage_ratio": 0.9605}
PASS coretext_pdf
CORETEXT_SUMMARY passed=11 failed=0 runner=.../out-gcc/macho-run latin_family=Liberation Sans
CORETEXT_SUMMARY passed=11 failed=0 runner=.../out-clang/macho-run latin_family=Liberation Sans
```

必测 7 项覆盖映射：
1. **字体创建与属性** → `coretext_font`（family/PS/fullname 非空、size==16、upem>0、glyphCount>100、ascent>0、descent/leading≥0、underlineThickness>0、capHeight>xHeight、retain 计数、未知字体回退、负数/NaN/NULL 拒绝、size 0 默认 12、错类型句柄安全）+ 宿主 ASan 压测。
2. **字形映射与度量** → `coretext_metrics`（`'A'` 非零 true、`'中'` 与 `U+E000` 在主 Latin 字体返回 false 且 glyph 0、批量部分缺字尽力写入、`adv` 翻倍总宽翻倍、`advances=NULL` 只算总宽、bounding rect 与 advance 同量级、boundingBox 非空）。
3. **中英混排与字体回退** → `coretext_fallback`（多 run、runs 字体属性区分、回退字体对 `中文世界` 全部映射非零 glyph、主字体不含汉字、typographic/image bounds、缺字 `U+FFFF` 在 line 中落 glyph 0、Hebrew 基础塑形不崩溃）。
4. **组合字符与代理对簇** → `coretext_clusters`（0.5pt 全行密集扫描、0.25pt 簇内扫描严格排除索引 2 和 4、offset 吸附）。
5. **断行与光标** → `coretext_breaks`（中英文标点混排窄框 13pt 字号产生 ≥4 行、`line origins` 严格均匀且间距 > ascent、行 range 无重叠拼接与原文 `memcmp` 相同、行首不为 `，`/`。`/`、`、每行宽 ≤ 框宽、line bounds 宽度差 < 1e-6、SuggestSize 与 fitRange、无效 path/range/句柄返回 NULL、段落居中与属性读取/拷贝）。
6. **不同字号与属性** → `coretext_attrs`（12 vs 24pt 宽度比误差 ≤5%，实测 0；`kCTKernAttributeName` 5pt 使 `"iiiiii"` 每相邻间距增加 `5.0 ± 0.01`pt、总宽增 `30 ± 0.1`pt；`CFAttributedStringCreateMutable`/`ReplaceString`/`SetAttribute`/`AddAttribute` 多字体 12/24pt 分段与 `GetAttributes`/`GetAttribute` 的 `effectiveRange` 精确断言、`maxLength` 上限拒绝超界写入）。
7. **屏幕与 PDF 一致** → `coretext_bitmap` + `coretext_pdf` + `coretext_repeat`/`repeat_run`（数值见第 8 节）。

### 9.2 宿主 ASan + LSan + UBSan

- 脚本把 25 个 CF/CG C 源文件以 `-fsanitize=address,undefined -fno-sanitize-recover=all -O1 -g` 全量插桩编译（不是只插桩本模块而链接未插桩对象），与本模块 `coretext_min.cpp`（额外 `-Wall -Wextra -Werror`）及 `host_stress.cpp` 链接运行。
- 运行环境：`ulimit -c 0`、`timeout 120`、`ASAN_OPTIONS=detect_leaks=1`、`UBSAN_OPTIONS=print_stacktrace=1`、`</dev/null`、独立 `mktemp -d` 临时目录（脚本内自动清理）。
- 结果（`logs/agent-L/final-host-asan.log`）：
  - `PASS host_asan_gcc`：`HOST_STRESS_OK iterations=1000 threads=4`
  - `PASS host_asan_clang`：`HOST_STRESS_OK iterations=1000 threads=4`
  - 0 AddressSanitizer 错误、0 LeakSanitizer 泄漏、0 UndefinedBehaviorSanitizer 报告（脚本 `-fno-sanitize-recover=all` 遇任何 UB 会立即非零退出）。
- 附加尝试：额外用 `-fsanitize=thread` 编译同一压测尝试 TSan 验证，GCC 和 Clang TSan 二进制在 45s 限时内均未完成输出（`rc=124`，容器内 ptrace 附加受限未能进一步抓取栈），**本报告不声称 TSan 通过，也不将其作为验收证据**；并发安全结论仅基于多线程压力在 ASan/LSan 下反复通过及 FreeType 库级/face 级互斥锁设计。

### 9.3 精确复现命令（仓库根目录执行）

```bash
# 1) 私有 runner 快照（若尚未创建）与最新头文件/导出源同步
bash logs/prepare-agent.sh L   # 若 logs/agent-L/compat-src 已存在则脚本返回 2，跳过此步即可
cp compat/cf_internal.h compat/cf_type.c compat/macho_exports.cpp logs/agent-L/compat-src/
cp compat/coretext_min.h compat/coretext_min.cpp logs/agent-L/compat-src/

# 2) 在私有 compat-src 的 Makefile 加入 coretext_min.o 和 pkg-config flags/libs，并在
#    bindings.cpp 顶部加 #include "coretext_min.h"、把 tests/compat/coretext/bindings.txt
#    的 BIND 行贴进 bindings[]（私有 compat-src 内本任务已完成这些改动；主仓库 Makefile/bindings.cpp 未动）。
make -C logs/agent-L/compat-src OUT="$PWD/logs/agent-L/out-gcc"   -j2 CC=gcc CXX=g++
make -C logs/agent-L/compat-src OUT="$PWD/logs/agent-L/out-clang" -j2 CC=clang CXX=clang++

# 3) 来宾测试（不触碰 build/compat/macho-run）
bash tests/compat/coretext/run.sh "$PWD/logs/agent-L/out-gcc/macho-run"
bash tests/compat/coretext/run.sh "$PWD/logs/agent-L/out-clang/macho-run"

# 4) 宿主 ASan + LSan + UBSan 压测（GCC 与 Clang 各一遍）
bash tests/compat/coretext/host_asan.sh all
```

主集成者将模块合入主仓库时按 `tests/compat/coretext/Makefile-snippet.txt` 修改 `compat/Makefile` 与 `compat/bindings.cpp` 即可；本任务没有改动仓库的这两个文件，也没有执行 `tests/test_compat.sh`（它会重建默认 `build/compat/macho-run`，属于本任务禁止覆盖的文件）。

## 10. 与 `Word.json` 强导入符号的关系（只读元数据核对）

按说明书提示，只读检查了已有扫描日志文件 `logs/loader-d5-wsvGuvoU/Word.json` 中的 `system_imports` JSON 字段（未扫描、未读取、未执行任何 Office 二进制或 `dprefix-*`）：

- 强导入的 `CFAttributedString` 符号共 3 个：`CFAttributedStringCreate`、`CFAttributedStringGetString`、`CFAttributedStringGetTypeID`——**3 个本模块均已实现并绑定**（同样放在 CoreFoundation 安装名 `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation` 下，与 `Word.json` 记录的 library 路径一致）。
- 强导入的 CoreText 符号共 120 个，本模块实现了其中 **46 个**（例如 `CTFontCreateWithName`、`CTFontCopyFamilyName`/`PostScriptName`/`FullName`/`DisplayName`、`CTFontGetAdvancesForGlyphs`、`CTFontGetBoundingBox`/`ForGlyphs`、`CTFontGetGlyphsForCharacters` 系列度量、`CTLineCreateWithAttributedString`/`Draw`/`GetTypographicBounds`/`GetStringIndexForPosition`/`GetBoundsWithOptions`/`GetImageBounds`/`GetGlyphRuns`、`CTRunGetGlyphs`/`Positions`/`Advances`/`Attributes`/`StringIndices` 系列、`CTFramesetterCreateWithAttributedString`/`CreateFrame`/`SuggestFrameSizeWithConstraints`、`CTFrameDraw`/`GetLines`、`CTParagraphStyleCreate`、`kCTFontAttributeName`/`kCTKernAttributeName` 等常量）。
- 其余未实现的 `Word.json` 强导入项（如 `CTFontDescriptor*`、`CTFontCollection*`、`CTFontCopyTable`、`CTFontCopyAttribute` 等）明确列为未支持，不做假成功桩；未加进 `CoreText.tbd` 或 `bindings.txt`。

## 11. 尚未支持项与已知边界（明确清单）

以下功能**未绑定、也未用空实现伪装**；若在 `CoreText.tbd`/`bindings.txt` 中没有列出，链接它们会得到明确缺符号错误：

1. **字体描述符/枚举/表级 API 未实现未绑定**：`CTFontDescriptor*` 全部、`CTFontCollection*` 全部、`CTFontCreateWithFontDescriptor(AndOptions)`、`CTFontCopyFontDescriptor`、`CTFontCopyAttribute`、`CTFontCopyTraits`、`CTFontCopyTable`、`CTFontHasTable`、`CTFontCopyAvailableTables`、`CTFontCopyCharacterSet`、`CTFontGetStringEncoding`、`CTFontCopyName`/`CopyLocalizedName`、`CTFontCreatePathForGlyph`、`CTFontCopyNameForGlyph`、`CTFontGetGlyphWithName`、`CTFontDrawGlyphs`、`CTFontCopyGraphicsFont`/`CreateWithGraphicsFont`、`CTFontCreateCopyWithSymbolicTraits`/`Family`/`Attributes`、`CTFontCreateForString`、`CTFontCreateUIFontForLanguage`、legacy ATS/Quickdraw 系列。
2. **粗斜体/可变字体/字体特性**：未实现 `CTFontSymbolicTraits` 与 `CTFontCopyWithSymbolicTraits`（粗斜体只能靠把带 `"Bold"`/`"Italic"` 的 family 名传给 `CTFontCreateWithName` 让 Fontconfig 匹配，属部分覆盖）；可变字体轴 `CTFontCopyVariationAxes`/`CopyVariation` 未绑；AAT/morx 私有特性设置及 `kCTFontFeatureSettings` 字典属性解析未实现（`hb_shape` 默认启用标准 OpenType GSUB/GPOS 特性如 kern/liga/ccmp）；`CTFontGetSlantAngle` 未绑。
3. **竖排与旋转**：`CTFontOrientationVertical` 在 `CTFontGetAdvancesForGlyphs`/`BoundingRects` 中显式返回 0 不排竖排（已知不支持）；不支持 CJK vertical forms 属性、`kCTVerticalFormsAttributeName`；`CTFont` 的 `matrix` 参数存储并可通过 `CTFontGetMatrix` 取回，但不参与 advance/轮廓的斜切变换；Cairo 绘制在非轴对齐（带旋转/斜切）CTM 下只按对角分量缩放字体轮廓而不旋转轮廓。
4. **双向文本（bidi）边界**：段内方向/script 由 `hb_buffer_guess_segment_properties` + `hb_shape` 处理（Hebrew 短串塑形已冒烟通过），但**未实现完整 Unicode Bidi Algorithm（UBA）段落级多 run 视觉顺序重排、多方向选区光标主/次位置**；对 RTL run 的 `positions` 以简单正宽度顺序排布（仅基础塑形可用，复杂双向混排与双向光标定位标记为部分/未完整支持）。`CTRunStatusRightToLeft` 在 HarfBuzz 返回 RTL 方向时置位。
5. **行/段高级排版**：`CTLineCreateTruncatedLine`、`CTLineCreateJustifiedLine`、`CTLineGetPenOffsetForFlush`、`CTLineGetTrailingWhitespaceWidth` 未绑定；`CTRunGetImageBounds`、`CTRunGetBaseAdvancesAndOrigins` 未绑；悬挂标点（`kCTLineBoundsUseHangingPunctuation`）、optical bounds、语言边界 extents 未专门实现（`CTLineGetBoundsWithOptions` 支持 0 与 `kCTLineBoundsUseGlyphPathBounds`）；非矩形 path 只按 bounding box 分行（不实现 `CTFramePathFillRule`、内联图像 `CTRunDelegate`、多 path/绕排）；连字（`kCTLigatureAttributeName` 属性值）不解析开关（HarfBuzz 默认连字开启）；`CTParagraphStyle` 首行缩进/headIndent/tailIndent/tabStops/baseWritingDirection 等 specifier 存储可读回但未参与布局（布局仅使用 Alignment、LineBreakMode、LineSpacing、LineHeightMultiple）。
6. **`CFAttributedString` 未实现部分**：`CFAttributedStringGetMutableString`（SDK 自身也注明未实现）、`CFAttributedStringBeginEditing`/`EndEditing`、`CFAttributedStringReplaceAttributedString` 未绑定；`CFAttributedStringSetAttribute` 在 `value == NULL` 时按安全无操作处理（Apple 文档说 value 不应为 NULL；删除属性请用 `CFAttributedStringRemoveAttribute`，本模块已实现并绑定）。`CFAttributedStringGetString` 在文本被后续可变修改后返回重建的新缓存字符串（符合文档“backing store 可能变化”的约定），返回值为借用引用。

## 12. D20 验收标准逐条自评（对照 `docs/WORD-EXECUTION-PLAN.md` 第 D20 节）

计划原文要点：**交付**：字体枚举、回退、字形定位、行布局和光标位置查询。**验收**：固定字体下断行和光标位置可重复；缺字走明确回退，未加载字体不崩溃；屏幕与 PDF 的关键基线和行数在约定容差内。禁止捆绑未获授权字体。

| 验收点 | 自评 | 依据 |
|---|---|---|
| 字体回退（Fontconfig→FreeType 双校验的真实字体回退） | **通过（自建验证）** | Latin 主字体缺汉字时自动按 codepoint `FcFontSort` 选候选并 `FT_Get_Char_Index` 验证；回退 `CTFont` 中文字形全部非 0；无候选时 `.notdef` glyph 0 明确落缺字 |
| 字体枚举（系统字体集合枚举、`CTFontCollection`） | **未通过/未实现（原型不含）** | 仅做按名匹配与按字符回退枚举 `FcFontSort` 候选，未提供 `CTFontCollection` API，如实标记未实现 |
| 字形定位（glyph 映射、advance、bbox） | **通过（自建验证）** | 映射成功/缺字部分写入、advance 与 line 共用 font-unit 比例、轮廓 CBox 外框与 SDK `CGRect` 联合框均已断言 |
| 行布局（多属性段、中英回退分段、字号/kerning、多行窄框断行与 kinsoku） | **通过（核心子集）** | 7 项必测中的混排、多属性、kerning、窄框多行拼接一致与避头尾均过 GCC/Clang 验证；竖排、非矩形绕排、UBA 完整双向未覆盖 |
| 光标位置查询与 UTF-16 簇边界 | **通过（LTR 文本）** | 组合序列与代理对 0.5pt/0.25pt 密集扫描严格只返回簇边界，offset 与簇位置一致；RTL/双向选区光标仅部分支持 |
| 固定字体下断行与光标位置可重复 | **通过** | 同进程两次独立排版完全一致、两次独立 runner 运行 `cmp` 字节一致、GCC 与 Clang runner 间 checksum/width 完全一致 |
| 缺字走明确回退，未加载字体不崩溃 | **通过** | 未知字体名走 Fontconfig 默认匹配（`matched_fallback` 记录）不崩溃；错误 CF 类型句柄与伪造地址 `0x12345` 句柄均安全返回 0/NULL（ASan 验证无越界解引用）；缺字非字符 `U+FFFF` 落 `.notdef` |
| 屏幕与 PDF 的关键基线和行数在约定容差内 | **通过** | 同一 `CTFrame` 屏幕直绘与 PDF 矢量输出经 Poppler 栅格化后：2 行带对 2 行带，行带重心差 0.588/1.025px（≤2px），profile 位移 -1/-1px（≤2px），墨覆盖率比 0.9605 |
| 中英混排、标点、组合字符、双向文本、缺字、粗斜体、多字号和多行段落 | **部分通过** | 中英混排、标点避头尾、组合字符/代理对簇、缺字、多字号（12/24pt 精确比例）、多行段落均自建验证通过；双向文本只做了 Hebrew 基本塑形冒烟（完整 UBA 部分支持）；粗斜体仅能通过 family 名包含 Bold/Italic 间接匹配，未实现 symbolic traits API |
| 禁止捆绑未获授权字体 | **通过** | 仓库内没有任何 `.ttf/.ttc/.otf` 文件；测试只用 Fontconfig 解析的系统字体路径 |
| 字体枚举 / 完整 D20 阶段最终验收 | **不宣称通过** | 原型子集覆盖上述核心语义；完整 D20 仍需 `CTFontDescriptor`/`CTFontCollection` 枚举匹配、完整 bidi 等后续工作；未运行真实 Word（本任务未授权也不需要） |
