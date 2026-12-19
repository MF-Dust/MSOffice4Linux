# STORAGE.md — DarlingOffice 项目磁盘占用审计

> 审计时间：2026-12-19 09:54 UTC（M2 `build-m2` 正在编译中的快照；随后 `build-m2` 仍在增长）
> 主机文件系统：`/dev/sda2` btrfs，`/home/mf/MSOffice4Linux` 位于同一 btrfs 文件系统（支持 CoW/reflink）
> 原始审计输出：`logs/m2/00-storage-audit.txt`
> 结论：**当前项目占用约 26.27 GiB（Btrfs 实际独占 15.35 GiB），远低于常态目标 50 GiB 与预警阈值 65 GiB；宿主剩余 381 GiB，远高于 100 GiB 下限。本轮未删除任何 M0/M1 文件，仅做审计并给出可回收清单。**

## 1. 总占用与文件系统余量

| 指标 | 数值 | 说明 |
|---|---:|---|
| `du -xhd1 .` 项目总占用 | **28 GiB**（实际块大小） | 含源码/构建/样本/日志/prefix |
| Btrfs `filesystem du -s /home/mf/MSOffice4Linux` | **Total 26.27 GiB / Exclusive 15.35 GiB / Set shared 2.30 GiB** | 共享数据块只计一次即为独占；`Shared` 为跨目录 CoW 共享部分 |
| `du -s --apparent-size` | 约 28 GiB 量级 | 与块占用接近，未见稀疏大文件异常 |
| 宿主 `df -h .` | 已用 95 GiB / 可用 **381 GiB** / 20% | 宿主剩余远大于 100 GiB 下限 |
| 项目 Git 对象（项目仓库） | `150 objects`，**2.08 MiB**（无 pack） | 主要是代码/报告/小日志；未提交任何 Office 包或构建产物 |

### 顶层目录（`du -xhd1 .` 与 Btrfs 实际占用）

| 目录 | `du` 逻辑/块显示 | Btrfs Total | Btrfs Exclusive | Btrfs Set shared | 说明 |
|---|---:|---:|---:|---:|---|
| `upstream/` | 8.6 GiB | 7.48 GiB | **7.34 GiB** | 61.31 MiB | Darling 单一源码树 + 子模块 + `.git` + 本地工具链 |
| `samples/` | 12 GiB | 11.64 GiB | **3.73 GiB** | 2.06 GiB | Office 原始 pkg（1.70 GiB 独占）+ xar（1.74 GiB 独占）+ raw + installed |
| `build/` | 2.9 GiB | 2.83 GiB | **2.51 GiB** | 196.29 MiB | M0/M1 构建目录（完整增量构建，当前非活跃） |
| `build-m2/` | 1.6–2.0 GiB（审计时 1.53 GiB，编译中增长） | 1.53 GiB+ | **1.53 GiB+** | 108 KiB | M2 独立构建目录（审计时正在编译，预计完成约 3–4 GiB） |
| `logs/` | 237 MiB | 239.54 MiB | **239.54 MiB** | 0 | 原始日志，其中 `logs/m1` 占 218 MiB（大 JSON/TSV 未压缩） |
| `opt/` | 523 MiB | 483.91 MiB | **0** | 256.95 MiB | M0 安装 `opt/darling`；与 build 共享 CoW 块 |
| `dprefix-m1/` | 2.2 GiB | 2.07 GiB | **988 KiB** | 1.63 GiB | M1 Word 测试 prefix；应用副本大部分与 `samples/installed` CoW 共享 |
| `dprefix-m0/` | 4.3 MiB | 4.03 MiB | 4.03 MiB | 0 | M0 测试 prefix |
| `dprefix-m0.workdir/`、`dprefix-m1.workdir/` | 0 | 无法读取 `private/work`（权限 000，属 overlay 工作目录） | — | — | 非业务数据；不删除 |
| `.venv/` | 17 MiB | — | — | — | PyYAML 构建依赖 |
| `.git/` + 报告/工具/测试 | 约 2.5 MiB | — | — | — | 项目代码与报告 |

