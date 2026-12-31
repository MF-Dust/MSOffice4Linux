# MSOffice4Linux 交接 · 独立 Core Graphics 几何裁剪 · 2026-12-31

## 当前总目标与验收标准

在 x86_64 Linux 上逐步替换 Darling，最终以 Word、Excel、PowerPoint 2016 for Mac 16.16.27 脱离 Darling 后能启动并打开、编辑和保存本地样例为验收标准。

**仅由用户手动续接，禁止自动创建或启动后续会话。** 接近 78–80 轮或 180K–200K 输入时，收尾验证、更新这五节并停止。用户主动发送「阅读 HANDOFF.md 继续执行」后再按下文接手。

本次完成独立层路径与矩形裁剪。完整 Office 仍需 Darling。主仓库 `main` 的代码提交为 `7ab1f21b5876`，父提交为 `60e0d84`。本交接文件单独提交。尚未推送。

## 已完成改动清单

代码提交包含自 `60e0d84` 以来的 55 个文件。完整清单可用 `git show --stat 7ab1f21b5876` 查看。以下先列累计开发范围，再列本轮裁剪改动。

- [compat/macho_run.cpp](compat/macho_run.cpp) 的 Image 负责映射和修复可信的单架构 Mach-O。配套 [tools/compat_imports.py](tools/compat_imports.py)、[tools/README.md](tools/README.md) 和 [tests/run_tests.sh](tests/run_tests.sh) 提供导入清单和独立回归入口。
- [compat/vimage.c](compat/vimage.c)、[compat/vimage_converter.c](compat/vimage_converter.c)、[compat/cf_object.c](compat/cf_object.c)、[compat/cfdata.c](compat/cfdata.c)、[compat/coregraphics.c](compat/coregraphics.c) 和 [compat/cgbitmap.c](compat/cgbitmap.c) 实现图像转换、引用管理、数据读写、图像提供者和消费者、位图与快照。配套头文件在 `compat/include/`，测试在 `tests/compat/`。
- [patches/MANIFEST.md](patches/MANIFEST.md) 与 [Darling 补丁 0010](patches/darling/0010-Update-cocotron-corefoundation-and-foundation-for-Of.patch) 更新 vImage 的共享源码构建和测试，移除重复实现。下表中的几何裁剪仅用于独立层。

| 文件 | 关键符号和改动 |
|---|---|
| [公开声明](compat/include/CoreGraphics/CoreGraphics.h)、[绑定](compat/bindings.cpp)、[链接声明](tests/compat/CoreGraphics.tbd)、[构建](compat/Makefile) | 新增五个裁剪入口及四个矩形符号。运行器导出 CoreGraphics 113、CoreFoundation 26、Accelerate 12、libSystem 22。 |
| [compat/cgcontext_clip.c](compat/cgcontext_clip.c) | 新增 CGContextClip、CGContextEOClip、CGContextClipToRect、CGContextClipToRects、CGContextGetClipBoundingBox。intersect_clip 保存路径或变换后的矩形，apply_clip 和 cg_restore_clips 管理 Cairo 状态。cg_set_page_size 按新高度重放裁剪。scan_clips、sweep、scan_band 对实际交集反算用户坐标范围，merge_regions 处理复合矩形相交。 |
| [compat/cgcontext_internal.h](compat/cgcontext_internal.h)、[compat/cgcontext.c](compat/cgcontext.c)、[compat/cgcontext_path.c](compat/cgcontext_path.c)、[compat/cgaffine.c](compat/cgaffine.c) | graphics_state.clip_count、CGContext.clips 和 size 记录裁剪及画布。cg_dispose_states、CGContextBeginPage、CGContextRestoreGState 处理释放和恢复。共用 cg_append_quad。新增 CGRectNull、CGRectZero、CGRectIsNull 和 CGRectIsEmpty，CGRectApplyAffineTransform 保留空集。 |
| [tests/compat/cgclip.c](tests/compat/cgclip.c)、[tests/compat/check_pdf.py](tests/compat/check_pdf.py)、[tests/compat/cfdata_alloc.c](tests/compat/cfdata_alloc.c)、[tests/test_compat.sh](tests/test_compat.sh) | scene、test_pixels、test_geometry、test_image、test_nested_regions、test_sampling、test_invalid、draw_pdf 和 CLIP_PAGES 验证两种位图、清除、快照绘制、斜切、反射、空集、抗锯齿、保存恢复及四页输出。test_clip 和 test_pdf 注入路径复制和分配失败。 |
| [README.md](README.md)、[compat/README.md](compat/README.md) | 更新绑定计数、语义、draw_windows 示例及限制。裁剪工作未改上游、原安装或前缀。 |

