# D9 正式验收记录（生命周期、TLS、基础 ABI、非执行预检、复用验证）

> **时点说明**：本报告记录 D9 验收时点（全量 399 项、1056 行 `--exports`）的原始证据。其后合入 D10–D20 及第二波模块，最终全量增至 **GCC/Clang 各 507/507**、`--exports` **1227** 行（见 `reports/PROGRESS.md` 与 `logs/word-plan-oqDHtUHG/formal-final-v2/`）。D9 本体验收结论不变。

**验收结论：D9 在“自建来宾样本 + 宿主测试 + 已存元数据”范围内通过（状态：`通过`）。**
- 未授权、未执行：D9.4d 真实 Office 输入的只读预检、真实 Office 执行/GUI、Office 安装或 Darling 前缀修改、系统包安装、联网下载、git 提交/推送。按方案 D9.4d：“无授权则交付工具、合成测试和已有元数据分析，不宣称已预检真实 Word。”
- D8 的 211 项已逐项追踪：**211/211 名称全部保留、相对顺序完全不变、无重复、0 缺失**；合并后正式全量为 **GCC 399/399、Clang 399/399**（净增 188 项新 PASS 用例），两套 PASS 名称与顺序完全一致，`--exports` 各 **1056 行且逐字节相同**。

## 1. 五个子项的结果

| 子项 | 结果 | 证据与交付 |
|---|---|---|
| D9.1 终止器与正常退出 | **通过（自建范围）** | `compat/lifecycle.cpp`、loader 快照验证、`tests/compat/lifecycle/`（34 项 PASS 中覆盖 D9.1 全部正负例）、`reports/d9/d91-d93-notes.md` |
| D9.2 线程局部存储 | **通过（自建范围）** | `compat/tls.cpp`、`tests/compat/tls/`（集成后 `run.sh` 17 项 PASS，`run_host.sh` 宿主 41 项单测 + 8 组多线程驱动测试）、`reports/d9/d92-notes.md` |
| D9.3 C/C++ 析构注册 | **通过（自建范围）** | `compat/lifecycle.cpp` 与 `tests/compat/lifecycle/`（跨库 LIFO、选择性 `dso` finalize、重复/重入/递归注册、异常安全、正常/显式/`_exit` 路径）、宿主 `host_test.cpp` 8 组测试 |
| D9.4 持续非执行预检 | **a/b/c 通过；d 未授权、未执行** | `compat/loader.{h,cpp}`、`preflight.{h,cpp}`（`macho-run --preflight [--json FILE]`）、`tools/compat_preflight.py`、`tests/test_compat_preflight.py`（23 项 OK）、`tests/compat/preflight/`（15 项 PASS）、`reports/d9/D5-METADATA-DELTA.md` |
| D9.5 开源复用验证 | **通过（完成规定实验并给结论）** | `reports/d9/D9.5-REUSE.md`（142 KB，28 个可复现实验源文件在 `tests/compat/reuse/`，总入口 `tests/compat/reuse/run_all.sh`） |

## 2. D9.1 与 D9.3 关键规则与实测

- **终止器表格式**：支持 `S_MOD_TERM_FUNC_POINTERS`（`0x0A`，8 字节步长，校验可读、文件后备、`offset/size` 对齐与范围）。测试用 `__attribute__((section("__DATA,__mod_term_func")))` 生成真实 `0x0A` 节并用 `llvm-readobj` 核验（不是把 `__cxa_atexit` 伪装成终止表）；空的 0 大小节、`__mod_term_func` + 自定义多表均覆盖。
- **快照与预执行拒绝**：完成全图映射、rebase、普通/延迟/弱绑定后、第一个构造函数前收集并校验全部映像的初始化表与终止表目标（必须落在本映像 `__text` 内）。非法终止表反例（空指针槽、指向数据段、指向映像外宿主地址、size 非 8 倍数、addr 8 字节未对齐、超出段文件范围、根程序坏表、后置库坏表）全部 `rc=126`、单行 `macho-run:` 诊断、**0 行初始化器输出**。
- **退出次序（Darwin dyld2 参考）**：`__cxa_atexit`/`atexit` 回调按 LIFO 先执行，随后按映像 `mark_image_initialized` **完成顺序的逆序**执行各映像静态终止表（每个表内按**逆槽序**）。`__cxa_atexit` 与 `__mod_term_func` 交错用 3 库+根+main 精确断言；环内初始化按 D8 SCC 规则，终止按完成逆序。
- **交错与注册语义（参考 FreeBSD `atexit.c`）**：先标记 `called` 再解锁调用（每条注册最多执行一次）、调回调不持互斥锁、回调内新注册项立即按 LIFO 先执行、重入 `__cxa_finalize(NULL)` 不死锁不重复执行当前项、`__cxa_finalize(dso)` 非空精确指针匹配（不触发静态终止器哨兵）。`atexit` 归属映像由 `image_base_resolver` 判定。
- **退出路径区分**：
  - `main` 正常返回（含非零如 37、23）：跑完整退出序列一次，返回码原样保留（`ExitKind::NormalReturn`）；
  - 显式 `exit(42)`：跑析构与终止器并 `fflush` 后 `_exit(42)`；回调中递归 `exit(77)` 不重复跑剩余回调/终止器并以 77 退出；
  - `_exit(43)` / `_Exit`（`__Exit` 亦绑定此语义）：不跑析构、不 flush stdio，立即退出；
  - 加载失败：`126`、单行 `macho-run:` 诊断、无回调执行（预检失败与强导入缺失同样 0 副作用）；
  - 异常终止（如 `abort`）：不跑最终化流程（`___cxa_throw` 等 C++ 异常路径未绑定，属 D12 边界）。