> 注：Btrfs `du` 对 dprefix 不可读的 `private/work` 报 `Permission denied`；`du` 无法统计该子项但 `dprefix-m0/m1` 主体可统计。该目录属于 overlayfs work 目录，不可手工清理。

## 2. 各构建目录与 Git 子模块/对象库

### 2.1 构建目录

| 目录 | 实际占用（`du -sh`） | Btrfs 独占 | 备注 |
|---|---:|---:|---|
| `build/`（M0/M1） | 2.9 GiB | 2.51 GiB | 生成文件 `build.ninja` 单个约 171 MiB；目标文件约 2.5 GiB 独占 |
| `build-m2/`（M2 进行中） | 审计时 1.53 GiB，编译中持续增长（当前约 2 GiB） | 1.53 GiB+ | M2 独立构建；JSC ExternalProject 产物也会落在其下（`build-m2/src/external/WebKit/darling/x86_64`） |
| 未来策略 | — | — | **撤销每里程碑必须保留完整独立构建目录的要求**：M2 完成后以 `build-m2` 作为唯一增量构建目录；后续里程碑不新建 `build-m3/...`，通过 Git 分支/提交保留历史；`build/`（M0/M1）仅在确认后回收 |

### 2.2 Darling 源码与 Git 对象库

- `upstream/darling` 总计 8.5 GiB（`du`），其中 `.git` 3.0 GiB、`src` 5.5 GiB、`Developer` 18 MiB。
- `git -C upstream/darling count-objects -vH`：1 个 pack，**76.69 MiB**（另有大量子模块对象库位于 `upstream/darling/.git/modules/`）。
- 主要子模块对象库（pack 大小）：
  - `src/external/WebKit`：243,461 对象，**741.78 MiB**（`upstream/darling/.git` 中最大 pack 约 735 MiB）
  - `src/external/openjdk`：1,014,365 对象，**314.64 MiB**（pack 约 288 MiB）
  - `src/external/tinyusdz` 约 172 MiB、`python_modules` 约 135 MiB、`perl` 约 131 MiB、`icu` 约 96 MiB、`cocotron` 约 77 MiB 等
- 子模块对象库合计使 `upstream/darling/.git` 实际占 2.94 GiB 独占；这些是完整历史/对象，**不能在保留历史且不重写 Git 历史的前提下安全回收**（要求明确“不改写 Git 历史”）。若未来需要压缩，只能由维护者决定改用 shallow clone（会改变对象库，需确认）。
- 本地第三方工具（`upstream/third-party`）：Vulkan-Headers 45 MiB、wayland-protocols 2 MiB、toolroot（ruby-erb/gperf/unifdef 等本地工具）30 MiB、toolpkgs 5 MiB；总计 82 MiB，属于 M1/M2 构建必需，保留。

## 3. Office 重复副本与 Btrfs CoW 共享

M1 解包结构（单源多视图，均在同一 btrfs）：

| 路径 | `du` 大小 | Btrfs Total | Exclusive | Shared | 性质 |
|---|---:|---:|---:|---:|---|
| `samples/office2016/Microsoft_Office_16.16.20101200_Installer.pkg` | 1.70 GiB | 1.70 GiB | **1.70 GiB** | 0 | 原始下载包（不可重新获得时不得删除；若可从微软 CDN 重下则保留优先） |
| `samples/office2016/xar/` | 1.8 GiB | 1.74 GiB | **1.74 GiB** | 0 | 从原始 pkg 解出的嵌套 pkg/Payload（可由原始 pkg 重新提取） |
| `samples/office2016/raw/` | 3.2 GiB | 3.01 GiB | **302.50 MiB** | 2.06 GiB | 各 Payload 静态解包结果（可直接从 xar/payload 重建） |
| `samples/office2016/installed/` | 5.4 GiB | 5.20 GiB | **0** | 2.06 GiB | 按 postinstall 映射重建的安装布局；**与 raw 完全 CoW 共享**（btrfs `filesystem du` 实测 exclusive 0） |
| `dprefix-m1/Applications/Microsoft Word.app` | 2.2 GiB | 2.07 GiB | **0**（prefix 统计 988 KiB） | 1.63 GiB | M1 启动测试副本；**与 installed CoW 共享**，不构成实际重复占用 |
| `dprefix-m2*`（未来） | 预计 0.01 GiB/prefix | — | 约等于元数据 | — | M2 起复制 app 时必须使用 `cp -a --reflink=always`，避免新增数据块 |

