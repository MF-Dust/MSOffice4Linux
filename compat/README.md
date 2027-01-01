# 独立 macOS 兼容层

目前可以在 x86_64 Linux 上直接运行一小类 x86_64 Mach-O 命令行程序。Word、Excel 和 PowerPoint 仍由原桌面启动器通过 Darling 运行。两条路径已开始共享 [vImage 实现](vimage.c)。

## 不安装 Darling 也能验证

在仓库根目录执行。需要 GNU Make、C11 和 C++17 编译器、LLVM 开发文件与 `llvm-config`、`pkg-config`、ICU、libpng 和带 PDF 后端的 Cairo 开发文件。运行 `pkg-config --modversion cairo-pdf libpng icu-i18n icu-uc` 可检查图形、时区和字符串依赖。测试还需要 Clang、`ld64.lld`、Python 3、Pillow、Bash 及 Poppler 的 `pdfinfo`、`pdftoppm` 和 `pdftocairo`。本轮在 LLVM 23 上验证。多版本环境可设置 `LLVM_CONFIG`。

```bash
tests/run_tests.sh --compat --rebuild
build/compat/macho-run --exports
```

[独立测试](../tests/test_compat.sh) 在临时目录用 Clang 和 LLD 编译原有的 [hello](../tests/guest/hello.c)、[vImage](../tests/m4/vimage_ops_test.c) 和 [内存提示](../tests/m8/madvise_dontneed_test.c) 程序，再用新运行器执行。测试目录中的头文件和 `.tbd` 只声明编译和链接所需的接口。内置接口的运行时地址由 [bindings.cpp](bindings.cpp) 提供；自建来宾动态库的符号只在本次运行中可见，不加入 `--exports`。

只构建运行器用 `make -C compat`。若已有旧测试构建产物，也可直接复用，例如 `build/compat/macho-run tests/build/vimage_ops_test`。来宾返回值直接传给调用者，加载失败返回 126。

**只运行可信的测试程序。** 来宾机器码在当前 Linux 进程内执行，继承当前用户权限和环境。运行器不提供沙箱，也不验证签名。

## 同目录动态库

主程序可以通过 `@loader_path/<文件名>.dylib` 加载同目录的自建 x86_64 动态库。下面用 [tiny_main.c](../tests/compat/dylib/tiny_main.c) 和 [tiny_math.c](../tests/compat/dylib/tiny_math.c) 复现：库通过重定位后的指针读取 `delta`，第一次 `plus(35)` 返回 42；主程序把 `delta` 从 7 改成 9，第二次调用返回 44。成功时只打印 `D1_OK 44`，退出码为 0。

```bash
make -C compat
(
    set -eu
    w=$(mktemp -d)
    trap 'rm -rf -- "$w"' EXIT
    cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
        -Icompat/include -Itests/compat/include -Ltests/compat)
    "${cc[@]}" -dynamiclib -Wl,-install_name,@loader_path/libTiny.dylib \
        tests/compat/dylib/tiny_math.c -lSystem -o "$w/libTiny.dylib"
    "${cc[@]}" tests/compat/dylib/tiny_main.c "$w/libTiny.dylib" -lSystem -o "$w/guest"
    timeout 10 build/compat/macho-run "$w/guest" </dev/null
)
```

动态库也可以按相同规则依赖其他同目录库。例如[菱形依赖测试](../tests/compat/dylib/diamond_main.c)中，主程序只链接 A、B，两者都链接 C。A 和 B 得到的 C 变量地址相同；A 把值从 11 改为 29 后，B 读到 29，主程序输出 `DIAMOND_OK 11 29`。

加载器先查完整个依赖图，再映射、重定位、绑定并恢复各段权限。缺少强依赖时报告缺失的安装名和引用方，例如 `missing library: @loader_path/libLeaf.dylib required by @loader_path/libMid.dylib`。缺失强依赖会在任何初始化器或入口执行前返回 126。库间有环本身不是错误。

[动态库回归](../tests/compat/dylib/run.sh) 已纳入 `--compat`，也可单独运行 `bash tests/compat/dylib/run.sh "$PWD/build/compat/macho-run"`。其中 `dylib_chain_call` 检查跨两层库的函数调用，`dylib_diamond` 检查共享状态，反例还检查失败时没有运行入口或初始化器。

## 应用包内的动态库

