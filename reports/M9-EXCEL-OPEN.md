# M9 — Excel 命令行与文件打开链路排查报告

## 结论

**非 Darling `AppKit` / `LaunchServices` 缺陷，属 Excel 自身首启门控逻辑**。未修改 Office 二进制，未绕过授权或伪造 `SetupUI_HasAppCompletedFirstRun()` 返回值。

## 三应用启动打开链路对比

通过运行时方法追踪（`NSApplication finishLaunching` / `_openArgumentDocuments:` / `_openFileNames:` / `NSAppleEventManager` / `NSDocumentController`）：

| 应用 | Delegate `openFiles:` / `openFile:` | 命令行文件派发链路 | `openDocumentWithContentsOfURL:` 返回 |
|---|---|---|---|
| **Word** (`cn_formula.docx`) | 均未实现（走 `NSDocumentController`） | `finishLaunching` → `_openArgumentDocuments:` → `_openFileNames:` → `NSDocumentController` | **`1` (YES)**，在 `"What's New in Word"` 后方打开 `800×600` 文档窗口 |
| **PowerPoint** (`sample.pptx`) | 均未实现（走 `NSDocumentController`） | 同上 | **`1` (YES)**，在 `"What's New in PowerPoint"` 后方打开 `1600×900` 文档窗口 |
| **Excel** (`cn_formula.xlsx` / `sample.xlsx`) | 均未实现（走 `NSDocumentController`） | 同上（已到达 `XLDocumentController application:openFile:` → `openDocumentWithContentsOfURL:` → `makeDocumentWithContentsOfURL:`） | **`0` (NO)**，返回 `NSCocoaErrorDomain Code=3072` (`NSUserCancelledError`) |

## Excel `Code=3072` 根因证据

对 `Microsoft Excel` 只读反汇编与符号绑定检查（`XLDocumentController makeDocumentWithContentsOfURL:ofType:error:` → `0x1010c5c84` → `0x1000fe5b5` → `0x101255b4a`）确认：

1. 在调用 `[super makeDocumentWithContentsOfURL:ofType:error:]` 之前，Excel 调用 `0x101255b4a` 检查以下三个导入函数：
   - `_MbuInAutomatedQTestMode`（`mbuinstrument`）
   - `_MbuInAutomatedAssertMode`（`mbuinstrument`）
   - **`_SetupUI_HasAppCompletedFirstRun`**（`mso99`）
2. 在合法首启状态（`"What's New in Excel"` 尚未完成）下，三者均返回 `false`，Excel **主动**返回 `nil` 并设置 `*error = NSCocoaErrorDomain Code=3072`（`NSUserCancelledError`），且不打开磁盘文件。
3. 此时 `[NSApp modalWindow]` 为 `nil`（`"What's New in Excel"` 的 `runModalForWindow:` 在 `_openArgumentDocuments:` 返回**之后**才启动），因此并非 Darling 模态会话时序问题。
4. 对照测试 `samples/m5/sample.xlsx` 产生完全一致的 `Code=3072` 结果；而在 `"What's New in Excel"` 界面正常点击 `"Get started >"` 后，应用平滑进入合法 `"Sign In to Activate Office"` 页面（[excel-gs-after.png](file:///home/mf/MSOffice4Linux/logs/m9/excel-gs-after.png)），按约束在此停止。

## 回归测试

新增 [appkit_launch_doc_open_test.m](file:///home/mf/MSOffice4Linux/tests/m9/appkit_launch_doc_open_test.m)，验证 Darling `AppKit` 的：
1. `_openFileNames:` 向 delegate `application:openFile:` 的正确派发；
2. `NSDocumentController openDocumentWithContentsOfURL:display:completionHandler:` 对子类返回 `NSUserCancelledError (3072)` 的无崩溃精确透传。

结果：**PASS**（已接入 `tests/run_tests.sh --fast` 与 `--full` 精简运行时测试）。
