# M8 — 遗留问题与 M9 输入

M8 两项核心目标（WebKit `img + cached async XHR` 堆损坏、PowerPoint `can't read` 文件解析失败）均已根治并通过 `--fast`（46/46）与 `--full`（54/54）全量回归。

## 遗留项与 M9 输入

1. **激活模态框与实机文档正文验证（合规边界）**
   - Word（`cn_formula.docx`）与 PowerPoint（`sample.pptx`、`Office Theme.thmx`）均已正常创建文档主窗口，无解析错误、无崩溃；但由于未绕过授权，`"What's New"` / `"Activate Office to Create and Edit"` 提示仍覆盖在编辑区上方。
   - **Excel（`cn_formula.xlsx`）**：在 `"What's New in Excel"` 模态页显示期间（14s 内）未触发命令行 `.xlsx` 的 `open()`，需在 M9 通过合法交互关闭引导后实测公式与中文单元格渲染。

2. **CoreText 字体映射与排版保真**
   - `CTFontCreateWithName("Helvetica", 14.0, NULL)` 在 Darling 中经 fontconfig 直接解析为 `Microsoft YaHei`，可能导致纯英文 UI 或文档出现中文字体度量偏差。
   - 启动日志仍持续输出 `convertFont:toHaveTrait: failed, San Francisco 2`。
   - Office 字体缓存 `systemfontmetadata.json` 中 `fl: []`（`fc: 1119`），可在 M9 检查是否影响字体下拉列表与粗斜体枚举。

3. **`Foundation` `NSOperation.m` 潜在生命周期竞态（非 M8 阻塞）**
   - 在 M8 调试堆损坏前，`caf2-3.log` 曾捕获 `NSOperation dealloc` 触发 `NSRangeException`（`Cannot remove an observer ... isExecuting`）。除受当时整页清零影响外，静态阅读注意到 `NSOperation.m:500` 的 `dispatch_after(6ms, ...)` 闭包未额外 retain `self`（仅 retain `_queue`），建议 M9 审视并补充并发单元测试。

4. **既有良性/非崩溃差异（延续自 M5–M7）**
   - 启动期无害 nib 异常：`<WhatsNewSubViewController> is not key value coding compliant for the key backGroundView`。
   - `XIM`：`Failed to open XIM (localeSupported=1 modifiers=@im=fcitx), falling back to im=none`（无头 Xvfb 下无 fcitx5 服务）。
   - `btrfs filesystem du -s .` 提示 `dprefix-*.workdir/private/work` `Permission denied`（overlayfs workdir 正常权限）。
   - `MESA-EGL: warning: DRI3 error` 及非矢量 emoji 字体提示（`Fluent Emoji` / `Noto Color Emoji`）。

5. **基线外部子模块脏状态**
   - `upstream/darling` 中 `src/external/icu` 与 `src/external/swift` 保持基线原样未触碰。
