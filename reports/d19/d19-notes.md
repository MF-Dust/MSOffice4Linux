# D19 二维渲染与图像解码补充（方案 C 隔离模块 K）说明

日期：2027-01-01（本地构建验证）
范围：自建 Mach-O 来宾 + 私有 `macho-run` 快照测试；**未扫描或运行真实 Office / `dprefix-*`，未运行 Darling，未联网或安装任何软件包，未修改 `upstream/`、`build/compat/macho-run`、根目录 `compat/Makefile` 或根目录 `.tbd`**。

## 1. 交付文件与归属

| 路径 | 说明 |
|---|---|
| `compat/cg_extra.h` | 宿主侧公共导出声明（`extern "C"`），`CGBlendMode` 枚举值（0–27）与 `CGLayerRef` 类型；不改 `compat/include/CoreGraphics/CoreGraphics.h`。 |
| `compat/cg_extra.cpp` | 15 个新增 CoreGraphics 导出 + 2 个宿主弱符号 hook 实现（`cg_extra_is_mask`、`cg_extra_restore_operator`）。 |
| `compat/cg_jpeg.c` | 纯 C 严格 libjpeg 解码器 `cg_decode_jpeg_rgba`（自定义 source manager + `setjmp/longjmp`）。 |
| `tests/compat/cgextra/CoreGraphicsExtra.tbd` | 完整复制 `tests/compat/CoreGraphics.tbd`（223 个符号）并追加 15 个新符号（共 238 个，无重复），install-name 保持 `/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics`。 |
| `tests/compat/cgextra/bindings.txt` | 15 行可直接粘贴进 `compat/bindings.cpp` 的 `BIND(graphics, ...)` 行（每行非注释行均为完整可编译 C++ 初始化项）。 |
| `tests/compat/cgextra/Makefile-snippet.txt` | 可直接合并进 `compat/Makefile` 的片段。 |
| `tests/compat/cgextra/cgextra_guest.c` | Darwin x86_64 Mach-O 来宾测试（11 个独立测试组，每项独立计分、不因单组失败中止其他组）。 |
| `tests/compat/cgextra/fixtures_and_checks.py` | Pillow 生成已知像素测试 JPEG/PNG/垃圾输入；Poppler `pdfinfo`/`pdftoppm` 页数与像素校验；PPM/PNG 差异图保存；来宾二进制输出净化。 |
| `tests/compat/cgextra/run.sh` | 接受可选 `$1` runner 路径（默认 `$root/build/compat/macho-run`），独立 `mktemp` 目录、隔离 `HOME`/`TMPDIR`、`ulimit -c 0`、`timeout 10`、`</dev/null` 运行。 |

**未交付 `ImageIO.tbd`**：`logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports` 中 `CGImageCreateWithJPEGDataProvider` 的 `library` 字段为 `/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics`（不属于 ImageIO），因此按说明书将 JPEG 接口放入 CoreGraphics 安装名并省略 `ImageIO.tbd`。Word 中也没有 ImageIO 侧额外符号需要强凑。

### 共享文件中的弱符号 hook（主集成者已落地，非本任务直接改写共享文件）

按任务书协作协议通过 `contact_supervisor` 申请并由主集成者批准、写入仓库（并已同步进私有快照 `logs/agent-K/compat-src/`）的三处小改动：

1. `compat/cgcontext_internal.h`：`struct graphics_state` 末尾新增 `int blend_mode;`（默认 0 = `kCGBlendModeNormal`，`cg_publish_context` 指定初始化器自动置 0，`CGContextSaveGState` 整结构拷贝自动保存）。
2. `compat/cgcontext.c` `CGContextRestoreGState`：在恢复 `context->state` 后调用弱符号 `cg_extra_restore_operator(context)`（仅在符号存在时调用，因此未链接 `cg_extra.o` 的旧目标也能正常编译链接）。
3. `compat/coregraphics.c` `CGImageIsMask`：调用弱符号 `cg_extra_is_mask(image)`（存在时按本模块规则判定，否则返回原 `false`）。

合入 `cg_extra.cpp` / `cg_extra.o` 后这两个 hook 自动生效；若把模块移植到**没有**这三处改动的分支，blend 的 RestoreGState 恢复与 `CGImageIsMask` 真值需要这三处 hook（代码内无强符号依赖，不会导致链接失败）。

## 2. 坐标原点、颜色空间与 alpha 约定（源码依据）

- 现有位图/PDF 上下文在 Cairo 上安装页翻转矩阵 `{1,0,0,-1,0,height}`（`cgbitmap.c:77`、`cgcontext_clip.c:95`），CG 用户坐标原点在左下；Cairo surface 第 0 行对应图像顶部（内存自上而下）。
  实测验证：`FillRect(10,20,5,5)` 在 100×100 位图上填充内存行 75–79；`px(x, y_cg)` 对应 `row_top = H - 1 - y_cg`。
- `CGImage` 像素缓冲第 0 行是图像顶行，`CGContextDrawImage` 将图像顶行绘制到目标 `rect` 的上边（`cgpng` 测试 `tests/compat/cgpng.c` 与本轮 64×64 JPEG 四象限偏移绘制均验证：图像画到 `(16,16,64,64)` 时左上象限落在画布内存行 16–47、列 16–47）。
- 颜色空间：解码与 mask/遮色结果均用 `cg_device_rgb`（mask 派生图保留源图 `space`，`CGImageCreate` 内部 `CGColorSpaceRetain` 持有）。
- alpha：
  - JPEG 无 alpha 通道，输出内存 `[R, G, B, 0xff]`，bitmap info 用 `kCGBitmapByteOrder32Big | kCGImageAlphaNoneSkipLast`，与 `cgpng.c` 无 alpha PNG 完全一致（`cg_layout` 映射为 RGBX、alpha=255）。
  - 新派生 RGB 图像统一用 `kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedLast`（内存 `[R_p, G_p, B_p, A]`）。输入图像像素按 `cg_layout` 区分 `CG_PIXEL_STRAIGHT`（`kCGImageAlphaLast/First`，存非预乘值）、`CG_PIXEL_PREMULTIPLIED` 和 `CG_PIXEL_SKIP`（后两者存预乘值），转换时重算预乘，杜绝把非预乘值直接写进预乘位图。

