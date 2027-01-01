# D9.4a / D9.4c 证据格式、预检工具测试与静态元数据分析说明（角色 C）

**范围声明**：本交付只做 D9.4a 证据格式与预检工具、D9.4c 自建样本非执行预检验收脚本与宿主无执行映射检查，以及只读 D5 历史元数据与当前 `--exports` 的静态差异分析。**未扫描或执行任何真实 `.app`、`dprefix-*` 或 Office 安装包，未运行 Darling，未联网或安装系统包，未修改 `upstream/`、`compat/`、`reports/BLOCKERS.md`、`reports/PROGRESS.md`、`reports/d5/*` 或默认 `build/compat/macho-run`。** 未执行 `git add/commit/checkout/restore/reset/clean`；`git diff --cached` 为空。

> 注：本任务并行期间，其他角色在主工作区 `compat/` 或 `reports/d9/` 中有各自文件（例如 `compat/preflight.cpp` 的 bug 由主集成者修复、`reports/d9/d91-d93-notes.md` 属于其他角色）。本角色只写任务书指定的自有路径和私有构建目录 `logs/agent-C/`。

---

## 1. 交付文件清单

| 路径 | 说明 |
|---|---|
| `tools/compat_preflight.py` | 纯 Python 标准库证据工具：`check-schema` / `compare` / `from-d5` / `delta` 四个子命令（均有清晰 `--help`） |
| `tests/test_compat_preflight.py` | 纯 `unittest` 完全自包含测试（23 个测试方法），无需 `logs/`、`reports/d5`、Office、编译器或运行器 |
| `tests/compat/preflight/run.sh` | 自建样本预检黑盒验收（接受可选 `$1` runner 路径，默认 `$root/build/compat/macho-run`），逐项打印 `PASS preflight_<name>` 并统计 passed/failed |
| `tests/compat/preflight/verify_case.py` | `run.sh` 调用的标准库断言辅助脚本（阶段/错误分类/计数/副作用标记/`check-schema`/`cmp` 等价与 `compare`） |
| `tests/compat/preflight/noexec_check.cpp` | 宿主无执行映射检查（链接私有快照除 `macho_run.o` 外全部 `.o` 与宿主库，`-fexceptions`） |
| `tests/compat/preflight/fixtures/*.c` | 14 个自建来宾夹具源码（链、环、弱库缺失、终止器、缺失强导入、坏初始化表、坏终止表、非法 rpath、缺库、TLS、noexec 样本） |
| `reports/d9/exports-current.tsv` | 私有快照 Clang 构建 runner 的 `--exports` 快照（431 行，与 GCC 构建输出 `cmp` 逐字节相同） |
| `reports/d9/D5-METADATA-DELTA.md` | 基于真实 D5 TSV/JSON 与当前 `--exports` 计算的静态差异报告（全部标注 `历史静态推断`），含 48 完整安装名状态表、Top 列表、P1 候选表与 `D5 阻塞表` 草稿 |
| `reports/d9/d94-evidence-notes.md` | 本说明（证据口径、实测命令与结果、bug 记录与修复复测、未决边界与合入说明） |

---

## 2. 证据种类与操作安全纪律

### 2.1 证据种类标注（严格区分）

- **本工具测试预检**（`tests/compat/preflight/run.sh` 对自建样本调用真实当前 runner `--preflight`）：runner 自身输出 `evidence_kind: "当前解析实测"`。按任务书约定，工具测试预检使用 `"当前解析实测"`；它只表示当前解析器对自建样本做了非执行解析/绑定实测，**绝不表示运行了真实 Office**。
- **`from-d5` 转换与 `delta` 元数据差异**：一律 `evidence_kind: "历史静态推断"`（`from-d5` 还固定 `mode: "static-history"`、`loader_version: "D4-static-baseline"`）。绝不把 D4 历史静态绑定统计写成当前解析实测，也不写成运行时绑定实测。
- **`自建执行` / `真实执行`**：本次工具测试没有运行来宾入口、构造函数或终止器，因此未把任何结果标为 `自建执行`（运行来宾代码）或 `真实执行`。`run.sh` 全程非执行。

### 2.2 来宾/宿主运行隔离

- 在 `run.sh` 与私有探针运行中统一设置 `ulimit -c 0`、`timeout 10`（秒级超时，均 ≤10s）、stdin 重定向 `</dev/null`；每次运行使用 `mktemp -d` 创建的独立工作目录并清理，独立 `HOME` 与 `TMPDIR` 指向该临时目录下子目录（仓库外/临时目录与仓库根 cwd 切换仅用于确定性用例，环境隔离保持不变）。
- `noexec_check` 直接调用 `LoadedProgram`（非执行模式 `map_rebase_bind(false)` + `validate_tables_and_tls(false)`），也运行于 `ulimit -c 0`、`timeout 10`、`</dev/null`、独立 `HOME/TMPDIR` 和临时 cwd 下。

---

## 3. 私有运行器构建与 `--exports` 快照

执行过的构建命令（均在 `logs/agent-C/` 下，独立 `OUT`、`-j2`）：

```bash
bash logs/prepare-agent.sh C
make -s -C logs/agent-C/compat-src OUT=$PWD/logs/agent-C/build-clang -j2 CC=clang CXX=clang++
make -s -C logs/agent-C/compat-src OUT=$PWD/logs/agent-C/build-gcc -j2 CC=gcc CXX=g++
logs/agent-C/build-clang/macho-run --exports > reports/d9/exports-current.tsv
logs/agent-C/build-gcc/macho-run --exports > logs/agent-C/gcc.exports.tsv
cmp reports/d9/exports-current.tsv logs/agent-C/gcc.exports.tsv   # 通过（无差异）
```

