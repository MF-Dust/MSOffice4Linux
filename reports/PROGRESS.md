# 方案 C 进度登记、文件所有权与阻塞台账

本文件按 [WORD-EXECUTION-PLAN.md](../docs/WORD-EXECUTION-PLAN.md) 第 2.2、3.2、10.4 节维护。
状态仅取：`待开始`、`进行中`、`部分验证`、`阻塞`、`通过`。
代码完成但缺运行证据标为 `部分验证`；下一阶段探索不改上一阶段状态；`通过` 只覆盖本行“目标样例 / 范围”列明并实际运行的证据范围，不外推到真实 Office。

## 当前总览（最终集成验收已完成；真实 Office 步骤保持未授权/未执行）

- **最终正式全量自建回归**（仓库根目录 `tests/test_compat.sh -B -j4` 强制重建）：**GCC 507/507 PASS、Clang 507/507 PASS**，退出码均为 0，末行 `COMPAT_RESULT PASS`；两编译器 PASS 用例名与顺序完全一致（`tools/compat_case_track.py compare` `ok=true`），`--exports` 各 **1227 行**且逐字节相同、零重复；D8 的 **211/211** 项全部按原顺序保留（0 缺失），净新增 296 项 PASS。正式日志与运行器在 `logs/word-plan-oqDHtUHG/formal-final-v2/`（GCC runner SHA-256 `d3bc1c7ab7adee4e98a85281fc1d7d21324a6c35c09933966906cea7cce6c834`；Clang 与当前默认 `build/compat/macho-run` 一致，SHA-256 `913bc8131cf0f99cc48aadd247e469efd78c595e87fa9b4f0d5591a81864eadd`）。阶段报告里 312/350/399/421 等数字分别是各阶段合入时点的历史验收记录。
- **干净检出模拟（无 `upstream/`、无 `logs/`、无 `build/`、无 Office）**：仅复制 `compat/ docs/ reports/ tests/ tools/` 到 `/tmp` 全新目录运行完整 `tests/test_compat.sh -B -j4`，GCC 与 Clang 也各 **507/507 PASS**（SDK 常量快照回退生效）；Python 自包含测试 `test_compat_preflight.py`（23）、`test_ooxml_check.py`（15）、`test_compat_case_track.py`（6）、`test_compat_startup.py`（11）全部 OK。日志保存在 `formal-final-v2/clean-{gcc,clang}.log`。
- **宿主 sanitizer 汇总（全部 `rc=0`）**：D11 线程/Blocks/队列 TSan+ASan（`PASS thread_host_tsan`、`PASS thread_host_asan_ubsan`）；CoreText 双编译器 ASan+LSan+UBSan（1000 次×4 线程）；Q 的 CF PropertyList/字符集 ASan（`external_entity_loads=0`）；R 的 RunLoop/通知 ASan+TSan（`PASS cfrunloop_host_asan`、`PASS cfrunloop_host_tsan`）；D12 异常桥自带 50 轮 ASan 加载/卸载测试（并入 507 项）+ 主集成者全模块 ASan 连续 3 轮加载/执行/析构卸载后再做宿主 C++ throw（`POST_UNLOAD_HOST_THROW_OK`）；ObjC 宿主 ASan、Foundation 双编译器 ASan（均并入 507 项）。
- **D5 强导入静态命中（`历史静态推断`，非真实应用运行）**：Word **382 → 919 / 3,957**（未绑定强导入 3,575 → **3,038**），Excel 373 → **883 / 3,607**（3,234 → **2,724**），PowerPoint 373 → **878 / 3,738**（3,365 → **2,860**）。强加载必需系统安装名 `provides_library` 认可数从 9/44 升至 **12/44**（仍有 **32** 个强必需系统库在 `parse_id` 会被拒，且已认可的 `libc++`/`Foundation`/`libxml2`/`libresolv` 仍有未绑强导入会在 `bind` 阶段拒绝）。明细见 `reports/d9/BINDING-DELTA-SUMMARY.md` 与重新生成的 `D5-METADATA-DELTA.md`。
- **真实 Word 只读非执行预检（已获用户单独授权并执行，`当前解析实测`）**：用户对本机选项 A（`dprefix-m7/Applications/Microsoft Word.app`）回复“`A 同意`”，授权范围严格限定为包内 `Info.plist` 与启动依赖路径 Mach-O 文件的只读非执行预检、脱敏报告写到 `logs/real-preflight/`。先核对 `Info.plist` 版本实测为 **16.16.27**（`CFBundleVersion` `16.16.20101200`）、主程序薄 x86_64。最终 Clang 与 GCC runner 执行 `macho-run --preflight` 均返回 **126**（stdout/stderr 为 0），两份 JSON 逐字节一致且通过 `check-schema`：**首阻塞为 `parse_id` 主程序 ordinal 46 强加载 `LC_LOAD_DYLIB` `AppKit.framework` 报 `unsupported library: /System/Library/Frameworks/AppKit.framework/Versions/C/AppKit`**，`stages_completed=[]`（尚未打开任何框架文件）。`LD_PRELOAD` 只读审计证明两次均只以 `O_RDONLY` 打开 `Contents/MacOS/Microsoft Word` 一个文件、**0 写模式打开、0 包外打开**；`Info.plist` + 67 个启动候选 Mach-O 共 **68 个文件**的 SHA-256 运行前后 **0 变化**。详见 [`reports/d9/D9.4d-REAL-PREFLIGHT.md`](d9/D9.4d-REAL-PREFLIGHT.md)（报告内为相对路径脱敏）。
- **被检 Word 预检结论与 D25/D26 边界**：被检真实 Word **预检未通过**（强加载 AppKit 未支持）；补充只读静态依赖遍历（仅限包内 `MacOS`/`Frameworks` 67 个候选文件，0 个 `PlugIns` 文件，加载命令 0 个被拒）显示 44 个强必需系统安装名中仅 12 个被 `provides_library` 认可，当前 normal/lazy bind 流去重 3,951 个强导入中命中 916、缺失 3,035（与 D5 列表口径 919/3,038 的差异来源已在报告解释）。**D25 保持 `待开始`（未通过），未进入 D26**。
- **真实用户操作通过数**：**0**。未执行任何真实 Office 初始化器/入口/`+load`/GUI/文档操作（D26–D32 未授权未执行）；**Xvfb 隔离显示授权用户未授予，本轮未启动 Xvfb 或连接任何显示会话**；发布/系统安装/git 提交推送未授权。