**实测结论**：同一文件系统上的重复副本已通过 CoW 共享数据块——`installed/` 独占为 0、`dprefix-m1/Applications` 独占为 0、`opt/darling` 独占为 0（与 `build/` 共享 256.95 MiB）。M0/M1 遗留的重复副本**没有造成相同规模的双份独占占用**；真正独占的主要是 `samples/office2016/xar` 的 1.74 GiB 和原始 pkg 的 1.70 GiB。

**后续复制策略（已遵守/将遵守）**：
- 对所有同文件系统副本使用 `cp -a --reflink=always`（如 `dprefix-m2` 部署三应用）；不使用硬链接共享可变文件。
- 不重复解包 Office：M2 直接复用 `samples/office2016/installed/` 与原始 `raw/`/`xar/`；不再生成新解包副本。
- 如需验证 CoW 共享，使用 `btrfs filesystem du -s <目录>`（见 `logs/m2/00-storage-audit.txt`）。

## 4. 日志、扫描 JSON/TSV 与超大文件

| 文件 | 大小 | 处理建议 |
|---|---:|---|
| `logs/m1/20-scan-word.json` | 41.8 MiB | 已完成阶段；zstd 压缩估算约 1.7 MiB（约 25×） |
| `logs/m1/22-scan-powerpoint.json` | 41.1 MiB | 同上 |
| `logs/m1/21-scan-excel.json` | 37.8 MiB | 同上 |
| `logs/m1/20-scan-word.tsv` / `22-*.tsv` / `21-*.tsv` | 32.5 / 32.1 / 30.3 MiB | zstd 压缩估算单个约 1.5 MiB |
| `logs/15-build.txt`（M0 构建日志） | 11.6 MiB | 已提交到 Git（历史不可改写）；当前为未压缩文本 |
| `logs/16-icu-data-build.txt`、`logs/17-install.txt` | 2.1 / 1.4 MiB | 同上 |
| `logs/m2/02-build.txt`（M2 构建日志，进行中） | 审计时 3.7 MiB，持续增长 | 完成后再压缩（避免压缩活动日志） |
| `logs/m1` 总计 | **218 MiB exclusive** | 其中大型 JSON/TSV 约 215 MiB，可通过 zstd 回收约 200 MiB |
| `logs` 总计 | 239.54 MiB exclusive | 无其他大文件 |

**Git 提交控制**：
- `.gitignore` 已忽略 `upstream/`、`build/`、`opt/`、`.venv/`、`dprefix-m*`、`samples/`、`tests/bin*`、`logs/m1/*.json`、`logs/m1/*.tsv`；**Office 安装包、解包内容、构建产物均不在 Git 中**。
- 当前项目仓库 `git count-objects -vH` 仅 2.08 MiB；M0 提交中已存在的 `logs/15-build.txt` 等历史文件不重写历史，保留。
- 后续 M2 生成的大型扫描 JSON/TSV 仍应写入 `logs/m2/`，并沿用 ignore 规则（`logs/m2/*.json`、`logs/m2/*.tsv` 不提交），完成后可 zstd 压缩；报告及 TSV（`reports/`）保留文本以便评审。

