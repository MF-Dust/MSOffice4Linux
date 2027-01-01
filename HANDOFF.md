# MSOffice4Linux 交接｜D8 循环依赖、重导出及资源预算已验收

`main`，HEAD `9610832`，比本地 `origin/main` 领先 2 次提交。工作区含 D1–D8 未提交改动，12 个已跟踪修改、35 个未跟踪文件。不要用干净工作树覆盖，也不要只看 `git diff`。用户已明确选择 C，授权 D8 自建来宾的双编译器完整回归。未确认的后续操作先询问。未暂存、提交或推送。

## 1. 当前总目标与验收标准

长期目标是在 x86_64 Linux 上不借助 Darling 打开、编辑、保存并重新打开 Office 2016 for Mac 的本地样例，Word 优先。当前 D8 仅针对独立加载器的循环依赖、重导出和资源预算。要求同一映像一次加载和初始化、全图绑定完成后再按确定顺序初始化，跨库转发只沿显式公开路径查找，保留身份、权限、映射和失败边界。

D8 已验收。GCC、Clang 两套宿主预检各 **140/140**，六组自建图回放通过。用户确认 C 后，GCC 和 Clang 全部自建运行时回归各 **211/211**，均退出 0 并报告 `COMPAT_RESULT PASS`。默认运行器现为 D8 Clang 版，D7 版已备份。

## 2. 已完成改动清单

- `compat/macho_run.cpp`：`DependencyGraph::discover` 按设备号与 inode 共享，回边仍逐边检查路径和 ID。Tarjan 强连通分量按依赖在前的顺序出栈，分量内逆首次发现顺序；首次发现序仍用于弱合并。第 129 个不同库在打开前拒绝，主程序不占库数但计入 1 GiB 页对齐映射预算。`Image::parse` 记录 `LC_REEXPORT_DYLIB` 的实际序号。`Image::lookup` 从指定库开始，先查本地定义、按序号同名或改名转发，再在表中无该项时依次查整库重导出。按映像与符号名去重，避免转发环和无关库兜底。`Image::bind` 预检指向非弱库的强转发；`bind_imports` 对普通和延迟导入使用同一查找。弱合并只收真实定义，宿主仅按已有绑定表解析。
- `compat/macho_exports.h`、`compat/macho_exports.cpp`：`read_exports` 分离定义和转发，支持导出标志 0、4、8、12，保留非法标志、空名与重名拒绝，校验转发序号。用 LLVM 的已解析 `other()` 和 `otherName()`，不把转发当成本地零偏移定义。
- `tests/compat/dylib/cycle.c`（新）、`tests/compat/dylib/run.sh`：`chain_cycle`、`rpath_cycle` 调整为成功。新增 27 项（12 正、15 反），覆盖四条回边及晚发现的外部依赖、反向进入、共享状态和错误回边，整库与按符号转发、重命名、自环、缺失目标、弱合并与畸形元数据，65、66、128、129 库和 1 GiB 单映像/全图边界。
- `README.md`、`compat/README.md`：更新 D8 规则和 D5 历史基线。未改 D5 工具、报告、D7 路径解析器或系统绑定表。

## 3. 已运行验证与真实结果

根目录 `D=logs/loader-d8-PAwfWEZ4`，D7 记录 `T=logs/loader-d7-MB2db2Fh/runtime-jgqY0FAh`，本轮正式验收 `R=$D/runtime-vnyKTeuX`。开始时已核对 D7 的 45 项文件校验、两份 184 项 PASS 记录和默认运行器。`$D/before/` 备份 D8 修改前的 7 个已有文件（含 D7 交接）；`before.sha256` 为修改前 46 项，`pre-runtime.sha256` 为 D8 除交接外的 46 项。相对 D7 除交接外，39 项未动、6 项修改、1 项新增。