## 3. 各绑定接口语义与失败边界

### 3.1 JPEG：`CGImageCreateWithJPEGDataProvider`

- 仅接受 `decode == NULL`，`intent` 必须在 `kCGRenderingIntentDefault`(0) 到 `kCGRenderingIntentSaturation`(4) 之间（与 `cgpng.c` 一致）；否则返回 `NULL`，不读取 provider。
- 取数：`CGDataProviderCopyData(source)`（内部校验 `CG_PROVIDER` 类型，非 provider 指针或 `NULL` 安全返回 `NULL`）→ `CFDataGetBytePtr`/`CFDataGetLength` → 解码后立即 `CFRelease(data)`。
- 解码成功后把像素再复制进不可变 `CFData` + `CGDataProviderCreateWithCFData` 并调用 `CGImageCreate`（与 `cgpng.c` 同一像素布局与 ownership 路径），释放解码临时缓冲，生成独立像素图像，不依赖输入 provider 后续存活。
- 解码器（`compat/cg_jpeg.c`）：
  - 版本：本机 **libjpeg-turbo 3.2.2**（`LIBJPEG_TURBO_VERSION 3.2.2`，`JPEG_LIB_VERSION 80`，`/usr/lib/libjpeg.so.8.3.2`，pkg-config `libjpeg` = 3.2.2），仅使用公开 `jpeglib.h` + `setjmp.h`，链接 `-ljpeg`。
  - 纯 C + `setjmp/longjmp`：所有跨 longjmp 的可变状态放在外层函数 `struct cg_jpeg_job` 栈对象中，执行 `setjmp` 的内层函数只通过指针访问（符合 C 标准非 volatile 局部变量规则，模式同 `cgpng.c`）。`jpeg_create_decompress` 也放在 `setjmp` 保护区内，任何阶段 OOM 或格式错误都不会跳入未初始化的 `jmp_buf`；longjmp 后统一 `jpeg_destroy_decompress` + `free(pixels)`，绝不 `exit`/`abort`。
  - **截断/损坏严格拒绝**：自定义 source manager（不用 `jpeg_mem_src`）的 `fill_input_buffer` 在字节耗尽时直接 longjmp 报错，**绝不注入伪造 EOI 字节**；`skip_input_data` 超界时调用同一 `fill_input_buffer`；restart marker 失步（`resync_to_restart`）直接判失败；`emit_message` 将所有 libjpeg warning（`msg_level < 0`，含截断 EOF 警告、熵流损坏、额外垃圾数据）升级为 fatal 错误；扫描结束后调用 `jpeg_finish_decompress` 确认读到正常 EOI。入口另校验 SOI `FF D8`、`data_precision == 8`、`sizeof(JSAMPLE) == 1`、尺寸与 stride 溢出边界。
  - 颜色空间：灰度/RGB/YCbCr 输出 `JCS_RGB`（灰度自动扩成 `R=G=B`）；CMYK/YCCK 输出 `JCS_CMYK` 后自行转 RGB：有 Adobe APP14 标记时按 libjpeg 反相约定算 `R=c*k/255, G=m*k/255, B=y*k/255`，无 Adobe 标记按非反相墨量算 `(255-c)*(255-k)/255`。
  - 容差与实测（Pillow `quality=95, subsampling=0` 大色块输入）：
    - RGB 四象限直接读像素最大通道误差 **1**（容差 ≤3）；偏移画到位图后四象限最大误差 **1**（容差 ≤3）。
    - 灰度图左半实测 `(40,40,40)`、右半 `(200,200,200)`，且 `R==G==B` 精确相等。
    - CMYK 左半实测 `(0,255,0)` 误差 0、右半 `(255,0,0)` 误差 0。
  - 截断实测：对 `small.jpg`（651 字节）**穷举全部 651 个字节前缀**（0 字节到 `size-1`）调用本接口，返回图像数 **0/651**；另有随机 4KB 垃圾、0 字节文件、有效 PNG 文件均返回 `NULL`。所有反例之后再次解码并绘制正常 JPEG 成功。

### 3.2 图像遮罩：`CGImageMaskCreate` / `CGImageCreateWithMask` / `CGImageCreateWithMaskingColors`

