# 独立 macOS 兼容层

目前可以在 x86_64 Linux 上直接运行一小类 x86_64 Mach-O 命令行程序。Word、Excel 和 PowerPoint 仍由原桌面启动器通过 Darling 运行。两条路径已开始共享 [vImage 实现](vimage.c)。

## 不安装 Darling 也能验证

在仓库根目录执行。需要 GNU Make、C11 和 C++17 编译器、LLVM 开发文件与 `llvm-config`、`pkg-config`、libpng 和带 PDF 后端的 Cairo 开发文件。运行 `pkg-config --modversion cairo-pdf libpng` 可检查图形依赖。测试还需要 Clang、`ld64.lld`、Python 3、Pillow、Bash 及 Poppler 的 `pdfinfo`、`pdftoppm` 和 `pdftocairo`。本轮在 LLVM 23 上验证。多版本环境可设置 `LLVM_CONFIG`。

```bash
tests/run_tests.sh --compat --rebuild
build/compat/macho-run --exports
```

[独立测试](../tests/test_compat.sh) 在临时目录用 Clang 和 LLD 编译原有的 [hello](../tests/guest/hello.c)、[vImage](../tests/m4/vimage_ops_test.c) 和 [内存提示](../tests/m8/madvise_dontneed_test.c) 程序，再用新运行器执行。测试目录中的头文件和 `.tbd` 只声明编译和链接所需的接口。运行时的函数和数据地址均由 [bindings.cpp](bindings.cpp) 提供。

只构建运行器用 `make -C compat`。若已有旧测试构建产物，也可直接复用，例如 `build/compat/macho-run tests/build/vimage_ops_test`。来宾返回值直接传给调用者，加载失败返回 126。

**只运行可信的测试程序。** 来宾机器码在当前 Linux 进程内执行，继承当前用户权限和环境。运行器不提供沙箱，也不验证签名。

## 按导入清单扩展

```bash
make -C compat
python3 tools/compat_imports.py "/path/to/Microsoft Word.app"
python3 tools/compat_imports.py --library Accelerate "/path/to/Microsoft Word.app"
python3 tools/compat_imports.py --library CoreGraphics "/path/to/Microsoft Word.app"
python3 tools/compat_imports.py --library CoreFoundation "/path/to/Microsoft Word.app"
```

[清单工具](../tools/compat_imports.py) 复用 Mach-O 静态扫描器，按动态库安装路径和符号名与 `--exports` 比对。可以一次传入多个文件或应用包。结果覆盖输入里的全部 x86_64 映像，包含可选插件和辅助程序。同一符号出现多次时，强引用优先。默认按库汇总，加 `--library` 逐个列出。扫描错误会返回非零状态，缺少实现会列为 `missing`。匹配只说明存在绑定，无法证明应用一定会调用该接口或所有参数组合都已支持。

逐个扫描本地 Office 2016 16.16.27 应用包，以下数字为已绑定的强导入数与该框架强导入总数。

| 应用 | Accelerate | CoreGraphics | CoreFoundation |
|---|---:|---:|---:|
| Word | 12/15 | 194/288 | 25/608 |
| Excel | 12/15 | 192/284 | 25/594 |
| PowerPoint | 12/15 | 193/314 | 25/603 |

单看主程序，Word、Excel、PowerPoint 的 CoreGraphics 强导入分别已绑定 74/83、75/88 和 92/135。三者共同强导入的 41 个 CoreGraphics 符号均已绑定。Excel 和 PowerPoint 仍缺 `CGDataProviderCreateWithURL`。扫描整个应用包时，三者共同强导入的 283 个 CoreGraphics 符号中已绑定 191 个。三包共同导入的 27 个 `CGPath` 接口和 `CGContextAddPath` 都已绑定。Word 主程序还使用相切圆弧，PowerPoint 主程序使用椭圆添加与描边，Excel 主程序使用路径遍历。

三者都已绑定 `CGColorCreateGenericRGB` 和 `CGColorRelease`。Excel 和 PowerPoint 用到的颜色对象、分量数组和绘图颜色空间设置函数也已绑定。三个应用包都导入的 5 个渐变接口已绑定，其中 Excel 主程序直接用到了按分量创建、释放和线性绘制。Excel 仍缺图案空间 `CGColorSpaceCreatePattern`。

三者主程序用到的 CGPoint、CGSize 和 CGRect 符号都已绑定。扫描整个应用包时，这组符号还缺 `CGRectMakeWithDictionaryRepresentation`，需要先支持 CFDictionary。

三款应用导入的 12 个 vImage 符号都有绑定，包括 RGBA8888 预乘和反预乘、ARGB8888 通道置换、垂直翻转、直方图、盒式卷积和缩放、ARGBFFFF 膨胀、格式转换器的创建、使用和释放，以及从 CGImage 初始化缓冲区。Accelerate 尚缺 `vU128FullMultiply`、`vU256Add` 和 `vU256Divide`。测试还覆盖了三包未强导入的 `CGColorSpaceGetNumberOfComponents`、`CGImageIsMask` 和 `CFDataCreateCopy`。

扩展时先选取实际缺失的导入，写一个能检查输出的 C 测试。实现接口后在绑定表中登记精确的安装路径和符号，并补充测试链接声明。新实现应同时验证成功路径、边界输入和不支持的情况。

## 当前边界