- 独立目录 `make -s -C compat OUT="$PWD/$D/gcc" -j4 CC=gcc CXX=g++`，Clang 对应 `OUT="$PWD/$D/clang" CC=clang CXX=clang++`，均成功。GCC 16.2.1、Clang/LLVM 23.1.7。仅用这两份运行器的 `--exports` 取宿主表，各 423 行，与 D5、D7 完全一致。独立构建阶段未覆盖默认运行器；正式回归前的备份 `$R/macho-run.before` 与 `$T/macho-run.clang` 逐字节相同。
- `$D/host.cpp` 只做解析、发现、非可执行映射、重定位、绑定、收集初始化表、读取实际槽值和释放；不调用 `seal`、构造函数或来宾入口。`$D/preflight.sh` 编译 Clang ASan/UBSan 版本，`$D/host.gcc` 为 GCC 版本。`$D/prepare.py` 从当前测试脚本生成宿主检查副本 `check.sh`，核对映像数、初始化槽数、分量顺序和部分普通/延迟绑定槽实际指向的提供者及符号。两轮均在精简环境、独立临时目录、关闭标准输入与 core dump 下运行 `bash "$D/check.sh" "$PWD/$D/host"` 或 `host.gcc`。`$D/host-{gcc,clang}.log` 逐字节相同，`Host-only checks: 140 ok, 0 failed`。初版转发夹具的弱库错误地提供了两个待测符号，已用 LLVM 核对并修正；两个畸形输入由 LLVM 在本地检查前拒绝，已更新预期。最终没有未解决的宿主失败。
- `python3 -B "$D/topology.py"` 仅用 D5 留存 JSON 中的边、序号顺序、弱标记与映射跨度，自建统一安装名的占位映像。用独立的可达集闭包核对每个分量、跨分量顺序和分量内顺序。`$D/topology.log` 六组均为 `order=OK`：Word 强路径/含弱库 65/66 库、Excel 57/57、PowerPoint 58/59。含弱库图已定位 537、478、494 条边，Excel 缺失弱边 1 条；每图四条回边同属一个四库分量。未使用真实应用字节或系统依赖，不等于真实加载验证。
- `python3 -B "$D/verify.py"` 的执行前核对见 `$D/cross-check.log`（脚本以默认运行器仍为 D7 为前提）。`git diff --check`、`bash -n tests/compat/dylib/run.sh`、`bash -n tests/test_compat.sh` 通过。clangd 对 4 个 C/C++ 文件零诊断。未安装 `bash-language-server`，如需 Shell LSP 可安装或调整 `pi-lsp.json`。

- 用户明确选择 C 后，复核清单并备份默认运行器及交接。关闭 core dump 和标准输入，各用独立 HOME、TMPDIR 和精简环境，依次运行 `bash tests/test_compat.sh -B -j4 CC=gcc CXX=g++` 和 `bash tests/test_compat.sh -B -j4 CC=clang CXX=clang++`。每轮强制重建，均 **211/211，退出码 0，COMPAT_RESULT PASS**。完整日志逐字节一致。D7 的 184 项名称与顺序均保留（两个环测试现要求成功），新增 27 项；140 个动态库用例名称和宿主预检一致。运行时正例核对返回值与输出，动态库反例均按预期返回 126、仅一行诊断且无提前初始化或入口输出。
- 证据在 `$R/{gcc,clang}.{log,rc,cases,exports}`、`$R/macho-run.{before,gcc,clang}` 与 `$R/cross-check.log`。两份运行器与独立构建逐字节一致，423 行导出与 D5、D7 一致。默认 `build/compat/macho-run` 为通过验收的 D8 Clang 版本，SHA-256 `d4ac3f81874a62393b2798be46915f2172e41f4e624560d1e16ec0b8735ca510`。运行前后 46 项非交接文件清单校验通过。无遗留回归失败。

## 4. 未完成事项与下一步第一条指令

1. 先核对状态，不覆盖新变化。以下只读核对 D8 运行记录，无需重跑已通过的测试。用运行目录中的验收脚本，不要重跑要求默认运行器为 D7 的预检脚本。

```bash
git status --short --branch --untracked-files=all
git log -1 --oneline
D=logs/loader-d8-PAwfWEZ4
sha256sum --quiet -c "$D/pre-runtime.sha256"
python3 -B "$D/runtime-vnyKTeuX/verify.py"
```

2. D8 无待办。下一候选 D9 是终止器、TLS 与基础 ABI，建议先确认范围和执行权限，再从自建样本的终止顺序、只执行一次和失败边界开始。D8 的 C 不授权后续运行或真实应用测试。

## 5. 关键约束与已排雷结论

- `macho-run` 不是沙箱。只允许在可信且期间不变的自建目录中测试。未运行 Office、Darling、X11、`--fast` 或 `--full`，未读取实际安装包或用户文档，未动安装、前缀或全局配置。不重新扫描 D5。未提交、推送。
- 宿主预检验证依赖顺序与绑定后的地址；后续自建运行时回归已覆盖构造函数副作用、精确输出、共享值变化和入口 ABI。环内逆发现序是本实现规则，不是 macOS 一致性证明。LLD 不支持直接给依赖库导出的符号起别名，改名测试只替换自建库的导出表元数据。
- 无 TLS、终止器、Objective-C、Foundation、AppKit 或其他新增系统接口支持。D8 的库数与映射预算覆盖 D5 统计量，不能推断 Office 可运行。D9 生命周期与 ABI 尚未开始。
