# M10-P — 性能基线与热点剖析报告

基于 `m10-polish` 标签节点（项目 `1f34612` / Darling `65e61344c` / `cocotron` `282861564`），在 `m10-perf` 与 `darlingoffice/m10-perf` 分支上建立标准化可复现性能基线，并在隔离 `Xvfb :97` 环境中采集优化前微基准与真实 Office 2016 三件套 `ITIMER_PROF`（500Hz）热点剖析。

> 说明：宿主环境未安装 `perf`（`perf_event_paranoid=2`），采用进程内 `ITIMER_PROF`（`500 Hz`）信号采样 + `dladdr` 符号化 + `mach_absolute_time` 微基准（`avg` / `p50` / `p95` / `max`）双维度剖析。

## 一、优化前基线数据

### 1. Office 2016 三件套暖启动至首帧可见耗时

| 应用 | 测试文档副本 | 首帧可见耗时 | 采样数 |
|---|---|---:|---:|
| **Microsoft Word** | `logs/m10/work/word_soak2_1.docx` | **`2,938 ms`** | 4,226 |
| **Microsoft Excel** | `logs/m10/work/excel_m10_saved2.xlsx` | **`3,181 ms`** | 4,610 |
| **Microsoft PowerPoint** | `logs/m10/work/ppt_m10_edit.pptx` | **`2,292 ms`** | 3,818 |

### 2. 标准化微基准基线（[perf_bench.m](../../tests/m10p/perf_bench.m)，单位：ms）

| 指标 | avg | p50 | p95 | max | n |
|---|---:|---:|---:|---:|---:|
| `o2_text_20lines` | 4.209 | 4.161 | 4.567 | 4.615 | 40 |
| `o2_text_sheared_12lines` | 3.570 | 3.549 | 4.038 | 4.384 | 40 |
| `o2_image_12x_scaled_alpha` | 17.484 | 17.272 | 19.059 | 21.285 | 40 |
| `o2_blend_span_normal_400x1280` | 2.425 | 2.373 | 2.514 | 4.205 | 40 |
| `x11_cursor_blink_16x24` | 1.597 | 1.545 | 2.203 | 2.874 | 40 |
| `x11_hover_dirty_200x40` | 1.673 | 1.691 | 2.208 | 2.571 | 40 |
| `x11_full_window_1280x720` | **67.346** | **65.491** | **77.492** | 97.321 | 40 |
| `x11_textbox_typing_320x36` | 1.503 | 1.432 | 2.111 | 2.237 | 40 |
| `x11_resize_burst` | 0.032 | 0.032 | 0.034 | 0.046 | 25 |

## 二、前 5 大瓶颈排名（按 CPU 采样与墙钟耗时）

| 排名 | 热点模块 / 函数 | 占比 / 耗时证据 | 根因定位 |
|---:|---|---|---|
| **1** | **X11 全窗 `XPutImage` 无 MIT-SHM + 脏区丢失** | 三件套实机 `libsystem_kernel.dylib!linux_syscall` 占 **23.7%–32.6%**；微基准 `x11_full_window_1280x720` avg **`67.346 ms`**（~14 FPS），`16x24` 光标闪烁仍达 **`1.597 ms`** | `X11Window.m:1299` 硬编码 `damage: CGRectMake(0, 0, width, height)` 丢弃脏区；`CGSWindowX11.m:579` 仅使用 UNIX socket `XPutImage`，未使用已导出于 `libXext.dylib` 的 `XShmPutImage`。 |
| **2** | **`O2ColorProfileConvert` + `libsystem_m.dylib!pow`** | 微基准 **`47.6%`** (`pow`) + **`3.7%`** (`O2ColorProfileConvert`) = **`51.3%` CPU**；`o2_image_12x_scaled_alpha` avg **`17.484 ms`** | `O2Context_builtin.m:1735` `createImageInSurfaceSpace` 每次 `drawImage:` 均重新分配并逐像素转换；每个像素调用 `O2ColorProfileConvert` 最多执行 6 次 `libm pow()`。 |
| **3** | **`O2ImageBilinear_largb8u_PRE` + `floorl` + `O2ImageRead_RGBA8888_to_argb8u`** | 微基准 **`9.1%`** + **`6.0%`** + **`4.8%`** = **`19.9%` CPU** | 每个输出像素两次调用 `O2ImageReadTileSpanExtendEdge_largb8u_PRE`，内部执行 `floorl()` 与格式解码函数指针回调，无直接指针与定点双线性快路径。 |
| **4** | **`O2argb8u` 标量合成热路径** | Excel 实机 **`O2argb8u_copy_solid_by_coverage` 占 `6.7%` CPU**（仅次于 `linux_syscall` 与 `DWriteCreateFactory`）；微基准 `O2argb8u_sover_by_coverage` **`3.5%`** + `O2BlendSpanNormal_8888` **`2.3%`** | `O2argb8u_copy_solid_by_coverage` / `O2BlendSpanNormal_8888` 均为纯标量逐像素循环，缺乏 SSE2 批量路径。 |
| **5** | **`O2Context_builtin_FT` 文本热路径与无界字形缓存** | 微基准 `o2_text_20lines` avg **`4.209 ms`**、`o2_text_sheared_12lines` avg **`3.570 ms`**；`renderFreeTypeBitmap` + `showGlyphs:` 占 `1.0%` | 每次 `showGlyphs:` 无缓存调用 `CFPreferencesCopyValue(@"AppleFontSmoothing", ...)` 并堆分配 `O2Paint_color`；`renderFreeTypeBitmap` 双重标量混合且不跳过 `coverage==0`；`O2Font_freetype` `_glyphCache` 无上限/淘汰。 |

> 另注：真实三件套中 `dwrite10!DWriteCreateFactory`（Office 闭源二进制）占 `4.1%–12.4%` CPU，不在 Darling 侧修改范围；`CoreFoundation!___CFBasicHashFindBucket_Linear` 占 `0.8%–1.1%`。

## 三、优化优先级路线

1. **优化 1（`Onyx2D` — 51.3% CPU）**：`O2ColorConversion` 传递函数 LUT 加速 + `createImageInSurfaceSpace` 转换结果按 `O2Image` 关联缓存。
2. **优化 2（`Onyx2D` — 19.9% CPU）**：`O2ImageBilinear_largb8u_PRE` 32bpp 直接内存 + 16.16 定点双线性快路径（跳过 `floorl` 与逐像素回调）。
3. **优化 3（`Onyx2D` — Excel 6.7% + 5.8% CPU）**：`O2BlendSpanNormal_8888` 与 `O2argb8u_copy_solid_by_coverage` SSE2 4 像素快路径 + `O2Context_builtin_FT` 偏好缓存、单遍纯色快路径及 `_glyphCache` 有界容量保护。
4. **优化 4（`CoreGraphics/X11.backend` + `AppKit/X11.backend` — 67.3 ms 全窗 & 1.6 ms 小脏区）**：`X11Window` 真实脏区收敛 + `CGSWindowX11` MIT-SHM (`XShmPutImage`) 零 socket 拷贝（含安全回退） + `CGSConnectionX11` 连续 `MotionNotify` / `ConfigureNotify` 合并。