- **参考源码依据**：`upstream/darling/src/external/dyld/src/ImageLoaderMachO.cpp:2515-2555`（`doTermination` 逆槽序）、`dyld2.cpp:1891-1940`（`runAllStaticTerminators` 逆初始化记录数组序、`cxa_atexit` 底部注册）、`ImageLoader.cpp:1626` 起（`recursiveInitialization` 记录 `terminationRecorder`）、`upstream/darling/src/external/libc/stdlib/FreeBSD/atexit.c:190-325`。

### D8 旧断言变更逐项说明（方案 10.1）
`tests/compat/dylib/run.sh` 中原有两项旧期望（均非行为测试反例，只是因“类型存在”而拒绝）：
1. `init_term`（把 4 字节对齐的 `S_INIT_FUNC_OFFSETS` 节类型改为 `0x0A`）：期望从 `'terminators are unsupported'` 改为 `'invalid terminator section'`（因为该节地址不满足 8 字节指针对齐）。同时新增真正的正例（`lifecycle` 的真实 `0x0A` 节 14+ 组）与其他错误终止表反例。
2. `init_tls`（把节类型改为 `0x15`）：期望从 `'thread-local storage is unsupported'` 改为 `'thread-local initializer callbacks are unsupported'`（按 D9.2 第 4 条，线程初始化回调继续显式拒绝，不作为通用 TLS 一刀切拒绝）。

## 3. D9.2 支持形式与仍被拒绝/未支持形式（D9 验收明确要求列出）

**已支持并验证**：
- `MH_HAS_TLV_DESCRIPTORS`（含纯导入 `__thread` 但本映像无本地 TLS 节的合法 dylib）；`S_THREAD_LOCAL_REGULAR`（`0x11` 初值，含指向共享全局的 rebased 指针初值 `__thread int *p = &global`）、`S_THREAD_LOCAL_ZEROFILL`（`0x12` 零初值）、`aligned(64)` 特殊对齐（`posix_memalign` 按模板最大对齐分配，实测 `% 64 == 0`）；`S_THREAD_LOCAL_VARIABLES`（`0x13` 24B 描述符）、`S_THREAD_LOCAL_VARIABLE_POINTERS`（`0x14`）；导出 kind `KIND_THREAD_LOCAL`（`0x01`，`compat/macho_exports.cpp` 已放行，并拒绝 `THREAD_LOCAL|REEXPORT` 非法组合，`dylib` 套件有正反例）。
- 跨库 `extern __thread` 绑定到提供者描述符地址；同线程多次取址一致；多线程并发互不串值；跨库访问落在同一镜像的同一线程块偏移；线程退出后新线程恢复初值且旧线程块被 `pthread_key` 析构释放（`stats().total_thread_frees` 增长验证）；D11 合入后还通过了真实来宾 `pthread_create` 线程上的 TLS 隔离与 C++ `thread_local` 析构测试（`thread/run.sh` 12 项 `skipped=0`）。
- x86_64 Darwin thunk 调用约定：`guest_tlv_thunk` 汇编跳板返回地址在 `%rax`，保留 `rdi/rsi/rdx/rcx/r8-r11` 与 `xmm0-xmm7`（专门来宾内联/汇编魔数测试 `tls_register_preservation` 通过）；不把 Darwin 描述符解释为 ELF TLS，也不改宿主 `%gs`。
- 防御：未知/NULL/错位描述符指针、分配失败注入（`macho_tls_test_fail_alloc`）在子进程中均以诊断退出 `126`，不返回野指针。