## 已运行验证与真实结果

- 提交前用 `git checkout-index` 在空目录检出暂存内容。运行 `tests/run_tests.sh --compat --rebuild` 通过 35/35，`bash tests/test_macho_scan.sh` 与 `bash tests/test_macho_scan_m1.sh` 均返回 ALL OK。核对导出表及 `git diff --cached --check` 通过。
- `tests/run_tests.sh --compat` 基线 33/33。旧运行器执行新 Mach-O 退出 126，报 `macho-run: missing import: /System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics _CGContextClipToRects`。最终 `tests/run_tests.sh --compat --rebuild` 和最小源码目录中 `CC=clang CXX=clang++ tests/run_tests.sh --compat --rebuild` 各 35/35，输出和导出一致。两端 -O0、-O2、-O3 来宾通过四页 1,538 像素检查。README 四段 C 合编成 Mach-O，draw_windows 640 像素及状态恢复正确。
- `python3 tools/compat_imports.py --library CoreGraphics` 逐包和主程序核对。Word 108/288、50/83，Excel 106/284、51/88，PowerPoint 106/314、63/135。三包各增加 9 个绑定，主程序增 2、4、5 个，无旧导出丢失。包清单包含插件和辅助程序，不能据此推断启动进度。
- Clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all 通过 16 组 C 测试、7 份 PDF 检查。cgcontext、cgcontext_path、cgcontext_clip 和 cgaffine 的 clang --analyze 无报告。种子 161627 的真实 Mach-O 及宿主 sanitizer 对照，固定及切换抗锯齿各 5,000 组矩形，每种 7,285,000 像素及逐层查询零误差。另 5,000 组仿射交集的边界与独立 Python 逐边裁剪相符。初测矩形 5 组多画 57 像素，仿射 4 组边界偏差，已修正并新增固定用例。
- `tools/apply_patches.sh upstream/darling --check` 八组 38/38，ALL_PATCHES_CHECKED。从 9d3e7fc337a4 解出 Accelerate 后在独立临时 Git 仓库定向应用 0010，复用 Ninja 参数编译链接签名 10 个源，核实 vimage.c 引入当前 CG 头文件，78 个外部定义不变。只替换 m2 临时副本。vImageTest 通过，vImageConverterTest 比较 622 组转换、1,508 项检查零失败。
- 同一 Mach-O 在运行器和隔离 m2 上四组位图和 PDF 各 3,840 像素完全一致。四次边界查询最初仅无交集时不同，改用 CGRectNull 后一致。Xvfb :98、zh_CN.UTF-8 隔离版 `tests/run_tests.sh --fast --rebuild` 首次 75/75，但其间更新了临时副本的 vImage。关停后使用完整新构建及新前缀重跑 75/75，`M5_FAST_RESULT PASS failures=0 wall=63.3s`。三款应用均出现首窗。未复核内容、编辑、保存，未跑 full、soak、完整 Darling 全新构建或原生 macOS 对照。
- 两个 Mach-O 扫描测试、两个入口 bash -n、README 本地链接、源码空白及 git diff --check 通过。停容器和隔离显示并核对进程、挂载、权限后清理三套前缀副本、运行时副本和临时文件。原 m2 vImage 与原构建一致。本机脱敏摘要、快速回归清单、裁剪示例和旧交接备份保存在 `logs/compat-clip-F78hWp/`，未纳入版本控制。

