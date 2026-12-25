# M9 — 遗留问题与后续输入

M9 两项核心目标（Excel 启动文件打开链路定位与验证、CoreText 拉丁/数学/中文分层字体回退）均已完成并通过单元测试及截图验证。

## 遗留项与合规边界

1. **Excel 首启引导门控（Office 自身行为，非 Darling 缺陷）**
   - 在合法首次运行状态下（未完成 `"What's New in Excel"`），Excel 的 `XLDocumentController makeDocumentWithContentsOfURL:ofType:error:` 内部检查 `_MbuInAutomatedQTestMode`、`_MbuInAutomatedAssertMode` 与 `_SetupUI_HasAppCompletedFirstRun`（`mso99`）；三者均为假时主动返回 `nil` 与 `NSCocoaErrorDomain Code=3072`（`NSUserCancelledError`）。
   - Darling `AppKit` 已正确完成命令行文件参数派发，未伪造上述标志或绕过首启流程。
   - 点击 `"Get started >"` 后正常跳转至 `"Sign In to Activate Office"` 界面；按合规约束未输入凭据、未绕过激活，因此无法在未激活状态下直接验收 Excel 单元格/公式编辑渲染。

2. **激活模态框边界（Word / PowerPoint / Excel）**
   - 三款应用均在无解析错误、无崩溃前提下正常启动并呈现修复后的 `Helvetica Neue` 拉丁排版度量；正文交互编辑与完整文档区渲染需待用户在实机桌面使用合法微软账号完成激活后验收。

3. **字体与日志层面的非阻塞提示**
   - 启动日志中仍可见 `convertFont:toHaveTrait: failed, San Francisco 2`（由 AppKit/Office 对不存在的字重特征转换触发，不影响基础 `San Francisco` / `.AppleSystemUIFont` 落到 `Helvetica Neue`）。
   - `O2Font_freetype.m` 编译期存在 9 条既有 Clang warning（如 `-Wshadow-ivar`、`-Wunguarded-availability-new`），均为未修改区域。

4. **`Foundation` `NSOperation.m:500` 潜在生命周期竞态（延续自 M8）**
   - `NSOperation.m:500` 的 `dispatch_after(6ms, ...)` 闭包未额外 retain `self`，建议后续里程碑单独审视并补充并发单元测试。

5. **既有良性/非崩溃差异（延续自 M5–M8）**
   - 启动期无害 nib 异常：`<WhatsNewSubViewController> is not key value coding compliant for the key backGroundView`。
   - 无头 Xvfb 下无 fcitx5 服务，日志输出 `Failed to open XIM (localeSupported=1 modifiers=@im=fcitx), falling back to im=none`。
   - `btrfs filesystem du -s .` 提示 `dprefix-m7.workdir/private/work` 与 `dprefix-slim.workdir/private/work` `Permission denied`（overlayfs workdir 正常权限）。
   - `MESA-EGL: warning: DRI3 error` 与非矢量 emoji 字体提示（`Fluent Emoji` / `Noto Color Emoji`）。

6. **基线外部子模块脏状态**
   - `upstream/darling` 中 `src/external/icu` 与 `src/external/swift` 保持基线原样未触碰。