**仍显式拒绝或未支持（不整体放开 TLS 检查）**：
- `S_THREAD_LOCAL_INIT_FUNCTION_POINTERS`（`0x15`）：节布局阶段即以 `thread-local initializer callbacks are unsupported` 拒绝（`rc=126`）。
- 非法 TLS 节/描述符（`offset >= template_size`、巨大溢出 offset、0 长度模板带描述符、描述符 size 非 24 倍数/为 0、addr 未 8 对齐、align 指数非法如 20 或地址不对齐、段 `PROT_EXEC`/缺读权限/只读不可写描述符段、超出段文件/VM 范围、重复注册描述符）全部预执行拒绝，且**零部分写入**（两阶段先全验后写）。
- 不支持 TLS 相关符号强导入时在 `bind` 阶段 `missing import` 拒绝（测试用未实现测试符号 `_tls_dtor_impl_not_bound_test` 反例验证）。
- 以下三项 D9.2 原负例断言在 D11 合入后发生**有理由的预期变更**（按方案 10.1 记录于此）：
  1. `tls_neg_missing_cxa_thread_atexit`（原期望 `missing import`）→ 替换为 `tls_thread_atexit_cxa_import_executes`（期望导入成功且 `__cxa_thread_atexit` 返回 0 正常执行）；
  2. `tls_neg_missing_tlv_atexit`（原期望 `missing import`）→ 替换为 `tls_thread_atexit_tlv_import_executes`（期望 `_tlv_atexit` 绑定执行成功）；
  3. `tls_exports_no_unsupported_tls_atexit`（原期望 `--exports` 不含）→ 替换为 `tls_exports_thread_atexit_bound`（期望 `--exports` 包含 `___cxa_thread_atexit` 与 `__tlv_atexit`）。
  理由：D11（`compat/threading.cpp`）已实现线程局部析构并在多线程 worker 退出/`pthread_exit` 时执行（`thread/run.sh` 有正向生命周期测试）。替代负例新增 `tls_neg_tls_unbound_strong_import`（仍要求未实现强导入在 ctor/main 前以 126 单行诊断拒绝且 0 副作用）。`___cxa_thread_atexit`/`__tlv_atexit` 与进程级 `___cxa_atexit` 符号不同，互不混淆。

## 4. D9.4 预检与证据格式

- **接口**：`macho-run --preflight [--json FILE] TRUSTED_MACH_O [args...]`；ok 时退出 0，拒绝时退出 126；不带 `--json` 时 stdout 输出单一 JSON 文档（无其他文本），带 `--json` 时写入文件且 stdout 为空。
- **非执行保证**：`map_and_rebase(false)` 只赋 `PROT_READ|PROT_WRITE` 页权限，`seal(false)` 移除 `PROT_EXEC`；从不调用构造函数、`main`、终止器、TLS thunk 或任何来宾地址。宿主核验 `tests/compat/preflight/noexec_check.cpp` 在 `/proc/self/maps` 中检查所有来宾映像地址范围**没有任何 `x` 段**（15 项中 `preflight_no_exec_mappings` 通过）；带 `CTOR_SIDE_EFFECT`/`MAIN_SIDE_EFFECT` 打印的样本在预检中零来宾输出。
- **证据区分**：JSON `evidence_kind` 严格区分 `历史静态推断 / 当前解析实测 / 自建执行 / 真实执行`；`tools/compat_preflight.py check-schema` 拒绝未知证据种类、绝对临时路径泄漏与内存地址泄漏、字段矛盾；`compare` 在两边 `evidence_kind` 不同时强制 `equivalent=false`；`from-d5` 生成的历史证据强制标 `历史静态推断`，旧 JSON 没有的细节标 `"未知"`。
- **确定性与阶段语义**：`parse_id → paths_budget → dependency_graph → map_relocate → bind → tables_tls → metadata_runtime` 七阶段。成功预检 `stages_completed` 为前 6 项、`unreached_stages` 为 `["metadata_runtime"]`；失败报告 `stopped_at`（stage/code/library/symbol/strength）及未到达阶段。同一输入在 4 种 cwd/相对路径/绝对路径组合下预检 JSON **逐字节相同**。
- **过程中发现并修复的真实缺陷（记录备查）**：
  1. Agent C 实测发现 `preflight.cpp` 初版在 `try` 块内析构 `LoadedProgram` 后解引用 `ordered` 裸 `Image*`（use-after-free SIGSEGV）及 `hit = ok` 逻辑导致阶段列表错误——主集成者修复并在 `ws-d9` 重测 15/15 通过。
  2. 主集成者全模块 ASan 宿主测试发现同一宿主进程连续两次调用 `run_preflight_json` 时，第 1 次映射释放后第 2 次 `mmap` 复用同一地址，命中 `guest_tls` 全局旧描述符表报 `duplicate TLS descriptor`——修复为在 `LoadedProgram::validate_tables_and_tls`（每实例一次、注册任何表之前）统一调用 `guest_lifecycle::reset()` 与 `guest_tls::reset()`。修复后 ASan+LSan（`detect_leaks=1`）下重复预检与执行均通过，且全套 399 项双编译器回归复验通过。
