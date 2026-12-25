# M9 — Darling 与项目仓库补丁清单

所有 Darling 补丁均通过单框架增量编译/链接/签名安装（未执行全量 `ninja install`，未触发 WebKit 重编），未修改 Office 二进制，未绕过授权或硬编码字体文件路径。

## Darling 子模块补丁

### `src/external/cocotron` — `Onyx2D` 拉丁/数学/中文分层字体回退
- 文件：`Onyx2D/O2Font_freetype.m`
- 变更：
  - 新增 `sansSerifStandIns`、`serifStandIns`、`monospaceStandIns`、`mathStandIns` 有序族名列表与线程安全缓存 `genericStandInCache`（在字体注册失效路径中同步清空）。
  - 在 `standardFamilyPattern()` 中为 macOS 标准字族及裸 `sans-serif`/`serif`/`monospace` 优先解析已安装的拉丁替代族并附加 `:lang=en`，避免 `zh_CN` locale 下劫持至微软雅黑/宋体/新宋体；裸泛型分支同步设置 `*canonicalName` 以确保 `standardFamilyCache` 缓存键非空。
  - 在 `O2FontCreateWithCodePointCoverage()` 中，针对无显式 CJK 语言提示且含数学运算符/字母/上下标码点的查询，优先选用完整轮廓覆盖的数学字体（如 `Cambria Math`）。
- 产物：`opt/darling-m2/libexec/darling/System/Library/PrivateFrameworks/Onyx2D.framework/Versions/A/Onyx2D`（SHA-256 `42fa01cbbd4fbcc33891789c92970d71b1d69fb3cada8c5813c9b06c806c57f0`），已同步至 `opt/darling-slim`。

> `upstream/darling` 中 `src/external/icu` 与 `src/external/swift` 保持基线原样未触碰。

## 项目仓库变更

- `.gitignore`：新增 `tests/bin-m9/`。
- `tests/m9/coretext_font_fallback_test.m`：22 项 CoreText 字体解析、度量与 CJK/数学回退单元测试。
- `tests/m9/appkit_launch_doc_open_test.m`：`NSApplication _openFileNames:` delegate 派发与 `NSDocumentController` `NSUserCancelledError (3072)` 透传单元测试。
- `tests/run_tests.sh`：将 2 项新增 M9 测试接入 `--fast` 与 `--full` 精简运行时测试集。
- `reports/M9-*.md`：5 份里程碑报告。