**未压缩保留原因**：本轮为审计优先，未删除/移动任何 M0/M1 文件；zstd 压缩可安全回收约 200 MiB（M1 大 JSON/TSV 压缩后约 10–30 MiB，`m2_diff.py` 可读取 `.json.zst` 或临时解压），待确认后执行，并同步更新报告路径引用。

## 5. 已删除但仍被进程占用的文件

- `lsof +L1` 检查：未发现项目目录（`/home/mf/MSOffice4Linux`、`build-m2`）相关的 deleted-open 文件。
- 仅发现用户桌面会话的系统/桌面进程占用已删除的共享文件（例如 `ksecretd/kded6` 的 icon-theme.cache、`dbus-broker`/`kded6`/`plasmashell` 的 memfd 日志/pulseaudio 缓冲），不属于项目数据，按“不执行全局系统清理”要求未处理。
- 正在进行的 `build-m2` 占用其自身构建文件，属正常活动文件，非已删除占用。

## 6. 构建策略与缓存（按补充约束）

- **单一源码树**：`upstream/darling` 为唯一 Darling 源码树；后续只在 Git 分支/提交上切换，不再克隆新源码树。
- **单一增量构建目录**：M2 完成并验证后，将 `build-m2` 作为后续里程碑唯一增量构建目录；不再为 M3/M4 创建新 build 目录。M0/M1 的 `build/` 保留到确认可回收为止（见 §7）。
- **构建类型**：沿用 `RelWithDebInfo`（不是全量 Debug），与 M0/M1 一致；未使用 Debug 构建。
- **编译器缓存**：当前系统无 ccache/sccache（`command -v ccache sccache` 为空），M2 构建未使用缓存。后续二选一选择 **ccache**（Arch 包可解到项目隔离 `upstream/third-party/toolroot`，不装系统），配置 `CCACHE_DIR=$HOME/MSOffice4Linux/.ccache`，`max_size = 5G`，并在 CMake 配置时使用 `-DCMAKE_C_COMPILER_LAUNCHER=ccache` / `-DCMAKE_CXX_COMPILER_LAUNCHER=ccache`；缓存上限严格 5 GiB。当前 `build-m2` 已开始的全量编译无法中途切换（切缓存会导致重复编译），从下一轮/之后的增量构建起启用。
- **JSC 构建并发限制**：已设置外部 WebKit/JSC 构建 `CMAKE_BUILD_PARALLEL_LEVEL=4`、外层 `ninja -j8`，控制峰值内存（避免 OOM）；日志 `logs/m2/02-build.txt` 保留。

## 7. 可安全回收空间（待确认，本轮未执行删除）

| 项目 | 可回收量（约） | 安全依据 | 风险/前置条件 |
|---|---:|---|---|
| `build/`（M0/M1 构建目录） | **2.51 GiB** Btrfs 独占（`du` 2.83 GiB） | M0/M1 安装 `opt/darling`、源码树、Git 提交与报告均已保留；`build-m2` 后续作为唯一增量构建 | 若需对 M0/M1 做增量重编译/复跑构建需重建；需确认后再删 |
| `logs/m1` 大 JSON/TSV zstd 压缩 | **约 200 MiB**（215 MiB → 约 10–30 MiB） | 已完成阶段日志；可恢复为原文本（解压） | 需保留/更新报告与工具对 `.json.zst` 的读取；确认后执行 |
| `samples/office2016/xar/` 嵌套 `Payload` | **1.74 GiB** | 原始 `.pkg` 仍在（1.70 GiB）；可由 `bsdtar` 重新提取 xar | 若保留 xar 以便快速复核则不删；需确认；`raw/` 与 `installed/` 已保留 |
| `samples/office2016/raw/` | 302.5 MiB 独占（3.01 GiB 总，2.06 GiB 与 installed CoW 共享） | 可由 xar 重建 | 删除后 `installed/` 仍可独立工作但失去从 raw 直接核对能力；仅回收 302 MiB；需确认 |
| `logs/15-build.txt` 等已入 Git 的 M0 日志 | 15 MiB（压缩后约 1–2 MiB） | 已提交 Git 历史，保留压缩副本即可 | 改写历史禁止；仅工作区压缩需改报告路径；需确认 |
| `dprefix-m0/`、`dprefix-m1/` | 几乎 0 独占（dprefix-m1 988 KiB；dprefix-m0 4 MiB） | CoW 与 `installed` 共享 | 保留 M0/M1 运行环境要求，不回收 |
| `upstream/darling/.git` | 2.94 GiB 独占 | 完整历史所需 | 禁止改写 Git 历史；若未来允许 shallow 需另行评估，不在本轮回收 |
| `build-m2/build.ninja` | 179 MiB（生成物） | 由 CMake 重新生成 | 活动构建中，不可删除；构建完成后保留以便增量 |