- **未授权项**：D9.4d 对真实 Word 的只读预检未获得第 3.3 节要求的单独授权（应用、版本、目录、读取范围、输出位置单独确认），**未执行**。`reports/d9/D5-METADATA-DELTA.md` 与 `reports/d9/BINDING-DELTA-SUMMARY.md` 仅基于已存 D5 元数据与当前 `--exports`，属于 `历史静态推断`。

## 5. D9.5 复用决策摘要（详见 `reports/d9/D9.5-REUSE.md`）

| 候选 | 结论 | 核心证据 | 许可证 / 分发要点 |
|---|---|---|---|
| 宿主 zlib（zlib-ng 1.3.1） | **采用** | `z_stream` 112B 布局与 SDK LP64 一致，版本首字符 `'1'` 兼容校验通过；已在 D13 完成 15/15 强导入绑定与行为验证 | zlib 类许可证（以宿主包许可证文件为准，发布前核对源码提供/声明义务） |
| 宿主 SQLite 3.55.0 | **采用** | C API 全是不透明指针与 SysV 标量，`sqlite3_threadsafe()!=0`；已在 D13 完成 55/55 绑定与事务测试 | SQLite 公有领域（public domain） |
| 宿主 libxml2 2.15.4 | **薄适配** | `xmlAttr` 尾部字段 size 差异（SDK 96 vs host 104）等由结构偏移核对与窄适配处理；强制 `XML_PARSE_NONET` + 拒绝外部实体 loader 防 XXE/远程拉取；已用于 D13 | libxml2 2.13+ MIT 许可证（保留版权与许可文本） |
| 系统 GNU `libobjc.so.4` | **拒绝** | GNU 运行时用 `objc_msg_lookup`，符号/元数据 ABI 与 Apple `objc_msgSend` 不同 | GPLv3 with runtime exception（GNU 运行时）/本方案不采用 |
| 本地 cctools 附带的 libobjc2 **1.7** | **拒绝**（作为接收 Apple Mach-O 二进制的运行时） | 自身 `gnustep-1.7` ABI 消息、`+load`、category、销毁实测正常；但 `-fobjc-runtime=gnustep-2.0` 缺 `__objc_load` 链接失败；`macosx-10.15` Apple ABI 目标类不注册、操作类结构在隔离子进程 `SIGSEGV`（结论限于本地 1.7 快照，未联网下载 2.x） | 见 `D9.5-REUSE.md` §2.2.3 实测许可证记录 |
| Apple `objc4` 源码 | **暂缓** | ABI 原生匹配但深绑 `dyld` SPI、Mach VM、Darwin `pthread`/锁内部实现，移植估算 4–8 人周（基于源码依赖计数） | Apple Public Source License 2.0（APSL-2.0），需保留声明与源码义务合规 |

## 6. 正式回归、用例追踪与宿主检查记录

### 6.1 正式仓库根目录全量自建回归（方案 10.2 流程）
命令（根目录执行，独立 `HOME`/`TMPDIR`，`ulimit -c 0`、stdin `</dev/null`、顺序强制 `-B -j4`）：
```
bash tests/test_compat.sh -B -j4 CC=gcc CXX=g++
bash tests/test_compat.sh -B -j4 CC=clang CXX=clang++
```
正式验收记录目录：`logs/word-plan-oqDHtUHG/formal-wave1-final/`（每轮已保存 `macho-run.{gcc,clang}`、`.log`、`.rc`、`.cases`、`.exports` 及 `track-{gcc,clang}.json`）。D8 旧默认运行器备份在 `logs/word-plan-oqDHtUHG/before/macho-run.d8`（SHA-256 `d4ac3f81...ca510`）。

| 指标 | GCC | Clang |
|---|---:|---:|
| 退出码 `.rc` | 0 | 0 |
| PASS 用例数 | **399** | **399** |
| 最终标记 | `COMPAT_RESULT PASS` | `COMPAT_RESULT PASS` |
| D8 基线 211 缺失 / 乱序 / 重复 | 0 / 否 / 0 | 0 / 否 / 0 |
| 相对 D8 新增 PASS 数 | +188 | +188 |
| `--exports` 行数 | 1056 | 1056 |