- `CGImageMaskCreate` 参数边界：只支持 `bitsPerComponent == 8`、`bitsPerPixel == 8`、`decode == NULL`、尺寸通过 `cg_supported_bitmap_size`、`bytesPerRow >= width` 且 provider 字节数 ≥ `(height-1)*bytesPerRow + width`。`bitsPerComponent` 为 1/4/16、`bitsPerPixel` 为 1/16/32、`bpr < width`、短 provider、`NULL` provider、非 NULL `decode` 均返回 `NULL` 不崩溃。
- mask 对象内部表示：由于共享 `coregraphics.c` 的 `CGImageCreate` 只接受 32bpp RGB 位图（`bpp == 32`、RGB model space、`cg_valid_rgb32`），mask 存成 32bpp 预乘像素 `[m, m, m, m]`（白底预乘自洽），并在 provider 像素尾部追加 **16 字节魔数标签**（总大小 `row_bytes*height + 16`）。`cg_extra_is_mask` 通过 `cf_lookup(..., CG_IMAGE, false)` 先验证句柄，再核对 bitmap info、`row_bytes == width*4`、provider 精确长度和尾部魔数——**不强转未知句柄、不依赖悬空指针集合、不泄漏 retain**。经弱符号 hook 接入现有 `CGImageIsMask`，所以本模块创建的 mask `CGImageIsMask` 返回 `true`，普通图/结果图返回 `false`。
  - 已知表示层差异：mask 对象 `CGImageGetBitsPerPixel` 返回 32、`CGImageGetBitsPerComponent` 返回 8、`CGImageGetAlphaInfo` 为 `PremultipliedLast`（不是 Quartz 原生 mask 的 `AlphaOnly`/8bpp）。且本模块未改共享 `draw_rect`，若直接把 mask 对象喂给 `CGContextDrawImage` 会按普通半透明图像画出，而不是 Quartz stencil 的“0 用填充色涂、255 透明”规则；本模块 mask 的契约消费方是 `CGImageCreateWithMask`（见未支持清单）。
- `CGImageCreateWithMask(image, mask)` 公式（按任务书指定灰度 alpha 乘法）：
  - 要求 `image` 为非 mask 有效图像，`mask` 为 `cg_extra_is_mask` 认定的 mask 且宽高严格等于 `image`；否则返回 `NULL`（含尺寸不符、非图像句柄等反例）。
  - 覆盖度 `m = mask_alpha`（即原采样字节 `0..255`）：`a_out = (a_src * m + 127) / 255`。
  - 源为预乘布局：`p_out[c] = (p_src[c] * m + 127) / 255`（直接对预乘通道乘覆盖度，避免先反预乘再预乘的二次舍入）；源为 `STRAIGHT` 布局：`p_out[c] = (p_straight[c] * a_out + 127) / 255`。
  - 测试覆盖 4×2、非紧凑输入 `bytesPerRow = 6`（行尾哨兵 `0xEE` 被正确跳过）、预乘源与 straight 源两组各 8 像素，**逐字节精确断言 mismatches = 0**，并验证派生图绘到白底画布上像素符合预期。
- `CGImageCreateWithMaskingColors(image, components)`：
  - 仅支持 RGB 颜色模型（3 通道 6 个阈值）、源非 mask；`components` 非 NULL 且 6 个值均 `isfinite` 且 `low <= high`，否则返回 `NULL`（测试 `NULL`、乱序区间、NaN、非图像句柄）。
  - 对每像素计算非预乘 RGB（`STRAIGHT` 直接取；预乘源按 `(raw*255 + a/2)/a` 反算，`a==0` 取 0；阈值 `low/high` 截断到 `[0,1]` 后乘 255）。若三个通道同时落在 `[lo_c, hi_c]` 内，输出像素置 `(0,0,0,0)`；否则保留原 alpha 与原预乘 RGB（straight 输入先按 `(raw*a+127)/255` 预乘）。
  - 测试 2×2 四像素含预乘半透明像素：2 个命中阈值像素精确变全 0、2 个未命中像素逐字节不变（`memcmp == 0`）；另测全区间 `[0,1]` 使所有像素透明。

### 3.3 图层：`CGLayer*` 与 `CGContextDrawLayer*`

- `CGLayer` 结构首字段 `struct cf_object base`，用 `cf_publish(&base, CG_LAYER, finalize_layer)` 注册；`finalize_layer` 只做 `CGContextRelease(layer->context)`，不 `free(layer)`（由 `cf_release` 负责），因此 `CFRetain`/`CFRelease`/`CFGetRetainCount` 全部走现有注册表引用计数。
- `CGLayerCreateWithContext(context, size, auxiliaryInfo)`：
  - `auxiliaryInfo` **仅支持 NULL**，非 NULL 返回 `NULL`；`context` 必须 `cg_active`；`size` 有限且 `>= 0.5`，四舍五入到整数像素宽/高并通过 `cg_supported_bitmap_size`；非法值返回 `NULL`。
  - 内部创建 `CGBitmapContextCreate(NULL, w, h, 8, w*4, cg_device_rgb, kRgb32PremultLast)` 持有 +1 引用（初始全透明，默认 CTM identity 页翻转）。
- `CGLayerGetContext(layer)` 返回 **借用** 的 `CGContextRef`（不额外 retain），生命周期随 layer；非 layer 句柄经 `cf_lookup(..., CG_LAYER, false)` 返回 `NULL` 不解引用。
- `CGLayerRelease(layer)` 调用 `cf_release(layer, CG_LAYER)`（对 `CG_LAYER` 种类的 `CFRelease` 等价物，避免误释放其他类型对象）。测试验证 `CFRetain`/`CGLayerRelease` 计数、释放 layer 后由其 context 的额外引用持有的 context 仍可绘制并正常释放。
- `CGContextDrawLayerAtPoint(context, point, layer)` / `CGContextDrawLayerInRect(context, rect, layer)`：
  - 每次绘制前 `cairo_surface_flush` 并用 `CGBitmapContextCreateImage` 做当前 layer 像素快照（独立图像，画完 `CGImageRelease`；自绘到自身也安全），再调用公共 `CGContextDrawImage`。
  - `AtPoint` 矩形为 `(point.x, point.y, layer_w, layer_h)`，尊重目标 CTM（含 `TranslateCTM` 后测试）、目标裁剪（`ClipToRect` 外像素不变）和目标混合状态；`InRect` 把图层缩放到目标 `rect`。
  - 像素精确断言（容差 0）：layer 内红块 `(0,0,10,8)`、蓝块 `(10,8,10,8)`，两次 `AtPoint`（第二次在 `TranslateCTM(40,0)` 下）、`InRect`、透明区透显白底、裁剪外白底全部精确命中。快照是 O(w*h) 拷贝，属于明确记录的语义/性能取舍。

