# M9 — CoreText 字体匹配与拉丁 / 中文 / 数学回退优化报告

## 结论

**已修复**。在 [O2Font_freetype.m](file:///home/mf/MSOffice4Linux/upstream/darling/src/external/cocotron/Onyx2D/O2Font_freetype.m) 中建立了**无硬编码路径、跨环境兼容**的字体回退层次：拉丁无衬线/衬线/等宽标准字族不再被宿主 `zh_CN` locale 劫持到中文字体，中文继续稳定回退至 `Microsoft YaHei`（或宿主 CJK 字体），未被当前字体覆盖的数学符号优先回退至 `Cambria Math`（或宿主数学字体）。

## 根因

宿主 `locale` 为 `zh_CN.UTF-8`，`fontconfig` 将通用族解析为：
- `sans-serif` → `msyh.ttc`（微软雅黑）
- `serif` → `simsun.ttc`（宋体）
- `monospace` → `simsun.ttc`（新宋体）

`O2Font_freetype.m` 的 `standardFamilyPattern()` 仅生成 `"<name>,<generic>"`（未指定拉丁首选族或 `:lang=en`），导致所有宿主未直接安装的 macOS 标准字族（`Helvetica`、`San Francisco`、`.AppleSystemUIFont`、`Lucida Grande`、`Times`、`Courier`、`Menlo`、`Monaco`）以及裸通用族全部误落到中文字体（`Times` 甚至落到等宽 `SimSun`：`adv(A)=7.00, adv(i)=7.00`）。

## 修复方案

1. **按通用族有序首选替代列表**（纯 `fontconfig` 族名查询，无硬编码路径，带线程安全缓存且在注册新字体时随 `standardFamilyCache` 一并失效）：
   - `sans-serif`：`Helvetica Neue` → `Arial` → `Liberation Sans` → `Noto Sans` → `DejaVu Sans` → `Calibri` → `FreeSans`（兜底 `<name>,sans-serif:lang=en`）
   - `serif`：`Times New Roman` → `Liberation Serif` → `Noto Serif` → `DejaVu Serif` → `Georgia` → `Cambria` → `FreeSerif`（兜底 `<name>,serif:lang=en`）
   - `monospace`：`Courier New` → `Consolas` → `Liberation Mono` → `Noto Sans Mono` → `DejaVu Sans Mono` → `FreeMono`（兜底 `<name>,monospace:lang=en`）
   - 裸通用族 `"sans-serif"` / `"serif"` / `"monospace"` 同样应用上述拉丁首选与 `:lang=en`（不污染 `O2FontCopyStandardFamilyNamesWithStandIn()`）。
2. **数学符号优先回退**（`O2FontCreateWithCodePointCoverage`）：
   - 当无显式 CJK 语言提示且请求字符包含数学运算符/希腊字母/上下标/数学字母符号（如 `U+2200–U+22FF`、`U+2A00–U+2AFF`、`U+1D400–U+1D7FF` 等）时，优先在已安装数学字体（`Cambria Math` → `STIX Two Math` → `Latin Modern Math` → `DejaVu Math TeX Gyre` → `Noto Sans Math` → `Symbol`）中查找完整轮廓覆盖的字面，未命中再回退到 `FcFontSort`。
3. **中文回退保持不变**：`CTFont.m` 的 `substituteLanguage()` 对含汉字文本自动传入 `zh-Hans`，从 `Helvetica Neue` / `Calibri` 干净回退到 `Microsoft YaHei`。

## 修复前后对比（14.0 pt）

数据来源：`logs/m9/fonts-before.txt` vs `logs/m9/fonts-after.txt`。

| 查询 | 修复前 (M8) | 修复后 (M9) | 度量 (`asc` / `desc` / `adv(A)` / `adv(i)`) |
|---|---|---|---|
| `Helvetica` | `Microsoft YaHei` | **`Helvetica Neue`** | `10.95 / 3.05 / 9.34 / 3.11` |
| `San Francisco` | `Microsoft YaHei` | **`Helvetica Neue`** | `10.95 / 3.05 / 9.34 / 3.11` |
| `.AppleSystemUIFont` | `Microsoft YaHei` | **`Helvetica Neue`** | `10.95 / 3.05 / 9.34 / 3.11` |
| `Lucida Grande` | `Microsoft YaHei` | **`Helvetica Neue`** | `10.95 / 3.05 / 9.34 / 3.11` |
| `Times` | `SimSun`（等宽 `7.00/7.00`） | **`Times New Roman`** | `12.48 / 3.03 / 10.11 / 3.89` |
| `Courier` | `NSimSun` | **`Courier New`** | `11.66 / 4.20 / 8.40 / 8.40` |
| `Menlo` | `NSimSun` | **`Courier New`** | `11.66 / 4.20 / 8.40 / 8.40` |
| `Monaco` | `NSimSun` | **`Courier New`** | `11.66 / 4.20 / 8.40 / 8.40` |
| `sans-serif` | `Microsoft YaHei` | **`Helvetica Neue`** | `10.95 / 3.05 / 9.34 / 3.11` |
| `serif` | `SimSun` | **`Times New Roman`** | `12.48 / 3.03 / 10.11 / 3.89` |
| `monospace` | `NSimSun` | **`Courier New`** | `11.66 / 4.20 / 8.40 / 8.40` |
| `Calibri` / `Cambria Math` | `Calibri` / `Cambria Math` | **`Calibri` / `Cambria Math`** | 保持精确匹配 |
| `Helv + '中文测试'` | `Microsoft YaHei` | **`Microsoft YaHei`** | 4/4 字形覆盖 |
| `Calibri + '中文测试'` | `Microsoft YaHei` | **`Microsoft YaHei`** | 4/4 字形覆盖 |
| `Helv + '∮∯∰∱∲∳'` | 未覆盖 | **`Cambria Math`** | 6/6 轮廓字形覆盖 |
| `Helv + '𝒜ℬ𝒞𝒟'` | 未覆盖 | **`Cambria Math`** | 7/7 轮廓字形覆盖（含代理对） |

## 截图对比

- Word `cn_formula.docx`：修复前 [word-cn.png](file:///home/mf/MSOffice4Linux/logs/m8/word-cn.png) vs 修复后 [word-after.png](file:///home/mf/MSOffice4Linux/logs/m9/word-after.png)
- PowerPoint `sample.pptx`：修复前 [ppt-sample-fixed2.png](file:///home/mf/MSOffice4Linux/logs/m8/ppt-sample-fixed2.png) vs 修复后 [ppt-after.png](file:///home/mf/MSOffice4Linux/logs/m9/ppt-after.png)
- Excel `cn_formula.xlsx`：修复前 [excel-cn.png](file:///home/mf/MSOffice4Linux/logs/m8/excel-cn.png) vs 修复后 [excel-after.png](file:///home/mf/MSOffice4Linux/logs/m9/excel-after.png)

三款应用 `"What's New"` 界面中的英文标题、正文与按钮标签（如 `"Get started >"`）均从宽扁偏高的微软雅黑度量切换为紧凑清晰的 `Helvetica Neue` 原生 macOS 无衬线度量，无缺字或截断。

## 单元测试

[coretext_font_fallback_test.m](file:///home/mf/MSOffice4Linux/tests/m9/coretext_font_fallback_test.m)（22 项断言：比例/等宽字宽度量、非 CJK 劫持、精确字族、CJK 覆盖与数学符号回退）：**PASS**（已接入 `tests/run_tests.sh --fast` 与 `--full` 精简运行时测试）。
