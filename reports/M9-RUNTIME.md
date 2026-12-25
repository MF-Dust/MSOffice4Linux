# M9 — 运行时验证、精简同步与空间复核

## 回归测试结果

统一扁平入口 `tests/run_tests.sh`（复用单一活跃前缀 `dprefix-m7`，未新建 `dprefix-m9`）：

| 模式 | 结果 | 失败数 | 墙钟耗时 | 关键说明 |
|---|---|---|---|---|
| `--fast` | **PASS** | `0` | **`38.6s`** | 37 个 guest 目标增量编译 `0.0s`；容器内 43 项检查 `21.9s`；三应用快速冒烟全过（Word `6.1s` / Excel `4.0s` / PowerPoint `5.6s`），总计 **48/48 PASS** |
| `--full` | **PASS** | `0` | **`181.0s`** | 含 43 项 warm suite（`53.0s`）、三应用冒烟（Word `7.5s` / Excel `4.6s` / PowerPoint `6.8s`）、M0/M1 Mach-O 静态扫描、JSC 校验、三应用全量依赖扫描、M1/M2 差异与 `opt/darling-slim` 冒烟（`tests_rc=0 word_win=1 word_crash=0`），总计 **56/56 PASS** |

### 新增 M9 回归测试

- `guest_m9_coretext_font_fallback`：**PASS**（22 项断言：比例/等宽字宽度量、非 CJK 劫持、精确字族、CJK 覆盖与数学符号回退）
- `guest_m9_appkit_launch_doc_open`：**PASS**（验证 `NSApplication _openFileNames:` 向 delegate `application:openFile:` 派发及 `NSDocumentController` 对 `NSUserCancelledError (3072)` 的精确透传）
- `guest_m5_fontconfig_mt`：**PASS**（回归验证裸泛型分支补齐 `*canonicalName` 后多线程字体缓存键非空）

## `opt/darling-slim` 同步与体积对比

通过 `tools/prune_runtime.py --apply`（基于 `logs/m6/word-webview-crash.log` 与三应用 `libs.tsv`）重新同步：

| 指标 | 文件数 | 符号链接 | 体积 (MiB) | 占比 |
|---|---|---|---|---|
| 精简前（`opt/darling-m2`） | `11,599` | `1,517` | `675.94` | `100.0%` |
| 精简后（`opt/darling-slim`） | `1,338` | `1,104` | **`375.47`** | `55.5%` |
| 裁剪节省 | `10,261` | `413` | **`300.47`** | `44.5%` |

SHA-256 核对确认 `opt/darling-slim` 与 `opt/darling-m2` 中的 `Onyx2D` 产物完全一致：
- `Onyx2D`：`42fa01cbbd4fbcc33891789c92970d71b1d69fb3cada8c5813c9b06c806c57f0`

## 磁盘与 Btrfs 独占空间复核

```text
btrfs filesystem du -s .
  Total:      32.65 GiB
  Exclusive:  12.52 GiB   (预算上限: 20 GiB)
  Set shared:  2.54 GiB

df -h .
  /dev/sda2  477G  已用 92G  可用 384G  (20%)
```

- 复用 `dprefix-m7` 与 `build-m2`，未新建 `dprefix-m9`，未触发 WebKit 全量重编。
- `logs/m9/` 中无超过 `1 MiB` 的日志。