### 3.4 混合模式：`CGContextSetBlendMode`

`CGBlendMode` 数值以 Apple SDK 元数据为准（只读交叉核对：`upstream/.../pyobjc-framework-Quartz-2.5.1/.../_metadata.py` 与 `PyObjCTest/test_cgcontext.py:65-89`）：`SoftLight=8`、`HardLight=9`（任务 prose 与之一致）；`PlusDarker=26`、`PlusLighter=27`（注意任务 prose 末尾把 PlusLighter 写在 PlusDarker 前，但 Apple SDK 实际是 PlusDarker=26、PlusLighter=27，本实现采用真实 Apple ABI 值并在头文件注释说明）。

显式 switch 映射（Cairo 1.18.6 `CAIRO_OPERATOR_*`，绝不依赖 Cairo 枚举数字顺序）：

| 数值 | CGBlendMode | Cairo operator | 状态 |
|---:|---|---|---|
| 0 | Normal | `CAIRO_OPERATOR_OVER` | 支持 |
| 1 | Multiply | `CAIRO_OPERATOR_MULTIPLY` | 支持 |
| 2 | Screen | `CAIRO_OPERATOR_SCREEN` | 支持 |
| 3 | Overlay | `CAIRO_OPERATOR_OVERLAY` | 支持 |
| 4 | Darken | `CAIRO_OPERATOR_DARKEN` | 支持 |
| 5 | Lighten | `CAIRO_OPERATOR_LIGHTEN` | 支持 |
| 6 | ColorDodge | `CAIRO_OPERATOR_COLOR_DODGE` | 支持 |
| 7 | ColorBurn | `CAIRO_OPERATOR_COLOR_BURN` | 支持 |
| 8 | SoftLight | `CAIRO_OPERATOR_SOFT_LIGHT` | 支持 |
| 9 | HardLight | `CAIRO_OPERATOR_HARD_LIGHT` | 支持 |
| 10 | Difference | `CAIRO_OPERATOR_DIFFERENCE` | 支持 |
| 11 | Exclusion | `CAIRO_OPERATOR_EXCLUSION` | 支持 |
| 12 | Hue | `CAIRO_OPERATOR_HSL_HUE` | 支持 |
| 13 | Saturation | `CAIRO_OPERATOR_HSL_SATURATION` | 支持 |
| 14 | Color | `CAIRO_OPERATOR_HSL_COLOR` | 支持 |
| 15 | Luminosity | `CAIRO_OPERATOR_HSL_LUMINOSITY` | 支持 |
| 16 | Clear | `CAIRO_OPERATOR_CLEAR` | 支持 |
| 17 | Copy | `CAIRO_OPERATOR_SOURCE` | 支持 |
| 18 | SourceIn | `CAIRO_OPERATOR_IN` | 支持 |
| 19 | SourceOut | `CAIRO_OPERATOR_OUT` | 支持 |
| 20 | SourceAtop | `CAIRO_OPERATOR_ATOP` | 支持 |
| 21 | DestinationOver | `CAIRO_OPERATOR_DEST_OVER` | 支持 |
| 22 | DestinationIn | `CAIRO_OPERATOR_DEST_IN` | 支持 |
| 23 | DestinationOut | `CAIRO_OPERATOR_DEST_OUT` | 支持 |
| 24 | DestinationAtop | `CAIRO_OPERATOR_DEST_ATOP` | 支持 |
| 25 | XOR | `CAIRO_OPERATOR_XOR` | 支持 |
| 26 | PlusDarker | —（不支持，保持原 blend mode） | 不支持 |
| 27 | PlusLighter | `CAIRO_OPERATOR_ADD` | 支持 |

未映射值（负值、`>= 28`、以及不支持的 26 `PlusDarker`）**不修改** `context->state.blend_mode` 也不修改 Cairo operator（测试验证设置这些值后仍按 Multiply 输出）。

**SaveGState / RestoreGState 交互机制（源码依据）**：
现有 `compat/cgcontext.c` 的 `CGContextSaveGState`（约 236–258 行）**只把 `context->state`（`struct graphics_state`）与 `clip_count` 存入 `context->saved` 数组，不调用 `cairo_save`**；`CGContextRestoreGState` 通过 `cg_restore_clips` 恢复裁剪并整体还原 `context->state`，也不调 `cairo_restore`。
- 普通绘制函数（`draw_rect`、`draw_path`）在内部 `cairo_save(cr)` 中不覆盖 operator（仅 `ClearRect` 显式用 `CLEAR`），所以持久设在 `c->drawing` 上的 operator 会被填充、路径、图像绘制继承。
- 仅靠 Cairo state 无法随 Save/Restore 恢复，因此按协作协议在 `graphics_state` 末尾加 `int blend_mode`（Save 自动保存），`CGContextSetBlendMode` 同时写 `c->state.blend_mode` 和 `cairo_set_operator(c->drawing, op)`；`CGContextRestoreGState` 末尾经弱符号调用 `cg_extra_restore_operator` 按恢复后的 `state.blend_mode` 重设 Cairo operator。
- 测试：Multiply → Save → Screen 画左半 → Restore → Multiply 画右半，左半像素 `(222,222,82)`、右半 `(78,78,8)`（期望公式舍入 ±2 LSB），证明 blend mode 真正随 gstate 恢复。`Normal` 重叠像素 1 LSB 容差内精确，`Multiply`/`Screen`/`PlusLighter` 容差 ≤2（实际 Multiply/Screen 与整数公式完全相等 `(78,78,8)` / `(222,222,82)`，`PlusLighter` `(250,130,60)`）。`CGContextDrawImage` 在 Multiply 下重叠像素也通过断言。

