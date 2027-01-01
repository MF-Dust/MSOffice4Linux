# tools/ 工具集说明

本目录包含 MSOffice4Linux 的静态依赖分析、运行时裁剪、崩溃符号化、桌面启动与 X11 辅助脚本。

## 工具一览

| 工具 | 用途 | 常用命令 |
|---|---|---|
| `macho_scan.py` | 纯标准库 Mach-O 静态依赖、导入/导出符号与闭包分析（schema v2） | `python3 tools/macho_scan.py "<App>.app" --arch x86_64 --darling-root opt/darling-m2/libexec/darling --json out.json --tsv out.tsv --tsv-libraries libs.tsv` |
| `compat_imports.py` | 统计系统库导入并与[独立兼容层](../compat/README.md)的导出表对照 | `python3 tools/compat_imports.py --library Accelerate "<App>.app"` |
| `compat_preflight.py` | 独立预检证据格式校验、比较、D5 历史 JSON 转换与静态绑定差异分析（纯标准库） | `python3 tools/compat_preflight.py check-schema preflight.json`；`compare a.json b.json`；`from-d5`；`delta --after-exports exp.tsv --out-md out.md` |
| `ooxml_check.py` | 自建 OOXML `.docx`/`.xlsx`/`.pptx` 四项结构校验与语义摘要（只读、不修改源文件，纯标准库） | `python3 tools/ooxml_check.py sample.docx --expect-type docx` |
| `compat_case_track.py` | 全量回归日志 PASS 用例集合、重复名、退出码、最终标记与基线逐项追踪核对 | `python3 tools/compat_case_track.py check full.log --rc-file full.rc --baseline d8-cases.txt --strict-order` |
| `prune_runtime.py` | 审计并基于 Btrfs reflink 生成精简运行层 `opt/darling-slim` | [使用三应用扫描结果生成精简运行时](#生成精简运行时) |
| `run_office_desktop.sh` | 在宿主 KDE Plasma（X11/XWayland）桌面启动 Word/Excel/PowerPoint，透传 DISPLAY/locale/XIM | `tools/run_office_desktop.sh word [--slim] [--prefix dprefix-m7] [--dry-run] [-- <doc>]` |
| `open_running.m` | 来宾程序，向运行中的应用发送文档请求 | [通过启动器使用和单独构建](#powerpoint-已运行时打开本地文档) |
| `m3_symbolize.py` | 离线符号化 `libm3crash.dylib` 产出的 guest 崩溃报告（DWARF + Office 基址偏移） | `python3 tools/m3_symbolize.py logs/crash.log` |
| `m2_diff.py` | 对比 M1 基线与当前 `macho_scan` 报告，刷新 `reports/m2/M2-SYMBOL-DIFF.tsv` | `python3 tools/m2_diff.py --m1-dir logs/m1 --m2-dir logs/m5/full --tsv reports/m2/M2-SYMBOL-DIFF.tsv` |
| `m2_jsc_verify.py` | 校验已安装 `JavaScriptCore.framework` 导出符号完整性 | `python3 tools/m2_jsc_verify.py --root opt/darling-m2/libexec/darling --json logs/jsc-verify.json` |
| `apply_patches.sh` | 校验或按序应用 `patches/` 中全部补丁至 Darling 源码树 | `tools/apply_patches.sh upstream/darling [--check]` |
| `x11_list_windows.py` | 轻量枚举 X11 顶层窗口及单进程轮询等待（无 `xwininfo`/`xdotool` 依赖） | `python3 tools/x11_list_windows.py :98 [--wait-mapped 20 --regex ... --pid ...] [--wait-clear 1.5]` |

## 生成精简运行时

在仓库根目录运行。下例使用本机的运行时镜像记录和三应用的扫描结果。先确认这些输入文件存在，缺失的输入会被跳过。扫描结果若已压缩，可传对应的 `.tsv.zst` 文件。

```bash
python3 tools/prune_runtime.py --source opt/darling-m2 --output opt/darling-slim \
  --runtime-log logs/m6/word-webview-crash.log \
  --scan-tsv logs/m5/full/20-scan-word-libs.tsv \
  --scan-tsv logs/m5/full/21-scan-excel-libs.tsv \
  --scan-tsv logs/m5/full/22-scan-powerpoint-libs.tsv \
  --manifest logs/slim-manifest.json
```

默认只审计并写清单。加 `--apply` 会删除并重建输出目录。更新已有安装前，先关闭使用它的 Darling 容器，或指定全新的 `--output` 目录做对照。

裁剪时要保留 `com.apple.diskarbitrationd.plist` 及其指定的 `/usr/libexec/diskarbitrationd`。缺少该服务时，DiskArbitration 无法通过 `DADiskCreateFromVolumePath` 查询根卷，在旧 slim 上可复现 PowerPoint 首窗前退出 139。WebKit 的独立辅助程序 `/usr/libexec/darling-webview-gtk` 也需要保留。只看应用加载的动态库会漏掉这些进程。

Darling 在来宾中用 `/dev` 和 `/usr/share/zoneinfo` 两条符号链接访问宿主的设备和时区数据。两条链接分别指向 `/Volumes/SystemRoot/dev` 和 `/Volumes/SystemRoot/usr/share/zoneinfo`，在宿主上可用 `readlink` 核对目标。旧版 slim 漏掉这两条链接时，来宾无法向 `/dev/null` 重定向，指定 `TZ=America/New_York` 时也可能显示 UTC。

`tests/test_prune_runtime.sh` 用小型样例验证裁剪规则。`tests/run_tests.sh --full` 还会在已安装的 slim 内查询根卷、读写 `/dev/null`、核对纽约冬夏两季的 UTC 偏移量、运行 Word 冒烟并检查无文档启动的 PowerPoint 窗口。

## 找回已关闭最后一个窗口的应用

PowerPoint 在没有文档时取消位置页或文件选择器，会关闭引导窗，进程仍在运行。若顶部菜单栏还在，可以点 `File → Open…` 回到位置页。菜单栏消失时，按原来的前缀和运行时选用下面一条命令。默认前缀为 `dprefix-m7`。

```bash
tools/run_office_desktop.sh ppt --reopen </dev/null
# 初次启动时指定了 --prefix 的情况
tools/run_office_desktop.sh ppt --prefix "$prefix" --reopen </dev/null
```

启动器调用来宾 `/usr/bin/open` 打开应用包。Launch Services 会向已运行的实例发送重开事件，由应用决定显示什么。找不到实例时会尝试启动应用。命令返回的是请求状态，窗口可能稍后才出现。若 KWin 保持其他窗口的焦点，可从任务栏切回 PowerPoint。

在 m2 的 KWin/XWayland 测试中，两种取消之后都能重新进入原位置页，再点 `On my Mac` 打开本地文件。更新后的 slim 已验证无实例时执行 `tools/run_office_desktop.sh ppt --slim --reopen </dev/null` 可显示引导窗。Word 和 Excel 也可用该参数，具体窗口行为取决于应用。

`--reopen` 可与 `--dry-run` 合用。它只接受应用请求，不能同时指定文档、`--kill` 或 `--capture-crash`。已运行进程沿用启动时的语言和输入法设置。

### PowerPoint 已运行时打开本地文档

取消文件选择器后，可以直接把一个文档发给原进程。沿用首次启动的运行时和前缀。已有宿主文件可以用相对或绝对路径，来宾文件请传来宾内的绝对路径。

```bash
tools/run_office_desktop.sh ppt --open-running -- './演示 #1.pptx' </dev/null
# 首次启动使用了 slim 和自定义前缀时
tools/run_office_desktop.sh ppt --slim --prefix "$prefix" --open-running -- /path/to/slides.pptx </dev/null
```

`--open-running` 只向前缀内唯一匹配应用包的运行实例发送请求。零个或多个匹配、文件不存在或不可读时会报错。它与 `--reopen`、`--kill`、`--capture-crash` 互斥。成功时打印来宾 PID，表示请求已发送。编辑器可能稍后才出现，KWin 保持其他应用焦点时可从任务栏切回。

发送程序由 `tests/run_tests.sh --fast` 构建。若缺少 `tests/build/open_running`，也可在仓库根目录单独构建。两套运行时共用这份通过 m2 链接的来宾程序。

```bash
mkdir -p tests/build
DARLING_SRC="$PWD/upstream/darling" DARLING_BUILD="$PWD/build-m2" \
DARLING_ROOT="$PWD/opt/darling-m2/libexec/darling" \
PATH="$PWD/opt/darling-m2/bin:$PWD/upstream/third-party/bin:$PATH" \
    upstream/darling-skills/darling-guest-testing/scripts/guest-cc.sh \
    -o "$PWD/tests/build/open_running" tools/open_running.m \
    -framework AppKit -framework Foundation -framework CoreServices -Wl,-sdk_version,10.15
```

在本机 Darling 上，来宾 `open -a` 发送的 `typeFileURL` 在 PowerPoint 的事件处理期间经 `stringValue` 读取时返回空值。[发送程序](open_running.m) 将同一个文件 URL 作为 UTF-8 文本放入打开文档事件。在隔离 KWin/XWayland 的 m2 和 slim 下，取消文件选择器后均在原进程显示了样例幻灯片。这是启动器提供的兼容选项，来宾 `open -a` 的行为未变。

要手动选择文件，可用 `--reopen` 回到位置页，再点 `On my Mac`。要启动新进程，可用 `tools/run_office_desktop.sh ppt -- /path/to/slides.pptx`。

Word 也支持 `--open-running`。在 m2 和 slim 的 Xvfb 测试中，Word 均从模板库在原进程打开了样例正文。

### Excel 已运行时打开工作簿

如果 Excel 启动时询问是否打开上次保存的版本，请先按需要处理恢复提示。可选项是 `Open` 和 `Cancel`。测试只在临时前缀中选择了 `Cancel`，随后出现 Excel 模板库。启动器不会自动选择恢复选项。

**请等恢复提示关闭后再发送工作簿。** 在 m2 和 slim 上，提示仍显示时执行 `--open-running` 都返回了成功。5 秒后点击 `Cancel`，再等 25 秒，Excel 仍停在模板库。如果已提前发送，请先确认工作簿没有打开。在模板库中重新发送一次，两套运行时都在原进程打开了样例。

在隔离副本里，Excel 在启动时用自己的处理器替换了 AppKit 默认的 `odoc` 处理器。恢复提示出现在 `NSApplicationDidFinishLaunchingNotification` 分发期间。两种发送时机下，事件里的 UTF-8 URL 字节都与样例一致，Excel 的处理器都在主线程收到事件。恢复提示仍显示时，处理器返回前未观察到 `AEGetParamDesc`、`AEGetParamPtr` 或列表项读取。模板库可操作后，处理器通过 `AEGetParamDesc` 和 `AEGetNthDesc` 读取文档，`stringValue` 返回样例 URL，随后文档控制器收到打开请求。两次 Apple Event 分发都返回 0。提前返回的原因尚未确定。

确认 Excel 已经可以操作后，用[同一个发送程序](#powerpoint-已运行时打开本地文档)发送工作簿。沿用首次启动的运行时和前缀，在另一个终端按实际路径选用一条命令。

```bash
# m2，默认前缀，宿主文件
tools/run_office_desktop.sh excel --open-running -- './表格 #1.xlsx' </dev/null
# slim，自定义前缀，来宾文件
tools/run_office_desktop.sh excel --slim --prefix "$prefix" --open-running -- /Users/mf/GridTest.xlsx </dev/null
```

在 Xvfb 下，m2 和 slim 均从模板库在原进程打开了宿主和来宾文件。复测时可复制 `samples/m5/sample.xlsx` 并改名，核对工作簿标题、A1 的 `Hello M4`、B1 的 `42` 和 A2 的 `DarlingOffice`。标题可能先于内容出现。`tests/run_tests.sh --fast` 的 Excel 冒烟只检查启动窗口，出现恢复提示也能通过。

在 m2 和 slim 的隔离对照中，从命令行传入样例和从模板库发送样例，都观察到 AppKit 基类的完成回调收到 `NSCocoaErrorDomain/3072`（`NSUserCancelledError`）。回调前控制器已经登记了同一 URL 的文档，两种方式都显示了内容正确的工作簿。`--fast` 另用独立的 `NSDocument` 程序检查正常打开、复用已有文档、传递读取器的取消错误和报告文件不存在。[独立测试源码](../tests/guest/document_controller_completion_test.m)

### 模态面板期间的文档请求

`--fast` 用[独立 AppKit 程序](../tests/guest/application_open_documents_test.m)测试 `open_running`。它在自己的模态面板可见时发送 `文档 #1.txt`，等发送进程退出后结束面板。只有面板已关闭、原进程已读到第一份文件的预期内容，才发送 `文档 #2.txt`。两次都检查发送状态、主线程回调、文件路径和内容。

| 面板出现的时点 | 本机 m2 和 slim 上第一次 `application:openFile:` 的时点 | 快速回归日志 |
| --- | --- | --- |
| 在 `applicationDidFinishLaunching:` 内 | 面板关闭、启动回调返回后 | `logs/m5/fast/run-application_modal_launch.txt` |
| 启动回调返回后 | 面板仍可见时 | `logs/m5/fast/run-application_modal_running.txt` |

两组的第二份文件均在面板关闭后读到。日志中可按 `send-1`、`panel-returned` 和 `callback-1` 的顺序核对时点。测试允许第一份文件延后送达。上表两组使用 AppKit 默认的文档事件处理器。

第三组 `--modal-handler` 在 `applicationWillFinishLaunching:` 中通过 `NSAppleEventManager` 注册自己的 `odoc` 处理器，随后在 `applicationDidFinishLaunching:` 内运行面板。处理器检查事件和 URL 文本，从 URL 读取两份文件。若 `application:openFile:` 也收到请求，测试失败。m2 和 slim 上，`handler-1` 均发生在面板可见时，`handler-2` 均发生在面板关闭后。可查看 `logs/m5/fast/run-application_modal_handler.txt`。用例记录时序，未将首次回调相对关窗的时点作为通过条件。

### 对照 Apple Event 文件转换

[独立用例](../tests/guest/ae_file_coercion_test.m)在临时目录创建 `文档 #2.txt`，用同一文件生成文件 URL（`furl`）、书签（`bmrk`）和 URL 的 UTF-8 文本（`utf8`）。程序分别记录 `stringValue`、`coerceToDescriptorType:` 和 `AECoerceDesc` 的结果。它直接解码后两者返回的字节，避免再次调用 `stringValue`。程序不发送事件，结束时清理样例。

Darling 的 `--fast` 会运行带 `--appkit` 的版本，记录在 `logs/m5/fast/run-ae_file_coercion.txt`。在 macOS 图形会话中，从仓库根目录执行以下命令。只需这份源码和 Xcode 命令行工具。

```bash
(
    set -e
    mkdir -p tests/build logs
    xcrun --sdk macosx clang -fobjc-arc tests/guest/ae_file_coercion_test.m \
        -framework AppKit -framework Foundation -framework CoreServices \
        -o tests/build/ae_file_coercion_macos
    sw_vers > logs/ae-macos.txt
    result=0
    tests/build/ae_file_coercion_macos >> logs/ae-macos.txt || result=1
    tests/build/ae_file_coercion_macos --appkit >> logs/ae-macos.txt || result=1
    exit "$result"
)
```

两次运行分别省略和调用 `[NSApplication sharedApplication]`。比较 `logs/ae-macos.txt` 与来宾日志时，按相同模式查看 `furl -> utxt` 和 `bmrk -> utxt`。其中 `utxt` 表示 Unicode 文本，`URL` 和 `PATH` 分别表示与本次的完整 URL、POSIX 路径相同，`nil` 表示没有返回值。对照行 `utf8 -> utxt` 与 `bmrk -> furl` 应返回原 URL。

**文件 URL 和书签转 Unicode 的结果只作记录。** m2 和 slim 下，Foundation 对这两种输入均返回 `nil`，`AECoerceDesc` 均返回 `-1700`。尚无原生 macOS 对照。测试检查输入是否完整、成功转换的结果能否解码、两项对照是否返回原 URL，以及临时文件是否清理成功。

## 采集桌面启动崩溃

偶发退出时，可给 `run_office_desktop.sh` 加 `--capture-crash`。它只给这次启动的应用加载 M3 采集器，启动前在标准错误输出 `M3_CRASH_LOG=<宿主路径>`，每次在 `logs/` 新建一个权限为 `0600` 的文件。默认启动不加载采集器。`--dry-run` 只显示路径模板，`--kill` 不能与采集选项合用。

已有 `tests/build/libm3crash.dylib` 时可跳过编译。若缺失，在项目根目录单独构建即可，无需启动测试套件。

```bash
mkdir -p tests/build
DARLING_SRC="$PWD/upstream/darling" DARLING_BUILD="$PWD/build-m2" \
DARLING_ROOT="$PWD/opt/darling-m2/libexec/darling" \
PATH="$PWD/opt/darling-m2/bin:$PWD/upstream/third-party/bin:$PATH" \
    upstream/darling-skills/darling-guest-testing/scripts/guest-cc.sh \
    -o "$PWD/tests/build/libm3crash.dylib" tests/m3/crash_harness.mm \
    -g -dynamiclib -fobjc-arc -framework Foundation -D_XOPEN_SOURCE=600 \
    -lc++ -lc++abi -Wl,-sdk_version,10.15
```

用已准备好的测试前缀副本启动。应用退出后，将 `report` 设为本次打印的路径，并在清理副本前符号化。

```bash
prefix=/absolute/path/to/test-prefix
tools/run_office_desktop.sh ppt --prefix "$prefix" --capture-crash </dev/null
report=/absolute/path/to/printed.log
python3 tools/m3_symbolize.py "$report" --prefix "$prefix"
```

只有 `M3_CRASH_HARNESS_LOADED` 表示采集器已加载，尚无崩溃记录。空日志可能意味着程序在采集器初始化前就已退出。检查 `CRASH_SIGNAL`、`UNCAUGHT_OBJECTIVE_C_EXCEPTION` 或 `CXX_TERMINATE` 段来确认是否捕获异常。采集器可能改变启动时序，请保留普通启动对照。原始报告含路径和地址，分享前请脱敏。

---

## `compat_startup.py` — 独立运行器的启动阻塞清单

只读指定的 `.app` 和已保存的 `macho-run --exports` TSV，按主程序的递归依赖图报告 D4 加载器限制、系统安装名和强弱导入。不调用 Darling 或运行来宾。见[命令示例](../compat/README.md#只读检查应用启动依赖)和[三款应用分析](../reports/d5/D5-STARTUP.md)。

## `compat_preflight.py` — 预检证据与静态差异工具

与 `macho-run --preflight [--json FILE] TRUSTED_MACH_O` 配套。预检只解析、发现、非执行映射（从不赋 `PROT_EXEC` 权限）、rebase、绑定和表/TLS 验证，不调用任何来宾地址；JSON 的 `evidence_kind` 严格区分 `历史静态推断 / 当前解析实测 / 自建执行 / 真实执行`。

```bash
make -C compat
build/compat/macho-run --exports > /tmp/exp.tsv
# 对自建可信样本运行非执行预检
build/compat/macho-run --preflight --json /tmp/pf.json tests/build/hello || true
python3 tools/compat_preflight.py check-schema /tmp/pf.json
python3 tools/compat_preflight.py compare /tmp/pf.json /tmp/pf.json
# 基于已存 D5 元数据与当前导出快照计算静态绑定差异（历史静态推断，不扫描 Office）
python3 tools/compat_preflight.py delta --d5-tsv reports/d5/D5-SYSTEM-LIBRARIES.tsv \
  --d5-json-dir logs/loader-d5-wsvGuvoU --after-exports /tmp/exp.tsv --out-md /tmp/delta.md
```

合成测试：`python3 -B tests/test_compat_preflight.py`（23 项，自包含，不需要 `logs/` 或 SDK）。真实 Office 预检需按方案 3.3 单独确认路径与只读范围。

## `ooxml_check.py` 与自建样例生成器

`tests/compat/ooxml_gen.py` 生成字节级确定性的自建 W0–W4、E0–E4、P0–P4 样例（无宏、未加密、内嵌自造 PNG）。`tools/ooxml_check.py` 检查 ZIP 完整性、`[Content_Types].xml`、OPC 关系闭合与越界目标、`r:id` 引用、XML 合法性与外部实体声明，并给出 `source_sha256`（只用于核对源文件未改动）和 `semantic_summary`（不受 ZIP 压缩级别与时间戳影响的语义内容，PPTX 页序按 `p:sldIdLst` 关系而非文件名解析）。

```bash
python3 tests/compat/ooxml_gen.py /tmp/ooxml
python3 tools/ooxml_check.py /tmp/ooxml/W1.docx --expect-type docx
python3 -B tests/test_ooxml_check.py
```

不计算公式、不做完整 XSD 校验或排版渲染，也不证明真实 Office 已能打开这些样例。

## `compat_case_track.py` — 回归用例集合核对

检查回归日志是否包含重复 `PASS` 名、`FAIL` 行、非零 `failed` 汇总、缺失最终标记 `COMPAT_RESULT PASS` 或 `.rc` 非 0，并可用 `--baseline` 验证历史用例（如 D8 的 211 项）一个不少且相对顺序不变（`--strict-order`）。比较两套编译器日志用 `compare A.log B.log`（默认比较 PASS 集合，加 `--require-same-order` 同时比较顺序）。含随机临时目录或耗时的非 PASS 行不要求字节相同。自测：`python3 -B tests/test_compat_case_track.py`。

## `macho_scan.py` 详解 — Mach-O 静态依赖分析工具

纯 Python 3 标准库实现（无第三方依赖），直接解析 Mach-O 元数据（header、load commands、
symbol table、dyld export trie、chained fixups imports、Objective-C classlist），不反汇编代码。

> M1 起 schema 升级为 `darlingoffice.macho_scan/2`，新增特性见文末“M1 增强”。

## 用法

```sh
python3 tools/macho_scan.py <APP_OR_MACHO> \
    [--arch all|x86_64|arm64|i386|...] [--arch-list x86_64,arm64] \
    [--darling-root <installed Darling tree>] \
    [--json report.json] [--tsv report.tsv] [--tsv-libraries libs.tsv] \
    [--pretty] [--quiet]
```

- `<APP_OR_MACHO>`：`.app` 目录、任意目录或单个 Mach-O 文件。目录会递归扫描，跳过符号链接。
- `--arch`：默认 `all`（扫描所有 slice）；`x86_64` 等则只扫描匹配架构的 slice。
- `--darling-root`：Darling 安装树（包含 `System/Library/Frameworks/...`、`usr/lib/...`）。
  默认依次查找：`PATH` 上 `darling` 启动器对应的 `<prefix>/libexec/darling`、
  `/opt/darling/libexec/darling`、`<repo>/opt/darling/libexec/darling`。
- `--json`：输出完整 JSON。
- `--tsv`：输出明细 TSV（`file` / `dylib` / `import` / `export` / `library` / `missing` 行）。
- `--tsv-libraries`：输出库级汇总 TSV（每个库一行）。

## 解析内容

对每个 Mach-O slice：

1. **架构**：cputype/cpusubtype → `i386` / `x86_64` / `x86_64h` / `arm64` / `arm64e` /
   `armv7` / `ppc` 等；支持 thin 与 fat（`FAT_MAGIC`、`FAT_MAGIC_64`）。
2. **最低系统版本**：`LC_BUILD_VERSION`（platform、minos、sdk）或
   `LC_VERSION_MIN_MACOSX/IPHONEOS/TVOS/WATCHOS`；输出 `platform`、`min_os`、`sdk`。
3. **动态库依赖**（按 load command 顺序记录 ordinal）：
   - `LC_LOAD_DYLIB` → `strong`
   - `LC_LOAD_WEAK_DYLIB` → `weak`
   - `LC_REEXPORT_DYLIB` → `reexport`
   - `LC_LAZY_LOAD_DYLIB` → `lazy`
   - `LC_LOAD_UPWARD_DYLIB` → `upward`
   - 另有 `LC_ID_DYLIB`（`install_name`）和 `LC_RPATH`（`rpaths`）。
4. **未定义（导入）符号**：来自 `LC_SYMTAB` 的 `N_UNDF|N_EXT` 条目：
   - `N_WEAK_REF (0x40)` → `weak`（弱引用）；否则 `strong`（强引用）。
   - `n_desc` 高 8 位为 library ordinal，解析为具体 dylib 路径；
     特殊值：`0` → `@unbound`，`0xfe` → `@dynamic_lookup`，`0xff` → `@executable`。
5. **导出符号**：优先解析 dyld export trie（`LC_DYLD_INFO_ONLY` / `LC_DYLD_EXPORTS_TRIE`），
   否则回退到 `LC_SYMTAB` 的已定义外部符号。区分：
   - `regular` / `thread_local` / `absolute`
   - `weak_definition`（`EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION`）
   - `reexport`（`EXPORT_SYMBOL_FLAGS_REEXPORT`，附带 `reexport_library` / `reexport_name`）
6. **对照 Darling 导出符号**：
   - 对 `/System/...`、`/usr/lib/...` 系统库，在 Darling 安装树中按 install name 定位文件，
     解析其对应架构 slice 的导出符号，并**递归跟随 `LC_REEXPORT_DYLIB` 与 trie 重导出**
     （记录 `origin` 与 `via` 链）。
   - 库缺失 → `library_missing`；库存在但缺符号 → `symbol_missing`；找到 → `ok`。
   - 库内依赖（`@rpath` / `@loader_path` / `@executable_path`）与扫描到的
     `LC_ID_DYLIB` 匹配，对照其自身导出符号，标记为 `bundle`。
   - 每个缺失符号区分**强引用**（任一 importer 为强引用）与**弱引用**（全部 importer 为弱引用）。
   - 同一符号在不同架构上的缺失按架构记录（`archs` 字段）。

## JSON 结构（schema `darlingoffice.macho_scan/2`）

```
{
  "schema": "darlingoffice.macho_scan/2",
  "tool": "macho_scan.py", "tool_version": "1.0.0",
  "generated_at": "...",
  "target": "<absolute path>",
  "arch_filter": ["all"],
  "darling_root": "<path>",
  "summary": {
    "files_scanned": N, "macho_slices": N,
    "architectures": {"x86_64": N, ...},
    "libraries_total": N, "libraries_present": N, "libraries_missing": N,
    "libraries_incomplete": N, "libraries_ok": N,
    "libraries_bundle": N, "libraries_bundle_unknown": N,
    "imports_total": N, "imports_satisfied": N,
    "imports_missing_strong": N, "imports_missing_weak": N, "imports_unknown": N,
    "errors": N
  },
  "files": [
    {
      "path": "...", "relative_path": "...",
      "arch": "x86_64", "cputype": 16777223, "cpusubtype": 3,
      "filetype": 2, "filetype_name": "MH_EXECUTE",
      "bits": 64, "endianness": "little", "flags": ...,
      "install_name": "...", "platform": "macOS",
      "min_os": "10.15.0", "sdk": "10.15.0",
      "dylibs": [{"install_name": "...", "load_type": "strong", "ordinal": 1}],
      "rpaths": ["..."],
      "imports": [{"symbol": "_foo", "weak": false, "ref_kind": "strong",
                    "ordinal": 1, "library": "/usr/lib/libfoo.dylib",
                    "status": "ok|symbol_missing|library_missing|bundle_unknown",
                    "darling_origin": "...", "darling_via": ["..."]}],
      "exports": [{"symbol": "_bar", "kind": "regular|weak_definition|reexport",
                    "weak_def": false,
                    "reexport_library": "...", "reexport_name": "..."}],
      "has_export_trie": true, "error": null
    }
  ],
  "libraries": [
    {
      "install_name": "/usr/lib/libfoo.dylib",
      "category": "system|bundle_or_other|special",
      "load_types": ["strong", "weak", "reexport", ...],
      "users": ["Contents/MacOS/App"],
      "imports_total": N, "satisfied": N,
      "missing_strong": [{"symbol": "_x", "users": ["..."], "archs": ["x86_64"]}],
      "missing_weak":   [{"symbol": "_y", "users": ["..."], "archs": ["x86_64"]}],
      "status": "ok|incomplete|missing|arch_missing|bundle|bundle_unknown|special",
      "present": true, "darling_path": "...",
      "darling_arch_available": {"x86_64": true},
      "export_origins": ["..."],
      "bundle_path": "..."
    }
  ],
  "errors": [{"path": "...", "arch": "...", "error": "..."}]
}
```

## TSV 列

明细 TSV（`--tsv`）列固定为：

```
record  file  arch  library  symbol  kind  status  detail
```

- `record=file`：`kind` 为文件类型（`MH_EXECUTE` 等），`detail` 含 min_os/sdk/platform/bits/cputype。
- `record=dylib`：`library` 为依赖路径，`kind` 为 `strong/weak/reexport/lazy/upward`。
- `record=import`：`kind` 为 `strong/weak`，`status` 为 `ok/symbol_missing/library_missing/bundle_unknown`。
- `record=export`：`kind` 为 `regular/weak_definition/reexport`。
- `record=library`：库级汇总（`kind` 为 category，`status` 为库状态）。
- `record=missing`：缺失符号行（`kind` 为 `strong/weak`）。

库级 TSV（`--tsv-libraries`）列：`library category status present load_types users imports_total satisfied missing_strong missing_weak darling_path export_origins`。

## 验证

`tests/test_macho_scan.sh` 用宿主 clang + `ld64.lld` 生成合成 Mach-O（普通 dylib、
`LC_REEXPORT_DYLIB`、弱引用、缺失库/缺失符号、假 Darling 根目录），断言 JSON/TSV 输出。
真实 `.app` 验证在 M0 构建安装后对 Darling 自带的 TextEdit.app / Finder.app 进行（见
`reports/m0/COMPATIBILITY.md` 与 `logs/`）。


## M1 增强（schema `darlingoffice.macho_scan/2`）

在 M0 能力基础上新增/验证：

- **加载路径解析**：`@rpath`、`@loader_path`、`@executable_path`、`LC_RPATH`（含 `@loader_path`/`@executable_path`
  展开），沿加载链继承 rpath（图像自身 rpath → 父加载链 rpath），用真实路径（realpath）解析符号链接；
  未解析依赖记录在 `files[].unresolved_dependencies` 与顶层 `unresolved_dependencies`，不会静默丢弃。
- **依赖闭包**：`Info.plist`（`CFBundleIdentifier`/`CFBundleExecutable`/`LSMinimumSystemVersion` 等）解析为
  `bundle`/`bundles`；从主可执行文件计算 `dependency_closure.direct` / `recursive`；按加载链标记
  `files[].role`（`main_executable` / `reachable_from_main` / `nested_app_*` / `plugin_or_bundle_unreachable` /
  `bundled_dylib_unreachable` 等）与 `reachable_from_main`。
- **Chained fixups**：解析 `LC_DYLD_CHAINED_FIXUPS`（`dyld_chained_fixups_header` + imports formats 1/2/3 + zlib symbols），
  与 `LC_SYMTAB` 导入合并（ordinal/weak 以 chained fixups 为准），输出 `files[].chained_fixups` 与 `has_chained_fixups`。
- **Two-level / flat namespace**：输出 `two_level`、每个导入的 `namespace`（`two_level`/`flat`/`object`）及
  `ordinal_valid`；无效 ordinal 记录到 `errors`。
- **ObjC class/metaclass**：对 `_OBJC_CLASS_$_*` / `_OBJC_METACLASS_$_*` / `_OBJC_IVAR_$_*` / `_OBJC_PROTOCOL_$_*` /
  `_OBJC_CATEGORY_*` 分类；解析 `__objc_classlist`/`__objc_nlclslist`（class_ro_t 名称、superclass、metaclass），
  chained fixups 下的 classlist 不解码并明确记录 `unsupported`，绝不猜测为零。
- **解析失败标注**：每个 slice 有 `parse_status`（`ok`/`partial`/`error`）、`errors`、`unsupported`；
  summary 增加 `parse_failures`、`files_with_parse_errors`、`unsupported_features`、
  `libraries_parse_error`、`libraries_arch_missing`、`imports_parse_errors`、`imports_arch_missing`、
  `imports_bundle_unresolved`；解析失败不会被统计成“0 缺失”。
- **符号状态**：库状态 `missing`/`incomplete`/`arch_missing`/`parse_error`/`ok`/`bundle_unresolved`，
  缺失项带 `reason`（`library_missing`/`symbol_missing`/`arch_missing`/`parse_error`/`bundle_unresolved` 等）；
  TSV 增加 `rpath`/`unresolved_dep` 行与 `reason` detail。
- 测试：`tests/test_macho_scan.sh`（M0 回归）与 `tests/test_macho_scan_m1.sh`（M1 新特性：rpath/loader/executable、
  继承、闭包、chained fixups、weak import、two-level、ObjC、fat x86_64 slice、解析失败计数）。
