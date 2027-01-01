# MSOffice4Linux 交接 · 独立 Core Graphics 可复用路径 · 2026-12-31

## 当前总目标与验收标准

在 x86_64 Linux 上逐步替换 Darling，最终让 Word、Excel、PowerPoint 2016 for Mac 16.16.27 脱离 Darling 启动并能打开、编辑和保存本地样例。本阶段已完成 CGPath 基础对象、几何、遍历、虚线及描边副本、上下文曲线和椭圆接口。独立 Mach-O、位图和 PDF 测试 46/46，隔离 Darling 快速回归 75/75。完整 Office 仍需 Darling，尚未验证独立文档编辑或保存。

仅在用户手动续接时继续，不自动创建后续会话。接近 78–80 轮或 180K–200K 输入时按五节交接并停止。本阶段改动已提交，当前工作区干净，尚未推送到远端。上一版交接和本轮临时验证脚本、脱敏结果在 `logs/compat-path-J4mbC9/`，不纳入版本控制。上轮顺序提供者的交接备份为该目录的 `before.md`。

## 已完成改动清单

- [公开接口](compat/include/CoreGraphics/CoreGraphics.h)、[类型登记](compat/cf_internal.h)、[构建](compat/Makefile)、[绑定](compat/bindings.cpp) 和 [来宾声明](tests/compat/CoreGraphics.tbd) 注册 37 个 CGPath 接口及 8 个 CGContext 接口。保留上一会话已落盘的基础实现并完成以下修正。路径只编入独立运行器。
- 新增 [compat/cgpath.c](compat/cgpath.c)、[compat/cgpath_internal.h](compat/cgpath_internal.h)。`cg_path_emit` 和 `reserve_entries` 管理元素，`CGPathApply` 持有源对象并遍历快照。支持可变与只读副本、自身追加、矩形和圆角矩形、椭圆、二次与三次曲线、圆弧、相切圆弧、变换、控制框与极值边界。修正点包含变换方向、切点坐标系、闭合后的当前点、极端角度循环、非有限坐标和分配失败留下部分结果等问题。
- 新增 [compat/cgpath_stroke.c](compat/cgpath_stroke.c)。`CGPathCreateCopyByDashingPath` 按相位分段，支持奇数模式和闭合接缝。`CGPathCreateCopyByStrokingPath` 生成可填充轮廓，支持线帽、转角、斜接限制和零长度实段。两者先按用户空间计算，再变换输出。曲线递归展平，控制点偏差阈值为 1/64 用户单位，最多 18 层。没有引入额外几何库。
- [compat/cgpath.c](compat/cgpath.c) 的 `replay` 同时用于 `CGContextAddPath`、曲线、圆弧和椭圆。直接构造圆弧和椭圆使用栈上定长缓冲。[compat/cgcontext_path.c](compat/cgcontext_path.c) 增加 `CGContextFillEllipseInRect` 和 `CGContextStrokeEllipseInRect`。[compat/cgcontext_clip.c](compat/cgcontext_clip.c) 仅为曲线路径另存展平副本供边界扫描，绘制和跨页恢复使用原路径，保留 `merge_regions` 对直线区域的处理。
- [compat/cgcontext.c](compat/cgcontext.c)、[compat/cgcontext_internal.h](compat/cgcontext_internal.h)、[compat/include/CoreGraphics/CoreGraphics.h](compat/include/CoreGraphics/CoreGraphics.h)、[compat/bindings.cpp](compat/bindings.cpp) 和 [tests/compat/cgbitmap.c](tests/compat/cgbitmap.c)、[tests/compat/cgstate.c](tests/compat/cgstate.c) 新增 `CGInterpolationQuality` 状态接口。常量为 Default=0、None=1、Low=2、High=3、Medium=4。状态随图形状态栈保存和恢复，显式 None 选择最近邻，其他质量级别沿用图像的 `shouldInterpolate` 标志。
- [tests/compat/cgpath_object.c](tests/compat/cgpath_object.c)、[tests/compat/cfdata_alloc.c](tests/compat/cfdata_alloc.c)、[tests/compat/check_pdf.py](tests/compat/check_pdf.py) 和 [tests/test_compat.sh](tests/test_compat.sh) 覆盖 Mach-O ABI、回调中追加和释放、几何与边界、无效输入、分配失败与重试、直接接口和可复用路径像素一致性、嵌套曲线裁剪、跨页复用和椭圆裁剪的两页 PDF。
- 优化后测试程序需要 Darwin 的 `___bzero`，三个应用包也都强导入该符号和 `_bzero`。[compat/bindings.cpp](compat/bindings.cpp) 增加 `guest_bzero`，[tests/compat/libSystem.tbd](tests/compat/libSystem.tbd) 和 [tests/compat/entry.c](tests/compat/entry.c) 覆盖两个入口、零长度及未对齐区间。更新 [README.md](README.md) 和 [compat/README.md](compat/README.md) 中的计数、示例和限制。