### 3.5 路径替换：`CGContextReplacePathWithStrokedPath`

- 实现方式说明：任务提示中提到的 `cairo_stroke_to_path` 在本机 Cairo 1.18.6 头文件 `/usr/include/cairo/cairo.h:957-961` 中仍是 `/* XXX: NYI */` 注释块，**不存在可链接导出符号**（直接调用编译失败已实测确认）。因此改用仓库**已实现且已绑定**的 `CGPathCreateCopyByDashingPath`（有 dash 时）+ `CGPathCreateCopyByStrokingPath`（`cgpath_stroke.c:332,358`）+ `CGContextAddPath`。
- 步骤：用 `cairo_copy_path` 复制当前路径（Cairo 用户坐标即 `cgcontext_path.c` 中已乘过 `state.ctm` 的点 `p`），转成临时 `CGPathRef`（`NULL` transform 不二次变换）；有 dash 先按 `s->dash` 生成虚线路径；调 `CGPathCreateCopyByStrokingPath(..., NULL, s->width, s->cap, s->join, s->miter_limit)` 得到描边轮廓；临时把 `c->state.ctm` 设为 identity 调 `cairo_new_path` + `CGContextAddPath` 后恢复 CTM（防止已含 CTM 的坐标被二次变换）。
- 边界：`cg_active`、路径非空、`width/miter_limit` 有限且 `>0` 才执行；空路径安全无操作；参数失败保留原路径不清空。
- 语义说明与未覆盖边界：线宽以路径已映射后的底层坐标下的 `state.width` 计算；**identity CTM 下与现有 `StrokePath` 的线宽与轮廓完全一致**（测试 4px 水平线得到 4px 精确填充带：内部 36×4 区域全 `(255,*,*,255)`、外部 `outside_bad=0`、butt 端点与方帽垂直线另测均过）。非 identity CTM 下不做 `draw_path` 那种额外的笔宽线性 CTM 拉伸（与 `CGPathCreateCopyByStrokingPath` 默认几何语义一致，在此注明）。测试同时覆盖 PDF 第 2 页的描边路径转填充并抽查黑色带像素。

### 3.6 透明度图层：`Begin/EndTransparencyLayer(WithRect)`

- 机制（基于已确认 `SaveGState` 不调 `cairo_save` 的事实）：
  - 层嵌套深度计数存在 `c->drawing` 的 Cairo user data 中（`cairo_set_user_data` 配析构 `free`），随 `cairo_destroy` 自动释放，无全局句柄表或泄漏。
  - `Begin`：要求 `cg_drawable(c)`；先 `CGContextSaveGState(c)`（保存 `state`、blend mode 和 `clip_count`），再 `cairo_push_group(c->drawing)`（Cairo 实测保留当前 operator 与 CTM，重定向后续绘制到透明 group surface）。`WithRect` 在 push group 后调用 `CGContextClipToRect(c, rect)` 限制层内容范围；非法 rect（负尺寸、NaN 等）直接忽略不 push group。`auxiliaryInfo` 键不解析，层合成 alpha 固定为 1；非 NULL 字典安全忽略（不解引用）。
  - `End`：若 `!cg_active` 直接返回；深度为 0（无配对 `Begin`）**安全忽略且不置 `context->failed`**（测试连调两次 `End` 后继续正常绘制验证）。
    配对时先 `CGContextRestoreGState`（`cg_restore_clips` 用 `cairo_restore` 弹出层内新增的裁剪 `cairo_save`——这些 save 都在 group 之上，顺序安全；同时恢复层外 `state` 并经 hook 恢复 blend operator），再 `cairo_pop_group_to_source` 将 group 图案设为源，然后在临时 `cairo_save` 中以 `CAIRO_OPERATOR_OVER` + `cairo_paint` 合成到父目标（恢复后 operator 保持层外状态）。
  - **必须同步回 guest 像素缓冲**：合成后直接调用 `cg_finish_draw` 触发 `cg_bitmap_transfer`（surface → guest `b->data`）。原因：`cgcontext.c` 的 `draw_rect`/`draw_path` 在每次绘制前把 guest `b->data` 当权威内存导入 surface 的受影响区域，若层合成只写 Cairo surface 不回写 `b->data`，下一次重叠 `FillRect` 会把层合成结果覆盖掉。
- 像素与层语义断言：
  1. 白底上层内 50% 红矩形 `(0,0,40,40)` 与 50% 蓝矩形 `(20,20,40,40)`：重叠区实测 `(127,63,191,255)`（理论 `0.5 / 0.25 / 0.75` → 约 `128/64/191`，容差 ≤3），纯红区 `(255,127,127)`、纯蓝区 `(127,127,255)`（容差 ≤2），区外纯白精确，结束后绘制绿色块不受层内填充色泄漏影响。
  2. **Group 隔离决定性测试**：绿底 `(0,200,0)` 上层内用 `Multiply` 画不透明红 `(200,0,0)`——group 内透明像素上 Multiply 结果等于源色，group 再 OVER 到绿底得纯红 `(200,0,0)`（实测 `(200,0,0)`）；紧接着在层外同样用 Multiply 画同一红块得黑 `(0,0,0)`（实测 `(0,0,0)`）。两者显著不同，证明层内先独立成组、再整体与背景合成，且层内 blend mode 在 End 后恢复（另测层内 `Clear` 不会清除父层绿底像素）。
  3. `WithRect` 内画超出 rect 的蓝色全屏块，结束仅 `rect` 内变蓝、`rect` 外保持白色精确不变；非法 rect 与无配对 `End` 均安全忽略。