**合计可安全回收（确认后）**：最大约 **4.4 GiB**（`build/` 2.51 + `xar` 1.74 + M1 日志压缩 0.2 + raw 0.3），其中不删除任何原始安装包/源码/历史。

## 8. 预期峰值与预算对照

估算基于当前状态（审计快照 26.27 GiB total / 15.35 GiB exclusive）与 M2 剩余步骤：

| 项目 | 现状 | 预计 M2 完成时 | 备注 |
|---|---:|---:|---|
| `build-m2/` | 1.53 GiB（编译中） | **3.5–4.5 GiB** | JSC 外部构建产物（含 ExternalProject 构建目录）预计增加 1.5–3 GiB |
| `opt/darling-m2/` | 未创建 | 约 0.55 GiB（Total），CoW 共享一部分 | 与 M0 相同组件 + JSC framework |
| `dprefix-m2*` | 未创建 | < 20 MiB exclusive（app 副本用 reflink） | 3 应用副本逻辑 5.5 GiB，但共享 `installed/` 块，独占仅元数据/偏好 |
| `logs/m2/` | 3.1 MiB（含构建日志） | < 200 MiB（未压缩）；压缩后 < 50 MiB | 扫描 JSON/TSV 按 M1 规模估算；完成后 zstd |
| 项目总独占 | 15.35 GiB | **约 20–23 GiB** | 含 build-m2 增长，不删 M0/M1 |
| 项目总逻辑/Total | 26.27 GiB | **约 31–35 GiB** | 仍低于常态目标 50 GiB |
| 宿主可用 | 381 GiB | > 370 GiB | 远高于 100 GiB 下限 |

- 常态目标 50 GiB：预计峰值 ~35 GiB，**满足**。
- 预警阈值 65 GiB：**不接近**。
- 临时编译预算 80 GiB：**不接近**。
- 宿主剩余磁盘下限 100 GiB：当前 381 GiB，预计完成后 > 370 GiB，**满足**。
- 若确认回收 `build/` 与压缩 M1 日志/删除 xar 副本，最终可降至约 24–27 GiB Total（exclusive 约 12–13 GiB）。

## 9. 本轮审计结论与未执行项

- 已执行全部要求的空间统计命令（`du -xhd1 .`、`du -xhd2 upstream/opt/samples/logs`、`git count-objects -vH`、`df -h .`、`btrfs filesystem du -s`、`lsof +L1`），原始输出保存于 `logs/m2/00-storage-audit.txt`。
- 当前磁盘状态健康：项目 26.27 GiB Total / 15.35 GiB Exclusive；预算目标全部满足。
- 已确认 Office 重复副本通过 Btrfs CoW 共享：`samples/installed`、`dprefix-m1`、`opt/darling` 的 exclusive 为 0/极小；后续 M2 复制将强制 `cp -a --reflink=always`。
- **未删除任何已有 M0/M1 成果或原始数据**；未执行全局清理；未改写 Git 历史。可回收项见 §7，待确认后执行。
- M2 构建继续使用 `build-m2`，后续按单一增量构建目录、ccache(≤5 GiB)、RelWithDebInfo、zstd 日志压缩策略执行。