中途主集成者修复 `preflight.cpp` 后，我们仅删除了私有目录的两个目标文件并按同一 `make` 命令重链（未触碰仓库默认 `build/compat`）：

```bash
rm -f logs/agent-C/build-clang/preflight.o logs/agent-C/build-gcc/preflight.o
make -s -C logs/agent-C/compat-src OUT=$PWD/logs/agent-C/build-clang -j2 CC=clang CXX=clang++
make -s -C logs/agent-C/compat-src OUT=$PWD/logs/agent-C/build-gcc -j2 CC=gcc CXX=g++
```

重链后 Clang runner `--exports` 与 `reports/d9/exports-current.tsv` 仍逐字节相同。

**快照事实**：
- `reports/d9/exports-current.tsv`：431 行（431 个去重 `(install_name, symbol)` 二元组），SHA-256 `dd6bfc7ea575da8f8dc1eb31b89984b914325271d251545e0713d70cc1a3f451`，仅含 4 个完整安装名：
  - `/usr/lib/libSystem.B.dylib`：32 个符号
  - `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation`：164 个符号
  - `/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics`：223 个符号
  - `/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate`：12 个符号
- D5/D4 历史基线 exports `logs/loader-d5-wsvGuvoU/exports.tsv`：423 行，SHA-256 `bee192994c6ea5710dcd28cd1b3d9c2e4436652e5eac74f4769c1b26c6eec3fe`（与 `D5-STARTUP.md` 记录一致）。
- 相对 D4 基线：当前快照 **新增 8 行、删除 0 行**。新增 8 个符号全部在 `libSystem.B.dylib`：`___cxa_atexit`、`___cxa_finalize`、`__exit`、`__tlv_bootstrap`、`_abort`、`_atexit`、`_exit`、`_fflush`。其中 6 个属于 D5 启动候选未绑定强导入（见第 7 节）。

---

## 4. 预检相关 bug 实测发现与修复复测记录

### 4.1 `preflight.cpp` 两个阻断性 bug（已上报，主集成者已修复并复测通过）

我们首次用私有参考快照 runner 实测预检正例时发现以下两个问题（**未自行修改 `preflight.cpp`**，已通过 `contact_supervisor` 立即上报主集成者）：

1. **UAF（Use-After-Free）导致全部预检正例崩溃**（修复前 `preflight.cpp` 第 79–102 行与第 123–183 行附近）：
   - 原因：`LoadedProgram prog(executable_path);` 定义在 `try { ... }` 块内部，`ordered = prog.init_order();` 保存的是指向 `prog` 拥有映像的裸 `Image*` 指针；离开 `try` 作用域时 `prog` 析构并 `munmap`/释放全部 `Image`，而 `try` 之后的 `counts` 统计与 `images` 序列化仍遍历 `ordered` 并解引用悬空指针。
   - 实测现象（修复前 Clang 私有 runner，GDB 回溯确认）：
     - `chain`（合法链）、`cycle`（环）、`weak`（弱库缺失）：`SIGSEGV`，退出码 **139**（`timeout` 报告被监视命令核心转储）。
     - `term`（合法终止器）、`noexec` 样本：`SIGFPE`（浮点异常），退出码 **136**（释放后内存被覆盖，`initializer_tables`/`terminator_tables` 的 `t.stride` 变成 0，在 `t.size / t.stride` 处除零）。
     - GDB 栈顶：`run_preflight_json ... at preflight.cpp:170`（`for (const auto &[name, def] : img->exports.definitions)`），调用点 `main`（`macho_run.cpp:51`）。
   - 主集成者修复：改为函数作用域 `std::unique_ptr<LoadedProgram> prog` 持有加载器直到 JSON 序列化完成后 `prog.reset()`，并在 `catch` 中清空 `ordered`。

2. **失败时阶段列表逻辑恒错**（修复前 `preflight.cpp` 第 105 行 `bool hit = ok;`）：
   - 原因：`ok == false` 时 `hit` 初始即为 `false`，循环里没有任何分支把它变回 `true`，导致所有失败样本 `stages_completed` 恒为 `[]`、`unreached_stages` 恒为全部 7 个阶段（连 `parse_id` 都出现在 `unreached_stages`）。例如缺失强导入实际 `stopped_at.stage == "bind"`，却报告 `stages_completed: []`、`unreached_stages: ["parse_id", ..., "metadata_runtime"]`，违反“`stages_completed` 严格早于 `stopped_at.stage`”契约及 D9.4c 缺失强导入断言。
   - 主集成者修复：阶段循环改用 `failed_already = false`（`ok` 时遇到 `metadata_runtime` 转入 `unreached`）。