- 两编译器 PASS 用例名与顺序比较：`compat_case_track.py compare` 返回 `equivalent_names=true`、`equivalent_order=true`、重复 0。`.exports` 逐字节 `cmp` 相同。
- 运行器 SHA-256：GCC `9af70b7000b487e95b98ba0323fe289fb9a57bd0914198c3fe2c552a30cb7c5e`；Clang（即当前 `build/compat/macho-run`）`30b2ac58caafa501b7ebfa46e35aa81c6c742496a972b3fdeaf7a8d1877f3d2a`（两份导出文本相同）。
- `.stderr` 仅 175 字节，为 bash 对 `tests/compat/cxx/run.sh` 内**有意触发 `SIGABRT` 的 pure-virtual 负例**打印的作业通知行，两套完全一致。
- `git diff --check`、`bash -n tests/test_compat.sh`、`bash -n tests/compat/dylib/run.sh` 通过；纯 Python 测试：`tests/test_compat_startup.py`、`tests/test_compat_preflight.py`（23 tests）、`tests/test_ooxml_check.py`（15 tests）、`tests/test_compat_case_track.py`（6 tests）全部 `OK`。

### 6.2 宿主内存与竞态检查（单独列示，不混入 399 项计数）
| 检查 | 命令 / 位置 | 结果 |
|---|---|---|
| TLS 宿主单测 + 多线程驱动（ASan+UBSan+LSan） | `SANITIZE=1 ... tests/compat/tls/run_host.sh` | 单测 **41/41**，宿主驱动 **8/8** 组，`detect_leaks=1` 零泄漏零报告（`ws-d9/tls-host-asan.log`） |
| 生命周期宿主测试（ASan+UBSan+LSan） | `host_test.cpp` + `lifecycle.cpp` | **8/8** 组通过，含异常释放锁与并发 finalize |
| C++ guard/new 宿主测试（ASan+LSan+UBSan） | `tests/compat/cxx/run.sh` 内嵌执行 | 10 组全过（并入 399 项 PASS 中） |
| ObjC 宿主元数据/生命周期测试（ASan+UBSan） | `tests/compat/objc/run.sh` 内嵌执行 | `PASS host_unit_asan_ubsan`（并入 399 项） |
| D11 pthread/Blocks/队列 宿主竞态 TSan + ASan | `tests/compat/thread/run-host-race.sh` | `PASS thread_host_tsan`、`PASS thread_host_asan_ubsan`（集成后在正式根目录重跑亦通过，`formal-wave1/thread-race-root.log`） |
| D20 CoreText 宿主压力（ASan+LSan+UBSan） | `tests/compat/coretext/host_asan.sh all`（GCC 与 Clang） | 1000 次迭代 × 4 线程，`HOST_STRESS_OK`，0 泄漏 0 UB，`PASS host_asan_gcc`、`PASS host_asan_clang` |
| `libsystem_extra` 无锁队列/自旋锁（ASan+UBSan 与 TSan） | `tests/compat/host/libextra_stress.cpp` | 两者均 `LIBEXTRA_STRESS_OK`，TSan `rc=0` 零告警 |
| 全模块链接 loader 的 ASan/UBSan/LSan 预检与执行 | `tests/compat/host/run_asan.sh` | `HOST_PREFLIGHT_ASAN_OK`、`HOST_EXEC_ASAN_OK`、`ASAN_LOADER_RUNS_OK`（同一宿主进程连续两次预检确定性、零 `x` 页、构造器零副作用、退出码 37 精确） |

未执行项：Valgrind/Helgrind（未运行，非本机必测项）、真实应用任何动态检查（未授权）、X11/GUI 测试（未授权）。

## 7. 回滚办法与下一项

- 回滚：本轮未执行任何 `git commit`；开工前全部 48 个非忽略变更/新增文件与 D8 运行器备份在 `logs/word-plan-oqDHtUHG/before/`。如需恢复 D8 已验收运行器，仅从备份复制二进制回 `build/compat/macho-run`（不影响用户源码）；如需回退源码，按本报告与 `PROGRESS.md` 增量说明逐项恢复对应模块文件，绝不使用 `git checkout/reset` 覆盖用户原有未提交 D1–D8 改动。
- 下一项：D9 完成后主集成者继续推进 D10/D11/D13 验收合入（其模块已在本轮 399 项中同时通过）与 D12 异常展开攻关、D15 Foundation 桥接等后续探索，同时重算 D5 差异并维护阻塞表。
