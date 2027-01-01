# D20 阶段状态记录（CoreText、字体与排版原型）

**当前状态：`部分验证`（字体回退、字形映射与度量、核心行布局与 UTF-16 光标命中、固定字体可重复性、缺字回退、屏幕与 PDF 关键基线/行数容差均通过自建验证；但计划 D20 交付列出的“字体枚举” API（`CTFontCollection`）未实现，完整 UBA 双向重排与竖排等未支持，故不标记整个 D20 全量通过）。**

## 1. 交付与实测结果
- 模块：`compat/coretext_min.h`、`compat/coretext_min.cpp`；复用宿主 Fontconfig + FreeType + HarfBuzz（`hb-ft`）+ ICU 和独立 CF 对象注册表（新增 `CF_ATTR_STRING`、`CT_FONT` 等 `enum cf_kind` 值追加在枚举末尾，不影响旧 CF/CG 类型 ID 数值，`CFRetain`/`CFRelease`/`CFGetTypeID` 原生可用）。
- 绑定：CoreText `/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText` 及少量 CoreFoundation `CFAttributedString`/`kCT` 相关绑定共 **92 条 `BIND`**（完整安装名，未用末项缩写）。静态 `kCT...` 常量通过 ELF constructor 在 main 前填充真实 CFString，同时 `BIND` 存变量地址无静态初始化空指针风险。
- 测试结果：
  - `tests/compat/coretext/run.sh`（已接入 `tests/test_compat.sh`）：在集成后的 GCC 与 Clang runner 上各 **11/11 PASS、退出码 0**（两次独立运行 checksum/width 字节一致，GCC 与 Clang runner 间排版结果一致）。
  - 宿主内存检查 `tests/compat/coretext/host_asan.sh all`（GCC 与 Clang 两套）：1000 次迭代 × 4 线程压力，`-fsanitize=address,undefined` + LSan 下均 `HOST_STRESS_OK`、0 泄漏 0 UB（`PASS host_asan_gcc`、`PASS host_asan_clang`）。
  - 正式全量回归 GCC/Clang 各 **399/399 PASS**。
  - 字体合规：**未将任何字体文件复制或捆绑进仓库**。测试通过 Fontconfig 在运行时解析系统已安装字体（本轮环境解析到 `Liberation Sans` 作 Latin 字体，中文回退匹配系统已装 Noto CJK/更纱黑体等），报告中记录实际字体族名/路径与版本策略。

## 2. 对照计划 D20 验收标准（详见 `reports/d20/d20-notes.md` §12）

| 验收点 | 结论与证据 |
|---|---|
| 字体枚举 | **未通过 / 未实现**：未提供 `CTFontCollection*`/`CTFontDescriptor*` API（只有按名匹配与按字符 `FcFontSort` 候选回退枚举），明确列为未支持未绑定 |
| 回退与字形定位 | **通过（自建）**：Latin 主字体遇汉字时按 codepoint 在 Fontconfig 候选中用 `FT_Get_Char_Index` 双校验选回退字体，回退中文 run 字形非 0；无候选时落 `.notdef` glyph 0 不崩溃；`glyphs`/advance/bbox 与 line 共用 font-unit 比例一致；`CTFontGetAdvancesForGlyphs` 支持合计值与数组 NULL |
| 行布局与 UTF-16 索引 | **通过（核心 LTR 子集）**：多属性段、字体回退分段、字号与 `kCTKernAttributeName`（`CFNumber` 解析）影响宽度、窄框多行断行（ICU `ubrk` 行断点直接给 UTF-16 索引，中文 `，`/`。` 避头尾通过）；拼接各行 `CFRange` 完整覆盖原串 UTF-16 范围不重叠、重组文本不丢字不乱序；组合序列 `e\u0301` 与 emoji 代理对以 0.5pt/0.25pt 步长密集扫描 `CTLineGetStringIndexForPosition` **只返回合法字形簇边界**（绝不返回代理对中间码元索引） |
| 固定字体下断行和光标位置可重复 | **通过**：同进程两次排版完全一致；跨独立进程、跨 GCC/Clang runner 排版结果字节一致 |
| 缺字走明确回退，未加载字体不崩溃 | **通过**：未知字体名由 Fontconfig 匹配默认替代字体（对象内记录 `matched_fallback`）；错误 CF 类型句柄与伪造指针句柄 `0x12345` 安全返回空/0（ASan 验证不读野地址）；非字符 `U+FFFF` 落 `.notdef` |
| 屏幕与 PDF 的关键基线和行数在约定容差内 | **通过**：同一 `CTFrame` 用 Cairo/FreeType 矢量绘制分别到位图 context 与 `CGPDFContext` PDF，Poppler 栅格化后对比：行带数一致（2 行对 2 行）、行带重心差在约定容差内（报告中记录实测重心差数值） |

## 3. 明确未支持 / 未绑定清单（不静默降级）
- `CTFontCollection*` / `CTFontDescriptor*` 系列（除按名创建外未绑）、`CTFontCopyTable`/`HasTable`/`CopyAvailableTables`/`CopyAttribute`/`CopyTraits`/`CopyName`、字体表字符集 `CopyCharacterSet`、`CTFontCreatePathForGlyph`、`CTFontDrawGlyphs`、`CTFontGetGlyphWithName` 等；
- `CTFontSymbolicTraits` / `CTFontCreateCopyWithSymbolicTraits` 与粗斜体合成 trait 属性解析（通过把 `"Bold"`/`"Italic"` 放进 family 名交 Fontconfig 匹配仅属部分覆盖）；可变字体轴与 `kCTFontFeatureSettings` AAT 特性未解析；`CTFontGetSlantAngle` 未绑；
- 竖排（`CTFontOrientationVertical` 在 advance/bbox 函数中显式返回 0，不伪造竖排布局）与 `kCTVerticalFormsAttributeName`；`matrix` 参数保存可读回但不参与斜切变换；非轴对齐 CTM 下 Cairo 字形缩放近似；
- 完整 Unicode Bidi Algorithm（UBA）段落级多方向视觉顺序重排与 RTL 双向选区主次光标：段内塑形用 `hb_buffer_guess_segment_properties`，但多方向 run 重排未实现（标部分/未支持）；
- `CTLineCreateTruncatedLine`/`CreateJustifiedLine`、悬挂标点/optical bounds、`CTRunDelegate` 内联图像、非矩形 path 绕排（按 bounding box）、`kCTLigatureAttributeName` 开关解析（HarfBuzz 默认连字开启）、`CTParagraphStyle` 除 Alignment/LineBreakMode/LineSpacing/LineHeightMultiple 外的缩进/tabStops 属性只存不参与布局；
- `CFAttributedString` 的 `BeginEditing/EndEditing`/`ReplaceAttributedString`/`GetMutableString` 未绑，`SetAttribute(value=NULL)` 安全 no-op（删除用已绑的 `CFAttributedStringRemoveAttribute`）。
- D5 Word `CoreText` 120 个强导入静态命中 **46/120**（`历史静态推断`），剩余 74 个未绑定（含 `CTFontDescriptor*`、`CTFontCopyTable`、`CTFontCollection*` 等）。真实 Office 未执行、未授权。