**复测结果**：主集成者将修复后的 `preflight.cpp` 同步至 `logs/agent-C/compat-src/preflight.cpp` 后，我们重编两个私有 runner 并实测：
- Clang 与 GCC 私有 runner 上，5 个非 TLS 正例/负对照样本（`chain`、`cycle`、`weak`、`term`、`noexec`）全部 `rc=0`、`ok=true`、`stages_completed` 恰为前 6 阶段、`unreached_stages == ["metadata_runtime"]`、stdout 仅 JSON 且 stderr 为空。
- 5 个非 TLS 负例（缺失强导入、坏初始化表、坏终止表、非法 rpath、缺失强库）全部 `rc=126`、`ok=false`，`stopped_at.stage` 精确为 `bind` / `tables_tls` / `tables_tls` / `paths_budget` / `paths_budget`，且 `stages_completed` 与 `unreached_stages` 严格按 `stopped_at.stage` 划分（如缺失强导入：`stages_completed=["parse_id","paths_budget","dependency_graph","map_relocate"]`、`unreached_stages=["bind","tables_tls","metadata_runtime"]`）。

### 4.2 当前 `preflight.cpp` 行为中的使用注意事项（非阻塞，未改动它）

- **失败 JSON 的 `images` 与 `counts`**：修复后 `catch` 中清空 `ordered`，因此任何失败预检（即使失败发生在 `bind` 或 `tables_tls`）输出的 `images` 都是空数组 `[]`，`counts.images_loaded`、`counts.imports_strong_bound` 等按 `ordered` 汇总的计数也均为 `0`（不是部分映射前的累计值）。`stages_completed` 与 `stopped_at` 保留了真实到达阶段信息；消费失败 JSON 时不要把 `images: []` 误读为“没有发现依赖图”。我们在 `run.sh` 失败断言中只断言阶段/错误字段及 `stages_completed`/`unreached_stages`，不断言失败 `counts.images_loaded` 等于已发现映像数。
- **`category` 与 `code` 相同**：`preflight.cpp` 输出 `"category": e.code`，当前二者值一致。
- **TLS 导出符号可见性**：在 Wave-1 快照 `macho_exports` 下，若把 `__thread` 变量直接导出（默认外部可见性），导出标志 `0x1` 会在 `Image::parse`（`parse_id` 阶段）报 `load_rejected`（`unsupported export flags 0x1 for symbol ...`），到不了 TLS 阶段。为使 TLS 正例真正测试 `tables_tls` 的 TLS 模板/描述符准备路径，`tls_main.c`/`tls_lib.c` 把 `__thread` 变量设为 `static`（或内部链接/隐藏可见性，跨模块用普通函数 `tls_dep_value` 调用），不导出 TLV 符号本身。调整后在当前快照准确到达 `tables_tls` 并报 scaffold 信息。

### 4.3 已知待集成复验项：TLS scaffold（唯一未通过的 `run.sh` 项）

- 私有快照 `logs/agent-C/compat-src/tls.cpp` 仍是参考 scaffold：`guest_tls::prepare_images` 固定返回 `false` 并置错误串 `"TLS scaffold"`。
- 我们的 `tls_valid` 夹具含真实 TLS 模板与描述符（主程序与 `libTls.dylib` 各含 `static __thread` 变量，跨模块函数引用保证库边不被丢弃）。预检在 `parse_id`..`bind` 均通过，进入 `tables_tls` 后由 `validate_tables_and_tls(false)` 调用 `prepare_images` 失败：
  - 实际退出码 `126`、`ok=false`；
  - `stopped_at.stage == "tables_tls"`、`code == "invalid_tls_layout"`、`category == "invalid_tls_layout"`、`message == "TLS scaffold"`；
  - `stages_completed` 为前 5 阶段（含 `bind`）、`unreached_stages == ["tables_tls", "metadata_runtime"]`；
  - **该失败 JSON 通过 `tools/compat_preflight.py check-schema`（实测 `SCHEMA_OK`）**，stdout/stderr 中零 `CTOR_SIDE_EFFECT`/`MAIN_SIDE_EFFECT`。
- 这是任务书明确允许的少数跨模块待集成项：主集成者合入 Agent B 的真实 `tls.cpp` 并构建新 runner 后，直接重跑 `bash tests/compat/preflight/run.sh <runner>` 即可复验 `preflight_tls_valid`（预期 `ok=true`、`rc=0`、`tls_images`/`tls_descriptors`/`tls_template_bytes` 为正）。我们未在本私有快照里改动或替换 `tls.cpp` 来伪造通过。

---

## 5. `tests/compat/preflight/run.sh` 实测命令与结果

### 5.1 用例设计（共 15 项，逐项打印 `PASS preflight_<name>` 或 `FAIL preflight_<name>`）

每个预检样本均断言：
- 退出码符合预期（正例 `0`、预检拒绝 `126`）；
- stdout/stderr（以及 `--json` 文件内容）不含 `CTOR_SIDE_EFFECT`、`MAIN_SIDE_EFFECT`、`DTOR_SIDE_EFFECT`、`NOEXEC_CTOR_SIDE_EFFECT` 字样；非 `--json` 模式 stderr 为空、stdout 可直接 `json.loads`；
- JSON 通过 `python3 -B "$root/tools/compat_preflight.py" check-schema`（返回 0 且输出 `SCHEMA_OK`）；
- 失败用例额外断言 `stages_completed` 恰为 `stopped_at.stage` 之前的阶段、`unreached_stages` 恰为失败阶段及之后全部阶段（比任务书最低断言更严格）。

