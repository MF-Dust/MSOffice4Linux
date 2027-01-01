# D16 阶段状态记录（CFRunLoop、定时器/源与本地通知中心子集）

**当前状态：`部分验证`（自建的 CFRunLoop/Timer/Source0/PerformBlock 与本地 CFNotificationCenter 子集全部通过并发/取消/生命周期与 TSan/ASan 测试；但 Foundation 文件管理 `NSFileManager`、NSRunLoop/NSNotification 类桥接与完整启动事件循环适配未实现，不标记整个 D16 通过）。**

## 1. 交付与实测
- 模块：`compat/cf_runloop_min.h`、`compat/cf_runloop_min.cpp`；**54 条** CoreFoundation 安装名精确绑定（含 `kCFRunLoopDefaultMode` 变量地址绑定）。使用自定义 CF kind（9010 起，注册进 `cf_object.c` 而无需改 `cf_internal.h`），`CFRetain`/`CFRelease`/`CFGetTypeID` 原生可用。
- 测试结果：
  - `tests/compat/cfrunloop/run.sh`（已接入 `tests/test_compat.sh`）：在集成后 GCC/Clang runner 上各 **8/8 PASS**。
  - 宿主 sanitizer 独立脚本 `tests/compat/cfrunloop/run_host_asan.sh`：在最终集成代码上 **`PASS cfrunloop_host_asan`**（ASan+UBSan+LSan）与 **`PASS cfrunloop_host_tsan`**（TSan）双双 `rc=0`、`errors=0`、零告警（一次早期运行中 TSan 内层 30s 超时系 5 个子代理并发抢满 12 核 CPU 造成，单独计时实测 14s 完成；主集成者将内层运行预算调至 90s 后正式脚本全过）。
  - 正式全量自建回归 GCC/Clang 各 **507/507 PASS**。
- 详细语义与结构偏移说明见 `reports/d16/cf-runloop-notes.md`。

## 2. 已实现与对照 D16 相关验收点
- **实现范围（54 条绑定，精确列表见 `tests/compat/cfrunloop/bindings.txt`）**：`CFRunLoop`（`GetCurrent` 每线程借用引用、`GetMain`、`GetTypeID`、`CopyCurrentMode`、`Run`、`RunInMode`、`IsWaiting`、`WakeUp`、`Stop`）、`CFRunLoopAdd/Remove/ContainsTimer`、`CFRunLoopAdd/Remove/ContainsSource`、`CFRunLoopAdd/Remove/ContainsObserver`、`CFRunLoopGetNextTimerFireDate`、`CFRunLoopTimer`（`Create`、`CreateWithHandler` Blocks 版、失效/有效性、`Get/SetNextFireDate`、`GetInterval`、`DoesRepeat`、`GetOrder`、`GetContext`、`GetTypeID`）、Source0（`Create`、`Invalidate`、`IsValid`、`Signal`、`GetContext`/`GetOrder`/`GetTypeID`）、`CFRunLoopObserver` 子集（`Create`、`CreateWithHandler`、`Invalidate`、`IsValid`、`DoesRepeat`、`GetActivities`、`GetOrder`、`GetContext`、`GetTypeID`，套件 `t_observer.c` 验证）、`CFRunLoopPerformBlock`（经 BlocksRuntime `_Block_copy`/`_Block_release` 跨线程投递块），以及本地 `CFNotificationCenter`（`GetLocalCenter` 进程单例、`AddObserver`、`RemoveObserver`、`RemoveEveryObserver`、`PostNotification`、`GetTypeID`）。全部 54 个绑定符号均在套件中测试覆盖。
- **后台读取后在主线程更新状态 / 跨线程唤醒**：通过 `SourceSignal` 或 `CFRunLoopPerformBlock` 从后台线程唤醒主 loop，测试断言回调在持有目标 loop 的线程执行、`CFRunLoopStop` 正常退出，不靠固定 sleep（`t_source_cross.c` 等）。
- **取消后无额外回调**：`CFRunLoopTimerInvalidate`/`CFRunLoopSourceInvalidate` 后不再执行回调（0 回调次数断言）；重复定时器在回调内失效后停止重排。
- **通知中移除观察者不崩溃**：同步分发前在锁内收集匹配快照并在锁外调用回调（配合移除状态检查），回调内移除自身/其他观察者不死锁、不迭代器失效；`RemoveEveryObserver` 生效。
- **不持锁调用回调与幂等生命周期**：上下文 `retain`/`release` 回调次数精确断言（Create retain 一次、最终 release 一次），timer/source context 内存计数配对（宿主压测 `retain == release` 或最终无泄漏）；loop 等待使用带超时的条件变量而非忙等。

## 3. 未实现/未包含（明确边界）
- Foundation 层文件管理（`NSFileManager` 目录/属性/复制/移动）、`NSRunLoop`/`NSTimer`/`NSNotificationCenter` Objective-C 类桥接未实现；D16 计划验收中的“文件不可读” Foundation 负例未在本 CF 子集实现（D10 POSIX 文件错误路径与 D15 NSString/NSData 参数边界已有各自测试）。
- 分布式通知中心（`CFNotificationCenterGetDistributedCenter`）与 mach 端口消息/跨进程通知未绑定；`CFRunLoopSource` 以 Source0 信号/执行模型为主；凡未在 `tests/compat/cfrunloop/bindings.txt` 54 条中列出的 `CFRunLoop*`/`CFNotificationCenter*` 符号均未绑定（保持加载期强导入缺失显式报错）。
- D5 Word 的 `CoreFoundation` 强导入命中因 Q+R+CFConstantString 等合并后由 156/596 升至 **209/596**（`历史静态推断`），其中 R 模块对 Word 缺失 CF 强导入的具体命中数见 `reports/d16/cf-runloop-notes.md`；其余未覆盖符号保持未绑定。
