# M8 — 运行时验证、精简同步与空间复核

## 回归测试结果

统一扁平入口 `tests/run_tests.sh`（复用单一活跃前缀 `dprefix-m7`，未新建 `dprefix-m8`）：

| 模式 | 结果 | 失败数 | 墙钟耗时 | 关键说明 |
|---|---|---|---|---|
| `--fast` | **PASS** | `0` | **`38.7s`** | 35 个 guest 目标并行增量编译 `0.9s`；容器内 41 项检查 `20.9s`；三应用快速冒烟全过（Word `6.5s` / Excel `4.0s` / PowerPoint `5.6s`） |
| `--full` | **PASS** | `0` | **`162.0s`** | 含 M0/M1 Mach-O 静态扫描、JSC 校验、三应用全量依赖扫描、M1/M2 差异与 `opt/darling-slim` 全项冒烟（含 3 项新增 M8 测试，`tests_rc=0 word_win=1 word_crash=0`） |

### 新增 M8 回归测试

- `guest_m8_madvise_dontneed`：**PASS**（验证 8B 堆块与 4 KiB 页 `MADV_DONTNEED` 非破坏性）
- `guest_m8_wv_cache_heap`：**PASS**（验证 `<img>` SVG + `Cache-Control: public,max-age=3600` 异步 XHR；独立压测 **`0/30`**；`wv_cache_split 2` 加 `MallocScribble=1 MallocCheckHeapEach=50` 压测 **`0/20`**）
- `guest_m8_nsaccessibility_orientation`：**PASS**（验证 `NSKVONotifying_NSView`、`NSAccessibilityElement`、`NSWindow` 的新旧方向与单位属性往返读写）
- `guest_m7_webkit_delegate_queue`：**PASS**（已恢复 `/async` 的 `Cache-Control: public,max-age=3600`）

## `opt/darling-slim` 同步与体积对比

通过 `tools/prune_runtime.py --apply`（基于 `logs/m6/word-webview-crash.log` 与三应用 `libs.tsv`）重新同步：

| 指标 | 文件数 | 符号链接 | 体积 (MiB) | 占比 |
|---|---|---|---|---|
| 精简前（`opt/darling-m2`） | `11,599` | `1,517` | `675.94` | `100.0%` |
| 精简后（`opt/darling-slim`） | `1,338` | `1,104` | **`375.47`** | `55.5%` |
| 裁剪节省 | `10,261` | `413` | **`300.47`** | `44.5%` |

SHA-256 核对确认 `opt/darling-slim` 与 `opt/darling-m2` 中的两份补丁产物完全一致：
- `libsystem_kernel.dylib`：`2d7cef6a30155559875b180bbf9a39e4fdbf93656e287cff69dae57060756129`
- `AppKit`：`1ac46b83a6b45417454af869662421f7c965ec64f79f8627ee386c0c6a2c5018`

## 磁盘与 Btrfs 独占空间复核

```text
btrfs filesystem du -s .
  Total:      32.65 GiB
  Exclusive:  12.52 GiB   (预算上限: 20 GiB)
  Set shared:  2.54 GiB

df -h .
  /dev/sda2  477G  已用 92G  可用 384G  (20%)
```

- 复用 `dprefix-m7` 与 `build-m2`，未新建 `dprefix-m8`，未触发 WebKit 全量重编。
- `logs/m8/` 中无超过 `1 MiB` 的日志。

## Word / Excel 文档加载与字体排版审计（M9 输入）

在 `samples/m8/` 下生成含中文与基础公式的最小 ECMA-376 样本进行非侵入审计：

1. **Word（`cn_formula.docx`，中文 + OMML 公式 $x^2+y^2=r^2$）**：
   - 成功打开并创建文档主窗口 `800x600 title='cn_formula [Compatibility Mode]'`，无文档解析异常或报错弹窗。
   - 截图：`logs/m8/word-cn.png`（前景为 `"What's New in Word"` 模态页，背景可见文档窗口与 `"Activate Office to Create and Edit"` 提示条）。
2. **Excel（`cn_formula.xlsx`，中文共享字符串 + `inlineStr` + `SUM(B2:B3)`）**：
   - 启动正常且无崩溃，但在 `14s` 观察窗口内 `"What's New in Excel"` 模态页显示期间尚未打开命令行 `.xlsx`（`logs/m8/excel-cn-trace.log` 未见 `open("cn_formula.xlsx")`）。需在 M9 中确认在关闭/跳过首启引导后（或用户合法登录激活后）的 `.xlsx` 解析与单元格/公式渲染。
3. **CoreText 与中文字体回退（`tests/m8/coretext_cjk_audit.m`）**：
   - 容器 `/System/Library/Fonts` 仅内置 `HelveticaNeue.ttc`，但宿主 fontconfig 提供了 `Microsoft YaHei`、`SimSun`、`NSimSun`、`Microsoft JhengHei`、`Sarasa Gothic SC`、`Maple Mono NF CN` 等中文字体；Office 字体缓存 `systemfontmetadata.json` 记录 `fc: 1119`、`fl: []`。
   - `CTFontCreateWithName("Helvetica", 14.0, NULL)` 直接解析为 **`Microsoft YaHei`**，中文回退 `CTFontCreateForString` 亦返回 `Microsoft YaHei`。中文显示有字体可用，但拉丁字符度量（`Helvetica` vs `Microsoft YaHei`）与 `San Francisco` 缺失（日志持续出现 `convertFont:toHaveTrait: failed, San Francisco 2`）建议作为 M9 排版保真优化项。