### 3.7 PDF URL：`CGPDFContextCreateWithURL`

- 薄包装现有 `CGPDFContextCreate`（不改 `cgcontext.c`）：
  - `auxiliaryInfo` 仅支持 NULL（透传给 `CGPDFContextCreate`，非 NULL 会被其拒绝并触发本模块清理）。
  - `mediaBox` 允许 `NULL`（默认 612×792）或满足现有 `valid_box` 规则（`origin == (0,0)`、`1 <= w,h <= 14400`、有限值），不满足在打开文件前返回 `NULL`。
  - 路径经 `CFURLGetFileSystemRepresentation` 获取（目录 URL 通过 `CFURLHasDirectoryPath` 拒绝；超长路径动态分配回退），`open(..., O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0666)`。
  - 自定义 `CGDataConsumerCreate`：`putBytes` 循环 `write` 处理 `EINTR` 与部分写，短写返回实际字节数由 `CGPDFContextCreate` 内部 `finish_pdf` 判为失败；`releaseConsumer` 关闭 fd 并 `free` target。
  - `CGPDFContextCreate` 成功则 context 持有 consumer（+1），我们释放本地 consumer 引用返回 context；随后由调用方用公共 `CGPDFContextClose` + `CGContextRelease`（或单独 `CFRelease`）走完既有完整跨页生命周期。若创建失败，释放 consumer 关闭 fd，`unlink` 清理截断产生的空文件并释放内存。所有 URL 参数先用 `cf_lookup` 校验（`CFURLGetFileSystemRepresentation`/`CFURLHasDirectoryPath`/`CFURLCopyFileSystemPath` 内部均先 `cf_lookup(url, CF_URL, false)`），非 URL 句柄（如传 `kCFBooleanTrue`）安全返回 `NULL`。

## 4. 未支持接口与明确边界清单

本次**未实现、未在 `.tbd` 声明**（不会假装成功）：

- Word 89 个强缺口中的其余 **75** 个符号（静态覆盖 14/89，见下节），包括：
  - **文本矩阵组**（按说明书允许取舍未做，避免再扩 `graphics_state` 字段，集中把 1–6 与 PDF 做扎实）：`_CGContextGetTextMatrix`、`_CGContextSetTextMatrix`、`_CGContextSetTextPosition`、`_CGContextSetTextDrawingMode`（及 `GetTextDrawingMode`/`GetTextPosition` 亦未声明）。
  - `_CGContextClipToMask`（层/裁剪栈需要改 `cgcontext_clip.c` 的 clip_count 配对机制，未在本隔离模块越界实现）。
  - 图案（Pattern）、字体（`CGFont*`/`CGContextSetFont*`）、PDF 文档读取（`CGPDFDocument*`/`CGPDFPage*`）、`CGPSConverter*`、显示/事件/窗口（`CGDisplay*`/`CGEvent*`/`CGWindow*`）、`_CGDisplay...`、颜色 CMYK/Indexed/Linear 空间等。
- 已绑定接口自身的限制：
  - `kCGBlendModePlusDarker`(26) 无精确 Cairo 对应算子，不生效（保持原 blend mode）；PDF 等 Cairo surface 不支持的特殊 blend operator 由 Cairo 自行回退（本测试在位图上下文验证像素）。
  - JPEG 不支持非默认 `decode` 数组、12-bit 精度源（`data_precision != 8` 拒绝）；将一切 libjpeg warning 视为错误（若文件 EOI 后带冗余尾部垃圾触发 `JWRN_EXTRANEOUS_DATA` 也会拒绝——严格性取舍）。
  - mask 仅 8bpc/8bpp/默认 decode；mask 内部为 32bpp 存储（`CGImageGetBitsPerPixel` 返回 32）；`CGContextDrawImage` 直接绘制 mask 对象不走 stencil 反相填充规则；`WithMaskingColors` 仅支持 RGB 模型源。
  - `CGLayerCreateWithContext` 不支持非 NULL `auxiliaryInfo`；layer 绘制通过每次快照合成，非实时共享 Cairo pattern；layer context 原点为左下默认 CTM（不继承创建时目标 context 的 CTM）。
  - 透明度层 `auxiliaryInfo` 不解析（层 alpha 固定 1）；不支持跨 `End` 留下未配对的 `SaveGState`（调用方需保持层内 gstate 配对，与 Quartz 一致）；`WithRect` 通过层内裁剪实现边界约束。
  - `ReplacePathWithStrokedPath` 非 identity CTM 下不额外按 CTM 拉伸线宽（identity CTM 精确匹配现有 `StrokePath`）。
  - `CGPDFContextCreateWithURL` 仅 `auxiliaryInfo == NULL` 及 `mediaBox` 原点 `(0,0)`；写入阶段磁盘短写在 close 时由既有机制标记失败，不产生伪 PDF 成功状态。

## 5. D5 Word CoreGraphics 强导入缺口覆盖统计（纯静态元数据，非 Office 验证）

数据来源：`logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports`，筛选条件为：
`library == "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics" and weak == false and bound == false`，精确得到 **89** 个缺口。