## 0. 本轮范围与权限（批次 0）

- **用户指令**：`完成docs/WORD-EXECUTION-PLAN.md`。
- **已授权并执行**：核对 D8 留存记录、备份工作区与默认运行器；在仓库内编译自有宿主代码；生成并限时运行仓库自建 Mach-O 样本（关闭 stdin 与 core dump，独立临时目录与 `HOME`/`TMPDIR`）；读取已存 D5 JSON/TSV 元数据与自建 `--exports`；宿主 ASan/UBSan 检查；读取 `upstream/` 中已存在的开源源码与 SDK 头文件做参考（不修改 `upstream/`）。
- **未授权 / 未执行**：
  - 批次 0 初始时：真实 Office / 包内系统库读取扫描或 D9.4d、D25 真实只读预检未授权。**后续变更**：用户在会话后段对本报告列出的选项 A 明确回复“`A 同意`”，单独授予对 `dprefix-m7/Applications/Microsoft Word.app` 的只读非执行预检权限（仅限 `Info.plist` 与启动依赖路径 Mach-O 文件），该授权已在本次严格执行（审计与哈希证明无写入、无越界读取、无执行）。除该 A 路径的只读非执行预检外，其余真实 Office 扫描、真实执行/GUI、B 路径预检与 Xvfb 仍未授权未执行。
  - 真实 Office 执行、初始化、GUI、授权服务交互（D26–D32）。不从 Darling 路径运行或计入本计划。
  - 安装系统包、联网下载组件、修改系统配置、修改 Office 安装或 Darling 前缀、读写真实剪贴板/钥匙串/通讯录/位置。
  - `git add` / `commit` / `push`。
- **基线与备份**：
  - 开工 `HEAD=9610832`（`main`），工作区含 D1–D8 未提交改动。`docs/WORD-EXECUTION-PLAN.md` 为开工前已存在的未跟踪文件（因此 D8 的 `verify.py` 中“恰好 46+1 个变更文件”断言在当前工作区不成立；D8 `pre-runtime.sha256` 46 项全部匹配，默认运行器 SHA-256 为 `d4ac3f81874a62393b2798be46915f2172e41f4e624560d1e16ec0b8735ca510`）。
  - 本地备份与机器日志目录：`logs/word-plan-oqDHtUHG/before/`（48 个非忽略变更/新增文件逐字节备份与 `files-before.sha256`、`tracked.diff`、D8 运行器 `macho-run.d8`、D8 211 项 PASS 名单）。
  - 回滚原则：仅回滚本轮改动的源码文件，绝不回退用户源码、Office 安装、Darling 前缀或未知目录；默认运行器 `build/compat/macho-run` 只有在双编译器正式回归通过后才更新，并保留上一已验收版本。