具体 15 项：
1. `chain_ok`：主程序+A+B（A 依赖 B），`ok=true`，`images_loaded=3`、`strong_edges=3`、`imports_strong_bound >= 3`，3 个 `image.path` 均为相对路径。
2. `cycle_ok`：`libCycA` ↔ `libCycB` 环，`ok=true`，`images_loaded=3`、`strong_edges >= 3`。
3. `weak_missing_ok`：`LC_LOAD_WEAK_DYLIB` + `weak_import` 符号指向已不存在的弱库，`ok=true`，`missing_weak_libraries == 1`、`weak_edges == 1`、`imports_weak_null >= 1`（实测为 2）。
4. `terminator_ok`：显式 `__DATA,__mod_term_func`（`S_MOD_TERM_FUNC_POINTERS`）表 + ctor，`ok=true`，`terminator_slots == 1`，`terminator_behavior` 在 `unchecked` 中，无任何终止器副作用输出。
5. `missing_strong_import`：完整库链接后替换为同安装名少符号库，`ok=false`、rc 126、`stage=="bind"`、`code=="missing_import"`、`strength=="strong"`、`symbol=="_pf_missing_symbol"`、`unreached_stages` 含 `tables_tls` 和 `metadata_runtime`、`stages_completed` 含 `map_relocate` 且不含 `bind`。
6. `invalid_init_table`：初始化槽指向非 `__text` 数据，`stage=="tables_tls"`，`code`/`category` 非空（实测 `invalid_initializer_target`），预检在 ctor 前失败、零 ctor 输出。
7. `invalid_term_table`：终止槽为 0，`stage=="tables_tls"`，`code`/`category` 非空（实测 `invalid_terminator_target`），零 ctor/main 输出。
8. `missing_library`：缺强加载 dylib，`stage=="paths_budget"`（`code=="missing_library"`），`paths_budget` 失败后才不进入 `map_relocate`。
9. `invalid_rpath`：`@executable_path/../../outside` 非法 rpath，`stage=="paths_budget"`，后续映射/绑定阶段全部未到达。
10. `noexec_fixture_preflight`：带 ctor 和合法终止表的 `noexec_fixture` 预检 `ok=true`、`initializer_slots=1`、`terminator_slots=1`（供 `noexec_check` 同源样本对照）。
11. `determinism`：同一样本 `chain/guest` 在「cwd=临时目录 × runner 相对路径」「cwd=临时目录 × runner 绝对路径」「cwd=仓库根 × runner 相对路径」「cwd=仓库根 × runner 绝对路径」四种组合各跑一次 `--preflight`；断言 4 次 rc 均为 0、文件均非空、4 份 JSON 用 `cmp` **逐字节相同**，并用 `tools/compat_preflight.py compare` 两两比较返回 `equivalent: true`（且 `evidence_kind_changed: false`）。特别防范了“4 份相同空输出/崩溃输出冒充确定性”的假通过（非空校验）。
12. `json_file_ok`：`--preflight --json FILE` 正例，stdout 为 0 字节，退出码 0，文件用 `cmp` 与 stdout 模式 JSON 逐字节相同并通过 `check-schema`。
13. `json_file_reject`：`--preflight --json FILE` 反例（缺失强导入），stdout 为 0 字节，退出码 126，文件与 stdout 模式 JSON 逐字节相同并通过 `check-schema` 与反例断言。
14. `no_exec_mappings`：编译 `noexec_check.cpp`（`clang++ $(llvm-config --cxxflags) -fexceptions`），链接 runner 所在目录（或 `COMPAT_PREFLIGHT_OBJ_DIR` 指定目录）中除 `macho_run.o` 外的全部 `.o` 以及 `llvm-config --ldflags --libs object --system-libs`、cairo-pdf、libpng、icu、`lm`、`pthread` 宿主库；运行断言退出 0 且输出含 `PASS preflight_no_exec_mappings`。
    - 实测 `noexec_check` 两轮 `LoadedProgram` 生命周期（并在每轮内重复调用一次 `map_rebase_bind(false)` 与 `validate_tables_and_tls(false)`）全部通过：每轮 1 个映像、3 行 `/proc/self/maps` 覆盖来宾地址区间，**没有任何一段带 `x`（`PROT_EXEC`）权限**，`loaded_non_exec()` 为真，来宾全局标记 `_noexec_side_effect` 保持初始值 `0`（构造函数未运行），离开作用域析构后来宾映射区间无残留 maps 行。`noexec` 样本本身无 TLS，因此避开 scaffold TLS 限制、直接验证了非执行映射路径与权限封印。
15. `tls_valid`：含有效 TLS 模板的正例（见 4.3，当前唯一因 scaffold 待集成复验的项；在 `run.sh` 中放在最后运行，不影响其他 14 项全部跑完并统计）。

### 5.2 实测命令与真实结果

运行环境：在仓库根执行，`HOME`/`TMPDIR` 预先 export 为私有隔离目录，`ulimit -c 0`，stdin `</dev/null`（`run.sh` 内部还自带 `ulimit -c 0` 与 `mktemp -d` 隔离）。

```bash
# Clang 私有构建（传入绝对 runner 路径；相对路径传入也实测可用）
ROOT=$PWD
PREFLIGHT_SAVE_DIR="$ROOT/logs/agent-C/preflight-evidence-clang" \
  timeout 120 bash tests/compat/preflight/run.sh "$ROOT/logs/agent-C/build-clang/macho-run" </dev/null
# 结果：exit code 1；14 PASS / 1 FAIL，最后一行：
# preflight summary: passed=14 failed=1 total=15

# GCC 私有构建
PREFLIGHT_SAVE_DIR="$ROOT/logs/agent-C/preflight-evidence-gcc" \
  timeout 120 bash tests/compat/preflight/run.sh "$ROOT/logs/agent-C/build-gcc/macho-run" </dev/null
# 结果：exit code 1；14 PASS / 1 FAIL：
# preflight summary: passed=14 failed=1 total=15
```