与 `tests/compat/cgextra/bindings.txt` 中 15 个 `BIND(graphics, ...)` 符号取交集，**本次精确覆盖 89 个缺口中的 14 个**：

1. `_CGImageCreateWithJPEGDataProvider`
2. `_CGImageMaskCreate`
3. `_CGImageCreateWithMask`
4. `_CGImageCreateWithMaskingColors`
5. `_CGLayerCreateWithContext`
6. `_CGLayerGetContext`
7. `_CGLayerRelease`
8. `_CGContextDrawLayerAtPoint`
9. `_CGContextSetBlendMode`
10. `_CGContextReplacePathWithStrokedPath`
11. `_CGContextBeginTransparencyLayer`
12. `_CGContextBeginTransparencyLayerWithRect`
13. `_CGContextEndTransparencyLayer`
14. `_CGPDFContextCreateWithURL`

说明：
- 第 15 个新增绑定 `_CGContextDrawLayerInRect` 不在 Word 主程序这 89 个静态缺口列表中（因此不计入 14/89，但已绑定并做了像素测试）。
- `_CGImageIsMask` 原本已绑定并在 `CoreGraphics.tbd` 中，本次经弱符号 hook 使本模块创建的 mask 返回 `true`，属于既有符号行为补全，未计入 14 个新增覆盖数，也未在 `bindings.txt` 重复绑定。
- 以上数字仅表示自建测试绑定表对 D5 历史静态元数据的符号覆盖，**不代表 Office 已验证或启动通过**。

## 6. GCC / Clang 两套私有 runner 真实构建与测试结果

构建均在私有快照 `logs/agent-K/compat-src`（由 `bash logs/prepare-agent.sh K` 创建，并按要求同步了最新 `cf_internal.h`、`cf_type.c`、`macho_exports.cpp` 及主集成者落地的弱符号 hook），**独立 `OUT`、`-j2`**，未触碰仓库 `build/compat/macho-run`（其 mtime 保持原值）：

```sh
# 私有快照 Makefile 已加 OBJS cg_extra.o/cg_jpeg.o、cg_extra.o 的 PDF_CFLAGS、链接 -ljpeg
(cd logs/agent-K/compat-src && make -j2 \
  OUT=/home/mf/MSOffice4Linux/logs/agent-K/build-gcc CC=gcc CXX=g++)
(cd logs/agent-K/compat-src && make -j2 \
  OUT=/home/mf/MSOffice4Linux/logs/agent-K/build-clang CC=clang CXX=clang++)
```

测试运行命令（每次独立临时目录、独立 HOME/TMPDIR、`ulimit -c 0`、`timeout 10`、`</dev/null`）：

```sh
CGEXTRA_LOG_DIR=/home/mf/MSOffice4Linux/logs/agent-K/cgextra-logs/gcc \
  bash tests/compat/cgextra/run.sh /home/mf/MSOffice4Linux/logs/agent-K/build-gcc/macho-run
CGEXTRA_LOG_DIR=/home/mf/MSOffice4Linux/logs/agent-K/cgextra-logs/clang \
  bash tests/compat/cgextra/run.sh /home/mf/MSOffice4Linux/logs/agent-K/build-clang/macho-run
```

编译器版本：**GCC 16.2.1**（宿主 C/C++ 编译私有 runner）与 **Clang 23.1.7**（宿主 C/C++ 编译另一套私有 runner；Mach-O 来宾统一由 `clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fstack-protector-strong` 编译，链接 `CoreGraphicsExtra.tbd` + 仓库 `CoreFoundation.tbd` + 仓库 `libSystem.tbd`）。

两套 runner 结果完全一致（日志：`logs/agent-K/cgextra-logs/gcc-run.log`、`clang-run.log`）：

- 私有模块 `cg_extra.cpp` 与 `cg_jpeg.c` 在 GCC 与 Clang 下均**零编译警告**（`-Wall -Wextra`）。
- 链接导入核验：`tools/compat_imports.py --runner <私有runner>` 显示 CoreGraphics `strong=63 bound=63 missing_strong=0`、CoreFoundation `strong=9 bound=9 missing_strong=0`、libSystem `strong=10 bound=10 missing_strong=0`；`CoreGraphicsExtra.tbd` 含 223 个旧符号 + 15 个新符号（共 238，无重复、无遗漏），15 个新符号也全部出现在私有 runner `--exports` 中。
- 11 个来宾测试组全过（`CGEXTRA_GUEST_SUMMARY passed=11 failed=0`）：
  `cgextra_jpeg_decode`、`cgextra_jpeg_negative`、`cgextra_mask_apply`、`cgextra_mask_negative`、`cgextra_masking_colors`、`cgextra_layer`、`cgextra_blend`、`cgextra_replace_stroked_path`、`cgextra_transparency_layer`、`cgextra_antialias_diff`、`cgextra_pdf_context_url`。
- 另 3 项宿主核验通过：`cgextra_imports_tbd`、`cgextra_pdf_pages_pixels`、`cgextra_diff_images`。
- **每套 runner 总计 `passed=14 failed=0`，退出码 0。**
- 抗锯齿与差异图证据：圆角抗锯齿椭圆内部/外部像素精确，部分覆盖像素 86 个；Cairo 三次曲线细分在镜像边界上有少量不对称（实测镜像最大通道差 17，限定容差 ≤32），差异图已落盘。失败路径也通过同一 `dump_pair` 输出实际/期望画布，由宿主脚本写 PPM 和放大 8 倍的 PNG 差异图到 `CGEXTRA_LOG_DIR`：
  - `logs/agent-K/cgextra-logs/{gcc,clang}/aa_circle_actual.ppm`（及 `.png`）
  - `logs/agent-K/cgextra-logs/{gcc,clang}/aa_circle_expected.ppm`（及 `.png`）
  - `logs/agent-K/cgextra-logs/{gcc,clang}/aa_circle_diff.png`

