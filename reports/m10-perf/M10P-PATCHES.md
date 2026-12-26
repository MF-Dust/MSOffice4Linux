# M10-P — 补丁明细与组件 SHA-256 校验

## 一、提交清单

- **基线标签**：`m10-polish`（项目 `1f34612` / Darling `65e61344c` / `cocotron` `282861564`；含 M10-A 全部修复及模板库渲染修复 `3896a84` / `fdcfff509`、`NSOpenPanel validateVisibleColumns` 修复 `1f34612` / `65e61344c`）。
- **Darling 分支 `darlingoffice/m10-perf`**：`956612bbf`

| 仓库 | 提交哈希 | 内容说明 |
|---|---|---|
| `cocotron` | `d09095929` | **优化 1**：`O2ColorConversion` 256/4096 项传递函数 LUT + `O2ColorProfileConvertRow_BGRA8_to_RGBA8` 预合并矩阵快路径 + `createImageInSurfaceSpace` 按 `O2Image` 关联缓存（`x11_full_window_1280x720` `8.5×`）。 |
| `cocotron` | `cfd053267` | **优化 2**：`O2ImageBilinear_largb8u_PRE` 32bpp 直接内存（`BGRA`/`RGBA`/`BGRX`/`RGBX`）+ 16.16 定点无分支双线性快路径（`o2_image_12x_scaled_alpha` `2.0×`–`2.4×`）。 |
| `cocotron` | `f31fa9250` | **优化 3**：`O2argb8u.m` `x86_64` SSE2 批量加速 `O2BlendSpanNormal_8888`（`9.7×`）、`O2argb8u_copy_solid_by_coverage`、`O2argb8u_sover_solid_by_coverage`；`O2Context_builtin_FT.m` `AppleFontSmoothing` 偏好缓存与纯色单遍混合（文本 `2.8×`–`3.1×`）；`O2Font_freetype.m` `_glyphCache` 4096 条有界淘汰。 |
| `cocotron` | `522679870` | **优化 4**：`AppKit/NSView.m` + `X11Window.m` 真实脏区累积与局部提交（`x11_cursor_blink_16x24` `19.0×`、`hover` `10.6×`、`typing` `7.3×`）；`CGSConnectionX11.m` 连续 `MotionNotify` / `ConfigureNotify` 事件合并；`CGSWindowX11.m` opt-in MIT-SHM 上传（`DARLING_X11_ENABLE_SHM=1`，默认跳过以避免未模拟 syscall 265 噪音并无缝回退 `XPutImage`）。 |
| `upstream/darling` | `956612bbf` | 更新 `src/external/cocotron` 子模块指针至 `522679870`（`icu` / `swift` 未改动）。 |

## 二、7 个同步组件 SHA-256 校验（`opt/darling-m2` ≡ `opt/darling-slim`）

| 组件路径（相对 `libexec/darling/`） | SHA-256 |
|---|---|
| `System/Library/PrivateFrameworks/Onyx2D.framework/Versions/A/Onyx2D` | `b1fc744555e5a082d2ddf2e0a08ef3cc0590758cbd663ef4b73e6b6dc88b8746` |
| `System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics` | `7aacc30db2d01897fb879281bdcb90b6995d3de042273dde8a084bfe85118fcc` |
| `System/Library/Frameworks/CoreGraphics.framework/Versions/A/Resources/Backends/X11.backend/Contents/MacOS/X11` | `712c3d7b2c611267b28b3590914eee57319f1e1a46cd651c0dde9a20dea6a4ef` |
| `System/Library/Frameworks/CoreText.framework/Versions/A/CoreText` | `6c80b8509f45bd90d216e560dbb6c61b4112c4dee09bc2a47d00ea0d327bc67f` |
| `System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore` | `73f2989c7bbd8855078904f8cb7f2b5fee97d4cd55c50793f0e165f6ebc11608` |
| `System/Library/Frameworks/AppKit.framework/Versions/C/AppKit` | `6ae5b656214944bc8fcbff12f2dbbc6a224325c08f7dd68003376cc50717c590` |
| `System/Library/Frameworks/AppKit.framework/Versions/C/Resources/Backends/X11.backend/Contents/MacOS/X11` | `b63d1681205d705bf7dd3cb605bdc9d5ce371ecdd8f61f1c10d0f3d2b5134bfd` |

- `opt/darling-slim` 表观体积：**`375.56 MiB`**。
- Btrfs 独占空间：**`12.65 GiB`**（预算 ≤ `20 GiB`）。