## 1. 文件所有权登记（每个任务一个写入者）

| 角色 / 负责人 | 独占写入范围 | 输入 | 预期返回值 / 交付 | 测试命令 |
|---|---|---|---|---|
| 主集成者 | `compat/macho_run.cpp`、`compat/loader.h`、`compat/loader.cpp`、`compat/bindings.h`、`compat/bindings.cpp`、`compat/Makefile`、`compat/lifecycle.h`、`compat/tls.h`、`tests/test_compat.sh`、`tests/compat/dylib/run.sh`、`reports/PROGRESS.md`、`reports/BLOCKERS.md`、最终 README/HANDOFF/PLAN | D8 基线、各角色交付头文件实现与测试 | 加载器分离、预检模式、绑定与回归合入、顺序全量回归 | 见各阶段验收命令与 `tests/test_compat.sh` |
| A：生命周期 | `compat/lifecycle.cpp`、`tests/compat/lifecycle/**`、`reports/d9/d91-d93-notes.md` | `compat/lifecycle.h`、`compat/loader.h` | 终止器、`__cxa_atexit`/`__cxa_finalize`/`atexit`/`exit` 实现与自建来宾测试脚本；测试全过退出 0 | `bash tests/compat/lifecycle/run.sh <runner>` |
| B：线程与 ABI（先 TLS） | `compat/tls.cpp`、`tests/compat/tls/**`、`reports/d9/d92-notes.md` | `compat/tls.h`、`compat/loader.h` | TLV 布局验证、描述符与按线程分配/清理、保留寄存器的 thunk、来宾与宿主线程测试；退出 0 | `bash tests/compat/tls/run.sh <runner>` |
| C：预检与证据 | `tools/compat_preflight.py`、`tests/test_compat_preflight.py`、`tests/compat/preflight/**`、`reports/d9/d94-evidence-notes.md`、`reports/d9/D5-METADATA-DELTA.md` | D9.4 预检 JSON、只读 D5 JSON/TSV、自建 `--exports` | 证据格式转换/比较工具、合成测试、D5 元数据差异与首阻塞分析；退出 0 | `python3 -B tests/test_compat_preflight.py`；`bash tests/compat/preflight/run.sh <runner>` |
| D：组件复用 | `tests/compat/reuse/**`、`reports/d9/D9.5-REUSE.md`（机器原始日志写 `logs/` 各自子目录） | 本机已装 zlib/SQLite/libxml2、本地 libobjc2/objc4/libcxx 源码与 SDK 头文件 | D9.5 复用与 ABI 对照表、最小实验脚本与真实输出；未安装组件只记录缺口 | 见 `reports/d9/D9.5-REUSE.md` 复现命令 |
| E：OOXML 结构基础 | `tools/ooxml_check.py`、`tests/compat/ooxml_gen.py`、`tests/test_ooxml_check.py`、`reports/d9/ooxml-notes.md` | Python 标准库、自建样本 | W0–W4 / E0–E4 / P0–P4 自建样例生成器与四项结构校验器、正反例测试；退出 0 | `python3 -B tests/test_ooxml_check.py` |

| J：Objective-C 原型 | `compat/objc_rt.h`、`compat/objc_rt.cpp`、`tests/compat/objc/**`、`reports/d14/d14-notes.md` | 本地 SDK 与 objc4 只读参考头、Clang 编译的自建 `.m` 夹具 | Apple ObjC ABI 最小运行时原型、loader hook patch（仅报告与 `tests/compat/objc/` 内）与自建测试 | `bash tests/compat/objc/run.sh <runner>` |
| K：二维绘制补充 | `compat/cg_extra.h`、`compat/cg_extra.cpp`（可选 `compat/cg_jpeg.c`）、`tests/compat/cgextra/**`、`reports/d19/d19-notes.md` | 现有 CG/CF 源码、libjpeg、SDK CG 头 | 无损/有损像素测试、JPEG 解码、mask/blend/layer/透明度层与 PDF 检查 | `bash tests/compat/cgextra/run.sh <runner>` |
| L：CoreText 原型 | `compat/coretext_min.h`、`compat/coretext_min.cpp`、`tests/compat/coretext/**`、`reports/d20/d20-notes.md` | Fontconfig、FreeType、HarfBuzz、ICU、现有 CF/CG | 字体回退、UTF-16 簇/光标、断行、屏幕/PDF 基线对照与 ASan 测试 | `bash tests/compat/coretext/run.sh <runner>` |

