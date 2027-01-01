# D19 阶段状态记录（二维渲染与图像解码）

**当前状态：`部分验证`（现有独立 CoreGraphics 大量用例与本轮新增的 JPEG/mask/layer/blend/透明度层/PDF 模块均通过像素与 PDF 断言，但 D19 计划列出的完整绘制能力如图案空间、打印路径、更多颜色空间/混合边界等未全部实现，不能宣称整个 D19 全量完成）。**

## 1. 已验证证据
- 既有独立层 CoreGraphics（本轮全部保留且全绿）：`tests/test_compat.sh` 中原有的位图、裁剪、路径/描边、渐变、颜色/颜色空间、PNG 解码、顺序流/文件 provider、多页 PDF context 与 `check_pdf.py` 像素/页数校验用例在 GCC/Clang 各 399 项中全部通过。
- 本轮新增模块 K（已合入并通过）：
  - 文件：`compat/cg_extra.h`、`compat/cg_extra.cpp`、`compat/cg_jpeg.c`（纯 C libjpeg `setjmp/longjmp` 严格解码器，错误不 exit）；绑定 CoreGraphics **15 条**新 `BIND`（`_CGImageIsMask` 通过弱 hook 在 `coregraphics.c` 中扩展而不重复绑定）。
  - 弱 hook 集成（主集成者批准并实施）：`cgcontext_internal.h` 的 `graphics_state` 末尾新增 `int blend_mode`（指定初始化器自动为 0，Save/Restore 随状态 memcpy），`cgcontext.c` 的 `CGContextRestoreGState` 末尾调用弱符号 `cg_extra_restore_operator`，`coregraphics.c` 的 `CGImageIsMask` 调弱符号 `cg_extra_is_mask`——未链接 `cg_extra.o` 的旧构建完全不受影响。
  - 测试结果：`tests/compat/cgextra/run.sh`（已接入 `tests/test_compat.sh`）在集成后的 GCC 与 Clang runner 上各 **14/14 PASS、退出码 0**：
    - JPEG 解码（纯色/色块 JPEG 关键像素、色彩布局与坐标）与负例（**651 个截断前缀全部拒绝**、垃圾字节、空输入、不支持 `decode` 参数均返回 NULL，绝不把半截解码图当成功）；
    - `CGImageMaskCreate`/`CGImageCreateWithMask`/`CGImageCreateWithMaskingColors` 像素精确与 `CGImageIsMask` 行为、参数负例；
    - `CGLayer`（创建/上下文/绘制到目标不同点与矩形/释放）与目标 CTM 像素精确；
    - `CGContextSetBlendMode`（`Normal`/`Multiply`/`Screen` 等显式映射到 Cairo operator，含 `kCGBlendModeNormal` → `CAIRO_OPERATOR_OVER` 正确映射与 `Save/Restore` 恢复验证）关键像素断言；
    - `CGContextReplacePathWithStrokedPath` 描边轮廓后填充像素几何断言；
    - 透明度图层 `Begin/EndTransparencyLayer`（含 group 语义下重叠半透明合成像素验证）；
    - 抗锯齿圆/曲线对称性区域按可解释容差（镜像最大通道差实测 17，容差 ≤32）断言并保存实际/期望/放大差异图（PPM/PNG，本地 `logs/` 忽略目录）；
    - `CGPDFContextCreateWithURL` 跨页 PDF：反例（空 URL、非 URL、非 NULL aux、非法 box）返回 NULL 且不残留失败文件；正例经 `pdfinfo` 验证 **Pages: 2**、MediaBox `(0,0,100,80)` 与 `(0,0,120,90)`，`pdftoppm -r 72` 渲染后抽查 **17 个位置像素 `max_err = 0`**（容差 ≤2，实际全为精确值）。
  - 编译清洁：`cg_extra.cpp` 与 `cg_jpeg.c` 在 GCC/Clang 下 `-Wall -Wextra` 零警告。

## 2. D19 验收对照与未完成边界
- “几何与关键像素精确断言；抗锯齿区域设可解释的容差并保存差异图”：**已通过**（上述 JPEG 色块容差、mask/blend/路径/透明度精确像素、抗锯齿容差与落盘差异图）。
- “覆盖空图、损坏图、多页 PDF、不同缩放和内存压力。不得仅以‘文件已生成’判通过”：
  - 空图/损坏图、多页 PDF（页数 + MediaBox + 渲染像素）已覆盖；
  - 不同缩放：既有 vImage/CG 缩放测试与本轮 layer/CTM 绘制覆盖基础缩放；完整 D19 专项高倍内存压力矩阵（大尺寸多倍缩放峰值 RSS 曲线）**未单独系统执行**。
- **未实现/未绑定的图形缺口（明确不冒充）**：`CGColorSpaceCreatePattern`/`CGColorCreateWithPattern`/`SetFillPattern`/`SetStrokePattern` 图案空间、CMYK/Indexed 颜色空间（`kCGColorSpaceGenericCMYK` 等）、`CGContextClipToMask`、`CGContextDrawTiledImage`、`CGContextDrawPDFPage` 及 PDF 文档读取渲染（`CGPDFDocument*`/`CGPDFPage*`——注意本轮做的是 PDF **写出** context 扩展，不是 PDF 页面渲染器）、字体/字体表（`CGFont*`）与打印/PDF 转换器（`CGPSConverter*`）、显示与事件硬件接口（`CGDisplay*`/`CGEvent*`，GUI/显示授权未确认不伪造设备能力）。
- D5 Word CoreGraphics 强导入静态命中由 197/286 → **211/286**（+14，`历史静态推断`），剩余 75 个未绑定。真实 Office 未执行、未授权。