Clang 构建实际逐项输出（完整日志保存在本地私有 `logs/agent-C/run-clang.log`、`run-gcc.log`）：

```text
PASS preflight_chain_ok
PASS preflight_cycle_ok
PASS preflight_weak_missing_ok
PASS preflight_terminator_ok
PASS preflight_missing_strong_import
PASS preflight_invalid_init_table
PASS preflight_invalid_term_table
PASS preflight_missing_library
PASS preflight_invalid_rpath
PASS preflight_noexec_fixture_preflight
PASS preflight_determinism
PASS preflight_json_file_ok
PASS preflight_json_file_reject
PASS preflight_no_exec_mappings
FAIL preflight_tls_valid: ... stage='tables_tls', code='invalid_tls_layout', message='TLS scaffold' ...
preflight summary: passed=14 failed=1 total=15
```

**跨编译器证据一致性**：`logs/agent-C/preflight-evidence-clang/` 与 `...-gcc/` 各有 11 份成功产出的预检 JSON（含正例与反例），用 `tools/compat_preflight.py compare` 同名配对比较，**11/11 报告 `equivalent: true`**（`evidence_kind_changed: false`）。

**结论**：所有 14 项非 TLS 预检/宿主检查在 Clang 与 GCC 两套私有构建上 **100% 真实通过**；唯一未通过项为任务书预先说明的 scaffold `tls.cpp` 跨模块项 `preflight_tls_valid`，按 `failed != 0` 规则 `run.sh` 如实退出 1，无任何跳过、吞错或假成功桩。待合入真实 `tls.cpp` 后需主集成者重跑至 `passed=15 failed=0`、退出码 0。

---

## 6. `tests/test_compat_preflight.py` 自包含测试实测

### 6.1 覆盖范围

`unittest` 共 **23 个测试方法**（内部含多组 `subTest` 循环，每个子项都真实调用 CLI 子进程并检查退出码/stdout/stderr 或 JSON 文件内容）：

- `check-schema`：合法正/反例与全部 4 种 `evidence_kind`、4 种 `mode`（含 `static-history`、`self-built`、`real-app`）、正常 `/usr/lib/...` 安装名不误报；坏 JSON/文件不存在、缺必备键、`schema_version != 1`、未知 `evidence_kind`/`mode`/`stopped_at.stage`、`counts` 键集合错误与负数/布尔值、`ok` 与 `stopped_at` 双向矛盾、`ordinal` 类型错误；`/tmp/`、`/var/tmp/`、`/home/`、`/Users/` 泄漏（含 `stopped_at.message`、`entry`、`images[].install_name`、`unchecked` 多处注入）；自定义 `tempfile` 临时目录前缀识别（in-process mock）；`0x7f...` / `0x00007f...` 内存地址拒绝而 `0x218085` 等普通 flags 放行。
- `compare`：同种证据等价与 `--json-out` 落盘一致、`unchecked` 乱序仍等价、`stages_completed` 乱序按不等价检出（顺序保留）、`./` 与 `//` 规范化、含 `/tmp/...` 绝对路径输入不拒绝且规范化 basename 后等价（并报告 `normalization_applied` 与 `normalization_notes`）、不同 `evidence_kind` 强制 `equivalent: false` 且中文 `summary` 说明证据种类不同不能直接等同、首阻塞符号变化/计数/映像差异检出；非法 JSON、`schema_version: 9`、缺 `counts`、顶层数组等输入均退出码 `2`。
- `from-d5`：最小合成 `{}` D5 JSON 转后 `evidence_kind="历史静态推断"`、`app_version="未知"`、`install_name="未知"`、`stopped_at.strength="unknown"`、消息含 `历史静态推断（D4 规则）：`、`unchecked` 含必需三项与 `counts_unavailable_in_d5`，且通过 `check-schema`；带 `weak_defines` 与 TLS 的仿真 D5 JSON 计数汇总与 `--version` 覆盖；临时绝对路径 `main` 自动清理后仍通过 `check-schema`。
- `delta`：合成 **48 行** D5 TSV + 合成 D5 JSON 目录 + 合成 before/after exports TSV，专门构造两对不同目录同名末项（`/opt/vendorA/Foo.framework` vs `/opt/vendorB/Foo.framework`、`/opt/f1/Common.dylib` vs `/opt/f2/Common.dylib`），且 `_alpha`、`_common_sym` 同名符号跨库出现，验证另一完整安装名绝不冒领 `provides_library` 覆盖或符号绑定；验证六种逐库状态分类、Top 列表无冒领、`--before-exports` 与 D5 `bound` 交叉核对 mismatch=0；无 `--before-exports`/`--d5-json-dir` 时回退 TSV `D4_provided`/`bound_strong` 基线并标注“符号级未知，仅库级绑定可用”；坏 `--after-exports` TSV 退出码 2；全部 `--help` 退出 0。

### 6.2 实测命令与结果

1. 仓库内直接运行：
   ```bash
   python3 -B tests/test_compat_preflight.py
   # Ran 23 tests ... OK（退出码 0）
   ```