## 已运行验证与真实结果

- 接手时 `tests/run_tests.sh --compat` 45/45。本次新增插值质量接口后，GCC、Clang `-Wall -Wextra -Werror` 普通构建和带 ASan/UBSan 的兼容运行器均通过 `COMPAT_RESULT PASS`。sanitizer 覆盖的是运行器及其宿主实现，脚本生成的来宾样例仍按原测试链编译。此前新增测试在接手时的运行器复现点变换、相切圆弧、虚线和矩形批处理问题。新直接接口绑定前退出 126，报 `missing import: /System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics _CGContextFillEllipseInRect`。优化编译初报 `ld64.lld: error: undefined symbol: __bzero`。以上均已修复。
- `CC=gcc CXX=g++ tests/run_tests.sh --compat --rebuild`、最小源码副本 `CC=clang CXX=clang++ tests/run_tests.sh --compat --rebuild`、含中文和空格的相对 TMPDIR 均 46/46。两个运行器的导出一致。新路径来宾在 -O0、-O2、-O3 下全通过。两套运行器通过 README 的 11 段 C 示例合编与运行，包含新示例的对称性和像素检查。
- Clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all 通过 24 个宿主测试和 10 份 PDF 检查，无泄漏报告。GCC 严格语法检查和 clang --analyze 对 4 个实现和 4 个测试均无报告。两个测试脚本的 bash -n、文档本地链接、未跟踪文件空白、`git diff --check` 通过。
- `python3 tools/compat_imports.py --library CoreGraphics` 扫描应用包和主程序。当前 Word 196/288、74/83，Excel 194/284、75/88，PowerPoint 195/314、92/135。三个包合计 CoreGraphics 318 个强导入中绑定 197 个。共同强导入交集仍分别绑定 191/283、41/41。当前运行器导出 CoreGraphics 220 个、CoreFoundation 26 个、Accelerate 12 个、libSystem 24 个。CoreGraphics 导出与来宾声明一致，全部由测试来宾导入。两种 bzero 在三个应用包均为 bound。绑定数不能推断启动进度。
- 同一 Mach-O 在独立层与隔离 Darling m2 对照，128 组矩形和多边形的填充或裁剪像素全部一致。加一组曲线共 129 组的元素类型、末点和控制框均一致。129 组在闭合后查询当前点存在差异，m2 返回最后一个显式顶点，本层返回子路径起点。未在原生 macOS 复核。
- 额外对照 `pens.c` 在 48 × 40 位图关闭抗锯齿后，比较直接 Cairo 描边和填充生成的轮廓。180 组中 83 组完全一致，合计 345600 个像素有 826 个不同，最大单组差异 64 个。零长度方形实段按轴对齐，斜线上的方向有差异。排除零长度实段后单组最多差 12 个像素，主要在曲线和虚线恰遇顶点的转角处。没有要求逐像素等价的原生参考。这项是精度对照，未计入兼容测试。
- `bash tests/test_macho_scan.sh`、`bash tests/test_macho_scan_m1.sh` 均 ALL OK。`tools/apply_patches.sh upstream/darling --check` 八组 38/38，ALL_PATCHES_CHECKED。使用原 m2 的隔离副本运行 AppKit 窗口探针及隔离版 `tests/run_tests.sh --fast --rebuild`，75/75，`M5_FAST_RESULT PASS failures=0 wall=64.3s`。三款应用均出现首窗，无崩溃报告。已关闭显示和容器，清除临时授权，检查归属、挂载和进程后删除本次隔离副本。未运行 full、soak 或新建完整 Darling。本阶段没有修改共享 vImage 源码、补丁、原安装或原前缀。

## 未完成事项与下一步第一条指令