## 7. PDF 验证摘要

来宾通过 `CGPDFContextCreateWithURL` 直接按 URL 生成 PDF（第 1 页 `100×80`、第 2 页自定义 `120×90`；含红/蓝半屏块、绿/黄色块和经 `ReplacePathWithStrokedPath` 得到的黑色矢量带），`CGPDFContextClose` + `CGContextRelease` 完整跨页生命周期；反例（`NULL` URL、非 URL 句柄、非 NULL `auxiliaryInfo`、非法 origin/零宽 box、目录 URL）均返回 `NULL` 且不残留失败文件。

宿主 Python 校验（`fixtures_and_checks.py pdf`，Poppler **26.12.0**）：
- `pdfinfo -f 1 -l 3 -box` 解析到 **`Pages: 2`**；第 1 页 MediaBox 精确 `(0, 0, 100, 80)`，第 2 页精确 `(0, 0, 120, 90)`。
- `pdftoppm -r 72 -f <N> -l <N> -singlefile` 渲染为精确 `100×80` 与 `120×90` 像素，抽查 **17 个位置像素**（左右半屏红蓝区分、绿/黄色块内外位置、黑色带中心与上下白边、页边白底）：**max_err = 0**（容差 ≤2，实际全为精确 0/255）。
- 渲染页 PNG 已保存：`logs/agent-K/cgextra-logs/{gcc,clang}/d19_pdf_page1.png`、`d19_pdf_page2.png`。若像素不符会额外生成 `_expected.png` 与 `_diff.png`。

## 8. 主集成者合入精确步骤

当前仓库 `compat/Makefile` 和 `compat/bindings.cpp` 中变量名分别为 `PDF_CFLAGS` 和 `graphics`（已核对）。合入时**不要**覆盖主集成者或其他 agent 对 `Makefile`/`bindings.cpp` 的并行改动，只追加下列内容：

1. **`compat/Makefile`**（直接参考 `tests/compat/cgextra/Makefile-snippet.txt`）：
   - 在 `OBJS` 定义之后加一行：
     `OBJS += $(OUT)/cg_extra.o $(OUT)/cg_jpeg.o`
     （`cg_extra.o` 自动匹配通用 `%.o: %.cpp` 规则，`cg_jpeg.o` 自动匹配 `%.o: %.c` 规则；二者内部已包含 `<cairo.h>`/`<jpeglib.h>`，系统默认包含路径可找到 libjpeg 头。）
   - 加一行 Cairo 头文件编译参数（`cg_extra.cpp` 包含 `cgcontext_internal.h`）：
     `$(OUT)/cg_extra.o: CPPFLAGS += $(PDF_CFLAGS)`
   - 在链接规则 `$(OUT)/macho-run` 的命令行库列表中加 `-ljpeg`：
     `$(CXX) $(LDFLAGS) -o $@ $^ $(LLVM_LIBS) $(PDF_LIBS) $(PNG_LIBS) $(ICU_LIBS) -ljpeg -lm -pthread`

2. **`compat/bindings.cpp`**：
   - 顶部 include 区加：`#include "cg_extra.h"`
   - 把 `tests/compat/cgextra/bindings.txt` 中以 `BIND(graphics,` 开头的 15 行粘贴进 `const Binding bindings[] = { ... }` 数组内（这些行已在私有快照的 `bindings.cpp` 中原样粘贴编译并实测绑定成功）。
   - 不要重复添加 `_CGImageIsMask` 的 `BIND`（现有绑定已存在，经弱符号自动扩展行为）。
   - 已确认共享 `cgcontext.c`、`coregraphics.c`、`cgcontext_internal.h` 中三处弱符号 hook 已由主集成者落地；若重新基线到不含 hook 的分支需保留这些 hook（弱符号属性保证不链接 `cg_extra.o` 也不会断链）。

3. **`.tbd`（正式测试链接清单）**：
   - 隔离测试方式（本交付 `run.sh` 用法）：直接链接 `tests/compat/cgextra/CoreGraphicsExtra.tbd` + 仓库 `tests/compat/CoreFoundation.tbd` + `tests/compat/libSystem.tbd`，**不要同时链接旧的 `tests/compat/CoreGraphics.tbd`**（否则 223 个符号重复）。
   - 若主集成者希望合并进现有 `tests/compat/CoreGraphics.tbd`：将 `bindings.txt` 对应的 15 个下划线符号（`_CGImageCreateWithJPEGDataProvider` 等，见 `CoreGraphicsExtra.tbd` 末尾）并入现有 `symbols: [...]` 列表即可，效果与 `CoreGraphicsExtra.tbd` 完全相同（无需 `ImageIO.tbd`）。
   - 如需把公开函数原型暴露给所有现有/未来 Mach-O 来宾公共头，可由集成者将 `cg_extra.h` 中 `CGBlendMode`/`CGLayerRef` 与各函数声明并入 `compat/include/CoreGraphics/CoreGraphics.h`（本任务遵守硬边界未改公共头；测试来宾通过自带原型验证真实 Mach-O ABI）。

4. **回归建议**：合入后按 `tests/test_compat.sh` 常规全量回归，并额外执行 `bash tests/compat/cgextra/run.sh build/compat/macho-run`（`run.sh` 默认参数即指向它，且只读运行不覆盖 runner）验证 GCC/Clang 两套正式构建。