2. **干净检出式隔离复验**（无任何 `logs/`、`reports/`、`compat/`、Office 或仓库其他文件）：
   - 新建临时目录 `proj/`，只复制 `tools/compat_preflight.py` 与 `tests/test_compat_preflight.py` 两个文件（分别放入 `proj/tools/`、`proj/tests/`）；
   - 在与 `proj` 无关的第三个临时 cwd 下、清除 `PYTHONPATH` 运行 `env -u PYTHONPATH python3 -B <proj>/tests/test_compat_preflight.py`；
   - 实测结果：**`Ran 23 tests ... OK`，退出码 0**。测试结束后临时目录已删除。

---

## 7. D5 元数据结构与三应用静态覆盖变化摘要

### 7.1 `logs/loader-d5-wsvGuvoU/*.json` 实际包含的字段（只读核对）

目录下的 JSON 分三类（我们只读、未修改）：

1. **主静态清单 `Word.json`、`Excel.json`、`PowerPoint.json`**（三者 schema 完全相同，`"schema": "compat_startup/1"`，由 `tools/compat_startup.py` 生成）：
   - 顶层键（11 个）：`schema`（`"compat_startup/1"`）、`main`（如 `Contents/MacOS/Microsoft Word`）、`version`（`"16.16.27"`）、`exports_sha256`（D4 exports SHA-256）、`exports`（整数 423）、`summary`（对象）、`images`（候选映像数组，长度 Word 67 / Excel 58 / PowerPoint 60）、`excluded`（未纳入启动候选的路径字符串数组，长度 134 / 119 / 118）、`edges`（依赖边数组，长度 1207 / 1066 / 1105）、`system_libraries`（对象数组，各 45 项）、`system_imports`（逐符号导入数组，长度 Word 4028 / Excel 3677 / PowerPoint 3815，含强与弱）。
   - `summary` 子键：`all_images`、`startup_images`、`required_images`、`required_imports`、`mapped_bytes_4k`、`over_1_gib`、`over_64_dylibs`、`image_issues`（字典计数）、`edge_issues`（字典计数）、`main_imports`、`startup_imports`、`all_imports`（`*_imports` 均为 `{strong, bound_strong, weak, bound_weak}`）。
   - `images[]` 每项键：`path`、`issues`（字符串数组，如主程序首项 `weak_defines`）、`flags`（十六进制字符串如 `0x218085`）、`weak_bind_bytes`、`entryoff`、`rpaths`、`export_flags`、`mapped_bytes_4k`、`initializers`、`terminators`、`objc_sections`、`special_imports`、`metadata_warnings`、`required`。**注意：D5 的 `images[]` 不含 `install_name` 字段**（包内路径本身在 `path`，安装名在 `edges`/`system_libraries`），也没有逐符号导入列表在单映像内（逐符号在顶层 `system_imports`）。
   - `edges[]` 键：`install_name`、`load_type`（`strong`/`weak` 等）、`ordinal`、`source`、`target`（相对路径或 `null`）、`issues`、`scope`（`system`/`bundle`/`unresolved`）。
   - `system_libraries[]` 键：`library`（完整安装名）、`provided`、`required`、`strong`、`bound_strong`、`weak`、`bound_weak`（`missing_strong` 不在此对象内，而在 TSV 列和可由 `strong - bound_strong` 算出；我们核对过 TSV 的 `strong/bound_strong` 与 `system_imports` 去重集合完全一致）。
   - **`system_imports[]` 含具体逐符号列表**（键：`library`、`symbol`、`weak`、`bound`），因此 `delta` 对 D5 JSON 可用库全部使用 **`(install_name, symbol)` 精确查当前 `--exports`**，不需要退回保守估计；真实数据下 48 个库中 48 个符号集合均可精确核对（强导入为 0 的库集合为空天然精确），有非空强符号列表的库数 Word 41、Excel 40、PowerPoint 42。
2. **`Word.init.json` / `Excel.init.json` / `PowerPoint.init.json`**：REA 证据信封对象（非启动清单 schema），顶层键含 `evidence_id`、`evidence_format`、`subject`、`provider`、`analysis_profile`、`predicate_type`、`operation`、`parameters`、`raw_result`、`normalized_result`、`confidence`、`authority`、`environment`、`limitations`（记录主程序初始化器检查证据）。`from-d5` 面向的是 `Word.json` 等 `compat_startup/1` 清单。
3. **`Word.thin-diagnostic.json`**：诊断错误对象（键 `code`、`category`、`message`、`retryable`、`retry_class`、`remediation`、`details`），非清单数据。

### 7.2 三应用当前 `--exports` 覆盖强导入变化（全部为 `历史静态推断`）

数据来自 `reports/d9/D5-METADATA-DELTA.md`（由命令生成，见 7.3）：

| 指标（历史静态推断） | Word | Excel | PowerPoint |
|---|---:|---:|---:|
| D5 历史强导入总数（分母） | 3,957 | 3,607 | 3,738 |
| D5/D4 基线已绑定强导入 | 382 | 373 | 373 |
| D5/D4 基线未绑定强导入 | 3,575 | 3,234 | 3,365 |
| 当前 `--exports` 精确命中后的估算已绑定强导入 | 388 | 379 | 379 |
| 当前估算仍未绑定强导入 | 3,569 | 3,228 | 3,359 |
| 本次静态估算新增覆盖的 D5 未绑定强导入对数 | +6 | +6 | +6 |
| 强加载系统安装名未被 `provides_library` 覆盖数（D4 → 当前） | 40 → 40 | 40 → 40 | 40 → 40 |
| 48 个系统库中当前 `--exports` 覆盖（`provides_library`）的安装名数 | 4 | 4 | 4 |