并行构建规则：所有子任务使用独立 `OUT`、`HOME`、`TMPDIR`（位于各自 `logs/agent-*` 下）和各自私有源码快照构建，不运行或覆盖共享 `build/compat/macho-run`。正式完整回归只由主集成者串行执行。

## 2. 阶段进度登记表

| 阶段 | 负责人 | 依赖 | 目标样例 / 范围 | 当前状态 | 最近证据 | 未决授权 | 下一动作 |
|---|---|---|---|---|---|---|---|
| D1–D8 | 主集成者 | — | 自建加载器、弱合并、路径、SCC、重导出、预算 | 通过 | D8 双编译器各 211/211（`logs/loader-d8-PAwfWEZ4/runtime-vnyKTeuX/`），本轮开工前 SHA 核对一致 | 无（历史已验收） | 保留回归，逐项追踪 D8 的 211 项 |
| D9.1 终止器与退出 | A + 主集成者 | D8 | 自建主程序/多库/环/非零返回/坏终止表 | 通过 | 集成后 lifecycle 34/34（含 D9.1 全部正反例），正式根目录 GCC/Clang 各 399/399（`reports/d9/D9-ACCEPTANCE.md`） | 无（自建范围已授权） | 保持回归 |
| D9.2 TLS | B + 主集成者 | D8 | 初值/bss/64B 对齐/跨库/宿主多线程屏障驱动 | 通过 | tls 17/17（含 D11 后预期变更记录），宿主 ASan 41 单测 + 8 驱动组全过，`d92-notes.md`/`D9-ACCEPTANCE.md` | 无 | 保持显式拒绝 0x15 与未支持形式 |
| D9.3 析构注册 | A + 主集成者 | D9.1 | 双库交错、选择性 finalize、回调内注册 | 通过 | lifecycle 34/34 + 宿主 8 组并发/异常测试通过 | 无 | 保持回归；`atexit_b` 不绑定 |
| D9.4 非执行预检 | 主集成者 + C | D8（汇合 D9.1/9.2/9.3） | 自建正反例预检、证据比较、D5 元数据对照 | 通过 | 工具侧 a/b/c/d 完成：自建预检 15/15 + Python 23 tests OK；经用户“`A 同意`”单独授权后 D9.4d 在 Word 16.16.27 只读非执行实测首阻塞 `parse_id` AppKit 强加载（双编译器 JSON 一致、0 写打开、68 文件 SHA 不变，`d9/D9.4d-REAL-PREFLIGHT.md`） | 无（D9.4d 只读预检已获单独授权并完成；被检 Word 预检结果 ok:false 属目标侧阻塞，另见 D25） | 保持工具非执行边界；D25 放行需先解决 AppKit 等 32 个强加载库与 3,035 个 bind 流强导入缺口 |
| D9.5 复用验证 | D + 主集成者 | D8 | zlib/SQLite 对照、ObjC 消息与销毁实验、ABI/许可证表 | 通过 | `reports/d9/D9.5-REUSE.md`：zlib/SQLite 采用、libxml2 薄适配、GNU libobjc 与本地 libobjc2 1.7 拒绝、objc4 暂缓；28 个实验脚本在 `tests/compat/reuse/` | 未安装系统包/未联网 | D14 路线按结论走自建 Apple ABI 原型（J 已做） |
| D10 libSystem/文件/时间/内存 | F + 主集成者 | D9（隔离模块提前开发） | 自建 POSIX/文件/Unicode/错误码/stat/dirent/时间用例 | 通过 | posix 32/32（GCC/Clang），正式全量 399/399；`reports/d10/D10-ACCEPTANCE.md` | 无（自建范围） | 保留未绑定 mprotect/statfs/socket 等边界；后续按 Word 缺口追加 |
| D11 pthread/Blocks/队列 | H + 主集成者 | D10（隔离模块提前开发） | 并行 once、TLS 隔离、同步原语、Blocks 生命周期、队列顺序 | 通过 | thread 12/12 skipped=0（与真 TLS 与 lifecycle 联测），TSan+ASan 宿主检查 PASS，`reports/d11/D11-ACCEPTANCE.md` | 无（自建范围） | 保持未绑定 pthread_cancel/dispatch_source_*；如需更多 dispatch API 另立窄适配 |
| D12 C++ ABI/异常 | I + D + M + 主集成者 | D11（guard/new 独立开发） | guard、new/delete、跨库异常展开与非 std 类型捕获 | 部分验证 | cxx 22/22 + unwind 19/19（0 skipped：跨库 int/自定义类/继承/多重继承偏移 `Base&`/重抛/guard 失败重试/6 线程并发、50 轮 ASan 加载卸载全过）；libc++ 标准库本体仅 26/406 静态命中，`MODE_DWARF` 显式拒载；`reports/d12/D12-STATUS.md` | 无（自建范围） | 保持 std 异常与 `MODE_DWARF` 显式边界；如未来推进 libc++ 本体另立专项 |
| D13 通用库/DB/XML | G + E（OOXML）+ 主集成者 | D10（隔离模块提前开发） | zlib 往返/截断、SQLite 提交/回滚、XML 命名空间/错误定位 | 通过 | commonlib 16/16（0 网络连接、XXE canary 零泄漏）+ OOXML 15 tests OK；`reports/d13/D13-ACCEPTANCE.md` | 无（自建本地输入） | 记录 `_xmlCleanupParser` 未绑与 2 个 `xmlBuf*` 仅静态；后续补齐或保留阻塞 |
| 横向 CommonCrypto / libresolv / Accelerate | O + 主集成者 | D10（窄适配模块） | AES/摘要/HMAC/PBKDF2/MD2 与离线 DNS 解压/跳过 | 部分验证 | CommonCrypto D5 libSystem 强导入 **37/37** 已绑且行为测试（28/28 cryptoextra + MD2 414 向量测试 PASS）；libresolv 2/5；Accelerate 保持 7/10（3 SIMD ABI 未证实不绑）；`reports/horizontal/HORIZONTAL-STATUS.md` 与 `crypto-accel-notes.md` | 真实网络 DNS/钥匙串/授权未授权 | Security.framework 232 强导入仍开放 P1 阻塞 |
| D14 Objective-C | J + D + 主集成者 | D12、D9.5（隔离原型提前） | Apple ObjC ABI 类注册/消息/nil/super/生命周期 | 部分验证 | 原型通过 D14 原文全部自建子项（objc 11/11）；Word `libobjc` 静态命中升至 **39/93**（含同地址 `NSObject` 类身份）；协议/ARC/weak/ObjC 异常未支持、前置 D12 未全量通过；`reports/d14/D14-STATUS.md` | 真实 Office 执行未授权 | 记录原型边界；未把强导入假桩补满 |
| D15 Foundation | N + 主集成者 | D14（隔离桥接原型提前） | 字符串、容器、数值、数据、URL、生命周期与桥接 | 部分验证 | Foundation 原型 38/38（GCC/Clang，含字面量/组合/代理对、跨库对象、键复制值持有、嵌套池、越界安全、双编译器 ASan）；无 NSError 等类；`reports/d15/D15-STATUS.md` | 真实 Office 未授权 | 保持最小桥接边界；`NSLog` 等 185 个 Word Foundation 强导入未满足 |
| D16 文件服务/通知/RunLoop | R + 主集成者 | D15、D11（CF RunLoop 子集提前开发） | CFRunLoop 定时器/源/唤醒与本地通知中心子集 | 部分验证 | cfrunloop 8/8（GCC/Clang）+ 宿主 ASan 与 TSan 均 PASS；`CFNotificationCenter` 本地中心在通知中移除观察者不崩；`reports/d16/D16-STATUS.md` | 无 | Foundation `NSFileManager`/NSRunLoop 桥接与“文件不可读”上层负例未做 |
| D17 CF/NS 桥接 | N + Q + R + 主集成者 | D15 | CF 补齐与显式 CF↔NS 桥接 | 部分验证 | Q 的 cfextra 14/14（16 个命中 Word CF 缺失强导入）+ N 的显式 CF 桥与常量字符串；Word CF 静态命中 **209/596**；`reports/d17/D17-STATUS.md` | 无 | 非完全 toll-free 指针强转桥接；CFRunLoop 等已绑项行为通过，Stream/Bundle 等仍缺 |
| D18 Bundle/资源/本地化/辅助服务 | 待定 | D16、D17 | 自建 `Info.plist`、资源回退、路径边界 | 待开始 | — | 无 | 待 D16/D17 |
| D19 二维绘制与解码 | K + 主集成者 | D10（隔离模块提前开发） | 几何/像素/PDF 差异 | 部分验证 | cgextra 14/14（JPEG 严格解码/mask/layer/blend/透明度层/差异图/PDF 2 页 17 像素精确）；Word CG 静态命中 211/286；`reports/d19/D19-STATUS.md` | 无 | 图案空间、CMYK、PDF 页面渲染与打印路径等未实现项保留缺口 |
| D20 CoreText/字体/排版 | L + 主集成者 | D19、D17（隔离原型提前） | 固定字体断行、UTF-16 光标、回退 | 部分验证 | coretext 11/11、宿主 ASan 1000×4 零泄漏；但字体枚举 CTFontCollection 未实现；`reports/d20/D20-STATUS.md` | 无 | 按需补字体枚举/traits/完整 UBA 或保留限制 |
| D21 AppKit 窗口/视图/响应链 | 待定 | D18、D20 | 离屏窗口/视图/焦点/菜单/关闭事件模型 | 待开始 | — | 无 | 未开工 |
| D22 Linux 显示后端 | 待定 | D21 | 隔离 X11 显示会话几何/首帧/重绘/退出 | 待开始 | 宿主有 `Xvfb` 与 X11 开发库 | GUI 显示会话授权未单独确认 | 未开工 |
| D23 输入法/键鼠/菜单/剪贴板 | 待定 | D22 | 隔离选择区文本/中文/撤销重做/剪贴板 | 待开始 | — | 真实桌面剪贴板/输入法未授权 | 未开工 |
| D24 QuartzCore/合成 | 待定 | D22、D23、D19 | 图层树/失效/合成/自建 GUI 往返 | 待开始 | — | GUI 授权未确认 | 未开工 |
| D25 真实 Word 非执行检查 | 主集成者 | D13、D18、D24、D9.4 | 真实 Word 只读预检放行结论 | 待开始 | 仅有 D4 规则下的 D5 历史元数据 | 真实只读预检未单独授权，本轮未执行 | 交付工具与合成证据，不进入 D26 |
| D26 真实初始化与受控启动 | 主集成者 | D25 通过 | 真实 Word 隔离环境入口与事件循环 | 待开始 | 未执行 | 真实执行与隔离未授权 | 未执行，不伪造 |
| D27 Word 主窗口与交互 | 主集成者 | D26 | 3 次冷启动可编辑空白文档 | 待开始 | 未执行 | 真实执行与 GUI 未授权 | 未执行 |
| D28 Word 打开 DOCX | 主集成者 | D27、D13 | W0–W4 显示与错误恢复 | 待开始 | E 提前做自建 W 系列样例 | 真实执行未授权 | 仅准备自建样例 |
| D29 Word 编辑/保存/重开 | 主集成者 | D28 | 3 次往返与源文件保护 | 待开始 | — | 真实执行未授权 | 未执行 |
| D30 Word 稳定性/中文/PDF/性能 | 主集成者 | D29 | 压力轮次、p95、PDF 与限制清单 | 待开始 | — | 真实执行未授权 | 未执行 |
| D31 Excel | 主集成者 | D30（XLSX 夹具提前） | E0–E4、公式重算 5→9、往返 | 待开始 | E 提前做自建 E 系列样例 | Excel 真实预检/执行未授权 | 仅准备自建样例 |
| D32 PowerPoint | 主集成者 | D31（PPTX 夹具提前） | P0–P4、页序关系、3 次往返与放映 | 待开始 | E 提前做自建 P 系列样例 | PowerPoint 真实预检/执行未授权 | 仅准备自建样例 |
| 发布与安装回滚 | 主集成者 | D30/D31/D32 已承诺范围 | 干净环境安装/升级/回滚/独立性 | 待开始 | 不捆绑 Office，无遥测 | 发布、系统安装、联网、提交推送均未授权 | 未执行 |