## 未完成事项与下一步第一条指令

1. 用户手动续接后，在根目录执行 `git status --short --untracked-files=all` 和 `tests/run_tests.sh --compat`。完整读 [兼容层说明](compat/README.md)、[公开接口](compat/include/CoreGraphics/CoreGraphics.h)、[几何实现](compat/cgaffine.c)、[内部接口](compat/coregraphics_internal.h)、[裁剪](compat/cgcontext_clip.c)、[绑定](compat/bindings.cpp)、[状态测试](tests/compat/cgstate.c)、[裁剪测试](tests/compat/cgclip.c) 与 [测试入口](tests/test_compat.sh)。核对实际导入。

   ```bash
   for app in Word Excel PowerPoint; do
       bundle="samples/office2016/installed/Applications/Microsoft $app.app"
       for input in "$bundle" "$bundle/Contents/MacOS/Microsoft $app"; do
           python3 tools/compat_imports.py --library CoreGraphics "$input" |
               grep -E '_CGRect|_CGPoint|_CGSize'
       done
   done
   ```

2. 下一项建议补齐独立矩形几何函数。三主程序都缺 CGRectGetMinX、GetMaxX、GetMinY、GetMaxY。另有宽高、中点、Intersection、Inset、Offset 等导入。先按 Apple 公开契约区分负宽高、边界相触、空集、无穷和零面积。用真实 Mach-O 验证按值传参和返回，结合裁剪交叉验证。用户未指定下一模块。
3. 逐包复核导入、独立构建及 sanitizer 回归。共享头或源码有改动时重建临时 vImage 并隔离回归。完整 Office 尚缺通用动态库加载、Objective-C、Foundation 和 AppKit 等。图像蒙版裁剪与 CGColor 对象仍待实现。

## 关键约束与已排雷结论

- 依据 Apple [路径裁剪](https://developer.apple.com/documentation/coregraphics/cgcontextclip)、[奇偶裁剪](https://developer.apple.com/documentation/coregraphics/cgcontexteoclip)、[矩形数组](https://developer.apple.com/documentation/coregraphics/cgcontextcliptorects)、[边界查询](https://developer.apple.com/documentation/coregraphics/cgcontext/boundingboxofclippath?language=objc)、[空集](https://developer.apple.com/documentation/coregraphics/cgrectnull) 及 [Cairo](https://www.cairographics.org/manual/cairo-cairo-t.html) 公开说明。没有路径时 Clip 和 EOClip 保持原裁剪，已有路径围不出面积则交集为空。零个矩形按空集、跨页保留裁剪及查询失败返回空集是本层选择，未在原生 Mac 核实。
- Cairo 1.18.6 可单独复现复合矩形裁剪多画一段的问题。相同采样或整数边界时先合并轴对齐区域。不同采样的分数边界仍单独提交。接近水平的边用区间内相对参数计算交点，避免从绝对 Y 反算 X 放大误差。查询只覆盖直线段，若新增曲线须同步处理 add_path_edges。大量相交斜边可能较慢。复合和图像页用 pdftocairo，其他页沿用 pdftoppm。
- 只执行可信 Mach-O，保护授权和激活流程。Darling 只共享 compat/vimage.c 及依赖头，禁止编入独立 CF、CG、Cairo 和转换器。勿在已有旧补丁的上游检出上叠加编译，不做顶层安装。guest-cc.sh 的 -o 在源文件前。
- 保护原 m2、slim、前缀、钥匙串和 Group Containers。只用 cp -a --reflink=always 临时副本，排除前缀顶层旧 PID 与 socket。先核实显示锁和 socket 空闲，顺序生成独立 Xauthority，禁用测试入口中结束其他 Xvfb 的逻辑。重定向运行时、前缀、构建、样例、日志和报告，来宾脚本落盘、加超时和 </dev/null。更新副本中库前停容器。清理前检查进程、挂载、路径和归属，仅对本次副本 prefix.workdir/private/work 恢复 0700。