- 新增覆盖的 6 个 `(完整安装名, 符号)` 全部是 `/usr/lib/libSystem.B.dylib` 下的符号，且三应用共同受益：`___cxa_atexit`、`__exit`、`__tlv_bootstrap`、`_abort`、`_exit`、`_fflush`。另外两个新增导出 `___cxa_finalize`、`_atexit` 不在 D5 启动候选强导入统计集合中（未作为 D5 启动候选强导入出现），所以不改变强导入覆盖分母/分子。
- **三应用共同未绑定强导入**：D5 基线共同未绑定 **3,143** 对 → 当前估算共同未绑定 **3,137** 对（共同缺口减少 6 对）。
- **48 库逐库状态分类计数**（完整安装名键）：
  - Word：`强导入待实现` 37、`强加载但提供绑定表仍缺符号` 4（当前提供的 4 个库 libSystem.B.dylib、CoreFoundation、CoreGraphics、Accelerate 均仍有未绑定强导入）、`强加载无直接导入` 3、`未涉及` 3、`仅弱可选` 1、`已有绑定（行为验证见说明）` 0。
  - Excel：对应为 36 / 4 / 4 / 3 / 1 / 0。
  - PowerPoint：对应为 38 / 4 / 2 / 3 / 1 / 0。
- 报告内已明确写出：分母是静态导入二元组数、**不等于必须手写的函数数**（未调用不等于可不绑定）；**历史静态推断不等于行为正确**，命中 `--exports` 不等于 ABI/布局/回调/行为正确；`有行为测试的绑定增量` 在严格的运行时行为测试口径下本次新增为 **0 项**（预检不做任何行为执行），非执行预检的绑定计数单独列明引用。

### 7.3 `delta` 实际生成命令

```bash
python3 -B tools/compat_preflight.py delta \
  --d5-tsv reports/d5/D5-SYSTEM-LIBRARIES.tsv \
  --d5-json-dir logs/loader-d5-wsvGuvoU \
  --before-exports logs/loader-d5-wsvGuvoU/exports.tsv \
  --after-exports reports/d9/exports-current.tsv \
  --self-built-dir logs/agent-C/preflight-evidence-clang \
  --out-md reports/d9/D5-METADATA-DELTA.md \
  --out-json logs/agent-C/delta-json/delta.json
```

`from-d5` 也已在真实 D5 三清单上实测通过 `check-schema`：

```bash
for app in Word Excel PowerPoint; do
  python3 -B tools/compat_preflight.py from-d5 "logs/loader-d5-wsvGuvoU/$app.json" \
    --app "$app" --out "logs/agent-C/d5-evidence/$app.json"
  python3 -B tools/compat_preflight.py check-schema "logs/agent-C/d5-evidence/$app.json"
done
# 三次 check-schema 均输出 SCHEMA_OK、退出码 0（转换结果全部为 历史静态推断、mode=static-history）。
```

---

## 8. 工具接口要点（供主集成者及下游调用）

### `check-schema FILE`
- 退出码：合法输出 `SCHEMA_OK` 返回 `0`；任何解析/结构/类型/一致性/脱敏违规返回 `1`（非零）并逐条写 stderr（不输出 `SCHEMA_OK`）。
- 校验内容：JSON 顶层对象、`schema_version == 1`（严格 int 非 bool）、14 个必备顶层键（`schema_version, evidence_kind, app_version, loader_version, mode, entry, ok, stopped_at, stages_completed, unreached_stages, counts, images, unchecked, legacy_d5_unknown_fields`）齐全且类型正确；`evidence_kind ∈ {历史静态推断, 当前解析实测, 自建执行, 真实执行}`；`mode ∈ {preflight, static-history, self-built, real-app}`；`counts` 精确等于规定的 16 个键且值为非负整数；`images[]` 12 个字段齐全类型正确；`stopped_at` 为 null 或 9 字段齐全且类型正确，且 `ok==true` 当且仅当 `stopped_at is None`；`stopped_at.stage` 属于 7 阶段名。
- 字符串扫描：递归扫描全部字符串值，拒绝 `/tmp/`、`/var/tmp/`、`/private/tmp/`、`/home/`、`/Users/` 以及当前 `tempfile.gettempdir()`（含 realpath）前缀，拒绝 12–16 位十六进制或带 4 个以上前导零的长地址形态（`0x7f...`、`0x55...`、`0x00007f...` 等），保留对普通短 hex flags（如 `0x218085`）与 macOS 系统安装名（`/usr/lib/...`、`/System/Library/...`）的兼容。

### `compare OLD.json NEW.json [--json-out PATH]`
- 退出码：完成比较退出 `0`（是否相等看 JSON `equivalent`）；输入不可解析、非对象、`schema_version != 1`、缺核心字段或 `counts` 不完整时退出 `2`。`compare` 不预先对输入做路径/地址泄漏拒绝（否则无法比较和规范化了含临时绝对路径的旧证据）。
- 规范化（报告 `normalization_applied` 和去重后的 `normalization_notes`）：映像 `path`、`entry`、`stopped_at.image` 折叠 `//` 与 `./`（`posixpath.normpath`）；映像/入口绝对路径退化为 basename；`stopped_at.message` 中长十六进制地址归一为 `<addr>`；`unchecked`、`legacy_d5_unknown_fields` 按集合比较；**`stages_completed`/`unreached_stages` 保留顺序比较**（阶段顺序本身有语义）。
- 匹配：`images` 按规范化 `(path, install_name)` 匹配（绝不按内存地址，也不按仅末项名或列表位置）；输出键含 `equivalent`、`evidence_kind_changed`、`stopped_at_diff`（无差异为 `{}`，字段级 `{field: {old, new}}`）、`counts_diff`、`stages_diff`、`image_diff`（`added`/`removed`/`changed`）、`other_diff`、`summary`（中文）。若两边 `evidence_kind` 不同，强制 `equivalent=false` 并在 `summary` 明确写“证据种类不同…不能直接等同”。

