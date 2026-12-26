# M10-P — 优化前后性能对比报告

基于 `m10-polish` 标签节点（项目 `1f34612` / Darling `65e61344c`），在 `m10-perf` 与 `darlingoffice/m10-perf`（`956612bbf`）分支上完成的四项独立优化及实测对比如下。

## 一、标准化微基准对比（[perf_bench.m](../../tests/m10p/perf_bench.m)，隔离 `Xvfb :97`，单位：ms）

| 指标 | 优化前基线 (`avg / p50 / p95`) | 优化后 (`avg / p50 / p95`) | 加速比（avg） | 主要驱动优化 |
|---|---:|---:|---:|---|
| `x11_cursor_blink_16x24` | `1.597 / 1.545 / 2.203` | **`0.084 / 0.086 / 0.096`** | **`19.0×`** | 优化 4：真实脏区局部提交 |
| `x11_hover_dirty_200x40` | `1.673 / 1.691 / 2.208` | **`0.158 / 0.157 / 0.163`** | **`10.6×`** | 优化 4：真实脏区局部提交 |
| `o2_blend_span_normal_400x1280` | `2.425 / 2.373 / 2.514` | **`0.249 / 0.246 / 0.260`** | **`9.7×`** | 优化 3：`x86_64` SSE2 批量混合 |
| `x11_full_window_1280x720` | `67.346 / 65.491 / 77.492` | **`7.720 / 7.708 / 8.182`** | **`8.7×`** | 优化 1：色彩 LUT + 转换缓存 |
| `x11_textbox_typing_320x36` | `1.503 / 1.432 / 2.111` | **`0.205 / 0.202 / 0.276`** | **`7.3×`** | 优化 4：真实脏区局部提交 |
| `o2_text_sheared_12lines` | `3.570 / 3.549 / 4.038` | **`1.163 / 1.163 / 1.256`** | **`3.1×`** | 优化 3：平滑偏好缓存 + 单遍纯色混合 |
| `o2_text_20lines` | `4.209 / 4.161 / 4.567` | **`1.530 / 1.524 / 1.582`** | **`2.8×`** | 优化 3：平滑偏好缓存 + 单遍纯色混合 |
| `o2_image_12x_scaled_alpha` | `17.484 / 17.272 / 19.059` | **`7.297 / 7.325 / 7.583`** | **`2.4×`** | 优化 2：16.16 定点直读双线性快路径 |
| `x11_resize_burst` | `0.032 / 0.032 / 0.034` | `0.033 / 0.032 / 0.038` | `~1.0×` | 已处于微秒级，保持零回归 |

> 注：表格"优化后"取各对应单项优化落地后的同环境稳态测量值（原始数据存于 `logs/m10p/baseline_microbench.tsv`、`opt1_microbench.tsv`、`opt2_microbench.tsv`、`opt3_microbench.tsv`、`opt4_microbench.tsv`、`opt4_noshm_microbench.tsv`、`opt4_final_microbench.tsv`）。最终轮带 `ITIMER_PROF`（500Hz）采样时微基准总采样数从 **`2,711` 降至 `644`（-76.2%）**，其中 `libsystem_m.dylib!pow`（原 `47.6%`）与 `floorl`（原 `6.0%`）均彻底从 Top 15 消失。

### MIT-SHM 实测说明

- Darling `libXext.dylib` 导出全部 `_XShm*` 符号，但内核尚未模拟 SysV `shmget`（Darwin syscall `265`，`upstream/darling/src/external/xnu/bsd/kern/syscalls.master`）。
- `CGSWindowX11.m` 中已实现完整 MIT-SHM（`XShmAttach` / `XShmPutImage` / `IPC_RMID` 自动回收）及错误回退；在 `DARLING` 下默认需显式 `DARLING_X11_ENABLE_SHM=1` 才启用，避免每次启动打印 `Unimplemented syscall (265)` 噪音。当前 `19.0×` / `10.6×` / `7.3×` 小脏区提速均由真实脏区收敛（`noteBackingDamageRect:`）驱动。

## 二、Office 2016 三件套暖启动首帧可见耗时对比

| 应用 | 测试文档 | 优化前基线 | 优化后 | 变化 |
|---|---|---:|---:|---:|
| **Microsoft Word** | `word_soak2_1.docx` | `2,938 ms` | **`2,507 ms`** | **`-431 ms (-14.7%)`** |
| **Microsoft Excel** | `excel_m10_saved2.xlsx` | `3,181 ms` | **`2,915 ms`** | **`-266 ms (-8.4%)`** |
| **Microsoft PowerPoint** | `ppt_m10_edit.pptx` | `2,292 ms` | **`1,978 ms`** | **`-314 ms (-13.7%)`** |

## 三、正确性、视觉回归、空间与 `--fast` 回归

- **像素一致性单测（[perf_correctness_test.m](../../tests/m10p/perf_correctness_test.m)）**：`guest_m10p_perf_correctness PASS rc=0`
  - `color_lut_accuracy`: `GenericRGB (1.8) -> sRGB` 查表转换 `maxDiff <= 1`、`DisplayP3 -> sRGB` 白点准确。
  - `sse2_blend_exactness`: `O2BlendSpanNormal_8888` **`maxDiff=0`**（位精确零误差），`O2argb8u_copy_solid_by_coverage` 覆盖 `coverage={0,1,64,127,255,256}` 与 `length={1,3,4,7,16,37}` 全通过。
  - `bilinear_and_text_direction`: 象限双线性缩放方向与单遍纯色中英文文本渲染通过。
- **视觉回归截图复核**：
  - [Word_10s.png](../../logs/m10p/Word_10s.png)：全宽蓝色 Ribbon、中文、`x² + y² = r²` 公式与模板库正常。
  - [Excel_10s.png](../../logs/m10p/Excel_10s.png)：全宽绿色 Ribbon、公式栏 `B3=25`、中文表头与 `SUM(B2:B3)=67` 完整清晰。
  - [PowerPoint_10s.png](../../logs/m10p/PowerPoint_10s.png)：全宽橙色 Ribbon、缩略图与画布清晰。
  - [ppt_gallery_after_m10p.png](../../logs/m10p/ppt_gallery_after_m10p.png)：模板库缩略图、底部名称与 `Cancel` / `Create` 按钮零回归。
- **`opt/darling-slim` 与 Btrfs 空间**：
  - 同步 7 个变更组件，SHA-256 与 `opt/darling-m2` 完全一致（见 [M10P-PATCHES.md](M10P-PATCHES.md)），表观体积 **`375.56 MiB`**。
  - `btrfs filesystem du -s .`：Total `32.72 GiB` / Exclusive **`12.65 GiB`**（≤ `20 GiB`）/ Set shared `2.54 GiB`。
- **`tests/run_tests.sh --fast`**：**`M5_FAST_RESULT PASS failures=0 wall=39.9s`**（**64/64 PASS**，含 `smoke_word 5.8s` / `smoke_excel 7.9s` / `smoke_powerpoint 6.9s`）。