运行器接收**主程序文件**，不解析 Info.plist。若其真实路径为 `名称.app/Contents/MacOS/程序`，还允许加载同一应用包 `Contents/Frameworks` 中的普通 `.dylib` 和[版本化框架](#版本化框架)。下面用 [菱形依赖夹具](../tests/compat/dylib/diamond_main.c) 构造一个不依赖 macOS SDK 的示例。主程序只链接 Alpha 和 Beta；两者都通过主程序声明的搜索路径找到 Shared。预期输出 `DIAMOND_OK 11 29`。

```bash
make -C compat
(
    set -euo pipefail
    w=$(mktemp -d)
    trap 'rm -rf -- "$w"' EXIT
    bin="$w/Demo.app/Contents/MacOS"
    fw="$w/Demo.app/Contents/Frameworks"
    fx=tests/compat/dylib
    mkdir -p "$bin" "$fw"
    cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
        -Icompat/include -Itests/compat/include -Ltests/compat)
    "${cc[@]}" -dynamiclib -Wl,-install_name,@rpath/libShared.dylib \
        "$fx/diamond_c.c" -lSystem -o "$fw/libShared.dylib"
    for pair in 'a Alpha' 'b Beta'; do
        read -r src name <<< "$pair"
        "${cc[@]}" -dynamiclib -Wl,-install_name,"@rpath/lib$name.dylib" \
            "$fx/diamond_$src.c" "$fw/libShared.dylib" -lSystem -o "$fw/lib$name.dylib"
    done
    "${cc[@]}" "$fx/diamond_main.c" "$fw/libAlpha.dylib" "$fw/libBeta.dylib" \
        -Wl,-rpath,@executable_path/../Frameworks -lSystem -o "$bin/Demo"
    timeout 10 build/compat/macho-run "$bin/Demo" </dev/null
)
```

| 路径 | 基准和查找顺序 |
|---|---|
| `@loader_path/名称.dylib` | 声明这项依赖的映像所在目录。 |
| `@executable_path/名称.dylib` | 主程序的真实目录；通过软链接启动时不使用链接所在目录。 |
| `@rpath/名称.dylib` | 按本映像的 `LC_RPATH` 声明顺序查找，再逐层向主程序查找。各条路径在声明方展开，不传给兄弟分支。无声明时不查默认目录。 |

`LC_RPATH` 只接受 `@loader_path` 或 `@executable_path` 为基准。基准是上述应用包的 `MacOS` 目录时，可以紧接固定的 `/../Frameworks`，直接引用库时也适用。除下列框架布局外，不接受其他子目录、任意上溯、嵌套的 `@rpath` 或自定义绝对路径。只有候选文件或目录不存在时才试下一项；遇到无效候选立即失败，即使是弱依赖也一样。

## 版本化框架

D7 在包内的 `Frameworks` 目录查找 `Kit.framework/Versions/A/Kit`，框架名和主二进制名必须一致。版本是一个非空目录名，不能为 `.` 或 `..`。也可加载版本目录下 `Resources` 或 `Libraries` 中的单个 `.dylib`。例：主程序声明 `LC_RPATH @loader_path/../Frameworks`，框架继承该路径，通过 `@rpath/Kit.framework/Resources/Shared.dylib` 引用资源目录里的库。

- 框架根下的 `Kit`、`Resources`、`Libraries` 仅接受指向 `Versions/<版本>/同名项` 的相对链接；其中 `Versions/Current` 可再指向一个真实版本目录，例如 `A`。逐段检查，不跟随其他链接。绝对、越界、改名、循环和悬空链接均报错。
- `@loader_path` 使用解开别名后的物理目录。版本目录允许直接进入 `Libraries`、`Resources` 或 `Frameworks`，也可用固定的 `../../..`、`../../../` 或 `../../../../Frameworks` 返回所属框架的搜索目录。版本内的 `Resources` 还允许 `../..` 指向 `Versions`；`Frameworks` 内的库可用 `../Frameworks` 指向自身目录。
- [自建测试](../tests/compat/dylib/run.sh)用多个别名引用同一个框架，检查只初始化一次、共享数据地址一致、同目录依赖和搜索顺序正确；错误路径须在任何构造函数或入口执行前被拒绝。

## 循环依赖和重导出

D8 仍按声明顺序深度优先发现依赖。每条边（包括回边）都经过路径与库 ID 检查，同一物理文件只占一次预算、映射一次、初始化一次。加载器用 Tarjan 算法把相互可达的库分成强连通分量：

- 先初始化整个分量依赖的外部库，再按分量内**首次发现的逆序**执行各库的初始化器。无环图的顺序不变。例如 A 先依赖 B、再依赖 E，B 又依赖 A，从 A 进入时顺序是 E、B、A，而不是 B、E、A。
- 环内各方的函数与数据地址在第一个构造函数前均已绑定，但不能假定对方的构造函数已执行。这是本加载器的确定性规则，不保证与所有版本的 dyld 一致。
- 查找从导入项指定的库开始。先查本库的导出表；按符号重导出（`EXPORT_SYMBOL_FLAGS_REEXPORT`，可带弱定义位）指向该库的一个有效依赖序号，目标名为空表示同名，否则使用目标名。只有表中没有该符号时，才按声明顺序查找 `LC_REEXPORT_DYLIB` 公开的库。普通依赖不会因此变成公共接口。
- 跨库查找按“映像、当前符号名”去重，允许改名后回到原库；遇到回边可继续尝试其他公开分支。转发项不是本地定义，弱合并由实际提供定义的映像决定。无效序号、无法解析的强转发（指向非弱库）和缺失强导入均在初始化前失败。弱导入没有可用目标时置空。

[动态库回归](../tests/compat/dylib/run.sh)包括[相互调用及共享状态](../tests/compat/dylib/cycle.c)、晚发现的环外依赖、按名与整库转发、改名环及资源边界。128 库上限覆盖 D5 中 Word 的 65 个强路径库和另一个可定位弱库；第 129 个不同库仍拒绝。含主程序的总映射按每个映像的首尾虚拟地址跨度向上取整到页后累加，上限仍是 1 GiB，不是整个进程的内存限制。

## 弱定义与弱绑定

D6 支持主程序与已加载来宾库之间的弱函数和弱数据导出。参与合并的必须是普通定义（标志为 0 或仅有 `EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION`）。同名定义有强选强，否则选第一个弱定义；同级按主程序优先、依赖声明顺序深度优先首次发现的顺序选择，不按构造顺序。宿主绑定表不参与合并，普通强导入仍按指定库解析，不跨库兜底。

传统 dyld 弱绑定表中的强定义声明不写内存。其余条目只支持可写段中的指针，需对应本映像的弱定义，或与普通/延迟绑定的符号和加数一致。两个表共用的槽只修复一次；缺失的弱导入保持空指针，缺失的强导入即使在其他库有同名定义也会失败。不支持解析器桩或链式修复。

[同一份 C 夹具](../tests/compat/dylib/coalesce.c)用于生成两个库和主程序。[动态库回归](../tests/compat/dylib/run.sh)检查两种链接顺序、强定义替换、构造函数访问的共享数据、函数与数据指针相等，以及遇到错误时所有初始化器和入口都保持静默。

## 初始化器与入口 ABI

主程序和来宾库都可以使用 C 构造函数。无环时先执行被依赖的库，再执行引用方；有环时按[分量顺序](#循环依赖和重导出)执行。同一文件只初始化一次。每个映像按表序调用，最后执行主程序的初始化器和 `LC_MAIN`。缺失的弱库没有初始化步骤。

- 支持 `S_MOD_INIT_FUNC_POINTERS`（重定位后的 64 位指针）和 `S_INIT_FUNC_OFFSETS`（相对本映像 Mach 头的 32 位无符号偏移）。两者可以出现在同一依赖图中。测试需要支持 `-init_offsets` 的 `ld64.lld`，不启用链式修复。
- 在执行第一个构造函数前，加载器必须完成全图的重定位、普通及延迟导入绑定、弱绑定、权限恢复和初始化表检查。表必须对齐、可读且完整落在段的文件数据中；每个目标必须位于本映像可执行的 `__text` 内。加载失败返回 126，不会先执行部分构造函数。检查地址范围不能证明目标是有效函数，也不会捕获来宾代码自身的崩溃。
- x86_64 构造函数和入口收到同一组 `argc, argv, envp, apple`，也可使用无参构造函数。保留来宾原始 `argv[0]`（包括相对启动路径），`envp` 是继承的环境，`apple` 仅有 `{argv[0], NULL}`，不提供完整 dyld 私有 ABI。入口返回值原样传出。

下面用[同一份测试源码](../tests/compat/dylib/init_order.c)构建四个映像。C 用偏移表将共享值依次设为 1、12，A 和 B 用指针表各递增一次。预期依次输出六行 `C1`、`C2`、`A 13`、`B 14`、`ROOT`、`MAIN`。

```bash
make -C compat
(
    set -euo pipefail
    w=$(mktemp -d)
    trap 'rm -rf -- "$w"' EXIT
    bin="$w/Demo.app/Contents/MacOS"
    fw="$w/Demo.app/Contents/Frameworks"
    mkdir -p "$bin" "$fw"
    cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
        -Itests/compat/include -Ltests/compat tests/compat/dylib/init_order.c)
    "${cc[@]}" -DSHARED -dynamiclib -Wl,-init_offsets,-install_name,@rpath/libC.dylib \
        -lSystem -o "$fw/libC.dylib"
    for branch in A B; do
        "${cc[@]}" "-DBRANCH=\"$branch\"" -dynamiclib -Wl,-install_name,"@rpath/lib$branch.dylib" \
            "$fw/libC.dylib" -lSystem -o "$fw/lib$branch.dylib"
    done
    "${cc[@]}" "$fw/libA.dylib" "$fw/libB.dylib" -Wl,-rpath,@executable_path/../Frameworks \
        -lSystem -o "$bin/Demo"
    timeout 10 build/compat/macho-run "$bin/Demo" </dev/null
)
```

## 只读检查应用启动依赖

[启动清单工具](../tools/compat_startup.py) 从顶层 Info.plist 的 `CFBundleExecutable` 出发，比较主程序、强路径、含可定位弱库的启动候选及全包四种范围。仅使用指定包和预先保存的宿主导出表，不运行任何来宾。

```bash
make -C compat
out=$(mktemp -d)
build/compat/macho-run --exports > "$out/exports.tsv"
python3 -B tools/compat_startup.py "/path/to/Example.app" --exports "$out/exports.tsv" > "$out/app.json"
python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["summary"])' "$out/app.json"
```

静态清单的加载器限制沿用 D4 基线，其中的弱定义、弱绑定、框架路径、链接、搜索路径、循环和重导出等标记不代表 D6–D8 仍会拒绝这些特性。它不改变加载器规则，不能证明程序已能启动。详见 [D5 三款应用实测清单、字段和限制](../reports/d5/D5-STARTUP.md) 与 [系统库明细](../reports/d5/D5-SYSTEM-LIBRARIES.tsv)。合成测试：`python3 -B tests/test_compat_startup.py`、`bash tests/test_macho_scan.sh`、`bash tests/test_macho_scan_m1.sh`。

## 生命周期、线程局部变量与非执行预检（D9）

### 终止器与退出协调（D9.1 / D9.3）

- 支持 `S_MOD_TERM_FUNC_POINTERS`（8 字节指针对齐的函数指针表）。全图重定位与绑定完成后、**第一个构造函数之前**统一快照并验证所有初始化表与终止表目标落在各映像可执行 `__text` 内；任何后置坏表都在 0 个初始化器执行的情况下以退出码 `126`、单行 `macho-run:` 诊断拒绝。
- 退出路径区分：`main` 正常返回（保留非零返回码）、显式 `exit`（执行最终化并 flush stdio）、`_exit`/`_Exit`（不执行析构、不 flush）、加载失败（`126`）与异常中止。最终化回调与静态终止器只执行一次，且只针对已完成初始化的映像。
- 绑定 `__cxa_atexit`、`__cxa_finalize`、`atexit` 及上述退出函数。`__cxa_atexit`/`atexit` 按 LIFO 执行（每条注册最多一次、先标记已执行再解锁调用回调、回调内新注册项按 LIFO 紧接执行），然后按映像完成初始化的逆序、每个终止表内逆槽序执行 `__mod_term_func`（与 Darwin dyld2 底部注册静态终止器的规则一致）。`__cxa_finalize(dso)` 非空时只按精确 `dso` 指针清理匹配的 `__cxa_atexit` 项（`atexit` 项按所在映像基址匹配），不触发静态终止器；`__cxa_finalize(NULL)` 清理全部剩余项。`atexit_b` 未绑定。

### 线程局部变量（D9.2）

- 支持 `MH_HAS_TLV_DESCRIPTORS`、`S_THREAD_LOCAL_REGULAR`（初值与重定位后的指针初值）、`S_THREAD_LOCAL_ZEROFILL`、`S_THREAD_LOCAL_VARIABLES`（24 字节描述符）与 `S_THREAD_LOCAL_VARIABLE_POINTERS`；导出表支持 `KIND_THREAD_LOCAL`（`0x01`）并拒绝与 `REEXPORT` 组合的标志。
- 每个描述符的 thunk 指向本运行器自带的汇编跳板：返回地址放在 `%rax`，保留 `rdi/rsi/rdx/rcx/r8–r11` 与 `xmm0–xmm7`（与 Darwin `tlv_get_addr` 的调用约定一致）。每个线程首次访问某映像的 TLS 时按模板最大对齐分配并复制该映像已 rebase 的模板区间；线程退出时经宿主 `pthread` TSD 析构释放各块。
- 绑定 `__tlv_bootstrap`（已被描述符初始化覆盖）。`S_THREAD_LOCAL_INIT_FUNCTION_POINTERS`（`0x15`）继续以 `thread-local initializer callbacks are unsupported` 拒绝；非法偏移、越界、非文件后备初值、未对齐、只读描述符段或重复描述符注册均在运行前拒绝且不做部分写入。D11 另提供 `__cxa_thread_atexit`/`_tlv_atexit` 线程析构绑定（见下节）。

### 非执行预检（D9.4）

`macho-run --preflight [--json FILE] TRUSTED_MACH_O` 共享正常加载的发现、预算、映射、rebase、绑定和表/TLS 验证代码，但**从不赋予 `PROT_EXEC` 权限、从不调用任何来宾地址**（不运行构造函数、`main`、终止器或描述符 thunk）。ok 时退出 0，拒绝时退出 126 并在 JSON 的 `stopped_at` 给出首个失败阶段、分类、安装名/符号与强弱性以及 `unreached_stages`。JSON 不含绝对临时路径或内存地址，相同输入在不同工作目录或相对/绝对调用下输出逐字节相同。使用工具见 [`tools/compat_preflight.py`](../tools/README.md#compat_preflightpy--预检证据与静态差异工具)。对真实应用的预检需另行授权。

## POSIX、文件、时间与内存子集（D10）

按完整安装名 `/usr/lib/libSystem.B.dylib` 与精确 Mach-O 符号绑定一组 POSIX/C 包装（详见 [`reports/d10/D10-ACCEPTANCE.md`](../reports/d10/D10-ACCEPTANCE.md)），明确做 Darwin ↔ Linux ABI 转换而非透传：

- `open`/`openat`/`fcntl` 标志位逐位转换（如 Darwin `O_CREAT=0x200` 不会误当 Linux `O_TRUNC`）；Darwin `errno` 编号映射（如 `EAGAIN=35` 而非 Linux 11），`__error`、`strerror`、`strerror_r`、`perror` 按 Darwin 错误码工作。
- `stat`/`lstat`/`fstat`（含 `$INODE64` 变体）按 144 字节 Darwin LP64 布局逐字段填写；`opendir`/`readdir`/`closedir`/`rewinddir` 返回不透明句柄并填充 Darwin `dirent` 布局。
- `gettimeofday`（32 位 `tv_usec` 字段转换）、`clock_gettime`/`clock_getres`（Darwin `CLOCK_*` ID 映射）、`localtime_r`/`gmtime_r`/`mktime`/`timegm`/`strftime` 等按 Darwin 结构处理；提供 `posix_memalign`、`arc4random*`、`getentropy`、字符串/内存、`qsort`/`bsearch`/`snprintf`/`strtol` 等子集。
- `mprotect`、`statfs`、socket 函数等未绑定（保持强导入缺失报错），保留原有私有匿名非执行 `mmap` 限制。本运行器不是沙箱，来宾文件描述符即宿主进程 fd。

## pthread、Blocks 与最小队列（D11）

按 `/usr/lib/libSystem.B.dylib` 绑定一组 `pthread_*`、Blocks 和最小调度接口（70 条绑定，详见 [`reports/d11/D11-ACCEPTANCE.md`](../reports/d11/D11-ACCEPTANCE.md)）：

- `pthread_create/join/detach/exit/self/equal/main_np` 与属性、TSD 析构（含 `__cxa_thread_atexit`/`_tlv_atexit` 的每线程析构链）。Darwin 的锁/条件变量/once 结构体布局不直接复用宿主内存布局，而用侧表映射到宿主同步对象；`pthread_*` 返回 Darwin 错误码（如 `EBUSY=16`、`ETIMEDOUT=60`）。支持 `pthread_once`、互斥锁（含递归/错误检查类型）、条件变量（含 monotonic clock 属性）。与 D9.2 联测来宾线程的 TLS 初始化与退出清理。
- Blocks 复用本地 LLVM compiler-rt 附带的 MIT 许可证 `BlocksRuntime` 源码（`compat/blocks_runtime/`，带许可证文本与来源说明，不依赖 Darling 运行环境），支持 `Block_copy`/`Block_release`、栈块拷堆、`__block` 捕获与多线程引用计数。
- 自建最小队列/信号量：串行队列 FIFO、`dispatch_sync`/`dispatch_async`、`dispatch_get_main_queue`（任务仅在主线程 `dispatch_main` 泵循环中执行）、全局并发队列、`dispatch_suspend`/`dispatch_resume`、`dispatch_semaphore_*`。
- 明确不绑定：`pthread_cancel`（不在未验证来宾帧上做强取消）、`dispatch_source_*` 等未实现接口。`pthread_exit` 用非局部跳转回线程入口清理，不展开来宾 C++ 局部自动对象析构（属 D12 边界）。

## C++ 局部静态量、new/delete 与跨库异常子集（D12，部分）

- 局部静态量与内存：绑定 `__cxa_guard_acquire/release/abort`（本模块统一 provider，按 Itanium 首字节初始化标志语义实现多线程单次初始化、构造失败 `abort` 重试与嵌套初始化不死锁）和常用 `operator new/delete`（`malloc`/`posix_memalign`/`free` 实现；普通 new 内存不足时输出诊断并 `abort` 而不抛越界异常，nothrow 版返回 `NULL`），以及 `__cxa_pure_virtual` 明确报错中止。
- **跨库 C++ 异常桥（已在自建非标准库类型上验证）**：`compat/unwind_macho.cpp` 把 Mach-O `__unwind_info`（compact unwind）中的 `RBP_FRAME`/`STACK_IMMD`/`STACK_IND` 条目转换成 `absptr` 编码的 DWARF CIE/FDE（LSDA 指向已重定位的原地位），在绑定完成后通过 `libgcc_s` 的 `__register_frame` 注册，并在 `Image` 析构 `munmap` 前先 `__deregister_frame` 再释放内存。异常 ABI 固定绑定到 `dlopen` 解析的宿主 **`libstdc++.so.6` + `libgcc_s.so.1`**（`__cxa_throw`/`__cxa_begin_catch`/`__cxa_end_catch`/`__cxa_allocate_exception`/`__cxa_rethrow`/`__gxx_personality_v0` 等按 D5 记录放在 `/usr/lib/libc++.1.dylib` 安装名下，`_Unwind_Resume` 在 `libSystem` 下），并提供基础类型 `typeinfo` 与 `type_info` vtable，不混用 `libc++abi`。
- **异常桥边界（显式）**：支持跨 2–3 层 dylib 的 `int`、自定义非平凡析构/拷贝类、继承 `Base&`、非二义多重继承非零偏移基类、`throw;` 重抛与 guard 构造失败自动重试；要求异常在来宾栈内 catch（抛穿宿主 `main` 的 C++ 调用帧会走 `terminate`/`SIGABRT`）。含 `UNWIND_X86_64_MODE_DWARF`（`0x04`）条目的映像**整个在加载期以 `rc=126` 拒绝**而不注册残缺表。未绑定 `std::exception`/`std::runtime_error` 构造器与 `__ZTISt*`（`catch(...)` 在来宾内可用），`libc++.1.dylib` 标准库本体仍未提供（406 强导入仅命中 26 个；`mbstate_t` 128B vs 8B 与 libc++ 头版本布局差异使其不能盲目直绑）。详见 [`reports/d12/D12-STATUS.md`](../reports/d12/D12-STATUS.md) 与 [`d12-unwind-bridge.md`](../reports/d12/d12-unwind-bridge.md)。

## 压缩、数据库与 XML 子集（D13）与自建 OOXML 工具

按完整安装名绑定三组宿主库适配（198 条绑定，详见 [`reports/d13/D13-ACCEPTANCE.md`](../reports/d13/D13-ACCEPTANCE.md)）：

- `/usr/lib/libz.1.dylib`（zlib-ng）：`compress2`/`uncompress`/`crc32`/`deflate*`/`inflate*`/`gz*` 等，112 字节 `z_stream` 布局核对。
- `/usr/lib/libsqlite3.dylib`（SQLite 3.55）：打开/关闭、事务、`prepare/step/finalize`、`bind_*`/`column_*`、错误信息及 `sqlite3_malloc`/`sqlite3_free`/`sqlite3_mprintf` 等。释放必须使用匹配的 `sqlite3_free`，不得用 `free` 释放 SQLite 内存或释放借用指针。
- `/usr/lib/libxml2.2.dylib`（libxml2 2.15）：解析、`xmlNode`/`xmlNs` 公开字段读取、`xmlNodeGetContent`/`xmlGetProp`、内存序列化、`xmlGetLastError` 等。所有解析包装强制 `XML_PARSE_NONET`，安装进程级外部实体拒绝 loader（本地文件主文档使用单次精确 URL 预算放行一次），拒绝远程 scheme 的 `xmlReadFile`；实测带 `NOENT` 的 HTTP XXE 与本地随机文件 XXE 外部实体连接数为 0 且不泄漏本地文件内容。`_xmlCleanupParser` 有意不绑定（保留进程全局表），`_xmlBufContent`/`_xmlBufUse` 仅静态绑定未做行为测试。

自建 OOXML 样例与结构检查（服务 D13/D28–D32 夹具，不证明真实 Office 已运行）：

```bash
python3 tests/compat/ooxml_gen.py /tmp/ooxml
python3 tools/ooxml_check.py /tmp/ooxml/W1.docx --expect-type docx
```

## Objective-C 最小原型运行时（D14，部分）

提供一个自建的 Apple ABI 最小 ObjC 运行时（`compat/objc_rt.cpp` + loader hook，详见 [`reports/d14/D14-STATUS.md`](../reports/d14/D14-STATUS.md)）：

- 在映射、rebase、绑定完成后、`seal` 前从 `__objc_classlist`/`__objc_catlist`/`__objc_nlcatlist` 注册类与分类并 intern 选择子（只写可写 `selrefs`）；`+load` 按依赖逐映像在该映像 `__mod_init_func` 之前运行；`+initialize` 首次发消息时按继承顺序执行一次。
- `objc_msgSend` 系列使用尾跳汇编跳板，支持普通、`super`、结构体 `sret` 与 `long double` 返回 ABI；支持非脆弱 ivar 偏移、分类覆盖、`nil` 消息返回零、MRC `retain/release/autorelease` 与嵌套自动释放池、基础 `objc_getClass`/`class_*`/`method_*` 查询。
- 原型自带测试根类 `Root`（不是完整 Apple `NSObject`）。**不支持**协议、ARC 全套（`objc_storeStrong` 等）、弱引用、Objective-C 异常、Block 捕获 ObjC 对象、Tagged pointer、`dlopen` 动态类追加；`@"..."` 常量字符串桥接与完整 Foundation 对象未包含在本模块（Foundation 桥接探索另行记录）。未知类查询返回空，未实现选择子或未注册 `isa` 输出诊断并中止，不伪造对象。Word 的 `libobjc` 强导入静态覆盖为 37/93。

## Foundation 桥接、CFRunLoop 与 CF 补充（D15 / D16 / D17，部分）

- **最小 Foundation 桥（`compat/foundation_min.cpp`，详见 [`reports/d15/D15-STATUS.md`](../reports/d15/D15-STATUS.md)）**：在 `objc_rt` 上提供 `NSObject`、`NSString`、`NSArray`/`NSMutableArray`、`NSDictionary`/`NSMutableDictionary`、`NSNumber`、`NSData`、`NSURL`、`NSAutoreleasePool` 共 10 个公开类与常量字符串类。支持 `@"..."` 字面量（绑定 `___CFConstantStringClassReference` 到对应 `class_t` 地址）的 UTF-16 长度/索引与代理对语义、跨库对象传递、自定义 CF 集合 callbacks 保证容器键复制与值持有（用 wrapper 的 retain/release 而非对非 CF 句柄调 `CFRetain`），`dealloc` 计数精确可观测，越界与 NULL 参数显式安全拒绝。通过显式 `guest_foundation_get_cf_object`/`guest_foundation_wrap_cf_object` 与底层 CF 对象转换（**禁止无条件指针强转当 toll-free 对象**）。类注册由 loader 在运行时（宿主静态构造完成后、来宾类注册前）显式触发，不依赖 `.init_array` 链接顺序。未实现 `NSError`/`NSMutableString`/`NSSet`、协议/ARC/weak、格式化 `stringWithFormat:` 与 fast enumeration 等；`Foundation` 的 Word 强导入仅命中 **4/189**（`NSObject` 另在 `libobjc` 同地址绑定）。
- **CFRunLoop 与本地通知（`compat/cf_runloop_min.cpp`，54 条绑定，详见 [`reports/d16/D16-STATUS.md`](../reports/d16/D16-STATUS.md)）**：每线程 `CFRunLoop`、`RunInMode`（精确 `Finished/Stopped/TimedOut/HandledSource` 返回值）、Timer（一次性/重复、C 回调与 Blocks handler、失效后不再回调）、Source0（signal 唤醒跨线程 loop）、Observer 子集、`CFRunLoopPerformBlock`（跨线程块投递 FIFO 执行）与本地 `CFNotificationCenter` 单例（通知回调在锁外执行，通知中移除观察者不死锁、后续被移除项不再收到）。未绑定分布式通知中心；不含 `NSFileManager`/Foundation RunLoop 类。
- **CF PropertyList、CharacterSet 与 URL 编码（`compat/cf_extra.cpp`，17 条绑定，详见 [`reports/cf/cf-extra-notes.md`](../reports/cf/cf-extra-notes.md)）**：XML PropertyList 内存解析/生成与有效性检查（拒绝 `<!ENTITY` 外部实体声明，外部实体加载数为 0；二进制 plist 与 `CFPropertyListWrite` 文件接口未实现）、`CFCharacterSet` 成员/反转/预定义集与 `CFStringFindCharacterFromSet`、URL 百分号编码/解码等。16 个绑定符号命中 Word 缺失的 CF 强导入。

## CommonCrypto、libresolv 与最小 CF 扩展

`libSystem.B.dylib` 与 `libresolv.9.dylib` 的窄适配（`compat/crypto_extra.cpp` 与 `compat/md2_compat.cpp`，详见 [`reports/horizontal/HORIZONTAL-STATUS.md`](../reports/horizontal/HORIZONTAL-STATUS.md) 与 [`crypto-accel-notes.md`](../reports/horizontal/crypto-accel-notes.md)）：

- **CommonCrypto（在 `libSystem.B.dylib` 安装名下）**：D5 Word 的 **37/37** 个 CommonCrypto 强导入均已绑定并通过行为向量测试（AES-128/192/256 CBC/ECB 一次性与流式、OpenSSL 4 EVP 摘要、HMAC、PBKDF2 使用宿主 OpenSSL 4.1.1；OpenSSL 不再提供的 **MD2** 由自包含 RFC 1319 实现补齐，414 组 KAT/边界/随机向量与流式比对通过）。仅支持 CBC/ECB，不支持 DES 等其他算法与 GCM 等 AEAD 模式；MD4 使用隔离上下文加载宿主 OpenSSL `legacy` provider（本机存在，若目标环境缺失会明确失败而不产出错误哈希）。故意不伪造 `CCCryptorCreateFromData`（未绑定）。
- **`libresolv.9.dylib`**：`provides_library` 已认可该安装名，绑定离线 `res_9_dn_expand`/`res_9_dn_skipname`（压缩指针多级域名展开正确，自环/越界指针安全报错）。其余 3 个强导入（`res_9_search` 真实网络查询、`dns_parse/free_resource_record` SDK 无公开结构原型）**未绑定**，因此 Word 的 `libresolv` 5 个强导入当前命中 **2/5**。
- **Accelerate**：3 个 SIMD 整数函数（`vU128FullMultiply`/`vU256Add`/`vU256Divide`）因缺少本地权威原型 ABI 依据保持未绑定（保守拒绝猜 ABI），三应用 Accelerate 静态命中保持 **7/10**。

## CoreGraphics 与 CoreText 补充（D19 / D20，部分）

- D19 新增 15 个 CoreGraphics 绑定（见 [`reports/d19/D19-STATUS.md`](../reports/d19/D19-STATUS.md)）：`CGImageCreateWithJPEGDataProvider`（libjpeg 严格解码，截断输入全部返回 `NULL`）、图像遮罩与遮色、`CGLayer` 及绘制、显式 `BlendMode` 映射（随 `Save/RestoreGState` 保存恢复）、`ReplacePathWithStrokedPath`、透明度图层及 `CGPDFContextCreateWithURL`。均有像素/差异图与 Poppler 渲染 PDF 页数/像素断言。图案空间、CMYK 与 PDF 页面渲染等仍未支持。
- D20 提供 CoreText 排版原型（`compat/coretext_min.cpp`，见 [`reports/d20/D20-STATUS.md`](../reports/d20/D20-STATUS.md)）：基于 Fontconfig → FreeType → HarfBuzz → ICU 的字体匹配、缺字字体回退、度量、HarfBuzz 塑形与 UTF-16 码元 cluster、组合字符与代理对光标命中、ICU 断行（中文标点避头尾）、`CTFrame` 多行布局、经 Cairo 绘制到屏幕位图与 PDF 的一致行带。不捆绑任何字体文件。**未实现** `CTFontCollection` 字体枚举、`CTFontDescriptor` 系列、完整 UBA 双向重排与竖排（已在绑定表中保留缺口）。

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
| Word | 12/15 | 198/288 | 156/608 |
| Excel | 12/15 | 196/284 | 156/594 |
| PowerPoint | 12/15 | 197/314 | 156/603 |

三款主程序的 CoreFoundation 强导入分别已绑定 87/179、75/149 和 66/144。三款主程序都强导入 `CFTimeZoneCopySystem`。三个应用包共同使用的 10 个 CFTimeZone 函数均已绑定，`kCFTimeZoneSystemTimeZoneDidChangeNotification` 尚未绑定。

Word 和 PowerPoint 主程序强导入 `CFDateCreate`，Word 还强导入 `CFAbsoluteTimeGetCurrent`。三个应用包都用到的 5 个 CFDate 函数、取当前时间的函数及 1904 和 1970 两个纪元常量均已绑定。

三款主程序都强导入 `CFUUIDGetConstantUUIDWithBytes`，PowerPoint 还强导入 `CFUUIDGetUUIDBytes`。三包用到的 7 个 CFUUID 函数均已绑定。556 个映像中，分别有 51 和 39 个强导入 `CFUUIDCreateString` 和 `CFUUIDCreate`。

三款主程序都强导入 `kCFBooleanTrue`、`kCFBooleanFalse`、`CFBooleanGetValue`、`CFNumberCreate`、`CFNumberGetValue` 和 `CFNumberGetTypeID`，Excel 还使用 `CFBooleanGetTypeID`。三包 556 个映像中分别有 80 和 77 个强导入数字读取和创建。三个包用到的 CFBoolean 和 CFNumber 符号均已绑定，CFNumberFormatter 尚未实现。

三个包各自强导入的 18 个 CFDictionary 函数、三张字典回调表和 `CFHash` 均已绑定。本层还支持 `CFDictionaryGetCountOfValue`。三包的 556 个映像中，分别有 112 和 104 个强导入 `CFDictionaryGetValue` 和 `CFDictionaryCreateMutable`。Excel 和 PowerPoint 主程序都强导入了 `kCFCopyStringDictionaryKeyCallBacks`。

Excel 主程序强导入 `CFStringCreateArrayWithFindResults`。在三个应用包的 556 个映像中，分别有 32、3 和 12 个强导入 `CFStringCreateArrayBySeparatingStrings`、`CFStringCreateByCombiningStrings` 和 `CFStringCreateArrayWithFindResults`。

三款主程序都强导入 `CFStringCreateWithPascalString` 和 `CFStringGetSystemEncoding`。三个应用包的 556 个映像中，分别有 13 和 20 个强导入这两个接口，另有 11 个强导入 `CFStringGetPascalString`。

Word 和 PowerPoint 主程序强导入 `CFStringGetIntValue`，Excel 主程序强导入 `CFStringGetDoubleValue`。三个应用包的 556 个映像中，分别有 44 和 4 个强导入这两个接口。

三者均强导入 `CFStringCompare`，Word 主程序还强导入 `CFStringCompareWithOptions`。在三个应用包的 556 个映像中，分别有 106 和 35 个映像强导入这两个接口。

三款主程序均强导入 `CFStringHasPrefix`、`CFStringHasSuffix` 和 `CFStringFindWithOptions`，Word 与 Excel 主程序还强导入 `CFStringFind`。扫描三个应用包的 556 个映像，分别有 51、20、41 和 41 个映像强导入这四个接口。

Word 主程序强导入 `CFStringCreateExternalRepresentation` 和 `CFStringCreateFromExternalRepresentation`，Excel 主程序强导入前者。三个应用包中分别有 19 和 18 个映像强导入这两个接口。

Word 和 Excel 主程序使用 `CFStringCreateWithBytes`，PowerPoint 主程序使用 `CFStringGetBytes` 和 `CFStringGetMaximumSizeForEncoding`。扫描三个应用包的 556 个映像，分别有 63、51 和 48 个映像强导入这三个接口。

三款主程序都强导入 `CFStringCreateWithCharacters` 和 `CFStringGetCharacters`。Word 和 Excel 还导入了 `CFStringCreateWithSubstring`。Word 还导入了 `CFStringGetCharactersPtr`，Excel 还导入了 `CFStringGetCharacterAtIndex` 和 `CFStringCreateCopy`。

三款主程序都使用追加路径和删除末级路径的接口。Word 还使用读取路径、方案、绝对 URL 和删除扩展名的接口，Excel 还使用绝对 URL，PowerPoint 还使用读取方案以及末级名称和扩展名的接口。

三个应用包各自强导入的 19 个 CFArray 函数、`kCFTypeArrayCallBacks`、`CFEqual` 和 `CFCopyDescription` 均已绑定。在三包的 556 个 x86_64 映像中，分别有 124 和 121 个强导入 `CFArrayGetValueAtIndex` 和 `CFArrayGetCount`。统计按包计数，共用组件会在不同包中重复出现。

单看主程序，Word、Excel、PowerPoint 的 CoreGraphics 强导入分别已绑定 75/83、76/88 和 93/135。三者共同强导入的 41 个 CoreGraphics 符号均已绑定。Excel 和 PowerPoint 主程序的 `CGDataProviderCreateWithURL` 已绑定。扫描整个应用包时，三者共同强导入的 283 个 CoreGraphics 符号中已绑定 195 个。三包共同导入的 27 个 `CGPath` 接口和 `CGContextAddPath` 都已绑定。Word 主程序还使用相切圆弧，PowerPoint 主程序使用椭圆添加与描边，Excel 主程序使用路径遍历。

三者都已绑定 `CGColorCreateGenericRGB` 和 `CGColorRelease`。Excel 和 PowerPoint 用到的颜色对象、分量数组和绘图颜色空间设置函数也已绑定。三个应用包都导入的 5 个渐变接口已绑定，其中 Excel 主程序直接用到了按分量创建、释放和线性绘制。Excel 仍缺图案空间 `CGColorSpaceCreatePattern`。

三个应用包强导入的 CGPoint、CGSize 和 CGRect 符号均已绑定，包括 `CGRectMakeWithDictionaryRepresentation`。本层还支持将矩形写成字典。

三款应用导入的 12 个 vImage 符号都有绑定，包括 RGBA8888 预乘和反预乘、ARGB8888 通道置换、垂直翻转、直方图、盒式卷积和缩放、ARGBFFFF 膨胀、格式转换器的创建、使用和释放，以及从 CGImage 初始化缓冲区。Accelerate 尚缺 `vU128FullMultiply`、`vU256Add` 和 `vU256Divide`。测试还覆盖了三包未强导入的 `CGColorSpaceGetNumberOfComponents`、`CGImageIsMask` 和 `CFDataCreateCopy`。

扩展时先选取实际缺失的导入，写一个能检查输出的 C 测试。实现接口后在绑定表中登记精确的安装路径和符号，并补充测试链接声明。新实现应同时验证成功路径、边界输入和不支持的情况。

## 当前边界

- [加载器](macho_run.cpp) 使用 LLVM Object 读取单架构、双级命名空间的 PIE 可执行文件，支持 `LC_MAIN` 和传统 dyld 指针重定位。加载时解析普通和延迟导入，缺失的弱符号置空。映射完成后按段恢复权限，拒绝同时可写和可执行的段。
- [路径解析器](macho_path.cpp) 只查主程序真实目录和符合上述布局的 `Contents/Frameworks` 及其框架。不跟随普通 `.dylib` 或 `Frameworks` 目录的软链接，不查工作目录或环境变量。只在可信、运行期间不变的目录使用。整个依赖图最多 128 个不同的来宾库，含主程序的映射合计不超过 1 GiB。
- 库须为二级命名空间的 `MH_DYLIB`，`LC_ID_DYLIB` 默认必须与请求的安装名完全相同。仅当两者只差版本别名，且在已选目录内解析到同一物理路径时才允许不同。两个版本是同一文件的硬链接也不能互换 ID。每条依赖先按引用方解析，再按设备号和 inode 去重。同名的不同文件独立映射；指向同一文件的硬链接共享数据及首次加载时解析的依赖。按各映像的依赖序号和符号名查找导出，只有[明确重导出](#循环依赖和重导出)才沿依赖继续查找。缺失弱库保留序号，但强符号仍须解析；已存在的无效库、缺少强依赖或强符号都会在进入 `main` 前以 126 退出。
- 支持常规 `__thread` 线程局部变量（TLV 描述符）与 `S_MOD_TERM_FUNC_POINTERS` 终止器（见下文生命周期章节）；`S_THREAD_LOCAL_INIT_FUNCTION_POINTERS`（`0x15`）仍显式拒绝。提供一个最小自建 Objective-C 原型运行时（`libobjc` 47 个函数符号绑定，见下文 D14 原型）与一个最小 Foundation 桥接原型（`Foundation` 安装名下类符号与少量桥接函数，覆盖 Word 的 4/189 个 Foundation 强导入），不提供完整 Apple `libobjc4`、ARC/弱引用/协议运行时或 AppKit。尚无运行时 `dlopen`、`LC_ROUTINES_64` 或链式修复支持，加载失败不会自动切换到 Darling。
- libSystem 仅提供绑定表列出的 C/POSIX 接口（含下文 D10 子集），包括 Clang 在优化大块清零时使用的 `__bzero` 以及 `bzero`，不向 glibc 名称空间泛化转发。标准流须作为不透明指针使用。`mmap` 只支持私有匿名非执行映射。`MADV_DONTNEED` 按页转成 Linux `MADV_COLD`，保留页内已有数据。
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

本层的 CFBoolean、CFNumber、CFUUID、CFDate、CFTimeZone、CFArray、CFDictionary、CFData、CFString、CFURL、颜色空间、颜色、渐变、路径、图像、提供者、消费者和绘图上下文[共用引用计数](cf_object.c)，可混用 `CFRetain`、`CFRelease` 与对应的 Core Graphics 引用管理函数。类型标识只在本运行器内比较。传入未知句柄时，本层返回空指针、零或忽略操作，不读取外部对象。此防护行为不保证与 macOS 一致。见[字节与分配器测试](../tests/compat/cfdata.c)和[位图互通测试](../tests/compat/cfdata_provider.c)。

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

### 按 UTF-16 区间读取字符串

[不可变字符串](cfstring.c)以 UTF-16 代码单元为单位计算长度和下标。一个 `UniChar` 占两个字节。下面的函数从“图😀.png”中取出表情符号的两个代码单元，分别为 `0xd83d` 和 `0xde00`。调用者提供两个元素的输出数组。

```c
#include <CoreFoundation/CoreFoundation.h>

Boolean read_face(UniChar out[2])
{
    if (!out)
        return 0;
    const UniChar name[] = u"图😀.png";
    CFStringRef text = CFStringCreateWithCharacters(NULL, name, sizeof(name) / sizeof(*name) - 1);
    if (!text)
        return 0;
    CFStringGetCharacters(text, CFRangeMake(1, 2), out);
    CFRelease(text);
    return 1;
}
```

- [`CFStringCreateWithCharacters`](https://developer.apple.com/documentation/corefoundation/cfstringcreatewithcharacters%28_%3A_%3A_%3A%29) 复制指定数量的代码单元，无需终止符。示例减去 1 是为了排除字面量末尾的零。显式计入的零会保留。用 `CFStringCreateCopy` 复制整个字符串，或用 `CFStringCreateWithSubstring` 复制指定区间。用完调用 `CFRelease`。
- [`CFStringGetCharacters`](https://developer.apple.com/documentation/corefoundation/cfstringgetcharacters%28_%3A_%3A_%3A%29) 只写入区间内的代码单元，不追加终止符。`CFStringGetCharacterAtIndex` 读取单个代码单元。区间可以从代理对中间开始或结束。本层遇到无效区间时不写缓冲区，创建子串返回 `NULL`。用 [`CFStringGetCharactersPtr`](https://developer.apple.com/documentation/corefoundation/cfstringgetcharactersptr%28_%3A%29) 借用指针时要持有原字符串，若返回 `NULL` 则改用区间复制。
- `CFEqual` 比较全部代码单元，数组描述也保留嵌入的零和未配对的代理项。对可编码文本，`CFStringGetCString` 复制完整的 UTF-8、MacRoman 或 7 位 ASCII 字节并补一个零。含有未配对代理项时转换失败。MacRoman 只对纯 ASCII 内容借出缓存指针。对含零或未配对代理项的文本，本层不借出 C 字符串指针，也不允许将它用作文件路径、URL、路径分量或扩展名。

[同一份 Mach-O](../tests/compat/cfstring.c) 在独立层和隔离 Darling m2 上都通过了区间、子串、复制和文件名检查。另测发现 m2 接受末尾带零的字符串作为文件系统表示，本层拒绝。对未配对代理项，两边的 UTF-8 转换都失败，m2 将输出首字节清零，本层保留原缓冲区。[边界测试](../tests/compat/cfstring_edges.c) 和[分配失败测试](../tests/compat/cfdata_alloc.c)覆盖独立层的保护行为。尚未在原生 macOS 上复核。

### 从字符串读取整数和小数

`CFStringGetIntValue` 和 `CFStringGetDoubleValue` 从开头跳过空白，然后读取十进制数值前缀。下例从字号文本中读出 `12` 和 `12.5`。两个接口都允许尾随单位，遇到无法解析的开头都返回零，因此不能用它们判断整串是否为合法数字。

```c
#include <CoreFoundation/CoreFoundation.h>

Boolean read_font_size(void)
{
    CFStringRef size = CFStringCreateWithCString(NULL, " 12.5pt", kCFStringEncodingUTF8);
    if (!size)
        return 0;
    SInt32 whole = CFStringGetIntValue(size);
    double points = CFStringGetDoubleValue(size);
    CFRelease(size);
    return whole == 12 && points == 12.5;
}
```

| 输入 | 整数 | 双精度 | 原因 |
|---|---:|---:|---|
| `-  2` | -2 | 0 | 只有整数接口会再次跳过符号后的空白。 |
| `25e-1` | 25 | 2.5 | 整数在第一个非数字处停止。 |
| `-.5px` | 0 | -0.5 | 小数点前可以省略零。 |
| `12,5` | 12 | 12 | 逗号结束数值，即使宿主使用十进制逗号。 |
| `2147483648` | 2147483647 | 2147483648 | 整数结果限于有符号 32 位范围。 |

- [实现](cfstring.c)按 UTF-16 代码单元读取，跳过开头的 U+0000–U+0020、U+007F–U+00A0、U+2000–U+200B 和 U+3000。数字开始后遇到零或孤立代理项即停止。只接受 ASCII 数字和正负号。整数溢出时返回 `INT32_MIN` 或 `INT32_MAX`。
- 双精度转换只使用 `.` 作为小数点，支持 `e` 和 `E` 指数。不完整的指数保留前面的数值。十六进制写法只读到开头的零，`NaN` 和 `Infinity` 返回零。用 C 区域的 `strtod_l` 一次转换整个数值前缀，保留负零，溢出可得到正负无穷。非法句柄或临时缓冲区、区域对象创建失败时返回零。
- [数字排序](#比较字符串和排序文件名)仍逐段比较数字的有效位数和各位内容，不受 32 位整数范围或浮点精度限制。

[共用来宾](../tests/compat/cfstring_number.c)在独立层和隔离 Darling m2 上均通过。[边界测试](../tests/compat/cfstring_edges.c)覆盖静态名称、错误句柄、空白边界和未配对的代理项。[宿主测试](../tests/compat/cfdata_alloc.c)检查分配失败后的重试和线程区域设置。

另用同一份 Mach-O 将每种 UTF-16 代码单元分别置于开头、负号后和两位数字之间，再加 2,216 组输入，共 198,824 组。独立层与本机 Darling m2 的整数结果和双精度位模式全部一致。尚未在原生 macOS 上复核。

### 比较字符串和排序文件名

用 [`CFStringCompare`](https://developer.apple.com/documentation/corefoundation/cfstringcompare%28_%3A_%3A_%3A%29) 比较两个完整字符串。下例对只含 CFString 的可变数组排序，结果依次为 `图1.png`、`图2.png`、`图02.png`、`图10.png`。用 `CFArrayBSearchValues` 查找时也传入同一个比较器。

```c
#include <CoreFoundation/CoreFoundation.h>

static CFComparisonResult compare_file_names(const void *left, const void *right, void *context)
{
    (void)context;
    return CFStringCompare(left, right, kCFCompareNumerically | kCFCompareForcedOrdering);
}

void sort_file_names(CFMutableArrayRef names)
{
    CFRange all = CFRangeMake(0, CFArrayGetCount(names));
    CFArraySortValues(names, all, compare_file_names, NULL);
}
```

- [`CFStringCompareWithOptions`](https://developer.apple.com/documentation/corefoundation/cfstringcomparewithoptions%28_%3A_%3A_%3A_%3A%29) 只截取第一个字符串的指定 UTF-16 区间，第二个字符串始终完整参与比较。空区间等同于空串。第一个值较小、相等或较大时分别返回 `-1`、`0` 或 `1`。向后和锚定标志只用于查找。
- [比较实现](cfstring_find.c)默认按无符号 UTF-16 代码单元逐个比较，包括嵌入的零和单独的代理项。公共前缀相同时短串在前。启用大小写、规范等价、附加标记或宽度选项时，与[子串查找](#按-utf-16-区间查找子串)共用折叠规则，按折叠后的 Unicode 码点排序。`CFEqual` 始终要求原始代码单元相同。
- [数字比较](https://developer.apple.com/documentation/corefoundation/cfstringcompareflags/comparenumerically)将连续的 ASCII 数字作为一个非负整数，按去掉前导零后的位数和各位数字比较，长度不受机器整数位宽限制。小数点分隔两段数字，所以 `2.10` 排在 `2.3` 之后。启用宽度选项时先折叠全角数字。
- [强制排序](https://developer.apple.com/documentation/corefoundation/cfstringcompareflags/compareforcedordering)只在整个区间按所选规则相等时生效。此时重新比较原文，保留数字比较，数值相同的数字段位数少的在前。例如 `02a` 排在 `2b` 之前，`02a` 排在 `2a` 之后。
- 暂无区域化排序，比较接口忽略 `kCFCompareLocalized` 和未知位。非法句柄或越界区间返回 0，调用者应先检查输入。折叠失败时退回原始 UTF-16 顺序。遇到内存不足时，同一批排序中的不同调用可能采用不同的规则。

[共用来宾](../tests/compat/cfstring_compare.c)在独立层和隔离 Darling m2 上均通过，覆盖区间、符号方向、折叠、排序和二分查找。[独立边界测试](../tests/compat/cfstring_edges.c)和[宿主测试](../tests/compat/cfdata_alloc.c)检查错误输入、超长数字、分配失败与重试。[文件用例](../tests/compat/cfurl.c)用查找得到的原文区间核对扩展名，再读取 PNG。

另用同一份 Mach-O 对照 93 对字符串和 256 种选项组合，每组核对整串、完整区间、带外部数字的子区间和反向比较。23,808 组中 22,816 组一致，差异如下。尚未在原生 macOS 上复核。

| 输入和选项 | 差异组数 | 独立层与本机 Darling m2 的差异 |
|---|---:|---|
| `a\0x` 与 `a\0y` 忽略大小写 | 32 | 本层比较零之后的字符，m2 判为相等。 |
| `𐐀` 与 `𐐨` 忽略大小写，或 `ｶﾞ` 与 `ガ` 同时折叠宽度和规范等价 | 96 | 本层按 ICU 78.3 判为相等，m2 判为不等。 |
| 忽略附加标记 | 384 | 本层保留独立标记及天城文基字符后的标记。强制排序时也区分原文末尾的标记。m2 在这些输入上判为相等。 |
| 同时启用宽度和数字比较 | 224 | 本层把折叠后的数字合并为数字段，m2 对原始全角数字的处理不同。 |
| 数字段超过 64 位整数范围 | 256 | 本层按实际数值大小排序。例如 `18446744073709551616` 大于 `1`，m2 返回小于。 |

### 按 UTF-16 区间查找子串

[`CFStringFindWithOptions`](https://developer.apple.com/documentation/corefoundation/cfstringfindwithoptions%28_%3A_%3A_%3A_%3A_%3A%29) 在指定区间内查找，返回的下标从原字符串开头算。下例识别文件名结尾的 `.png`，也接受 `.PNG`。对 `图😀.PNG`，结果是 `{3, 4}`，可直接传给 `CFStringCreateWithSubstring`。

```c
#include <CoreFoundation/CoreFoundation.h>

Boolean find_png_suffix(CFStringRef name, CFRange *result)
{
    CFStringRef suffix = CFStringCreateWithCharacters(NULL, u".png", 4);
    if (!suffix)
        return 0;
    CFStringCompareFlags options = kCFCompareCaseInsensitive | kCFCompareBackwards | kCFCompareAnchored;
    Boolean found = CFStringFindWithOptions(name, suffix, CFRangeMake(0, CFStringGetLength(name)),
                                            options, result);
    CFRelease(suffix);
    return found;
}
```

- `CFStringHasPrefix` 和 `CFStringHasSuffix` 逐个比较 UTF-16 代码单元，区分大小写，保留嵌入的零。空模式不匹配任何字符串，包括空串。
- `CFStringFind` 查找整个字符串，失败时返回 `{kCFNotFound, 0}`。`CFStringFindWithOptions` 的结果指针可以为 `NULL`，失败时保留原值。默认取第一个匹配，`kCFCompareBackwards` 取最后一个，包括重叠的匹配。`kCFCompareAnchored` 限定在给定区间开头，与向后查找组合时限定在区间末尾。
- [查找实现](cfstring_find.c)用 ICU 处理非 ASCII 文本的大小写、规范分解及宽度映射。`kCFCompareCaseInsensitive` 采用默认 Unicode 大小写折叠。例如在 `Straße` 中查找 `STRASSE` 返回 `{0, 6}`，单个 `s` 不能匹配半个 `ß`。`kCFCompareNonliteral` 支持规范等价，预组的 `é` 可以匹配 `e` 加组合锐音符，结果长度为 2。发生重排的组合标记序列只能整体匹配。
- `kCFCompareDiacriticInsensitive` 对 ASCII、拉丁、希腊和西里尔基字符忽略附加标记。模式本身以组合标记开头时保留标记。`kCFCompareWidthInsensitive` 只折叠宽窄字符。数字比较和强制排序标志不改变查找结果。本层暂不支持 `kCFCompareLocalized`。不支持的选项、非法句柄、越界区间和分配失败均按没找到处理。需要规范重排时，折叠后长度限于 `INT32_MAX`。

[共用来宾](../tests/compat/cfstring_find.c)在独立层和隔离 Darling m2 上都通过了。[边界用例](../tests/compat/cfstring_edges.c)覆盖静态名称、错误输入、补充平面和原文下标。[宿主测试](../tests/compat/cfdata_alloc.c)逐次模拟分配失败并重试。[文件测试](../tests/compat/cfurl.c)从查找结果提取扩展名，再构造文件 URL 并核对 PNG 像素。

另用同一份 Mach-O 对照了 31,304 组区间和选项，31,160 组结果完全一致。其余 120 组涉及 `𐐀` 与 `𐐨` 的大小写匹配，24 组涉及 `ｶﾞ` 与 `ガ` 同时启用宽度折叠和规范分解。独立层按 ICU 78.3 的转换结果匹配，本机 Darling m2 未匹配。尚未在原生 macOS 上复核。

### 拆分和拼接字符串，批量查找子串

下面的函数将制表符分隔的字段改用竖线连接。输入 `图像\t\t报告\t` 时返回 `图像||报告|`，中间和末尾的空字段都保留。调用者用完返回的字符串后调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFStringRef replace_tabs(CFStringRef line)
{
    CFStringRef tab = CFStringCreateWithCharacters(NULL, u"\t", 1);
    if (!tab)
        return NULL;
    CFArrayRef fields = CFStringCreateArrayBySeparatingStrings(NULL, line, tab);
    CFRelease(tab);
    if (!fields)
        return NULL;
    CFStringRef bar = CFStringCreateWithCharacters(NULL, u"|", 1);
    CFStringRef output = NULL;
    if (bar) {
        output = CFStringCreateByCombiningStrings(NULL, fields, bar);
        CFRelease(bar);
    }
    CFRelease(fields);
    return output;
}
```

- [拆分](https://developer.apple.com/documentation/corefoundation/cfstringcreatearraybyseparatingstrings%28_%3A_%3A_%3A%29)从左向右按完整的分隔串进行字面匹配。分隔串为空或找不到时，结果数组只含原字符串。原文和非空分隔串相同时得到两个空字段。数组持有各字段，释放输入后仍可读取。
- [拼接](https://developer.apple.com/documentation/corefoundation/cfstringcreatebycombiningstrings%28_%3A_%3A_%3A%29)按顺序在相邻元素之间插入分隔串。空数组得到空串，单元素数组返回该字符串的一个持有引用。所有元素和分隔串都必须是字符串。按 UTF-16 长度拼接，保留嵌入零和未配对代理项。跨字段的两个代理项也可以组成一个完整字符。
- [批量查找](https://developer.apple.com/documentation/corefoundation/cfstringcreatearraywithfindresults%28_%3A_%3A_%3A_%3A_%3A%29)返回只读数组。用 `const CFRange *hit = CFArrayGetValueAtIndex(matches, i)` 读取原文的 UTF-16 区间。指针由数组持有，释放数组前可用 `CFRange saved = *hit` 保存区间。只对数组调用 `CFRelease`。本层复制数组时也复制区间。
- 采用[单次查找](#按-utf-16-区间查找子串)的选项与边界规则，按搜索方向返回互不重叠的区间。在 `aaaaa` 中查找 `aa`，正向得到 `{0, 2}` 和 `{2, 2}`，反向得到 `{3, 2}` 和 `{1, 2}`。锚定时只收集从指定端开始的连续匹配。找不到或模式为空时返回 `NULL`。
- [搜索实现](cfstring_find.c)为整个区间准备一次折叠结果和下标映射。非锚定查找按方向构建一次 KMP 前缀表，后续从上次匹配结束处继续。三个创建接口遇到非法句柄、长度溢出或分配失败都返回 `NULL`，不交付部分结果。

[共用来宾](../tests/compat/cfstring_fields.c)在独立层和隔离 Darling m2 上均通过。[边界测试](../tests/compat/cfstring_edges.c)覆盖只读性、错误类型、代理项和数组副本。[宿主测试](../tests/compat/cfdata_alloc.c)检查分配失败、重试与长度上限。[文件用例](../tests/compat/cfurl.c)拆分并拼回中文文件名，再通过文件 URL 打开 PNG 并核对像素。

另用同一份 Mach-O 对照 18,761 组输出，18,563 组一致。1,924 组拆分的字段全部相同。拼回时有 6 组差异，分隔串含零时 m2 截断结果，部分非 ASCII 分隔串在 m2 上内容改变，本层均能还原原文。16,836 组批量查找中有 192 组差异，128 组涉及 `𐐀` 与 `𐐨` 的大小写，64 组涉及 `ｶﾞ` 与 `ガ` 的宽度与规范分解，沿用单次查找的 ICU 规则。空数组拼接结果一致。尚未在原生 macOS 上复核。

### 读写 Pascal 字符串和 MacRoman

Pascal 字符串的首字节是正文的字节数，后面紧跟 0 到 255 个字节，不需要终止符。[读取](https://developer.apple.com/documentation/corefoundation/cfstringcreatewithpascalstring%28_%3A_%3A_%3A%29)时复制正文，保留嵌入的零。下例将旧式 MacRoman 标签 `Café` 转为 UTF-8。输入正文有 4 个字节，输出有 5 个，加上长度字节正好占 6 个字节。

```c
#include <CoreFoundation/CoreFoundation.h>

Boolean convert_label(UInt8 out[6])
{
    const UInt8 label[] = {4, 'C', 'a', 'f', 0x8e};
    CFStringRef text = CFStringCreateWithPascalString(NULL, label, kCFStringEncodingMacRoman);
    if (!text)
        return 0;
    Boolean ok = CFStringGetPascalString(text, out, 6, kCFStringEncodingUTF8);
    CFRelease(text);
    return ok;
}
```

- [写入容量](https://developer.apple.com/documentation/corefoundation/cfstringgetpascalstring%28_%3A_%3A_%3A_%3A%29)包含长度字节。空串也需要一个字节。通用缓冲区可声明为 `Str255 out` 并传入 `sizeof(out)`。独立层限制输入为最多 255 个 UTF-16 代码单元，输出正文最多 255 字节。即使缓冲区更大也不会让长度回绕。
- 写入成功才使用结果。纯 ASCII 内容直接复制到兼容的单字节编码或 UTF-8，容量不足时保留缓冲区。需要转码时，失败会将可用的长度字节清零，后面可能留有已经转换的前缀。无效句柄、未知编码、输入过长或容量非正时不写入。
- 使用[普通计数字节规则](#按字节长度转换字符串)，UTF-16 的长度按字节计算，拒绝奇数字节，不额外添加字节序标记。输入必须至少有首字节声明的正文长度。暂未实现无复制构造和 Pascal 指针借用。
- [系统编码](https://developer.apple.com/documentation/corefoundation/cfstringgetsystemencoding%28%29)在本层固定返回 `kCFStringEncodingMacRoman`，其值为 0。本机 Darling m2 在中文、英文和 C 区域设置下均返回 0。macOS 的系统编码可能随语言偏好变化。已知源编码时应直接指定。文件路径仍使用 UTF-8。

[共用来宾](../tests/compat/cfstring_pascal.c)在独立层和隔离 Darling m2 均通过，覆盖所有单字节值、所有长度、复制寿命、嵌入零、组合字符和多字节边界。[文件用例](../tests/compat/cfurl.c)把中文文件名转成 Pascal 字符串再读回，打开 PNG 并核对像素。[边界测试](../tests/compat/cfstring_edges.c)和[宿主测试](../tests/compat/cfdata_alloc.c)验证错误输入、分配失败与重试。

单独对照 MacRoman 的 256 个输入字节、全部 65,536 个单独的 UTF-16 代码单元以及 6,496 组 U+0041–U+007A 与 U+0300–U+036F 的配对，成功与否、转换长度和有效字节一致。无法组合时，m2 有时还会在已报告的长度以外留下基字符，本层只写入已报告的字节。连续多个组合标记的有损转换仍有差异。

另用同一份 Mach-O 对照 11,866 组系统编码、输入和输出，10,703 组一致。下表按实际输出计数，包含不同容量下的重复输入。尚未在原生 macOS 上复核。

| 差异 | 组数 | 独立层与本机 Darling m2 的行为 |
|---|---:|---|
| 普通 UTF-16 或 UTF-16LE 输入 | 546 | 本层跳过长度字节再解码，m2 将它读入正文。 |
| 奇数字节 UTF-16BE 输入 | 261 | 本层拒绝创建，m2 忽略末字节。 |
| 正文超过 255 字节且缓冲区大于 256 字节 | 274 | 本层限制写入并返回假。m2 有 154 组报告成功且长度回绕，另 120 组失败时写入了更长的前缀。 |
| 仅能放下长度字节 | 54 | 本层拒绝非空输出，m2 在这些转换中只写长度并报告成功。 |
| `A` 加组合锐音符转 ISO Latin-1，容量至少 2 | 27 | 本层沿用按代码单元转换的规则，m2 合成为 `Á`。 |
| 单字节 `0xa9` 作为 UTF-8 输入 | 1 | 本层拒绝无效序列，m2 读成 U+FFFD。 |

### 按字节长度转换字符串

[`CFStringCreateWithBytes`](https://developer.apple.com/documentation/corefoundation/cfstringcreatewithbytes%28_%3A_%3A_%3A_%3A_%3A%29) 复制指定数量的字节，允许嵌入零。[`CFStringGetBytes`](https://developer.apple.com/documentation/corefoundation/cfstringgetbytes%28_%3A_%3A_%3A_%3A_%3A_%3A_%3A_%3A%29) 按 UTF-16 区间读取，返回已转换的代码单元数，通过最后一个参数报告实际字节数，不补终止符。例如 `图😀` 占 3 个代码单元，转为 UTF-8 占 7 个字节。若缓冲区只有 6 个字节，本次只写入 `图` 的 3 个字节，返回 1。下次从下标 1 继续。

下例先用空指针测长，再分配恰好够用的 CFData。调用者用完结果后调用 `CFRelease`。两次转换都要检查是否完成了整个区间，避免把不可编码文本的前缀当成完整结果。

```c
#include <CoreFoundation/CoreFoundation.h>

CFDataRef copy_utf8_bytes(CFStringRef text)
{
    if (!text)
        return NULL;
    CFRange all = CFRangeMake(0, CFStringGetLength(text));
    CFIndex size;
    if (CFStringGetBytes(text, all, kCFStringEncodingUTF8, 0, 0, NULL, 0, &size) != all.length)
        return NULL;
    CFMutableDataRef data = CFDataCreateMutable(NULL, size);
    if (!data)
        return NULL;
    CFDataSetLength(data, size);
    if (CFDataGetLength(data) != size ||
        CFStringGetBytes(text, all, kCFStringEncodingUTF8, 0, 0,
                         CFDataGetMutableBytePtr(data), size, NULL) != all.length) {
        CFRelease(data);
        return NULL;
    }
    return data;
}
```

| 编码 | 每个 UTF-16 代码单元的字节上限 | 本层的转换规则 |
|---|---:|---|
| UTF-8 | 3 | 补充平面字符用两个代码单元和四个字节，输出时不会拆开。遇到孤立代理项即停止。字节构造函数去掉一个开头的 UTF-8 签名，两种输出模式均不自动加签名。 |
| UTF-16（也叫 Unicode） | 2 | 普通模式使用 x86_64 的小端顺序。外部模式读取字节序标记，无标记时按大端读取。外部输出以 `FF FE` 开始，随后写小端代码单元。 |
| UTF-16LE、UTF-16BE | 2 | 始终使用指定的字节序，保留输入的标记字符，输出不额外加标记。所有 UTF-16 模式都保留孤立代理项。 |
| MacRoman | 1 | 低 128 个字节对应 ASCII，高位按 MacRoman 映射。编码时 `Ω` 和 `Ω` 都写成 `0xbd`，支持 52 种拉丁字母与组合标记的配对，如 `e` 加组合锐音符转为 `0x8e`。编码失败时指定非零替代字节会替换整个配对。 |
| ASCII、ISO Latin-1 | 1 | 字节构造函数将每个字节直接映射到同值的代码单元。输出上限分别是 127 和 255。超出时若 `lossByte` 为 0 就停止，否则每个不能编码的代码单元写一个替代字节。 |

[`CFStringGetMaximumSizeForEncoding`](https://developer.apple.com/documentation/corefoundation/cfstringgetmaximumsizeforencoding%28_%3A_%3A%29) 用表中的上限计算容量，不包括外部标记和终止符。本层对负长度、溢出和不支持的编码返回 `kCFNotFound`。空输出指针表示测长，此时忽略容量。已有缓冲区时严格遵守容量。文件路径仍按原始 UTF-8 字节处理，不剥离开头的签名，也不接受含零的字符串。C 字符串和 URL 的 ASCII 输入仍限于 7 位。

[公共用例](../tests/compat/cfstring_bytes.c)在独立层和隔离 Darling m2 上均通过。[文件用例](../tests/compat/cfurl.c)将中文文件名转为外部 UTF-16 再读回，打开 PNG 并核对像素。另用同一份 Mach-O 对照 3,210 组输入，3,138 组结果一致。42 组传入非空指针和零容量时 m2 报告了测长结果，24 组外部 UTF-16 缓冲区不足两字节时 m2 仍写出了标记，本层均返回零且不写入。另 6 组奇数字节的 UTF-16 输入被 m2 截去末字节，本层拒绝创建。见[边界用例](../tests/compat/cfstring_edges.c)。尚未在原生 macOS 上复核。

### 在 CFString 和 CFData 之间转换文本

用 [`CFStringCreateFromExternalRepresentation`](https://developer.apple.com/documentation/corefoundation/cfstringcreatefromexternalrepresentation%28_%3A_%3A_%3A%29) 读取整份 CFData，再用 [`CFStringCreateExternalRepresentation`](https://developer.apple.com/documentation/corefoundation/cfstringcreateexternalrepresentation%28_%3A_%3A_%3A_%3A%29) 把完整字符串编码成只读 CFData。下例将外部 UTF-16 数据转为 UTF-8，保留嵌入的零，不添加终止符。调用者用完结果后调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFDataRef utf16_to_utf8(CFDataRef input)
{
    CFStringRef text = CFStringCreateFromExternalRepresentation(NULL, input, kCFStringEncodingUTF16);
    if (!text)
        return NULL;
    CFDataRef result = CFStringCreateExternalRepresentation(NULL, text, kCFStringEncodingUTF8, 0);
    CFRelease(text);
    return result;
}
```

- 两个接口都采用[上表的外部编码规则](#按字节长度转换字符串)。普通 UTF-16 按标记识别字节序，缺少标记时按大端读。输出时即使字符串为空，也写入两个字节 `FF FE`。指定 UTF-16LE 或 UTF-16BE 时不增删标记。读取 UTF-8 时去掉一个开头的签名，写出时不自动添加。
- 返回的对象独立持有内容，调用者可以释放源对象，也可以继续改写原来的 CFMutableData。读取期间由调用者同步可变数据的访问。零长度数据能解码为空串。含零的文本仍不能用作文件路径。
- `lossByte` 为 0 时，只要一个字符无法编码，整个操作就返回 `NULL`。例如把 `A图` 转成 ASCII 时，传 0 会失败，传 `'?'` 得到 `A?`。需要部分转换时用 `CFStringGetBytes`。无法完整解码、编码不受支持或分配失败也会返回 `NULL`。

[共用测试](../tests/compat/cfstring_external.c)在独立层和隔离 Darling m2 上均通过。[文件用例](../tests/compat/cfurl.c)将中文文件名存入 UTF-16 数据，释放源对象后再读回并核对 PNG 像素。[边界测试](../tests/compat/cfstring_edges.c)和[分配失败测试](../tests/compat/cfdata_alloc.c)覆盖只读性、错误输入与重试。

另用同一份 Mach-O 对照 936 组输入，800 组结果一致。其余 136 组差异如下，尚未在原生 macOS 上复核。

| 输入 | 组数 | 独立层 | 本机 Darling m2 |
|---|---:|---|---|
| 奇数字节的 UTF-16、LE 或 BE | 117 | 拒绝创建 | 忽略尾字节 |
| ASCII 输出指定 `lossByte = 0xff` | 12 | 按代码单元写入指定替代字节 | 部分字符转为近似 ASCII 字符 |
| `A` 加组合锐音符转 ISO Latin-1 | 4 | 按代码单元处理，不合成 | 合成为 `Á` |
| 孤立代理项前有可编码文本，UTF-8 输出指定非零替代字节 | 3 | 拒绝创建 | 仅返回前缀 |

### 用文件 URL 读取图像

Excel 和 PowerPoint 主程序都导入了 [`CGDataProviderCreateWithURL`](https://developer.apple.com/documentation/coregraphics/cgdataprovider/init%28url%3A%29?language=objc)。本层把本地文件 URL 解析为绝对路径，沿用文件名接口的普通文件检查和完整读取逻辑。下例接受一个以零结尾的 UTF-8 路径，例如 `图像 #2.png`。图像用完调用 `CGImageRelease`。

```c
#include <CoreGraphics/CoreGraphics.h>

CGImageRef load_png_path(const char *path)
{
    CFStringRef name = CFStringCreateWithFileSystemRepresentation(NULL, path);
    if (!name)
        return NULL;
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, name, kCFURLPOSIXPathStyle, false);
    CFRelease(name);
    if (!url)
        return NULL;
    CGDataProviderRef source = CGDataProviderCreateWithURL(url);
    CFRelease(url);
    if (!source)
        return NULL;
    CGImageRef image = CGImageCreateWithPNGDataProvider(source, NULL, false,
                                                       kCGRenderingIntentDefault);
    CGDataProviderRelease(source);
    return image;
}
```

- [文件路径](cfurl.c)按 POSIX 字面值输入。也可以用 `CFURLCreateFromFileSystemRepresentation` 直接传字节和长度，末尾无需补零。创建时复制路径，接受末尾的零，拒绝空路径、嵌入的零和无效 UTF-8。不要求文件已经存在。目录标志决定相对路径的解析方式，标为目录的 URL 不可用作图像源。
- 相对路径默认以创建时的工作目录为基准。两个以 `RelativeToBase` 结尾的路径构造函数允许指定基准。基准是目录时在该目录下查找，是文件时从其所在目录查找。绝对路径忽略基准。相对路径解析时按路径分量处理 `.` 和 `..`，无需访问文件系统。用 `CFURLCopyAbsoluteURL` 取得解析后的 URL。用 `CFURLGetBaseURL` 借用原 URL 持有的绝对基准。
- `CFURLCopyFileSystemPath` 返回未拼接基准的路径。用 `CFURLGetFileSystemRepresentation` 写出以零结尾的文件系统字节，第二个参数决定是否解析基准。缓冲区容量包含结尾的零，太小时本层返回假且不写入。打开文件后提供者保存独立快照，调用者可立即释放 URL。
- `CFURLGetString` 借出带转义的 URL 字符串。例如文件名 `a%20 #.png` 对应 `a%2520%20%23.png`。`CFURLCreateWithString` 支持 `file:///tmp/a%20b`、`file:/tmp/a%20b`、`file://localhost/tmp/a%20b` 等已转义的本地 URL，也接受带文件基准的相对引用。路径中的非 ASCII 字节须用百分号转义，解码一次，保留加号。拒绝远程主机、其他协议、查询、片段、无效转义、转义的零和斜线。未实现网络访问、书签、文件引用 URL 或 HFS、Windows 路径。
- `CFURLCopyPath` 返回带转义的原始路径片段，保留前导斜线、目录末尾斜线和相对 URL 的写法。`CFURLCopyScheme` 对本层的本地文件 URL 返回 `file`，相对 URL 沿用其文件基准的方案。`CFURLCreateAbsoluteURLWithBytes` 接受计数的 UTF-8 或 ASCII 字节，带基准时直接返回解析后的绝对文件 URL，不带基准时保留绝对或相对输入。没有方案和基准的引用在编辑后仍不带基准，不能再用作其他相对引用的文件基准。兼容模式在当前本地文件语法中与严格模式相同，网络方案和未转义的非法字符仍不支持。
- `CFStringGetLength` 计算 UTF-16 代码单元数，不能用作 UTF-8 缓冲区容量。用 `CFStringGetMaximumSizeOfFileSystemRepresentation` 取得包含终止符的字节数。`CFStringGetCStringPtr` 返回借用指针，持有字符串期间才有效。文件名字节不做 Unicode 规范化。尚未支持可变字符串或 NSString 桥接。

[Mach-O 测试](../tests/compat/cfurl.c)覆盖中文、补充平面字符、空格、百分号、嵌套基准、错误输入和 PNG 像素。[宿主测试](../tests/compat/cfdata_alloc.c)检查切换工作目录、截断和删除文件、分配失败与重试。同一份 Mach-O 在本机 Darling m2 和独立层对照了 88 组路径、6 个文件 URL 字符串和 3 个文件读取结果，97 组输出一致。尚未在原生 macOS 上复核。

### 修改文件 URL 的路径和扩展名

要找到文档同目录下的图片，先[删除末级路径](https://developer.apple.com/documentation/corefoundation/cfurlcreatecopydeletinglastpathcomponent%28_%3A_%3A%29)，再[追加图片名](https://developer.apple.com/documentation/corefoundation/cfurlcreatecopyappendingpathcomponent%28_%3A_%3A_%3A_%3A%29)。直接给 `/docs/report.docx` 追加 `cover.png` 会得到 `/docs/report.docx/cover.png`。下面的函数会得到 `/docs/cover.png`。返回的 URL 可以交给 `CGDataProviderCreateWithURL`，用完调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFURLRef sibling_url(CFURLRef document, CFStringRef name)
{
    CFURLRef folder = CFURLCreateCopyDeletingLastPathComponent(NULL, document);
    if (!folder)
        return NULL;
    CFURLRef file = CFURLCreateCopyAppendingPathComponent(NULL, folder, name, 0);
    CFRelease(folder);
    return file;
}
```

- 追加时传入未转义的 UTF-8 名称。已有 URL 的写法和转义保持不变。传入的 `%20` 表示三个文件名字符，URL 中写成 `%2520`。斜线可分隔多级路径。最后一个参数非零时追加目录标记 `/`。删除单级相对路径得到 `./`，再删除一级得到 `../`，两者都保留原基准。根路径的末级名称是 `/`，删除时按本机 Darling m2 的结果保留 `/../`。
- [`CFURLCopyLastPathComponent`](https://developer.apple.com/documentation/corefoundation/cfurlcopylastpathcomponent%28_%3A%29) 返回解码后的末级名称。[`CFURLCopyPathExtension`](https://developer.apple.com/documentation/corefoundation/cfurlcopypathextension%28_%3A%29) 取该名称最后一个点之后的内容。没有点返回 `NULL`，末尾是点返回空字符串。本层对 `.hidden` 返回 `hidden`。返回的字符串用完后需调用 `CFRelease`，包括空字符串。
- [追加扩展名](https://developer.apple.com/documentation/corefoundation/cfurlcreatecopyappendingpathextension%28_%3A_%3A_%3A%29)自动添加一个点，目录的扩展名放在末尾斜线之前。[删除扩展名](https://developer.apple.com/documentation/corefoundation/cfurlcreatecopydeletingpathextension%28_%3A_%3A%29)只去掉 URL 末级中最后一个字面点及其后缀。例如 `a.tar.gz` 变成 `a.tar`，`a%2Eb` 的扩展名读作 `b`，删除时保留原来的 `a%2Eb`。所有修改都返回独立持有的结果，原 URL 不变。
- 本层拒绝含斜线的扩展名，以及删除扩展名后会变成空路径或根引用的单级相对点文件。路径构造函数允许 `a:b` 这样的相对文件名，编辑时保留文件基准。将它的原字符串传回 `CFURLCreateWithString` 会触发协议检查。需要序列化后再解析时，可先调用 `CFURLCopyAbsoluteURL`。

[路径用例](../tests/compat/cfurl_components.c)在独立层与本机 Darling m2 上都通过，覆盖路径、方案、计数的 UTF-8 和 ASCII 输入，以及无基准引用的扩展名修改。非法输入由独立层另测。m2 接受了标为 ASCII 的中文 UTF-8 字节，独立层拒绝。[图像用例](../tests/compat/cfurl.c)从同目录的文件 URL 构造图片名、更换扩展名，再检查 PNG 像素。[宿主测试](../tests/compat/cfdata_alloc.c)逐次模拟内存分配失败。另用同一 Mach-O 对照 1,169 组输出，1,123 组完全相同。其余 46 组涉及上述扩展名限制、首段冒号和 `a/.` 的父目录写法。

第二批专测 165 个边界输入，其中 120 个输入的全部操作结果一致。本层拒绝了 4 个带网络主机或转义斜线的输入。另有 41 个输入的结果有差异，涉及点目录、连续斜线、冒号、未转义分号以及删除后为空的路径。尚未在原生 macOS 上复核。

### 用 CFDate 计算时间差

[CFDate](cfdate.c) 保存一个不可变的时间点。`CFAbsoluteTime` 和 `CFTimeInterval` 都是以秒为单位的 `double`。前者从 **2001-01-01 00:00:00 UTC** 起算，负值表示更早的时间。把 Unix 时间戳转换成日期时要减去纪元差，反向转换时加回。下例返回的对象用完后调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFDateRef date_from_unix_seconds(double seconds)
{
    return CFDateCreate(NULL, seconds - kCFAbsoluteTimeIntervalSince1970);
}
```

- `kCFAbsoluteTimeIntervalSince1970` 为 978307200 秒，`kCFAbsoluteTimeIntervalSince1904` 为 3061152000 秒。`CFAbsoluteTimeGetCurrent()` 读取系统实时时钟，不依赖本地时区。系统校时可能使结果倒退，不要用它测量耗时。
- `CFDateGetAbsoluteTime(date)` 返回创建时的秒数。`CFDateGetTimeIntervalSinceDate(a, b)` 返回 **a 减 b** 的秒数，保留小数。`CFDateCompare(a, b, NULL)` 在 a 更早时返回 `kCFCompareLessThan`。公历转换、日期格式化和 NSDate 桥接尚未实现。
- 默认字典键按时间点比较，正负零相等。同一秒内不同时间点可能具有相同哈希，仍可分别查找。不要用 NaN 作为日期：本机 Darling m2 与独立层的 `CFDateCompare` 遇到 NaN 时都返回 0，但 `CFEqual` 不认为两个不同的 NaN 日期对象相等。

[共用来宾](../tests/compat/cfdate.c)在独立层和隔离 Darling m2 上均通过。另用相同 Mach-O 对照 576 个有序对和 20,480 组双精度输入，读回值、时间差、比较、哈希和字典查询结果一致。[边界测试](../tests/compat/cfdate_edges.c)覆盖错误句柄及极端值，[宿主测试](../tests/compat/cfdata_alloc.c)模拟纪元前后、纳秒精度、时钟与分配失败。未在原生 macOS 验证。

### 用 CFTimeZone 查询时区和夏令时

[CFTimeZone](cftimezone.c) 按给定的绝对时间查询当地与 UTC 相差的秒数，东正西负。`CFTimeZoneGetSecondsFromGMT` 已经包含夏令时，不要再加一次。下面的函数在纽约 2024 年 3 月 10 日 07:00 UTC 前一秒返回 −18000，在切换时刻返回 −14400。

```c
#include <CoreFoundation/CoreFoundation.h>

Boolean new_york_offset(CFAbsoluteTime time, CFTimeInterval *seconds)
{
    CFStringRef name = CFStringCreateWithCString(NULL, "America/New_York", kCFStringEncodingASCII);
    if (!name)
        return 0;
    CFTimeZoneRef zone = CFTimeZoneCreateWithName(NULL, name, 0);
    CFRelease(name);
    if (!zone)
        return 0;
    *seconds = CFTimeZoneGetSecondsFromGMT(zone, time);
    CFRelease(zone);
    return 1;
}
```

- `CFTimeZoneCopySystem()` 首次成功时缓存时区，优先使用 `TZ`，未设置时查询 ICU。无法识别时尝试从 Linux 的 `/etc/localtime` 链接取得区域名，最后回退到 GMT。本层没有默认时区设置接口，`CFTimeZoneCopyDefault()` 返回同一时区。每次 Create 或 Copy 都需释放，`CFTimeZoneGetName` 返回借用的字符串。字典键按名称比较，不按某一天的偏移比较。
- `CFTimeZoneCreateWithTimeIntervalFromGMT` 的输入为 ±18 小时以内的秒数，按最近的分钟取整，半分钟远离零。零偏移名称为 `GMT`，其余如 `GMT+0545`。不随日期变化。按名称创建时，m2 的数字格式为 `GMT±HH` 或 `GMT±HHMM`，最大 14:59。
- 命名时区用宿主 ICU 的规则，不改变进程时区。`CFTimeZoneIsDaylightSavingTime` 判断指定时刻是否处于夏令时，`CFTimeZoneGetDaylightSavingTimeOffset` 返回夏令时分量，可能不是一小时。`CFTimeZoneGetNextDaylightSavingTimeTransition` 返回严格晚于输入的下一次偏移切换的绝对时间，没有则返回 0。切换也可能来自标准时区调整。
- 建议用完整区域名。`tryAbbrev` 为真时，`PST` 和 `PDT` 都映射到 `America/Los_Angeles`。m2 可能复用之前用其他选项查到的结果，本层不依赖创建顺序。ICU 与 m2 的历史规则、2038 年后的预测和夏令时标记可能不同。例如都柏林冬季总偏移相同，m2 报夏令时 −3600 秒，ICU 78.3 报 0。未实现时区变更通知、自定义数据或 NSTimeZone 桥接。

[共用来宾](../tests/compat/cftimezone.c)在独立层和隔离 Darling m2 上均通过。另用同一份 Mach-O 对照 1970 至 2036 年纽约、伦敦、豪勋爵岛、上海、加德满都、UTC、奥克兰和东京每月 15 日的 6,432 组结果，总偏移、夏令时、下一次切换均一致。另有[边界测试](../tests/compat/cftimezone_edges.c)和[分配失败及并发测试](../tests/compat/cfdata_alloc.c)。未在原生 macOS 验证。

### 用 CFUUID 查找字典条目

[CFUUID](cfuuid.c) 可以作为使用 `kCFTypeDictionaryKeyCallBacks` 的字典键。下例用 16 个字节查找对应的值，不需要先拼接字符串。返回值是借用引用，修改或释放字典前要自行持有它。

```c
#include <CoreFoundation/CoreFoundation.h>

CFTypeRef find_by_uuid(CFDictionaryRef entries, CFUUIDBytes bytes)
{
    CFUUIDRef key = CFUUIDCreateFromUUIDBytes(NULL, bytes);
    if (!key)
        return NULL;
    CFTypeRef value = CFDictionaryGetValue(entries, key);
    CFRelease(key);
    return value;
}
```

- `CFUUIDBytes` 的 `byte0` 至 `byte15` 按文本中的字节顺序排列。创建和 `CFUUIDGetUUIDBytes` 都按值传递，不对前几个字段做大小端转换。`CFUUIDCreateString` 输出大写十六进制，分组为 8-4-4-4-12。`CFUUIDCreate` 从 Linux `getrandom` 读取随机字节并设置版本 4 和变体位，读取失败返回 `NULL`。
- `CFUUIDCreateFromString` **不能用来校验格式**。按本机 Darling m2 的行为，空串返回 `NULL`。其他输入只读前 100 个 UTF-16 代码单元，从首个十六进制字符开始，不区分大小写，固定跳过四个分隔位置。缺失或无效的字符对按零字节处理。多个错误输入可能变成同一个键。
- 同值的存活对象共用一个地址，每次 `Create` 取得的引用仍须释放。`CFUUIDGetConstantUUIDWithBytes` 返回进程内长期有效的借用引用，不要释放。若先创建了普通对象，再请求同值常量，本层额外持有一次，避免原引用释放后常量失效；m2 此时未增加引用计数。

[公共用例](../tests/compat/cfuuid.c)在独立层和隔离 Darling m2 上均通过。同一份 Mach-O 对照的 9,657 组字符串结果一致。另有[句柄与寿命测试](../tests/compat/cfuuid_edges.c)和[宿主测试](../tests/compat/cfdata_alloc.c)，覆盖分配失败、随机源短读、中断及多线程释放与重建。未在原生 macOS 验证。

### 在字典中保存布尔值和数字

[CFBoolean 和 CFNumber](cfnumber.c)可以一起放入数组和字典。下例用布尔值表示是否启用缩放，用整数表示缩放百分比。调用者用完返回的字典后调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFDictionaryRef zoom_settings(Boolean enabled, SInt32 percent)
{
    CFStringRef flag = CFStringCreateWithCharacters(NULL, u"Enabled", 7);
    CFStringRef scale = CFStringCreateWithCharacters(NULL, u"Percent", 7);
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberSInt32Type, &percent);
    CFDictionaryRef settings = NULL;
    if (flag && scale && number) {
        const void *keys[] = {flag, scale};
        const void *values[] = {enabled ? kCFBooleanTrue : kCFBooleanFalse, number};
        settings = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                      &kCFTypeDictionaryValueCallBacks);
    }
    if (flag) CFRelease(flag);
    if (scale) CFRelease(scale);
    if (number) CFRelease(number);
    return settings;
}
```

- `kCFBooleanTrue` 和 `kCFBooleanFalse` 在进程内始终有效。用 `CFBooleanGetValue` 读取。它们与数字 1 和 0 分属不同类型，作为默认字典键时也彼此独立。处理未知值时先用 `CFGetTypeID` 与 `CFBooleanGetTypeID` 或 `CFNumberGetTypeID` 比较。
- `CFNumberCreate` 按[指定类型](https://developer.apple.com/documentation/corefoundation/cfnumbertype)的宽度复制输入。支持 16 个类型编号，包括有符号 8、16、32、64 位整数和单、双精度浮点数。在本层的 x86_64 ABI 下，`long`、`long long`、`CFIndex` 和 `NSInteger` 是 64 位整数，`CGFloat` 是双精度浮点数。
- `CFNumberGetType` 返回规范化后的存储类型。`CFNumberGetByteSize` 返回该类型的字节数，`CFNumberIsFloatType` 判断是否为浮点数。默认和系统分配器共享整数 −1 至 12 的 32 位对象。NaN 和正负无穷使用双精度常量。即使返回了共享对象，也要释放每次创建取得的引用。尚未实现 NSNumber 桥接。
- [读取](https://developer.apple.com/documentation/corefoundation/cfnumbergetvalue%28_%3A_%3A_%3A%29?language=objc)时按**请求的类型**准备缓冲区。发生精度损失时仍会写入近似结果，调用者应检查返回值。本层也允许传 `NULL` 只检查转换结果。类型编号或对象无效时返回假，缓冲区不变。

| 输入 | 目标 | 写入结果 | 返回值 |
|---|---|---|---|
| 整数 255 | SInt8 | `0xff` | 真，沿用 m2 对无符号字节和短整数的兼容行为 |
| 双精度 255 | SInt8 | `0xff` | 假，超出有符号范围 |
| 单精度 −12.75 | SInt32 | −12 | 假，向零截断 |
| 整数 16,777,217 | Float32 | 16,777,216 | 假，丢失最低位 |

[数值比较](https://developer.apple.com/library/archive/documentation/CoreFoundation/Conceptual/CFPropertyLists/Articles/Numbers.html)保留 64 位整数的全部有效位。`CFNumberCompare`、`CFEqual` 和 `CFHash` 允许等值的整数与浮点数互相查找。整数零等于正零。负零小于 NaN，NaN 小于正零，各个 NaN 彼此相等。不要通过先转成 `double` 来判定两个大整数相等。

[共用来宾](../tests/compat/cfnumber.c)在独立层和隔离 Darling m2 上都通过。另用同一份 Mach-O 对照 131,216 组输入，每组读出 16 种类型，2,099,456 次转换的返回值和缓冲区字节全部相同。6,889 对数值的相等结果一致，其中 128 对排序不同，涉及负整数与 −0.5 或 NaN。本层将负整数排在这两个值之前，m2 的顺序相反。[边界用例](../tests/compat/cfnumber_edges.c)检查混合类型键、特殊值、未对齐缓冲区和非法输入。尚未在原生 macOS 上验证。

### 用 CFArray 管理文件 URL

[CFArray](cfarray.c) 可以保存来自不同目录的文件 URL。下例按输入顺序保存两个 URL。创建成功后可以释放这两个 URL 的原引用，再用 `CFArrayGetValueAtIndex` 取出借用的 URL 交给 `CGDataProviderCreateWithURL`。用完数组调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFArrayRef image_sources(CFURLRef first, CFURLRef second)
{
    const void *items[] = {first, second};
    return CFArrayCreate(NULL, items, 2, &kCFTypeArrayCallBacks);
}
```

- [默认对象回调](https://developer.apple.com/documentation/corefoundation/kcftypearraycallbacks)按每个位置持有一次对象，替换时先持有新值，再释放旧值。回调表为 `NULL` 时只保存指针，按地址比较，调用者管理元素寿命。自定义回调表使用版本 0，创建时复制。实际存储的是 `retain` 回调返回的指针。
- `CFArrayCreateMutable` 创建空数组。`CFArrayCreateCopy` 和 `CFArrayCreateMutableCopy` 复制元素顺序并沿用源回调，分别返回只读和可写数组。与本机 Darling m2 的实测行为一致，本层将初始容量作为提示，允许继续增长。`CFArraySetValueAtIndex` 在下标等于长度时追加。可以插入、删除、清空，或用 `CFArrayAppendArray` 追加另一数组或自身的指定区间。
- 区间使用 `CFRangeMake(起点, 数量)`。`CFArrayGetValues` 复制借用指针。`CFArrayGetFirstIndexOfValue` 找不到时返回 `kCFNotFound`。`CFArraySortValues` 只排序给定区间，比较器收到的是元素本身。[二分查找](https://developer.apple.com/documentation/corefoundation/cfarraybsearchvalues%28_%3A_%3A_%3A_%3A_%3A%29)要求该区间已按同一比较器排序，本层返回第一个匹配位置或插入位置，下标从整个数组起点算。
- [CFEqual](cf_type.c) 按内容比较数字、日期、时区、字符串、字节、数组、字典、颜色、颜色空间和路径。文件 URL 按原字符串与基准比较。其余已登记对象按身份比较。`CFCopyDescription` 提供调试文本，数组会调用元素描述回调。输出格式不保证与 macOS 一致。循环引用须由调用者主动断开。尚未支持 NSArray 桥接。
- 运行回调时临时持有涉及的数组，不持登记表锁。可以读取数组，本层忽略回调中对正在操作的数组的修改。调用者负责同步可变数组的跨线程访问。空元素、越界和分配失败不会导致部分写入。回调自己产生的外部副作用无法回滚。

[数组来宾](../tests/compat/cfarray.c)在独立层与隔离 Darling m2 上运行同一份 Mach-O，均通过复制、元素寿命、排序、二分查找和自定义回调检查。[边界测试](../tests/compat/cfarray_edges.c)覆盖自追加、回调重入、类型比较和非法输入。[文件测试](../tests/compat/cfurl.c)从数组取出 URL 后解码 PNG 并逐字节检查像素。[宿主测试](../tests/compat/cfdata_alloc.c)模拟创建、扩容、排序和描述生成时的内存分配失败。尚未在原生 macOS 上复核。

### 用 CFDictionary 按文件名查找 URL

[字典](cfdictionary.c)可以用文件名作键，保存文件 URL。下面的函数用调用者提供的名称查询。即使它和 URL 的末级名称来自两次独立的字符串构造，只要 UTF-16 内容相同就能命中。返回的 URL 已单独持有，调用者用完后调用 `CFRelease`。

```c
#include <CoreFoundation/CoreFoundation.h>

CFURLRef copy_named_url(CFURLRef file, CFStringRef name)
{
    CFStringRef leaf = CFURLCopyLastPathComponent(file);
    if (!leaf)
        return NULL;
    CFMutableDictionaryRef files = CFDictionaryCreateMutable(NULL, 0, &kCFCopyStringDictionaryKeyCallBacks,
                                                             &kCFTypeDictionaryValueCallBacks);
    if (!files) {
        CFRelease(leaf);
        return NULL;
    }
    CFDictionarySetValue(files, leaf, file);
    CFRelease(leaf);
    CFURLRef found = CFDictionaryGetValue(files, name);
    if (found)
        CFRetain(found);
    CFRelease(files);
    return found;
}
```

| 操作 | 键不存在 | 已有相等的键 |
|---|---|---|
| `CFDictionaryAddValue` | 插入 | 保留原有键值对 |
| `CFDictionaryReplaceValue` | 不变 | 替换 |
| `CFDictionarySetValue` | 插入 | 替换 |
| `CFDictionaryRemoveValue` | 不变 | 移除 |

- [创建只读字典](https://developer.apple.com/documentation/corefoundation/cfdictionarycreate%28_%3A_%3A_%3A_%3A_%3A_%3A%29)时传入等长的键数组和值数组。本层按本机 Darling m2 的行为保留重复键的第一对。可变字典的容量是提示，允许继续增长。两个复制函数均沿用原有回调，分别返回只读和可写的独立字典。
- 键和值分别指定版本 0 的回调表，创建时复制。`kCFTypeDictionaryKeyCallBacks` 与 `kCFTypeDictionaryValueCallBacks` 持有对象并按 `CFEqual` 比较。`kCFCopyStringDictionaryKeyCallBacks` 复制字符串键。替换时本层与 m2 都先持有新值和新键，再释放旧值和旧键。即使键相等，实际保存的键指针也可能变化。[Apple 对设置操作的说明](https://developer.apple.com/documentation/corefoundation/cfdictionarysetvalue%28_%3A_%3A_%3A%29)只保证已有键对应的值会更新。请勿依赖替换后键的指针身份。
- 回调表为 `NULL` 的一侧只保存原指针，按地址比较，调用者管理寿命。此时可保存空指针。`CFDictionaryGetValueIfPresent` 找到时返回真，可选的输出指针接收借用值，未找到时不改输出。仅用 `CFDictionaryGetValue` 返回的 `NULL` 无法区分两种情况。默认对象回调不接受空指针。
- `CFDictionaryGetKeysAndValues` 按对应位置写出借用指针。每个非空输出数组须至少有 `CFDictionaryGetCount` 个位置。`CFDictionaryApplyFunction` 遍历每个键值对。两者都不保证顺序。要在修改或释放字典后继续使用对象，须先单独持有它。
- [哈希](https://developer.apple.com/documentation/corefoundation/cfhash%28_%3A%29)与[内容相等](cf_type.c)一致。同值对象有相同哈希，碰撞时仍要比较键。数组和字典按元素数量散列，以支持循环引用和自定义相等回调。比较两个字典要求键和值的相等回调分别一致，忽略插入顺序。自定义键的持有回调应返回等价的键，相等的键须有相同的哈希。只提供相等回调时，本层在同一组中逐个比较。键在字典中的相等性和哈希须保持稳定。
- 回调期间临时持有相关字典，允许读取，忽略对操作中字典的嵌套修改。分配失败或持有回调返回 `NULL` 时，创建或复制返回 `NULL`，单次修改保留原内容。回调的外部副作用无法回滚。调用者负责同步可变字典，主动断开循环引用。未实现 NSDictionary 桥接。

[共用来宾](../tests/compat/cfdictionary.c)在独立层和隔离 Darling m2 均通过。另用相同 Mach-O 对照 13 组引用和查询结果，以及 8,192 次混合操作后的计数、查询和键值配对摘要，两边输出一致。[边界测试](../tests/compat/cfdictionary_edges.c)覆盖静态与堆对象、循环引用、回调重入和错误输入。[宿主测试](../tests/compat/cfdata_alloc.c)逐次模拟分配失败和重试。[文件用例](../tests/compat/cfurl.c)用中文文件名查找 URL，释放字典后再打开 PNG 并核对像素。尚未在原生 macOS 上复核。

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

### 用字典保存和还原矩形

[矩形字典](cggeometry_dict.c)用 `X`、`Y`、`Width` 和 `Height` 四个区分大小写的字符串键保存 CFNumber。用 [`CGRectCreateDictionaryRepresentation`](https://developer.apple.com/documentation/coregraphics/cgrectcreatedictionaryrepresentation%28_%3A%29?language=objc) 创建只读字典，不改变原点或宽高的符号。下例从字典读取裁图区域，返回的子图用完后调用 `CGImageRelease`。

```c
#include <CoreGraphics/CoreGraphics.h>

CGImageRef crop_from_settings(CGImageRef image, CFDictionaryRef settings)
{
    CGRect region;
    if (!CGRectMakeWithDictionaryRepresentation(settings, &region))
        return NULL;
    return CGImageCreateWithImageInRect(image, region);
}
```

[还原矩形](https://developer.apple.com/documentation/coregraphics/cgrectmakewithdictionaryrepresentation%28_%3A_%3A%29?language=objc)要求四个值都能精确转为 `CGFloat`，允许额外字段。缺少字段、类型不符、转换有损或分配失败时，本层返回假并保留整个输出矩形。m2 在末项错误时可能已经写入前面的分量。还原不检查区域是否适合绘制或裁图，后续操作各自检查范围。

[共用来宾](../tests/compat/cggeometry_dict.c)在独立层和隔离 Darling m2 上均通过，覆盖负尺寸、复制、以整数替换坐标和布尔值误用。[几何测试](../tests/compat/cggeometry.c)检查失败输出与回调中释放外部引用，[裁图测试](../tests/compat/cgimage_crop.c)核对还原后的实际像素，[宿主测试](../tests/compat/cfdata_alloc.c)验证分配失败和重试。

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

[Core Graphics 实现](coregraphics.c) 接受未压缩的 8 位四通道 RGB 位图。可用设备 RGB、通用 RGB 或 sRGB 创建图像。灰度颜色可用于绘图，灰度 PNG 解码时展开为 RGB。尚未实现 ICC 颜色管理、原生灰度像素格式和图像掩码。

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

Darling 补丁 `0010` 保留框架声明，通过 CMake 将本仓库的 `compat/vimage.c` 编入 vImage。默认布局为 `upstream/darling` 和 `compat`，其他布局请在配置 Darling 时传入 `-DMSOFFICE_COMPAT_DIR=/absolute/path/to/compat`。构建期间需要保留该目录及其中的[内部辅助函数](vimage_internal.h)和头文件。Darling 继续使用自己的 Core Foundation、Core Graphics、转换器和 CoreVideo 路径。`compat/cf_object.c`、`compat/cf_type.c`、`compat/cfnumber.c`、`compat/cfuuid.c`、`compat/cfdate.c`、`compat/cfarray.c`、`compat/cfdictionary.c`、`compat/cfdata.c`、`compat/cfstring.c`、`compat/cfstring_find.c`、`compat/cfurl.c`、`compat/coregraphics.c`、`compat/cgpng.c`、`compat/cgcolor.c`、`compat/cggradient.c`、`compat/cggeometry.c`、`compat/cggeometry_dict.c`、`compat/cgaffine.c`、`compat/cgcontext.c`、`compat/cgcontext_path.c`、`compat/cgpath.c`、`compat/cgpath_stroke.c`、`compat/cgcontext_clip.c`、`compat/cgbitmap.c` 和 `compat/vimage_converter.c` 只编入独立运行器。两条路径的对象不能互换。

补丁还移除了 `vImageLegacy.c` 中的通道置换占位函数、旧盒式卷积和双线性缩放，保留同文件中的普通卷积等其他操作。已经应用旧版补丁的源码树仍可能含有旧实现。更新时应在干净的上游基线上回放新补丁，避免同时编入两份实现。独立测试不会修改任何既有安装或 Office 前缀。
