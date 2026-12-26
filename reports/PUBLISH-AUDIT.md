# MSOffice4Linux 开源发布前审计报告

- **审计基线**：`m10-perf`（`2fa81f0` / Darling `956612bbf`）
- **上游 Darling M0 基线**：`9d3e7fc337a4533cb6337d222e682cbb32b81914`
- **发布准备范围**：仅在本地仓库整理就绪，未执行 `git push`。

## 一、安全、合规与隐私扫描结论

| 审计项 | 扫描范围 | 结果 | 处理 |
|---|---|---|---|
| **专有二进制与安装包**（`.pkg`/`.dmg`/`.app`/`.dylib`/`.so`/`.exe`/`.dll`/`.msi`） | 完整 Git 历史 + 当前工作区 | **0 命中** | 通过 |
| **Office 文档与 PDF 样本**（`.docx`/`.xlsx`/`.pptx`/`.pdf`） | 完整 Git 历史 + 当前工作区 | **0 命中** | 通过 |
| **钥匙串、证书与令牌**（`.keychain`/`.pem`/`.p12`/私钥/JWT/Bearer） | 完整 Git 历史 + 当前工作区 | **0 命中** | 通过 |
| **大对象（`> 1 MiB` / `> 200 KiB`）** | `git rev-list --objects --all` | **0 个 `> 200 KiB` 对象**（`.git` 初始仅 `2.4 MiB`） | 通过 |
| **主仓库作者邮箱** | `git log --all --format='%ae'` | 全部为 **`dev@local`** | 通过 |
| **Darling 补丁作者邮箱** | `upstream/darling` 及各子模块 `format-patch` | 发现个人邮箱 | 已在导出 `patches/` 时统一匿名化为 `DarlingOffice Contributor <dev@local>`（未改动 diff） |
| **非官方激活/破解工具文件名** | 全仓库正文与历史（`-S` 检索引擎） | **0 命中**（仅保留合规约束声明） | 通过 |
| **硬编码个人路径（`/home/mf`）** | `tests/`、`tools/`、`reports/` | 检出 28 个文件（含 7 个脚本/测试、21 份历史报告） | 已全部清理（详见下节） |
| **个人会话 ID 与私人课件描述** | `reports/` | 检出 1 处 `xauth_bJKidx` 与 3 处私人课件类型描述 | 已脱敏为 `xauth_<session>` 与「39 页复杂演示文稿样本」 |

## 二、清理与改动清单

### 1. 脚本与测试去硬编码（动态推导路径）
- `tests/run_tests.sh`：`ROOT=/home/mf/MSOffice4Linux` → `ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"`
- `tests/legacy/{m4_doc_open,run_m2,run_m3,run_m4,run_m4_5,run_runtime_tests}.sh`：`ROOT` 改为相对脚本目录推导
- `tests/m9_5/nsfilemanager_replace_exdev_test.m`：`dstDir` 改为读取环境变量 `M95_EXDEV_DST_DIR`（默认 `/Volumes/SystemRoot/tmp`）

### 2. 报告脱敏
- 将 `reports/` 全部 23 份文档中的 `/home/mf/MSOffice4Linux` 替换为 `<REPO_ROOT>` 或相对链接（`../../logs/`、`../../tests/`、`../../upstream/`），`/home/mf/.local/bin` 替换为 `$HOME/.local/bin`，`/home/mf/MSOffice4Linux-slim-backup` 替换为 `<BACKUP_DIR>`。
- `reports/m6/M6-DESKTOP.md` 中的临时会话文件名脱敏为 `xauth_<session>`。
- `reports/INDEX.md`、`reports/m9.5/M9.5-ACTIVATED-VERIFICATION.md`、`reports/m9.5/M9.5-BLOCKERS.md` 中的私人课件描述脱敏为「39 页复杂演示文稿样本」。

### 3. 新增开源交付物
- `patches/`：共导出 **74 个标准补丁**（约 `688 KB`），覆盖 `darling`（11）与全部 7 个已修改子模块：`cocotron`（43）、`corefoundation`（6）、`foundation`（6）、`cfnetwork`（3）、`objc4`（3）、`xnu`（1）、`security`（1）。
- `patches/MANIFEST.md` 与 `tools/apply_patches.sh`：已通过 `tools/apply_patches.sh upstream/darling --check` 对 8 个仓库从 M0 基线逐一干净重放校验（`ALL_PATCHES_CHECKED`）。
- `docs/screenshots/`：精选 4 张无账号隐私的成品展示截图（经裁剪与优化压缩）。
- `LICENSE`：根目录 MIT 许可证，并明确声明 `patches/` 下各子模块补丁沿用对应 Darling 上游开源许可证。
- `README.md`：重构为面向开源用户的门面文档（截图展示、M10-P 性能数据、复现与打补丁指南、KDE 桌面运行、测试与合法授权声明）。

> 提示：`upstream/darling` 本地工作树仍保留原有提交用于继续开发；本审计未改动或重置任何 `dprefix-m7` 钥匙串、Group Containers 或激活状态。
