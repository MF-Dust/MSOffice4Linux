# M8 — PowerPoint `can't read` 文件解析失败根治报告

## 结论

**已根治**。`samples/m5/sample.pptx` 与自带 `Office Theme.thmx` 在 PowerPoint 中均不再弹出 `"Sorry, PowerPoint can't read ..."` 或 `Repair` 对话框，可直接进入 **1600×900 PowerPoint 2016 文档主窗口**（`sample (Read-Only)` / `Presentation1 (Read-Only)`）。

- **缺陷文件**：
  - `upstream/darling/src/external/cocotron/AppKit/NSAccessibilityStorage.h`
  - `upstream/darling/src/external/cocotron/AppKit/NSAccessibilityProtocols.m`
- **根因**：并非 ZIP / XML / 文件锁 / 沙盒 / I/O 错误，而是 Darling Cocotron `AppKit` 的 `ACCESSIBILITY_COMMON_METHODS` 宏缺失 macOS `NSAccessibility` 协议方法 `accessibilityOrientation` / `setAccessibilityOrientation:`（以及 `accessibilityHorizontalUnits` / `accessibilityVerticalUnits` 对应读写方法）。PowerPoint 在 `-[NSViewController view]` 加载演示文稿视图时调用 `-[NSKVONotifying_PPTCollectionContentView setAccessibilityOrientation:]`，抛出未识别选择器异常，被外层 `mso99+0x2bbbd4` 捕获并转为 `-[NSResponder presentError:]`（`"Sorry, PowerPoint can't read ..."`）。

## 诊断证据

使用临时 `DYLD_INSERT_LIBRARIES` 追踪 `objc_exception_throw`、`open`、`fcntl` 与 `-[NSAlert setMessageText:]`：

1. **`samples/m5/sample.pptx`**（`logs/m8/ppt-trace-sample.log`）：
   - `open`、`fcntl` 均正常成功（`fd=45 errno=0`）。
   - 紧接抛出：
     ```text
     OBJC_THROW NSException: -[NSKVONotifying_PPTCollectionContentView setAccessibilityOrientation:]: unrecognized selector sent to instance 0x7f78ff01ea00
       ex[7]  Microsoft PowerPoint+0x669c9a
       ex[12] AppKit+0xdbb07 -[NSViewController view]+0x27
       ex[13] Microsoft PowerPoint+0x311ca0
     ```
   - 随后触发：
     ```text
     NSALERT setMessageText: Sorry, PowerPoint can't read /Volumes/SystemRoot/home/mf/MSOffice4Linux/samples/m5/sample.pptx.
       nsal[2] AppKit+0x676f8 +[NSAlert alertWithError:]+0xd8
       nsal[3] AppKit+0x2c4c1 -[NSResponder presentError:]+0x211
       nsal[4] mso99+0x2bbbd4 DocsUITerminate+0x504d
       nsal[5] AppKit+0x138435 -[NSDocumentController openDocumentWithContentsOfURL:display:completionHandler:]+0x1b5
     ```
2. **`Office Theme.thmx`**（`logs/m8/ppt-trace-thmx.log`）：
   - **完全相同**的 `-[NSKVONotifying_PPTCollectionContentView setAccessibilityOrientation:]` 异常与 `NSAlert` 调用栈。

## 修复内容

沿用 `NSAccessibilityStorage.h` 既有的关联对象存储机制（`ACCESSIBILITY_STORED_*`），新增 `ACCESSIBILITY_STORED_ENUM` 宏并在 `ACCESSIBILITY_COMMON_METHODS` 中实现：

- `accessibilityOrientation` / `setAccessibilityOrientation:`（`NSAccessibilityOrientationAttribute`，默认 `NSAccessibilityOrientationUnknown`）
- `accessibilityHorizontalUnits` / `setAccessibilityHorizontalUnits:`（`NSAccessibilityHorizontalUnitsAttribute`，默认 `NSAccessibilityUnitsUnknown`）
- `accessibilityVerticalUnits` / `setAccessibilityVerticalUnits:`（`NSAccessibilityVerticalUnitsAttribute`，默认 `NSAccessibilityUnitsUnknown`）

同步在 `NSAccessibilityProtocols.m` 中将上述 3 个属性接入 `_NSAccessibilityLegacyAttributeValue`、`_NSAccessibilityModernSetterForAttribute` 与 `_NSAccessibilityLegacySetAttributeValue`。

仅增量重编 4 个包含 `NSAccessibilityStorage.h` 的 `.m` 文件并重新链接签名安装 `AppKit`（未触发 WebKit 重编）。`llvm-nm` 确认 `NSView`、`NSWindow`、`NSCell`、`NSMenu`、`NSMenuItem`、`NSApplication`、`NSAccessibilityElement` 均已导出 `setAccessibilityOrientation:`。

## 验证与截图

- 单元测试 `tests/m8/nsaccessibility_orientation_test.m`（覆盖 `NSKVONotifying_NSView`、`NSAccessibilityElement`、`NSWindow` 的新旧属性 API 往返读写）：**PASS**
- `samples/m5/sample.pptx`：窗口 `0x400004` `1600x900` `title='sample (Read-Only)'`，零 `can't read`、零 `Repair`、零崩溃。
  - `logs/m8/ppt-sample-fixed2.png`：可见幻灯片缩略图编号 `1`、Share 顶栏与黄色 `"Activate Office to Create and Edit"` 提示条，前景为 `"What's New in PowerPoint"` 模态页。
  - `logs/m5/full/smoke-powerpoint.png`：`--full` 回归无模态框遮挡时，幻灯片 1 缩略图清晰渲染出完整正文：**`"DarlingOffice M5 Sample"`**、`"• Hello from PowerPoint under Darling!"`、`"• CFCalendar & fontconfig thread-safety fixed."`。
- `Office Theme.thmx`：窗口 `0x400004` `1600x900` `title='Presentation1 (Read-Only)'`，零 `can't read`、零 `Repair`、零崩溃。截图：`logs/m8/ppt-thmx-fixed.png`。
- 剩余异常仅有一条启动期既有的无害 nib 异常：`<WhatsNewSubViewController> is not key value coding compliant for the key backGroundView`。