1. 手动续接时先执行 `git status --short --untracked-files=all` 与 `tests/run_tests.sh --compat`，保留全部工作区改动。完整阅读 [独立层说明](compat/README.md)、[公开接口](compat/include/CoreGraphics/CoreGraphics.h)、[上下文内部结构](compat/cgcontext_internal.h)、[绘制与状态](compat/cgcontext.c)、[位图](compat/cgbitmap.c)、[位图测试](tests/compat/cgbitmap.c)、[状态测试](tests/compat/cgstate.c) 和 [测试入口](tests/test_compat.sh)。
2. 当前用户未指定下一模块。可继续做文件 CFURL 与 `CGDataProviderCreateWithURL`，Excel 和 PowerPoint 主程序都缺该接口。
3. 路径仍可改进虚线顶点、曲线描边精度和零长度实段方向。三个应用包还缺 `CGContextReplacePathWithStrokedPath`。通用动态库加载、Objective-C、Foundation、AppKit 等仍未实现。

## 关键约束与已排雷结论

- [点包含](https://developer.apple.com/documentation/coregraphics/cgpathcontainspoint)先变换查询点。[相切圆弧](https://developer.apple.com/documentation/coregraphics/cgpathaddarctopoint)在用户空间求切点，追加时转换控制点和终点。[闭合](https://developer.apple.com/documentation/coregraphics/cgmutablepath/closesubpath%28%29?language=objc)后按起点续画。不能持登记表锁调用来宾。保留曲线原始快照和直线裁剪合并逻辑。分配失败测试链接需要 `--wrap=cairo_copy_path_flat` 和已有的读取、内存、Cairo 包装。
- [Apple 顺序回调](https://developer.apple.com/documentation/coregraphics/cgdataprovidersequentialcallbacks) 的版本为 0。创建只保存回调和 info，getBytes 必需。读完整流不调用 skipForward。有 rewind 时每轮读取前后都回绕。无 rewind 时连续复制从当前位置继续，图像已缓存的单向流从缓存复制。回调可释放自己的外部引用，读取期间须保持相关对象有效。不要持有登记表锁调用来宾。回调报告的长度不能超过请求。输入必须有限，单向流在出错后不能自动退回。
- [Apple 文件接口](https://developer.apple.com/documentation/coregraphics/cgdataprovider/init%28filename%3A%29?language=objc) 支持绝对及相对路径，打开失败返回 NULL。本层选择只读普通文件并在创建时完整复制，测试只用自建临时文件。空文件仍可复制为空 CFData。文件和 PNG 的宿主测试在样本目录运行，cfdata_alloc 链接要加 `--wrap=read`。构建环境要有 `pkg-config --modversion cairo-pdf libpng`。
- [PNG 解码](https://developer.apple.com/documentation/coregraphics/cgimage/init%28pngdataprovidersource%3Adecode%3Ashouldinterpolate%3Aintent%3A%29?language=objc) 当前仅支持 decode 为 NULL。输出独立像素提供者，源提供者可立即释放。libpng 报错可从最后一个 CRC 跳回，清理状态须由 setjmp 所在函数的调用方持有。交错图的全部行完成后再预乘。未实现 ICC 或伽马校正、CgBI、JPEG、原生灰度像素、CMYK、图案和图像蒙版。
- 裁图先向外取整再求交，坐标自首行首像素起算，子图保留原图。普通提供者复制全部字节，裁图提供者只暴露紧密的有效像素。画笔先持有新引用再释放旧引用，常量按地址识别。保留 merge_regions，曲线边界交给展平后的 add_path_edges。
- 只执行可信 Mach-O，保护授权和激活流程。Darling 只共享 compat/vimage.c 及依赖头。勿将独立 CF、CG、libpng 解码器、Cairo 或转换器编入 Darling。勿在带旧补丁的检出叠加编译或顶层安装。guest-cc.sh 的 -o 在源文件前。
- 保护原 m2、slim、前缀、钥匙串和 Group Containers。运行时、前缀、测试构建、样例、日志和报告均隔离。仅用 cp -a --reflink=always 临时副本，排除前缀顶层旧 PID 与 socket。修改副本中库前停容器。来宾脚本落盘，加超时及 </dev/null。清理前检查本次目录、归属、进程、挂载、授权和显示，仅对本次副本的 prefix.workdir/private/work 恢复 0700。已停容器的临时前缀仍可能留下 PID 和 socket 文件。勿沿符号链接清理。
- 确认显示锁、文件及抽象 socket 空闲，禁用临时入口结束其他 Xvfb 的逻辑。用 zh_CN.UTF-8 和关闭 TCP 的独立 Xvfb。仅为本次独立显示生成临时 FamilyWild 记录，私有 Xauthority 放项目隔离目录，并按同一绝对路径复制到前缀内。显式把 DISPLAY 与 XAUTHORITY 传给来宾脚本和应用。先跑 appkit_window_test，再跑隔离版 fast，结束后清除授权文件。勿输出认证内容。