- [加载器](macho_run.cpp) 使用 LLVM Object 读取单架构、双级命名空间的 PIE 可执行文件，支持 `LC_MAIN` 和传统 dyld 指针重定位。加载时解析普通和延迟导入，缺失的弱符号置空。映射完成后按段恢复权限，拒绝同时可写和可执行的段。
- 目前没有通用 dylib 加载、Objective-C 运行时、AppKit、线程局部存储、初始化器、弱定义合并和链式修复支持。缺少强依赖会停止加载，不会自动切换到 Darling。
- libSystem 仅提供绑定表列出的 C 接口，包括 Clang 在优化大块清零时使用的 `__bzero` 以及 `bzero`。标准流须作为不透明指针使用。`mmap` 只支持私有匿名非执行映射。`MADV_DONTNEED` 按页转成 Linux `MADV_COLD`，保留页内已有数据。
- vImage 仅接受当前实现识别的选项。膨胀沿用先前的零填充边界。重叠读写会按需保存输入快照。独立测试覆盖行填充、局部重叠、原地膨胀和溢出检查，尚未在原生 macOS 上对照全部像素结果。
- [`vImagePermuteChannels_ARGB8888`](https://developer.apple.com/documentation/accelerate/vimagepermutechannels_argb8888%28_%3A_%3A_%3A_%3A%29) 按目标通道顺序读取源通道索引。例如 `{1, 2, 3, 0}` 将 ARGB 转为 RGBA，可原地操作。当前实现要求 0 到 3 各出现一次，重复或越界时返回 `kvImageInvalidParameter`，不写入目标。错误码尚未在原生 macOS 上复核。

### ARGB8888 盒式卷积

[`vImageBoxConvolve_ARGB8888`](https://developer.apple.com/documentation/accelerate/vimageboxconvolve_argb8888%28_%3A_%3A_%3A_%3A_%3A_%3A_%3A_%3A_%3A%29) 以源图像的 X、Y 偏移和目标宽高确定输出区域。卷积核的高、宽都必须是正奇数。窗口可读取输出区域外的源像素，只有越过源图像边界时才应用边界规则。调用时选择下列一种方式。

| 标志 | 窗口越界时的处理 |
|---|---|
| `kvImageCopyInPlace` | 直接复制源图像中窗口中心的像素 |
| `kvImageTruncateKernel` | 只对窗口内有效的源像素取平均值 |
| `kvImageEdgeExtend` | 用最近的边缘像素填充越界部分 |
| `kvImageBackgroundColorFill` | 用指定的四通道背景色填充，空指针按全零处理 |

本层对每个通道求和后一次舍入，恰好半个单位时向上取整。加 `kvImageLeaveAlphaUnchanged` 时从中心像素复制首通道。舍入和错误码尚未在原生 macOS 上复核。

传入空的 `tempBuffer` 可让函数自行分配工作区。要复用内存，先用相同参数加 `kvImageGetTempBufferSize` 查询字节数，再分配独立缓冲区并去掉查询标志执行。查询不会写入目标。工作区大小取决于窗口覆盖的源列数。源和目标重叠时，本层会额外保存源图像快照。

### ARGB8888 缩放

[`vImageScale_ARGB8888`](https://developer.apple.com/documentation/accelerate/vimagescale_argb8888%28_%3A_%3A_%3A_%3A%29) 以目标宽高确定缩放比例，两轴可分别放大或缩小。默认使用 Lanczos-3，加 [`kvImageHighQualityResampling`](https://developer.apple.com/documentation/accelerate/kvimagehighqualityresampling) 时改用 Lanczos-5。两种模式均独立处理四个通道，忽略 `kvImageLeaveAlphaUnchanged`。等尺寸时逐行复制有效像素，保留目标行填充。

本层按像素中心对齐，缩小时加宽滤波窗口，越界时重复最近的边缘像素。两轴处理完成后才舍入并限制到 0–255。支持 `kvImageDoNotTile` 和 `kvImageEdgeExtend`。要求两轴尺寸在 1 到 `INT_MAX` 之间。边界取样、舍入和错误码尚未在原生 macOS 上逐项比对。

传入空的 `tempBuffer` 可让函数管理工作区。也可用相同的尺寸、行跨度和质量标志加 `kvImageGetTempBufferSize` 查询字节数，分配独立工作区后去掉查询标志重复调用。查询不读取像素，返回的大小可覆盖两种处理顺序。Apple 要求分开源和目标。本层额外支持重叠缓冲区，必要时单独分配源快照。

### 在 CFData 和图像提供者之间传递字节

[CFData 和 CFMutableData](cfdata.c) 共用类型标识和读取接口，支持二进制内容和零长度数据。`CFDataGetLength` 返回字节数，`CFDataGetBytePtr` 借出只读指针，使用期间须持有数据对象。`CFDataGetBytes` 按 `CFRangeMake(起点, 长度)` 复制指定区间。本层遇到负数或越界范围时不写目标。

| 创建方式 | 字节归属 |
|---|---|
| [`CFDataCreate`](https://developer.apple.com/documentation/corefoundation/cfdatacreate%28_%3A_%3A_%3A%29) 和 `CFDataCreateCopy` | 本层复制全部字节，创建成功后可释放原缓冲区或原对象。 |
| [`CFDataCreateWithBytesNoCopy`](https://developer.apple.com/documentation/corefoundation/cfdatacreatewithbytesnocopy%28_%3A_%3A_%3A_%3A%29) 的末参数为 `kCFAllocatorNull` | 调用者管理缓冲区，在最后一个引用释放前保持字节有效且不变。 |
| 同一接口的末参数为 `NULL`、`kCFAllocatorDefault`、`kCFAllocatorSystemDefault` 或 `kCFAllocatorMalloc` | 成功后数据对象接管可用 `free` 回收的缓冲区，最后一次释放时回收。创建失败时仍由调用者负责。 |

本层的默认、系统和 malloc 分配器均使用宿主堆。用 `kCFAllocatorNull` 创建对象或分配内存会失败。不支持自定义分配器或 NSData 桥接。

#### 编辑可变数据

用 [`CFDataCreateMutable`](https://developer.apple.com/documentation/corefoundation/cfdatacreatemutable%28_%3A_%3A%29) 创建空对象，或用 [`CFDataCreateMutableCopy`](https://developer.apple.com/documentation/corefoundation/cfdatacreatemutablecopy%28_%3A_%3A_%3A%29) 复制已有内容。容量为 0 表示按需扩容。正容量指定上限，复制时须能容纳原数据。两种创建方式返回的对象都用 `CFRelease` 释放。

- [`CFDataSetLength`](https://developer.apple.com/documentation/corefoundation/cfdatasetlength%28_%3A_%3A%29) 设置总长度，`CFDataIncreaseLength` 按增量延长。新增加的字节全部清零，包括先前删除或截断后重新露出的区域。
- [`CFDataAppendBytes`、`CFDataReplaceBytes` 和 `CFDataDeleteBytes`](https://developer.apple.com/documentation/corefoundation/cfmutabledata) 分别用于追加、替换和删除。用长度为 0 的范围可在指定位置插入。本层允许追加或替换时传入同一对象的有效字节区间，读取的是修改前的内容。
- 用 `CFDataGetMutableBytePtr` 在当前长度内直接写入。零长度时指针可能为空。修改对象后重新获取指针，尤其是可能扩容的操作。调用者负责同步同一可变对象的读写。
- 本层拒绝向只读对象借用可写指针。越界、超出固定容量或内存分配失败时，创建函数返回空指针，修改操作保留原有内容和长度。这些保护行为未在原生 macOS 上逐项验证。

[编辑用例](../tests/compat/cfdata_mutable.c) 检查了复制、重叠和边界输入。[宿主测试](../tests/compat/cfdata_alloc.c) 用链接器的 `--wrap` 模拟分配失败。[补零测试](../tests/compat/cfdata_growth.c) 有 12 种缩短再延长的组合，独立层全部通过。本地 Darling m2 的固定容量对象经删除或较短替换后再延长，有 4 组保留了旧字节。重建共享 vImage 前后结果相同。

#### 交给图像提供者

对不可变输入，[`CGDataProviderCreateWithCFData`](https://developer.apple.com/documentation/coregraphics/cgdataprovider/init%28data%3A%29?language=objc) 持有原数据对象。对可变输入，本层在创建时复制全部字节，后续改写和扩容都不影响提供者及其图像。创建成功后调用者可立即 `CFRelease(data)`。对这种提供者或外部字节提供者调用 [`CGDataProviderCopyData`](https://developer.apple.com/documentation/coregraphics/cgdataprovider/data?language=objc)，本层会复制提供者的全部字节，包括行填充和图像末尾的额外数据。释放图像和提供者后副本仍可读，用完调用 `CFRelease`。

本层的 CFData、颜色空间、颜色、渐变、路径、图像、提供者、消费者和绘图上下文[共用引用计数](cf_object.c)，可混用 `CFRetain`、`CFRelease` 与对应的 Core Graphics 引用管理函数。类型标识只在本运行器内比较。传入未知句柄时，本层返回空指针、零或忽略操作，不读取外部对象。此防护行为不保证与 macOS 一致。见[字节与分配器测试](../tests/compat/cfdata.c)和[位图互通测试](../tests/compat/cfdata_provider.c)。

### 通过回调顺序读取数据

当输入只能逐块提供时，可以用 [`CGDataProviderCreateSequential`](https://developer.apple.com/documentation/coregraphics/cgdataprovider/init%28sequentialinfo%3Acallbacks%3A%29?language=objc) 创建提供者。下面的函数从调用者的流中读取一张 PNG。调用者负责管理 `info`，在函数返回后就能关闭输入。返回的图像用完后调用 `CGImageRelease`。

```c
#include <CoreGraphics/CoreGraphics.h>

CGImageRef load_stream_png(void *info, CGDataProviderGetBytesCallback read_bytes)
{
    CGDataProviderSequentialCallbacks callbacks = {.version = 0, .getBytes = read_bytes};
    CGDataProviderRef source = CGDataProviderCreateSequential(info, &callbacks);
    if (!source)
        return NULL;
    CGImageRef image = CGImageCreateWithPNGDataProvider(source, NULL, false,
                                                       kCGRenderingIntentDefault);
    CGDataProviderRelease(source);
    return image;
}
```

- 创建时复制[版本 0 的回调表](https://developer.apple.com/documentation/coregraphics/cgdataprovidersequentialcallbacks)，保留原样传入的 `info` 指针，暂不读流。`info` 可以为空。缺少回调表或 `getBytes`、版本不符或分配失败时返回 `NULL`，调用者负责清理资源。成功后，可选的 [`releaseInfo`](https://developer.apple.com/documentation/coregraphics/cgdataproviderreleaseinfocallback) 在提供者最后一次释放时调用一次，即使从未读过数据。
- [`getBytes`](https://developer.apple.com/documentation/coregraphics/cgdataprovidergetbytescallback?language=objc) 向给定缓冲区写入最多 `count` 个字节，返回实际写入量。本层遇到短读会继续请求，返回 0 才结束。空流可复制成零长度 CFData。当前操作都需要完整输入，不调用 `skipForward`。输入必须有限，且能在内存中容纳。
- 提供 [`rewind`](https://developer.apple.com/documentation/coregraphics/cgdataproviderrewindcallback?language=objc) 时，每轮读取前后都会调用它。每次 `CGDataProviderCopyData` 都会重新读取。没有 `rewind` 时从当前位置继续，连续两次复制通常第二次为空。
- 本层在首次创建位图或解码 PNG 时缓存完整输入，先检查像素长度或文件格式。后续图像共用稳定的字节，重新读流不会改变已有像素。对于没有 `rewind` 的输入，此后 `CGDataProviderCopyData` 从缓存复制，避免图像在校验时耗尽数据。直接创建的位图持有原提供者，PNG 图像则持有独立的像素提供者。
- 同一提供者正在读取时，嵌套或并发的读取请求会返回 `NULL`。回调可以操作其他对象。读入期间会持有提供者，因此回调内释放外部引用不会提前销毁它。报告的字节数超过请求或分配失败时，不交付部分结果。单向流已读过的字节无法自动退回。

[来宾测试](../tests/compat/cgprovider_sequential.c) 检查回调布局、短读、重复读取、重入、裁图、vImage 和 PNG。[宿主测试](../tests/compat/cfdata_alloc.c) 检查分配失败后的释放与重试。同一份 Mach-O 在本机 Darling m2 和独立层运行 59 组对照，返回值、数据长度和像素一致。可回绕的位图在创建后立即复制提供者时，本层因创建时校验长度多读一遍，其余 58 组回调计数一致。尚未在原生 macOS 上复核。

### 从文件或内存读取 PNG

[`CGDataProviderCreateWithFilename`](https://developer.apple.com/documentation/coregraphics/cgdataprovider/init%28filename%3A%29?language=objc) 接受以零结尾的绝对路径或相对路径。相对路径从运行器的工作目录解析。提供者保存原始文件字节，`CGDataProviderCopyData` 会复制全部内容。要得到像素，把提供者传给 [`CGImageCreateWithPNGDataProvider`](https://developer.apple.com/documentation/coregraphics/cgimage/init%28pngdataprovidersource%3Adecode%3Ashouldinterpolate%3Aintent%3A%29?language=objc)。下例返回的图像用完后调用 `CGImageRelease`。

```c
#include <CoreGraphics/CoreGraphics.h>

CGImageRef load_png(const char *path)
{
    CGDataProviderRef source = CGDataProviderCreateWithFilename(path);
    if (!source)
        return NULL;
    CGImageRef image = CGImageCreateWithPNGDataProvider(source, NULL, false,
                                                       kCGRenderingIntentDefault);
    CGDataProviderRelease(source);
    return image;
}
```

- 本层只读取普通文件。创建时按打开后的文件长度读取全部字节，关闭文件后返回。空文件可以创建零长度提供者。目录、管道、打开失败、读取出错、读到的长度不符或分配失败时返回 `NULL`。创建完成后再改写或删除文件不会影响已有提供者。读取期间请避免并发改写。
- 对内存中的 PNG，可用 `CGDataProviderCreateWithData` 或 `CGDataProviderCreateWithCFData` 创建源提供者。[解码器](cgpng.c) 在返回前读完输入。图像使用独立的像素提供者，调用者可立即释放源提供者。通过 `CGImageGetDataProvider` 取得的提供者给出解码后的像素。图像保留插值标志和渲染意图，可直接裁图、绘制或交给 vImage。
- 使用 libpng 展开调色板、灰度、RGB 和透明度，支持 Adam7 交错。16 位样本取高 8 位。每行从左向右，占 `4 * 宽度` 字节，首行为图像顶部。输出使用设备 RGB 和 `kCGBitmapByteOrder32Big`。带 alpha 或 `tRNS` 时输出预乘 RGBA，否则输出 RGBX，X 为 255。
- 解码使用与位图绘制相同的尺寸限制，两轴各为 1 至 32,767，解码后字节数不超过 `INT_MAX`。仅支持 `decode = NULL`。截断、CRC 错误、尺寸超限和无效渲染意图会使创建失败。未实现 ICC 或伽马校正、Apple 专用 CgBI 格式和 JPEG 解码。

[文件测试](../tests/compat/cgprovider_file.c) 和 [PNG 测试](../tests/compat/cgpng.c) 使用[临时生成的样本](../tests/compat/image_fixtures.py)。[宿主测试](../tests/compat/cfdata_alloc.c) 模拟读取中断、短读、长度变化和内存分配失败。另用同一份 Mach-O 在本机 Darling m2 及独立层对照普通文件、空文件、缺失路径和 7 张 PNG。文件结果、图像尺寸、行跨度、位图标志、插值、渲染意图及像素一致。尚未在原生 macOS 上复核。

### 用 CGDataConsumer 接收字节

三款应用都导入了两种创建函数和 `CGDataConsumerRelease`。本层还提供 `CGDataConsumerRetain` 和 `CGDataConsumerGetTypeID`。创建成功后，调用者持有一个引用。最后一个引用释放时，本层先移除句柄，再在登记表锁外清理资源。

- [`CGDataConsumerCreate`](https://developer.apple.com/documentation/coregraphics/cgdataconsumer/init%28info%3Acbks%3A%29?language=objc) 复制回调表，保留原样传入的 `info` 指针。调用者须保证上下文有效。`info` 可以为空。[写入回调](https://developer.apple.com/documentation/coregraphics/cgdataconsumerputbytescallback) 返回实际复制的字节数，无法继续写入时返回 0。可选的[释放回调](https://developer.apple.com/documentation/coregraphics/cgdataconsumerreleaseinfocallback) 在消费者销毁时执行一次。缺少写入回调或分配失败时，本层返回空指针，调用者仍负责清理上下文。
- [`CGDataConsumerCreateWithCFData`](https://developer.apple.com/documentation/coregraphics/cgdataconsumer/init%28data%3A%29?language=objc) 持有可变对象，每次从当前末尾追加，已有字节保留。可以从空对象开始，也可以在创建后释放调用者自己的引用。本层要求每次追加完整成功。超出固定容量、长度溢出或分配失败时，返回的写入量为 0，原长度和字节不变。调用者负责同步同一目标的读写。

[内部写入函数](coregraphics_internal.h) 每次只提交一块非空数据。回调短写时返回实际字节数，交由调用方处理剩余部分。回调报告的数量超过请求时，本层返回 0，无法回滚外部回调已经产生的写入。写入期间临时持有消费者，回调内释放外部引用时，清理仍会等到回调返回。

[Mach-O 用例](../tests/compat/cgconsumer.c) 检查公开接口和释放回调。[宿主写入测试](../tests/compat/cgconsumer_write.c) 和[分配失败测试](../tests/compat/cfdata_alloc.c) 直接验证内部写入路径。运行器没有向来宾导出内部写入函数。尚未实现 URL 目标或 Image I/O 编码。

### 输出多页 PDF

[独立 PDF 上下文](cgcontext.c) 使用 [Cairo PDF 后端](https://www.cairographics.org/manual/cairo-PDF-Surfaces.html) 绘制矢量路径并嵌入位图。调用者可以用回调接收 PDF，也可以从可变数据取得字节。以下示例用 `CGContextBeginPage` 单独指定第二页大小。返回的数据由调用者用 `CFRelease` 释放。

```c
#include <CoreGraphics/CoreGraphics.h>

CFDataRef make_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    if (!data)
        return NULL;
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    if (!sink) {
        CFRelease(data);
        return NULL;
    }
    CGContextRef pdf = CGPDFContextCreate(sink, NULL, NULL);
    CGDataConsumerRelease(sink);
    if (!pdf) {
        CFRelease(data);
        return NULL;
    }

    CGPDFContextBeginPage(pdf, NULL);
    CGContextSetRGBFillColor(pdf, 1, 0, 0, 1);
    CGContextFillRect(pdf, CGRectMake(18, 36, 72, 72));
    CGPDFContextEndPage(pdf);

    CGRect box = CGRectMake(0, 0, 200, 100);
    CGContextBeginPage(pdf, &box);
    CGContextSaveGState(pdf);
    CGContextTranslateCTM(pdf, 10, 15);
    CGContextScaleCTM(pdf, 2, 3);
    CGContextSetAlpha(pdf, 0.5);
    CGContextSetRGBFillColor(pdf, 0, 0, 1, 0.5);
    CGContextFillRect(pdf, CGRectMake(0, 0, 20, 10));
    CGContextRestoreGState(pdf);
    CGContextFillRect(pdf, CGRectMake(60, 15, 20, 10));
    CGContextEndPage(pdf);

    CGPDFContextClose(pdf);
    CGContextRelease(pdf);
    if (CFDataGetLength(data) == 0) {
        CFRelease(data);
        return NULL;
    }
    return data;
}
```

- [创建上下文](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_pdf/dq_pdf.html) 时传入的媒体框按值复制。空指针采用 612 × 792 点的 Letter 纸张。[单页设置](https://developer.apple.com/documentation/coregraphics/cgcontext/beginpage%28mediabox%3A%29) 只影响当前页。坐标原点在左下，Y 轴向上。页面外的绘制忽略，页内按边界裁剪。
- 本层只支持零原点、宽高各为 1 至 14,400 点的媒体框。创建选项和 `CGPDFContextBeginPage` 的页面字典须为 `NULL`。超出范围时，创建函数返回 `NULL`，开始页函数不新建页面。未实现元数据、加密、链接和文本。
- 只在开始页和结束页之间绘制。未画内容的页会保留，从未开始过页的上下文不会输出文档。绘图状态可以在开始第一页前和两页之间修改。
- 上下文持有消费者到最后一次释放。[关闭](https://developer.apple.com/documentation/coregraphics/cgcontext/closepdf%28%29) 时结束仍打开的页，完成 PDF 并向消费者提交一次。随后重复关闭或绘制都不会追加字节。未显式关闭时，最后一次释放会执行相同的收尾操作。关闭不替代释放。
- 本层在内存中暂存完整 PDF。暂存失败时放弃整份输出，固定容量目标装不下时保留原内容。回调短写后停止，已经写出的部分由调用者处理。`CGPDFContextClose` 没有返回值，调用者应检查目标数据或自己的回调记录。调用者负责同步同一上下文的操作。

[Mach-O 程序](../tests/compat/cgpdfcontext.c) 分别用可变数据和回调生成四页 PDF。[独立检查](../tests/compat/check_pdf.py) 用 Poppler 读取每页媒体框，并以每点一个像素逐页核对方向、裁剪、叠色、换页和空白页。另有短写、回调重入及[分配失败](../tests/compat/cfdata_alloc.c)测试。

#### 保存状态和变换坐标

示例第二页先把原点移到 (10, 15)，再缩放坐标系。原来 20 × 10 点的矩形变为 40 × 30 点，左下角仍在 (10, 15)。蓝色填充的 alpha 和全局 alpha 各为 0.5，相乘得到 0.25。恢复状态后，第二个矩形沿用第一页的不透明红色，尺寸为 20 × 10 点。

- 每个上下文有自己的[绘图状态栈](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_overview/dq_overview.html)。`CGContextSaveGState` 保存当前变换矩阵、裁剪区域、填充色、描边色、线型、抗锯齿偏好、图像插值质量和全局 alpha，`CGContextRestoreGState` 取回最近一次保存的状态。状态和栈在换页时保留，页面大小独立设置。空栈恢复无效。栈扩容失败时本层放弃整份 PDF，保留输出目标原有的字节。
- 初始填充色和描边色均为不透明黑色，全局 alpha 为 1。`CGContextSetRGBFillColor` 和 `CGContextSetGrayFillColor` 分别接受 RGB 或灰度及填充色的 alpha。灰度按相同的 R、G、B 分量绘制。`CGContextSetAlpha` 单独设置全局 alpha。[两种 alpha 在绘制时相乘](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_color/dq_color.html)。各分量限制在 0 至 1 之间。
- `CGContextGetCTM` 初始返回 `CGAffineTransformIdentity`。用 `CGContextTranslateCTM`、`CGContextScaleCTM` 和 `CGContextRotateCTM` 修改坐标系，旋转角度使用弧度。在默认坐标系中正角度逆时针旋转。[`CGContextConcatCTM`](https://developer.apple.com/documentation/coregraphics/cgcontext/concatenate%28_%3A%29?language=objc) 对应 `CGAffineTransformConcat(新变换, 当前矩阵)`。后端按本页高度翻转 Y 轴，这一步对调用者不可见。
- `CGContextGetInterpolationQuality` 初始返回 `kCGInterpolationDefault`。`CGContextSetInterpolationQuality` 接受 `Default`、`None`、`Low`、`High` 和 `Medium`，并随状态保存与恢复。显式 `None` 使用最近邻采样，其余质量级别保留图像自身的 `shouldInterpolate` 选择。该质量是图形上下文的提示，PDF 的最终采样仍由阅读器决定。
- [仿射变换](cgaffine.c) 用六个 double 表示，点 (x, y) 映射到 (a·x + c·y + tx, b·x + d·y + ty)。[`CGAffineTransformConcat(t1, t2)`](https://developer.apple.com/documentation/coregraphics/cgaffinetransformconcat%28_%3A_%3A%29) 对点先应用 t1，再应用 t2。[`CGRectApplyAffineTransform`](https://developer.apple.com/documentation/coregraphics/cgrectapplyaffinetransform%28_%3A_%3A%29) 返回包住四个变换后角点的最小轴对齐矩形。实际填充沿变换后的四边形绘制。
- [不可逆矩阵求逆](https://developer.apple.com/documentation/coregraphics/cgaffinetransforminvert%28_%3A%29) 返回原矩阵。零缩放等退化变换仍可查询，矩形没有面积时不着色。可先保存状态，绘制后恢复。本层忽略含非有限分量的设置、组合溢出和坐标溢出的绘制。

[状态测试](../tests/compat/cgstate.c) 验证矩阵按值传递和返回、嵌套保存、跨页恢复与错误输入。同一 Mach-O 的三页状态样例在独立层和本机 Darling m2 上渲染一致。尚未在原生 macOS 对照跨页状态和边界输入。

### 用颜色对象设置填充和描边

[CGColor](cgcolor.c) 保存颜色空间、颜色分量和独立的 alpha。下例画一个带黑框的半透明红色色块。设置填充后就可以释放自己的引用。恢复绘图状态后，原来的填充色、描边色和全局 alpha 都会恢复。

```c
#include <CoreGraphics/CoreGraphics.h>

void draw_swatch(CGContextRef c)
{
    CGColorRef red = CGColorCreateGenericRGB(1, 0, 0, 0.5);
    if (!red)
        return;
    CGContextSaveGState(c);
    CGContextSetAlpha(c, 1);
    CGContextSetFillColorWithColor(c, red);
    CGColorRelease(red);
    CGContextSetStrokeColorWithColor(c, CGColorGetConstantColor(kCGColorBlack));
    CGRect box = CGRectMake(2, 2, 12, 8);
    CGContextFillRect(c, box);
    CGContextStrokeRectWithWidth(c, box, 2);
    CGContextRestoreGState(c);
}
```

| 颜色空间 | 创建颜色 | 分量次序 |
|---|---|---|
| 设备 RGB、通用 RGB、sRGB | `CGColorCreate`，后两种也可用 `CGColorCreateGenericRGB` 和 `CGColorCreateSRGB` | 红、绿、蓝、alpha |
| 设备灰度、通用灰度 | `CGColorCreate`，通用灰度也可用 `CGColorCreateGenericGray` | 灰度、alpha |

- 用 `CGColorSpaceCreateDeviceRGB`、`CGColorSpaceCreateDeviceGray` 或 `CGColorSpaceCreateWithName` 创建空间。具名空间接受框架的 `kCGColorSpaceGenericRGB`、`kCGColorSpaceGenericGray` 和 `kCGColorSpaceSRGB`。[创建颜色](https://developer.apple.com/documentation/coregraphics/cgcolor/init%28colorspace%3Acomponents%3A%29?language=objc)时持有空间并复制数组。`CGColorSpaceGetNumberOfComponents` 只计算颜色通道，`CGColorGetNumberOfComponents` 还包括末尾的 alpha。分量无需预乘。
- `CGColorGetColorSpace` 和 `CGColorGetComponents` 返回借用的空间和只读数组，需在持有颜色时使用。用 `CGColorGetAlpha` 读取透明度。`CGColorCreateCopy` 可共享不可变对象，[带 alpha 的副本](https://developer.apple.com/documentation/coregraphics/cgcolor/copy%28alpha%3A%29?language=objc)替换原 alpha，原色不变。每次创建、复制或持有后都要释放自己的引用。`CGColorEqualToColor` 比较空间的模型与名称、全部分量和 alpha。
- `CGColorGetConstantColor` 接受 `kCGColorBlack`、`kCGColorWhite` 和 `kCGColorClear`，返回借用的通用灰度颜色。常量在进程内始终有效。示例用黑色描边，调用者无需释放这个借用的引用。
- 初始填充和描边均为设备灰度的不透明黑色。[切换填充空间](https://developer.apple.com/documentation/coregraphics/cgcontext/setfillcolorspace%28_%3A%29?language=objc)或描边空间时，对应颜色重置为不透明黑色。用 `CGContextSetFillColor`、`CGContextSetStrokeColor` 传入当前空间对应的完整数组。RGB 和灰度便捷设置函数会切换到相应的设备空间。[设置颜色对象](https://developer.apple.com/documentation/coregraphics/cgcontextsetfillcolorwithcolor)会同时指定空间，后续数组的长度随之改变。绘制时颜色 alpha 与全局 alpha 相乘。
- 本层按原数值绘制不同 RGB 空间，将灰度复制到三个通道。有限分量限制在 0 至 1。未知句柄、空数组或非有限分量会使创建失败或保留原绘图状态。未实现 ICC 转换、线性 RGB、CMYK、索引色、图案或灰度像素格式。边界行为和颜色管理尚未在原生 macOS 上对照。

[颜色测试](../tests/compat/cgcolor.c) 覆盖创建与释放、共用颜色对象、状态保存与恢复、分量数组和跨页绘制。[PDF 检查](../tests/compat/check_pdf.py) 逐像素验证两页填充、描边和混色。另用同一 Mach-O 在本机 Darling m2 和独立层对照了 256 组通用 RGB、灰度与替换 alpha 的颜色，三种常量和 128 个位图像素，结果一致。

### 绘制线性或径向渐变

[CGGradient](cggradient.c) 保存颜色和位置。同一个对象可以画多次，每次指定不同的端点或圆。下例在 32 × 12 点的矩形内绘制一条色带。左边 4 点为红色，右边 4 点为蓝色，中间从红色经过绿色过渡到蓝色。

```c
#include <CoreGraphics/CoreGraphics.h>

void draw_ramp(CGContextRef c)
{
    const CGFloat colors[] = {1, 0, 0, 1,  0, 1, 0, 1,  0, 0, 1, 1};
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    if (!rgb)
        return;
    CGGradientRef ramp = CGGradientCreateWithColorComponents(rgb, colors, NULL, 3);
    CGColorSpaceRelease(rgb);
    if (!ramp)
        return;
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(0, 0, 32, 12));
    CGContextDrawLinearGradient(c, ramp, CGPointMake(4, 0), CGPointMake(28, 0),
                                kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGContextRestoreGState(c);
    CGGradientRelease(ramp);
}
```

- [按分量创建](https://developer.apple.com/documentation/coregraphics/cggradient/init%28colorspace%3Acolorcomponents%3Alocations%3Acount%3A%29?language=objc)时，最后一个参数是颜色数量，至少为 2。每个 RGB 颜色依次提供红、绿、蓝、alpha，灰度颜色提供灰度和 alpha。创建成功后对象持有颜色空间，并复制两个数组。可用 `CGGradientRetain` 增加引用，用 `CGGradientRelease` 释放。最后一次绘制返回后即可释放，无需等到 PDF 关闭。
- 位置数组为 `NULL` 时，颜色等距分布。示例的三个位置为 0、0.5、1。显式位置按非递减顺序给出，范围为 0 至 1。省略两端时，用最近的颜色补齐。相邻位置相同可以产生颜色突变。有限颜色分量限制在 0 至 1。未知颜色空间、非有限分量、缺少颜色数组或位置无效时，本层返回 `NULL`。
- [线性渐变](https://developer.apple.com/documentation/coregraphics/cgcontext/drawlineargradient%28_%3Astart%3Aend%3Aoptions%3A%29?language=objc)沿两点连线变化，垂直于连线的每条直线上颜色相同。[径向渐变](https://developer.apple.com/documentation/coregraphics/cgcontext/drawradialgradient%28_%3Astartcenter%3Astartradius%3Aendcenter%3Aendradius%3Aoptions%3A%29?language=objc)同时插值圆心和半径。例如 `CGContextDrawRadialGradient(c, ramp, center, 0, center, 12, 0)` 从圆心画到半径 12，圆外不变。两个圆也可以不同心，或从大圆画向小圆。
- [绘制选项](https://developer.apple.com/documentation/coregraphics/cggradientdrawingoptions?language=objc)为 0 时只画起点到终点之间的区域。示例中的两个选项分别让起始色向前延伸、结束色向后延伸，可单独使用。绘制采用当前 CTM 和裁剪区域，保留当前路径及画笔。示例中另行调用的 `CGContextClipToRect` 会清空路径。
- 本层分别对未预乘的颜色分量和 alpha 进行线性插值，绘制时再乘全局 alpha。位图按像素中心采样。Cairo 可用软蒙版把变化的 alpha 写入 PDF，结果受阅读器影响。Apple 的 [Quartz 2D 指南](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_shadings/dq_shadings.html) 提醒，面向 PDF 输出时应使用不透明色标。
- 本层忽略未知选项、非有限参数、不可逆变换、重合的线性端点、负半径、两个相同的圆或两个半径均为零的圆。极端坐标及过近的色标受后端精度限制。尚未实现用 CFArray 创建渐变的 `CGGradientCreateWithColors`。

[来宾测试](../tests/compat/cggradient.c) 覆盖数组复制、释放时机、等距和重复位置、正反方向的四种延伸组合、变换、裁剪、透明度及路径保留。[PDF 检查](../tests/compat/check_pdf.py) 逐像素核对三页输出。另用同一 Mach-O 在本机 Darling m2 对照四种选项，8 次绘制都保留了路径，128 个径向像素完全一致。线性渐变的着色范围一致，单通道最大差异为 11（满量程 255）。尚未在原生 macOS 上对照。

### 绘制线段和多边形

[线段路径](cgcontext_path.c) 适用于位图和已开始的 PDF 页面。下例用蓝色虚线描出一个浅灰矩形的边框。矩形的四个角点都在描边的中心线上，2 点宽的边框向内外各延伸 1 点。函数会替换调用者已有的路径，返回时恢复原来的画笔。

```c
#include <CoreGraphics/CoreGraphics.h>

void draw_box(CGContextRef c)
{
    const CGFloat dash[] = {4, 2};
    CGContextSaveGState(c);
    CGContextSetGrayFillColor(c, 0.8, 1);
    CGContextSetRGBStrokeColor(c, 0, 0, 1, 1);
    CGContextSetLineWidth(c, 2);
    CGContextSetLineDash(c, 0, dash, 2);
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(4, 4, 24, 12));
    CGContextDrawPath(c, kCGPathFillStroke);
    CGContextRestoreGState(c);
}
```

- [构造路径](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_paths/dq_paths.html) 时，用 `CGContextBeginPath` 清空原路径，`CGContextMoveToPoint` 开始子路径，`CGContextAddLineToPoint` 连接到下一点。也可以用 `CGContextAddLines` 从数组第一点开始新的折线。`CGContextClosePath` 把末端连回起点，`CGContextAddRect` 添加一条闭合子路径。用 `CGContextIsPathEmpty` 查询是否为空。
- 路径独立于[绘图状态栈](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_overview/dq_overview.html)。添加点时应用当时的 CTM，后续改变 CTM 不会移动已有点。描边时的 CTM 决定画笔的缩放、方向及虚线间距。本层允许在第一页前或两页之间构造路径，未绘制的路径跨页保留，只有页内才能着色。
- `CGContextFillPath` 按非零环绕规则填充，`CGContextEOFillPath` 按奇偶规则填充。填充时把开放的子路径视作闭合。`CGContextStrokePath` 只描边。`CGContextDrawPath` 支持上述三种操作及 `kCGPathFillStroke`、`kCGPathEOFillStroke` 两种先填充再描边的组合。绘制完成后清空路径。填充色和描边色可分别用 RGB 或灰度设置，各自的 alpha 与全局 alpha 相乘。
- [矩形填充](https://developer.apple.com/documentation/coregraphics/cgcontext/fill%28_%3A%29-7a0rk?language=objc)、矩形描边和 `CGContextStrokeLineSegments` 会替换并清空当前路径。后者按点对画独立线段，点数须为偶数。`CGContextStrokeRectWithWidth` 只为这一次指定宽度。本层按本机 m2 的行为在 `CGContextClearRect` 后清空路径，在 `CGContextDrawImage` 后保留路径。
- 默认线宽 1，平头线帽、斜接转角，斜接限制为 10。用 `CGContextSetLineCap`、`CGContextSetLineJoin`、`CGContextSetMiterLimit` 调整。使用 [`CGContextSetLineDash`](https://developer.apple.com/documentation/coregraphics/cgcontext/setlinedash%28phase%3Alengths%3A%29) 时，本层复制虚线数组，按相位偏移交替绘制实段和间隔。数量为 0 时恢复实线。忽略负数或全零的虚线数组、非正线宽和非有限参数。不可逆或超出后端数值范围的画笔变换跳过描边。
- 位图默认抗锯齿。`CGContextSetShouldAntialias` 随状态保存和恢复，[`CGContextSetAllowsAntialiasing`](https://developer.apple.com/documentation/coregraphics/cgcontext/setallowsantialiasing%28_%3A%29) 独立作用于整个上下文。两项都开启才启用抗锯齿。PDF 保留矢量路径，边缘采样取决于阅读器。

[路径测试](../tests/compat/cgpath.c) 核对两种位图布局和两页 PDF 的像素。复合路径页使用 `pdftocairo`，本机 `pdftoppm` 对手写参考 PDF 和来宾生成的 PDF 都在相同的 47 个边缘像素出现额外覆盖。另测实线图形和跨页路径与本机 Darling m2 结果一致。m2 生成的虚线 PDF 在 Poppler 中有语法错误，不能作为虚线的像素参考。未在原生 macOS 复核。

### 复用路径和绘制曲线

[CGPath](cgpath.c) 保存独立于上下文的路径元素。下例创建一条圆角矩形路径，把它分别添加到两个位置，最后一次填充。示例会清空当前路径，填充使用调用者的画笔。在位图上可直接调用，在 PDF 上应先开始页面。

```c
#include <CoreGraphics/CoreGraphics.h>

void draw_pair(CGContextRef c)
{
    CGPathRef tile = CGPathCreateWithRoundedRect(CGRectMake(2, 2, 10, 8), 2, 2, NULL);
    if (!tile)
        return;
    CGContextBeginPath(c);
    CGContextAddPath(c, tile);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 16, 0);
    CGContextAddPath(c, tile);
    CGContextRestoreGState(c);
    CGPathRelease(tile);
    CGContextFillPath(c);
}
```

- 用 [`CGPathCreateMutable`](https://developer.apple.com/documentation/coregraphics/cgmutablepath?language=objc) 创建空路径。先用 `CGPathMoveToPoint` 指定起点，再添加直线、二次或三次贝塞尔曲线。[闭合](https://developer.apple.com/documentation/coregraphics/cgmutablepath/closesubpath%28%29?language=objc)后本层将当前点设回子路径起点。`CGPathAddLines` 从数组首点另起折线。`CGPathAddRect` 和 `CGPathAddRects` 添加闭合矩形。椭圆和圆角矩形由顺时针子路径表示。
- [圆弧](https://developer.apple.com/documentation/coregraphics/cgpathaddarc)的角度用弧度表示。`CGPathAddArc` 指定起止角和方向，`CGPathAddRelativeArc` 指定起始角和有符号的角度增量。[相切圆弧](https://developer.apple.com/documentation/coregraphics/cgpathaddarctopoint)需要已有当前点。先在用户坐标里求切点，再将贝塞尔控制点和端点一起变换。直接绘制时可用对应的 `CGContextAddArc`、`CGContextAddArcToPoint`、`CGContextAddQuadCurveToPoint`、`CGContextAddCurveToPoint` 和 `CGContextAddEllipseInRect`。直接填充或描边椭圆会清空当前路径。
- 路径构造和复制时的可选矩阵作用于新加入的点。`CGPathAddPath` 支持追加另一条路径或追加自身。`CGPathCreateCopy` 和 `CGPathCreateMutableCopy` 分别返回只读和可写副本。两者都有带变换的版本。`CGContextAddPath` 在追加时再应用当前 CTM，之后可以立即释放源路径。使用 `CGPathRetain` 和 `CGPathRelease` 管理引用。
- [`CGPathApply`](https://developer.apple.com/documentation/coregraphics/cgpathapplierfunction) 按顺序遍历元素。移动或直线有一个点，二次和三次曲线分别有两个和三个点，末点为终点，闭合没有点。回调内才能使用借出的元素和点。本层在遍历期间持有路径并复制元素，回调中修改同一路径不会改变本次遍历。调用者负责同步跨线程的可变访问。
- [`CGPathGetBoundingBox`](https://developer.apple.com/documentation/coregraphics/cgpath/boundingbox?language=objc) 包含控制点，`CGPathGetPathBoundingBox` 按曲线极值计算。空路径的两个边界均为 `CGRectNull`。[`CGPathContainsPoint`](https://developer.apple.com/documentation/coregraphics/cgpathcontainspoint) 的可选矩阵作用于待测点，再用非零环绕或奇偶规则判断。
- [虚线副本](https://developer.apple.com/documentation/coregraphics/cgpathcreatecopybydashingpath)将实段保留为可描边的子路径。[描边副本](https://developer.apple.com/documentation/coregraphics/cgpathcreatecopybystrokingpath)按线宽、线帽、转角和斜接限制生成可用非零环绕规则填充的轮廓。两种操作都先在原坐标计算，再对输出应用矩阵。[实现](cgpath_stroke.c)对曲线递归细分，控制点与直线对应点的偏差阈值为 1/64 用户单位，最多 18 层。零长度实段没有切线方向，方形线帽按坐标轴对齐。内存不足、无效虚线或无法细分时返回 `NULL`。批量追加失败保留原路径，遍历快照分配失败时不调用回调。

[来宾用例](../tests/compat/cgpath_object.c) 验证回调重入、叠加变换、曲线极值、点包含、线帽、转角、像素、曲线裁剪与跨页复用。[宿主用例](../tests/compat/cfdata_alloc.c) 模拟分配和后端快照失败。另用同一 Mach-O 在独立层和本机 Darling m2 比较 128 组矩形和多边形及一组曲线。元素序列、端点和控制框一致，128 组位图像素一致。闭合后 m2 查询到的是闭合前的末点，本层返回子路径起点。未在原生 macOS 上复核。

在 48 × 40 的位图上关闭抗锯齿，对照填充描边副本和直接由 Cairo 描边。四种路径、五种线型、三种线帽和三种转角共 180 组，83 组像素完全一致。其余差异集中在虚线恰好落在顶点、曲线展平和零长度实段的线帽。每组最多 64 个像素不同，排除零长度实段后最多 12 个。尚未实现路径布尔运算。

### 计算矩形边界与交集

[矩形几何函数](cggeometry.c) 直接处理用户坐标，不需要绘图上下文。下例求两个矩形的交集，再向外取整，得到可以覆盖交集的最小整数矩形。先判断面积可以避免把落在小数坐标上的一条线扩成一列像素。

```c
#include <CoreGraphics/CoreGraphics.h>

CGRect dirty_bounds(CGRect content, CGRect viewport)
{
    CGRect visible = CGRectIntersection(content, viewport);
    return CGRectIsEmpty(visible) ? CGRectNull : CGRectIntegral(visible);
}
```

- [宽高可以为负](https://developer.apple.com/documentation/coregraphics/cggeometry?language=objc)。例如 `CGRectMake(10, 8, -8, -6)` 与 `CGRectMake(2, 2, 8, 6)` 表示同一区域。`CGRectEqualToRect` 对两者返回真。`CGRectStandardize` 将原点移到两轴最小值，宽高取绝对值。`CGRectGetMinX`、`CGRectGetMidX`、`CGRectGetMaxX` 和 Y 轴的对应函数分别返回两端和中点。`CGRectGetWidth` 和 `CGRectGetHeight` 返回非负尺寸。
- [点包含判断](https://developer.apple.com/documentation/coregraphics/cgrectcontainspoint%28_%3A_%3A%29) 包含最小 X、Y 边，排除最大 X、Y 边。上例包含 (2, 2)，排除 (10, 2)。线、点和空集均不包含任何点。`CGRectContainsRect(a, b)` 按[两者的外接矩形是否等于 a](https://developer.apple.com/documentation/coregraphics/cgrectcontainsrect%28_%3A_%3A%29) 判断，允许共边。
- [交集](https://developer.apple.com/documentation/coregraphics/cgrectintersection%28_%3A_%3A%29) 在完全分离时返回 `CGRectNull`。仅边或角相触时，本层保留相触位置，宽或高为零。`CGRectIntersectsRect` 对这种情况返回真，`CGRectIsEmpty` 也返回真。绘图裁剪需要正面积，只有一条边或一个点时，裁剪边界查询返回 `CGRectNull`。
- [`CGRectUnion`](https://developer.apple.com/documentation/coregraphics/cgrectunion%28_%3A_%3A%29) 返回能包住两个矩形的最小轴对齐矩形。与 `CGRectNull` 合并时原样返回另一个矩形。`CGRectZero` 会把原点纳入边界。从一组矩形累积外接矩形时，初始值可用 `CGRectNull`。
- `CGRectOffset` 平移原点。[`CGRectInset`](https://developer.apple.com/documentation/coregraphics/cgrectinset%28_%3A_%3A_%3A%29) 在两侧各内缩指定距离，负值向外扩展。结果宽高恰好为零时保留位置，任一尺寸变负时返回 `CGRectNull`。[`CGRectIntegral`](https://developer.apple.com/documentation/coregraphics/cgrectintegral%28_%3A%29) 向外取整。
- 本层参考 [Swift Foundation 的几何实现](https://github.com/swiftlang/swift-corelibs-foundation/blob/main/Sources/Foundation/NSGeometry.swift)，将任一原点分量为正无穷的矩形视作空集。`CGRectInfinite` 使用以原点为中心、两轴长度均为 `DBL_MAX` 的有限表示。可逆变换下，用它裁剪会清空当前路径并保留已有裁剪。用它填充或清除时只处理当前画布内允许绘制的区域。普通运算面向有限坐标和可表示的结果，不能保证坐标溢出、奇异变换或任意非有限输入的行为与 macOS 一致。

[几何测试](../tests/compat/cggeometry.c) 检查按值传参、结构体返回、零值常量、相触和分离、小数、极大坐标及位图裁剪。另以同一 Mach-O 在本机 Darling m2 上对照了 256 组正宽高、相交的普通矩形。特殊值和退化情形尚未在原生 macOS 上验证。

### 用路径或矩形裁剪

[几何裁剪](cgcontext_clip.c) 限制后续填充、描边、渐变、位图清除和图像绘制。下例只把图像画进两个窗口，左下角分别为 (2, 2) 和 (18, 2)。调用前已有的裁剪区域仍然有效。恢复状态后可以继续在原区域绘制。

```c
#include <CoreGraphics/CoreGraphics.h>

void draw_windows(CGContextRef c, CGImageRef image)
{
    CGRect windows[] = {CGRectMake(2, 2, 12, 16), CGRectMake(18, 2, 12, 16)};
    CGContextSaveGState(c);
    CGContextClipToRects(c, windows, 2);
    if (!CGRectIsEmpty(CGContextGetClipBoundingBox(c)))
        CGContextDrawImage(c, CGRectMake(0, 0, 32, 20), image);
    CGContextRestoreGState(c);
}
```

- [`CGContextClipToRects`](https://developer.apple.com/documentation/coregraphics/cgcontextcliptorects) 将一组矩形的并集与原裁剪区域相交。重叠部分保留，负宽高按相反方向展开。单个矩形可用 `CGContextClipToRect`。本层把零个矩形视为空集。两种调用都清空当前路径，恢复状态也不会找回该路径。
- [`CGContextClip`](https://developer.apple.com/documentation/coregraphics/cgcontextclip) 用非零环绕规则，[`CGContextEOClip`](https://developer.apple.com/documentation/coregraphics/cgcontexteoclip) 用奇偶规则。开放子路径按闭合处理，求交后清空当前路径。调用时没有路径则保持原裁剪。已有路径围不出面积时，裁剪结果为空。
- 路径点在添加时应用变换，矩形在裁剪时应用变换。后续改变 CTM 不会移动已设好的裁剪区域。[`CGContextGetClipBoundingBox`](https://developer.apple.com/documentation/coregraphics/cgcontext/boundingboxofclippath?language=objc) 返回当前用户坐标系中包住交集的最小轴对齐矩形。边界考虑位图尺寸或当前 PDF 页大小。本层换页时按新纸张重新应用显式裁剪，保存过的裁剪仍能恢复。
- 无交集时本层返回 [`CGRectNull`](https://developer.apple.com/documentation/coregraphics/cgrectnull)，可用 `CGRectIsNull` 判断。`CGRectZero` 是原点处的零尺寸矩形。[`CGRectIsEmpty`](https://developer.apple.com/documentation/coregraphics/cgrectisempty%28_%3A%29) 对两者和任何零宽或零高的矩形都返回真。不可逆变换、反算溢出或查询工作区分配失败也返回 `CGRectNull`，可在恢复状态或内存可用后重试。无效或已关闭的上下文返回 `CGRectZero`。
- 本层忽略空指针配非零数量、地址范围溢出及含非有限坐标的无效矩形数组（空集按上节规则处理），原路径和裁剪保留。设置裁剪时若内存分配失败，停止绘制并拒绝快照或 PDF 提交。曲线裁剪向 Cairo 提交原曲线，查询边界时用展平后的线段近似求交。线段路径受 Cairo 坐标精度限制，复杂多边形的边界查询耗时随边数及交点数增加。尚未实现图像蒙版裁剪。

[裁剪测试](../tests/compat/cgclip.c) 检查复合区域、斜切、反射、换页、快照重绘、抗锯齿和错误输入。[PDF 检查](../tests/compat/check_pdf.py) 核对四页全部像素。在本机 Cairo 1.18.6 上，直接连续裁剪两组复合矩形会多画一段。对采样方式相同或边界均为整数的轴对齐复合区域，本层先求交再一次提交。另在本机 Darling m2 上对照了四组基本裁剪及边界查询。尚未在原生 macOS 上复核。

### 在位图上绘制并保存快照

[位图上下文](cgbitmap.c) 和 PDF 共用绘图状态、坐标变换与矩形填充。位图创建后就能画，不需要开始或结束页。下面的函数创建一张上半部为红色、下半部透明的图像。上下文释放后，仍可把图像传给 `vImageBuffer_InitWithCGImage` 或画到另一个上下文，用完调用 `CGImageRelease`。

```c
#include <CoreGraphics/CoreGraphics.h>

CGImageRef make_bitmap(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    if (!space)
        return NULL;
    CGBitmapInfo info = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
    CGContextRef c = CGBitmapContextCreate(NULL, 32, 16, 8, 0, space, info);
    CGColorSpaceRelease(space);
    if (!c)
        return NULL;

    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 32, 16));
    CGContextClearRect(c, CGRectMake(0, 0, 32, 8));
    CGImageRef image = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
    return image;
}
```

- [创建位图](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/drawingwithquartz2d/dq_context/dq_context.html) 时传入设备 RGB、通用 RGB 或 sRGB。本层支持每分量 8 位、每像素 32 位、预乘 alpha 或跳过一个字节的四通道布局。首尾位置和字节序见下表。非预乘 alpha 可用作图像源，不能创建绘图目标。两轴范围为 1 至 32,767，目标完整存储和绘制源的紧密像素各不超过 `INT_MAX` 字节。不支持的上下文创建返回 `NULL`。
- 传入外部可写内存时，每行至少 `width * 4` 字节，整块须容纳 `bytesPerRow * height` 字节。允许非对齐地址及奇数行跨度。传入 `NULL` 时本层分配并清零，行跨度为 0 时取 `width * 4`。用 `CGBitmapContextGetBytesPerRow` 查询实际跨度。`CGBitmapContextGetData` 和 `CGBitmapContextGetColorSpace` 借出指针，使用期间必须持有上下文。
- 普通创建借用外部内存。使用 `CGBitmapContextCreateWithData` 并指定[释放回调](https://developer.apple.com/documentation/coregraphics/cgbitmapcontextreleasedatacallback) 时，本层在末次释放时调用一次，传入原始 `releaseInfo` 和像素地址。**外部内存即使在创建失败时也会交给回调，调用者不要重复释放。** 若内存由本层分配，回调只能在返回前访问该地址，本层在返回后回收内存。分配失败且无外部内存时不会回调。这些边界依据本地 Darling 和独立用例，未在原生 macOS 上逐项核实。
- 左下角为绘图原点，内存首行对应图像顶部。每次绘制后直接可读，下一次绘制会使用外部写入的像素。`CGContextClearRect` 按当前变换清除位图区域，忽略两种 alpha，预乘目标变透明，跳过 alpha 的目标变黑并保留 X 字节。本层在 PDF 上忽略清除。没有窗口更新队列，`CGContextFlush` 和 `CGContextSynchronize` 不改变像素或提交 PDF。调用者负责同步访问。
- [创建图像快照](https://developer.apple.com/documentation/coregraphics/cgcontext/makeimage%28%29) 时本层立即复制所有行和行填充，后续绘制、直接写入和释放都不改变快照。复制失败可重试。保存状态或后端绘制发生内存错误时，上下文停止绘制，不能继续创建快照，已写入的像素不回滚。
- [绘制图像](https://developer.apple.com/documentation/coregraphics/cgcontext/draw%28_%3Ain%3Abytiling%3A%29) 时，`CGContextDrawImage` 将图像映射到目标矩形，再应用当前变换。图像 alpha 乘全局 alpha，填充色不参与。源像素先复制为预乘格式，因此允许重叠，PDF 也可以推迟输出。位图按上下文插值质量和源图的 `shouldInterpolate` 选择双线性或最近邻采样，快照默认最近邻。PDF 最终采样受阅读器影响。

[来宾测试](../tests/compat/cgbitmap.c) 核对原始字节、释放回调、快照到 vImage、缩放、旋转、裁剪、插值质量和透明度。嵌入图像的 PDF 用 `pdftocairo` 渲染并用 Pillow 读取，逐像素检查第一页的两处图像、半透明混合和后续矩形，以及第二页的快照子图。基础矩形和状态页面继续用 `pdftoppm` 验证。

### 从图像中裁出子图

[`CGImageCreateWithImageInRect`](https://developer.apple.com/documentation/coregraphics/cgimage/cropping%28to%3A%29?language=objc) 按图像像素坐标取出矩形区域。原点是图像首行的第一个像素，X 向右，Y 向下。即使当前绘图上下文的原点在左下，取图也从左上开始。下例取出上方最多 8 行，返回的图像用完后调用 `CGImageRelease`。

```c
#include <CoreGraphics/CoreGraphics.h>

CGImageRef top_strip(CGContextRef bitmap)
{
    CGImageRef image = CGBitmapContextCreateImage(bitmap);
    if (!image)
        return NULL;
    CGRect rect = CGRectMake(0, 0, CGImageGetWidth(image), 8);
    CGImageRef strip = CGImageCreateWithImageInRect(image, rect);
    CGImageRelease(image);
    return strip;
}
```

- 先用 `CGRectIntegral` 向外取整，再与图像边界求交。对 4 × 3 的图像，`CGRectMake(1.75, 0.25, 1.5, 1)` 会取出第 2 至 4 列、前两行。负宽高按矩形几何规则展开。交集没有像素、句柄无效或分配失败时返回 `NULL`。再次裁图时坐标相对于上一次的结果。
- 本层保留颜色空间、字节序、alpha 布局、插值标志及渲染意图。子图每行恰好占 `4 * 宽度` 字节。`CGDataProviderCopyData` 得到的内容只包含选中的像素，保留像素内的 X 字节。连续区域可共享原字节，跨行有间隔时逐行复制。末行无需尾部填充。
- 子图持有原图。子图副本或单独持有的子图提供者都可能延长原始字节的寿命。外部数据应在提供者的释放回调中回收。可把子图直接交给 `vImageBuffer_InitWithCGImage` 或 `CGContextDrawImage`。

[裁图测试](../tests/compat/cgimage_crop.c) 覆盖 18 种布局、连续裁图、提供者字节、回调、格式转换和位图绘制。另用同一份 Mach-O 在本机 Darling m2 和独立层对照了 256 组正宽高矩形，两边返回的空结果、尺寸、行跨度、像素、插值标志和渲染意图一致。释放原图后，m2 立即触发了原始数据回调，独立层在子图释放后才触发。尚未在原生 macOS 上对照。

### 从 Core Graphics 位图读取像素

[Core Graphics 实现](coregraphics.c) 接受未压缩的 8 位四通道 RGB 位图。可用设备 RGB、通用 RGB 或 sRGB 创建图像。灰度颜色可用于绘图，灰度 PNG 解码时展开为 RGB。当前未实现通用 CFString、ICC 颜色管理、原生灰度像素格式和图像掩码。

1. 用 `CGDataProviderCreateWithCFData` 或 [`CGDataProviderCreateWithData`](https://developer.apple.com/documentation/coregraphics/cgdataprovider/init%28datainfo%3Adata%3Asize%3Areleasedata%3A%29) 提供只读像素。直接传入外部字节时，保持像素有效，直到提供者的最后一个引用释放。若传了回调，它会收到原始上下文、地址和长度，恰好调用一次。
2. 用 [`CGImageCreate`](https://developer.apple.com/documentation/coregraphics/cgimage/init%28width%3Aheight%3Abitspercomponent%3Abitsperpixel%3Abytesperrow%3Aspace%3Abitmapinfo%3Aprovider%3Adecode%3Ashouldinterpolate%3Aintent%3A%29) 创建图像。每行至少有 `width * 4` 字节，末行可以省略尾部填充。创建成功后图像持有颜色空间和提供者，调用者可以释放自己的引用。图像副本也持有这两者。查询接口返回借用的对象。只有本层创建的句柄才能参与转换。
3. 调用 [`vImageBuffer_InitWithCGImage`](https://developer.apple.com/documentation/accelerate/vimagebuffer_initwithcgimage%28_%3A_%3A_%3A_%3A_%3A%29)。传入全零的 `vImage_CGImageFormat` 时，函数填入原图格式并复制有效像素。本层为返回的 `format.colorSpace` 增加一次引用，用完须调用 `CGColorSpaceRelease`。传入完整格式时，函数按下节规则转换，不改变格式描述符。完成后用 `CGImageRelease` 释放图像。

默认分配的新缓冲区独立于图像，使用后调用 `free(buffer.data)`。位图标志和颜色空间相同则沿用原行跨度。为与当前 Darling 的行跨度一致，分配时把未指定的目标颜色空间与设备 RGB 归为一类。其他情况按有效字节数选行跨度，1–16 字节用 16，17–31 字节用 32，之后向上取到 64 的倍数。只保证有效像素内容。位图标志相同时复制像素中的 X 字节，布局转换时才将 X 设为 255。

使用 `kvImageNoAllocate` 时先设置 `data` 和 `rowBytes`，提供能容纳整张图的独立可写内存。成功后更新宽高，保留地址、行跨度和行填充。目标与源像素重叠会返回 `kvImageOutOfPlaceOperationRequired`。失败保留调用者的缓冲区描述符和像素。另支持 `kvImagePrintDiagnosticsToConsole`。参见[对象与回调测试](../tests/compat/cgimage.c)和[图像输入测试](../tests/compat/vimage_cgimage.c)。颜色空间所有权、行跨度和错误行为尚未逐项与原生 macOS 比对。

### 8 位四通道 RGB 格式转换

用 [`vImageConverter_CreateWithCGImageFormat`](https://developer.apple.com/documentation/accelerate/vimageconverter_createwithcgimageformat%28_%3A_%3A_%3A_%3A_%3A%29) 创建一次转换器，可以多次调用 [`vImageConvert_AnyToAny`](https://developer.apple.com/documentation/accelerate/vimageconvert_anytoany%28_%3A_%3A_%3A_%3A_%3A%29)。转换器保存通道位置、透明度模式和所需的背景色，持有显式颜色空间，不依赖原始描述符的寿命。所有调用完成后用 [`vImageConverter_Release`](https://developer.apple.com/documentation/accelerate/vimageconverter_release) 释放一次。

[独立实现](vimage_converter.c) 两端均要求每通道 8 位、每像素 32 位、单个交错缓冲区、`version = 0` 和 `decode = NULL`。颜色空间可设为 `NULL`（默认 sRGB）、本层的显式 sRGB、通用 RGB 或设备 RGB。遇到其他颜色空间、解码数组或 RGB888 等超出范围的格式，创建返回 `NULL` 并通过可选的错误指针报告 `kvImageUnsupportedConversion`。无效的 8 位格式组合返回 `kvImageInvalidImageFormat`。

| `bitmapInfo` 中的透明度选项 | 默认或 32 位大端的内存顺序 | 32 位小端的内存顺序 |
|---|---|---|
| `kCGImageAlphaFirst` 或 `kCGImageAlphaPremultipliedFirst` | ARGB | BGRA |
| `kCGImageAlphaLast` 或 `kCGImageAlphaPremultipliedLast` | RGBA | ABGR |
| `kCGImageAlphaNoneSkipFirst` | XRGB | BGRX |
| `kCGImageAlphaNoneSkipLast` | RGBX | XBGR |

输入中的 X 按不透明处理，输出中的 X 写为 255。去掉透明度时按 RGB 顺序取三个 0 到 1 的背景分量，先量化为 8 位，再做合成。空背景按黑色处理。反预乘遇到零透明度时输出黑色，恰好半个单位时向上取整。例如 `55 × 255 ÷ 66 = 212.5`，本层返回 213，Darling 浮点路径可返回 212。未在原生 macOS 上核对舍入。

以目标尺寸转换源图左上角的区域，保留行填充。支持 `kvImageDoNotTile` 和 `kvImagePrintDiagnosticsToConsole`。转换只需一遍，传入 `kvImageGetTempBufferSize` 时仅检查描述符并返回 0 或负错误码。可在行起点相同的缓冲区原地转换。本层还为部分重叠单独分配输入快照。[来宾测试](../tests/compat/vimage_converter.c) 覆盖 18 种布局的 324 个组合、缓冲区重叠、背景合成和错误路径。

## 与现有 Office 运行时共用源码

Darling 补丁 `0010` 保留框架声明，通过 CMake 将本仓库的 `compat/vimage.c` 编入 vImage。默认布局为 `upstream/darling` 和 `compat`，其他布局请在配置 Darling 时传入 `-DMSOFFICE_COMPAT_DIR=/absolute/path/to/compat`。构建期间需要保留该目录及其中的[内部辅助函数](vimage_internal.h)和头文件。Darling 继续使用自己的 Core Foundation、Core Graphics、转换器和 CoreVideo 路径。`compat/cf_object.c`、`compat/cfdata.c`、`compat/coregraphics.c`、`compat/cgpng.c`、`compat/cgcolor.c`、`compat/cggradient.c`、`compat/cggeometry.c`、`compat/cgaffine.c`、`compat/cgcontext.c`、`compat/cgcontext_path.c`、`compat/cgpath.c`、`compat/cgpath_stroke.c`、`compat/cgcontext_clip.c`、`compat/cgbitmap.c` 和 `compat/vimage_converter.c` 只编入独立运行器。两条路径的对象不能互换。

补丁还移除了 `vImageLegacy.c` 中的通道置换占位函数、旧盒式卷积和双线性缩放，保留同文件中的普通卷积等其他操作。已经应用旧版补丁的源码树仍可能含有旧实现。更新时应在干净的上游基线上回放新补丁，避免同时编入两份实现。独立测试不会修改任何既有安装或 Office 前缀。