### `from-d5 D5.json --app NAME [--version VER] [--out OUT.json]`
- 固定 `evidence_kind="历史静态推断"`、`mode="static-history"`、`loader_version="D4-static-baseline"`；`app_version` 取 `--version` > D5 `version` > `"未知"`；`ok=false` 且 `stopped_at` 按 D4 规则填（优先主程序 `weak_defines`/`MH_WEAK_DEFINES` 对应 `parse_id`，消息前缀 `历史静态推断（D4 规则）：`，`strength="unknown"`），`stages_completed=[]`、`unreached_stages` 为全部 7 阶段；`unchecked` 含规定项及 `counts_unavailable_in_d5`；`counts` 填 D5 可直接对应的静态 `initializer_slots`/`terminator_slots`/`tls_images`，其余运行时计数置 0 并在 `unchecked` 明确说明为 0 占位而非实测；`images` 用 D5 相对路径，`install_name` 缺失填 `"未知"`，详情未知字段列在 `legacy_d5_unknown_fields`。写出前内部先过一遍 `validate_schema`，保证产物通过 `check-schema`。

### `delta` 其他可移植用法
- `--after-exports` 必填；`--d5-tsv` 默认 `reports/d5/D5-SYSTEM-LIBRARIES.tsv`；`--d5-json-dir`、`--before-exports` 可选（未给 `--before-exports` 时按规则在 `--d5-json-dir/exports.tsv` 或默认历史路径查找，仍找不到则只用 TSV `D4_provided`/`bound_strong` 和 D5 `bound` 字段并在报告写明基线来源）。`--out-md` 默认 `reports/d9/D5-METADATA-DELTA.md`，`--out-json` 可选（同时总是把结构化 JSON 打到 stdout，完成退出 0，输入/写出错误退出 2）。`--self-built-dir` 可选，用于引用 `run.sh` 保存的预检 JSON 汇总非执行绑定计数。

---

## 9. 未支持/未执行边界与主集成者合入说明

### 9.1 未做或仍受限的边界
1. **真实 Office 未做当前预检**：本任务未获得真实应用只读预检授权（对应 D9.4d / D25 需单独授权），因此没有任何真实 Word/Excel/PowerPoint 的当前解析实测结果。报告中 Word 首拒绝 `MH_WEAK_DEFINES` 等均明确标为 D4 规则下的 `历史静态推断`。
2. **唯一待集成复验用例**：`tests/compat/preflight/run.sh` 中 `preflight_tls_valid` 因私有快照 `tls.cpp` scaffold 在 `tables_tls` 返回 `TLS scaffold` 而本地失败（其余 14 项在 Clang 与 GCC 全部实测通过）。合入 Agent B 的真实 `tls.cpp` 后需重跑确认 15/15 通过、`run.sh` 退出 0。
3. **运行时行为绑定未验证**：本交付不涉及调用 Office 或第三方系统函数实现；`--exports` 命中只说明导出符号存在。`from-d5`/`delta` 的计数仅反映静态/历史覆盖。
4. **失败 `counts` 口径**：如 4.2 所述，当前 `preflight.cpp` 在失败时清空 `ordered` 输出 `images: []` 与 0 映射计数，下游聚合失败样本时以 `stopped_at`/`stages_*` 为准。

### 9.2 合入与复验步骤（给主集成者）
- 直接合入本清单第 1 节中的文件即可（互不修改 `compat/` 源码或主入口）。`reports/d9/` 下他人文件（`d91-d93-notes.md`、`ooxml-notes.md`）不在本交付内，请勿覆盖。
- 合入真实 `tls.cpp` 并构建新 runner（注意 `.o` 与 runner 同目录或设置 `COMPAT_PREFLIGHT_OBJ_DIR`）后运行：
  ```bash
  # 自建样本预检全套（默认 runner 为 $root/build/compat/macho-run；也可显式传私有或新默认路径）
  bash tests/compat/preflight/run.sh /absolute/path/to/macho-run
  # 若私有 .o 目录与 runner 不同目录：
  COMPAT_PREFLIGHT_OBJ_DIR=/path/to/objdir COMPAT_SRC_DIR=/path/to/compat-src \
    bash tests/compat/preflight/run.sh /path/to/macho-run
  ```
  通过标准：`PASS preflight_...` 共 15 行、最后一行 `preflight summary: passed=15 failed=0 total=15`、脚本退出码 0（`noexec_check` 打印 `PASS preflight_no_exec_mappings`）。若 `noexec_check` 发现任何来宾映射带 `x`，会以非零退出并在输出打印 `EXECUTABLE GUEST MAPPING BUG` 及具体 maps 行（这是真 P0 安全 bug 信号，不应豁免）。
- 纯 Python 工具与自包含单测可随时在任何干净检出运行：
  ```bash
  python3 -B tests/test_compat_preflight.py
  python3 -B tools/compat_preflight.py check-schema <evidence.json>
  ```
