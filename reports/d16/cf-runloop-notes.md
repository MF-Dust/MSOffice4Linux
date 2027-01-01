# 代理 R 报告：CFRunLoop 最小可测子集与本地 CFNotificationCenter（D16 / D17）

## 1. 交付范围与硬边界核对

本模块实现并绑定了 **54 个 CoreFoundation 符号**（53 个函数 + 1 个数据常量指针变量 `_kCFRunLoopDefaultMode`），覆盖：
- `CFRunLoop` 基本接口与运行模式、停止/唤醒/等待状态查询、当前模式副本；
- `CFRunLoopTimer`（含一次性/重复、`CFRunLoopTimerContext` 所有权、Block 版 `CreateWithHandler`、下一次触发时间读写）；
- `CFRunLoopSource`（SourceContext version 0 手动源，含 `schedule`/`cancel`/`perform`/`retain`/`release`、`context == NULL` 最小源、跨线程 signal 唤醒）；
- `CFRunLoopObserver` 可测子集（context 回调与 Block 版 `CreateWithHandler`，用于覆盖 Word 对 `_CFRunLoopAddObserver` / `_CFRunLoopObserverCreateWithHandler` 的强导入）；
- `CFRunLoopPerformBlock`（FIFO、跨线程投递、剩余 block 释放）；
- 本地 `CFNotificationCenter`（进程单例、注册/移除/移除全部/同步派发、快照 + active 二次检查）。

**严格遵守硬边界**：
- 仓库内只新增了独占路径文件：`compat/cf_runloop_min.h`、`compat/cf_runloop_min.cpp`、`tests/compat/cfrunloop/**` 与本报告。未修改仓库 `compat/Makefile`、`compat/bindings.cpp`、`compat/cf_internal.h`、`compat/cf*.c`、`compat/include/*`、根 `.tbd`、`tests/test_compat.sh`，未改 `build/compat/macho-run`（mtime 未变），未 stage/commit 任何文件（`git diff --cached` 为空）。
- 用 `bash logs/prepare-agent2.sh R` 生成私有快照 `logs/agent-R/compat-src`，在私有目录内加入 `cf_runloop_min.cpp` 与 `bindings.txt` 中的 `BIND` 行，分别用 GCC（`g++`/`gcc`）与 Clang（`clang++`/`clang`）以 `make -j2` 和独立 `OUT`（`logs/agent-R/out-gcc`、`logs/agent-R/out-clang`）构建私有 runner。所有来宾测试只针对私有 runner 运行。
- 未扫描/运行 Office 或 `dprefix-*`，未运行 Darling，未联网或安装系统包，`upstream/` 仅只读查阅 SDK 头文件。
- 测试全部带 `timeout`（来宾单次 10s、宿主 30s）、`ulimit -c 0`、stdin `</dev/null`、独立临时目录与隔离 `HOME`/`TMPDIR`。并发同步靠 `pthread_mutex`/`pthread_cond`、C++ 条件变量、状态标志（如 `CFRunLoopIsWaiting` 带单调时钟上限的状态观察）与 `CFRunLoopStop`/有限次数条件完成，**没有用固定 `sleep` 猜测任务完成**。

---

## 2. SDK 依据、精确签名、结构偏移与枚举值

只读 SDK 头文件路径（下文记作 `$SDK`）：
`upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/System/Library/Frameworks/CoreFoundation.framework/Headers`

### 2.1 `CFRunLoop.h`（行号均经 `nl -ba` 核实）

| 项 | 行号 | SDK 值 / 签名要点 |
|---|---|---|
| `CFRunLoopMode` | 26 | `typedef CFStringRef CFRunLoopMode` |
| `CFRunLoopRunResult` | 35–40 | `CF_ENUM(SInt32, ...)`：`kCFRunLoopRunFinished = 1`、`kCFRunLoopRunStopped = 2`、`kCFRunLoopRunTimedOut = 3`、`kCFRunLoopRunHandledSource = 4`（底层 4 字节 `SInt32`） |
| `CFRunLoopActivity` | 42–51 | `kCFRunLoopEntry = 1<<0`（1）、`BeforeTimers = 1<<1`（2）、`BeforeSources = 1<<2`（4）、`BeforeWaiting = 1<<5`（32）、`AfterWaiting = 1<<6`（64）、`Exit = 1<<7`（128）、`AllActivities = 0x0FFFFFFF` |
| `kCFRunLoopDefaultMode` | 53 | `CF_EXPORT const CFRunLoopMode kCFRunLoopDefaultMode;`（宿主以构造函数初始化的全局 `CFStringRef` 变量提供，绑 `&kCFRunLoopDefaultMode`） |
| `CFRunLoopGetTypeID`/`GetCurrent`/`GetMain` | 55, 58–59 | 返回借用引用（Get 规则，调用者不 CFRelease） |
| `CFRunLoopCopyCurrentMode` | 61 | 返回 retain+1 的 `CFStringRef`（用 `CFStringCreateCopy`）或 NULL |
| `CFRunLoopRun`/`RunInMode` | 69–70 | `void CFRunLoopRun(void)`；`CFRunLoopRunResult CFRunLoopRunInMode(CFRunLoopMode, CFTimeInterval, Boolean)` |
| `CFRunLoopIsWaiting`/`WakeUp`/`Stop` | 71–73 | `Boolean`/`void`/`void` |
| `CFRunLoopPerformBlock` | 76 | `void CFRunLoopPerformBlock(CFRunLoopRef rl, CFTypeRef mode, void (^block)(void))` — **参数顺序为 rl, mode, block** |
| `AddSource`/`RemoveSource`/`ContainsSource` | 78–80 | `mode` 为 `CFRunLoopMode`（`CFStringRef`） |
| `CFRunLoopSourceContext` | 91–102 | 11 个字段（见偏移表），含 `equal`/`hash`/`schedule`/`cancel`/`perform`；`schedule(void *info, CFRunLoopRef, CFRunLoopMode)`，`perform(void *info)` |
| Source 函数 | 121–129 | `CFRunLoopSourceCreate(CFAllocatorRef, CFIndex order, CFRunLoopSourceContext *context)`（context 非 const 指针），`Signal`/`Invalidate`/`IsValid`/`GetContext`/`GetOrder` |
| `CFRunLoopObserverContext` | 131–137 | 5 字段，与 TimerContext 同布局 |
| `CFRunLoopObserverCallBack` | 139 | `void (*)(CFRunLoopObserverRef observer, CFRunLoopActivity activity, void *info)` |
| Observer Create/WithHandler | 143, 145 | `CreateWithHandler` block 签名为 `void (^)(CFRunLoopObserverRef, CFRunLoopActivity)` |
| `CFRunLoopTimerContext` | 155–161 | 5 个字段（见偏移表） |
| `CFRunLoopTimerCallBack` | 163 | `void (*)(CFRunLoopTimerRef timer, void *info)` |
| Timer Create/WithHandler | 167, 169 | `CreateWithHandler` block 签名为 `void (^)(CFRunLoopTimerRef timer)`；`interval` 为 `CFTimeInterval`（`double`） |
| Timer 其他接口 | 172–179 | `GetNextFireDate`/`SetNextFireDate`/`GetInterval`/`DoesRepeat`/`GetOrder`/`Invalidate`/`IsValid`/`GetContext` |

`CFRunLoopSourceContext` 字段偏移（在 `cf_runloop_min.cpp` 顶部用 11 条 `static_assert` 编译期断言）：

| 字段 | `offsetof`（字节） |
|---|---:|
| `version` | 0 |
| `info` | 8 |
| `retain` | 16 |
| `release` | 24 |
| `copyDescription` | 32 |
| `equal` | 40 |
| `hash` | 48 |
| `schedule` | 56 |
| `cancel` | 64 |
| `perform` | 72 |
| **`sizeof`** | **80** |

`CFRunLoopTimerContext`（`CFRunLoopObserverContext` 同）字段偏移：`version=0`、`info=8`、`retain=16`、`release=24`、`copyDescription=32`，**`sizeof = 40`**（同样 `static_assert` 断言）。

### 2.2 `CFNotificationCenter.h`

| 项 | 行号 | SDK 值 / 签名要点 |
|---|---|---|
| `CFNotificationCallback` | 23 | `void (*)(CFNotificationCenterRef center, void *observer, CFNotificationName name, const void *object, CFDictionaryRef userInfo)` — 回调内 `observer` 为 `void *`（AddObserver 入参为 `const void *`，调用时 `const_cast` 传回同一地址值） |
| `CFNotificationSuspensionBehavior` | 25–33 | 底层 `CFIndex`（64 位）：`Drop = 1`、`Coalesce = 2`、`Hold = 3`、`DeliverImmediately = 4`（注意 SDK 枚举名**不带** `k` 前缀） |
| `CFNotificationCenterGetTypeID` | 36 | 本模块返回 `9014`（与 `CFGetTypeID(center)` 一致） |
| `CFNotificationCenterGetLocalCenter` | 38 | **`CFNotificationCenterGetLocalCenter(void)` — 无 allocator 参数！** |
| `GetDistributedCenter` | 41 | 仅声明，**未实现、未绑定** |
| `AddObserver` | 62 | `(center, const void *observer, callBack, CFStringRef name, const void *object, CFNotificationSuspensionBehavior)` |
| `RemoveObserver` / `RemoveEveryObserver` | 64–65 | 按 `observer` 指针精确匹配；`name == NULL` / `object == NULL` 为对应维度通配 |
| `PostNotification` | 67 | `(center, name, object, userInfo, deliverImmediately)` |

### 2.3 自定义 `cf_kind` 区间

核对 `compat/cf_internal.h`：`enum cf_kind` 最大内建值 `CG_LAYER` 为 34 左右，远小于本模块取值。本模块使用 **9010–9014**（与代理 Q 的 9001 起区间错开）：
- `9010` = `CFRunLoop`（`CFRunLoopGetTypeID` 返回值）
- `9011` = `CFRunLoopTimer`（`CFRunLoopTimerGetTypeID`）
- `9012` = `CFRunLoopSource`（`CFRunLoopSourceGetTypeID`）
- `9013` = `CFRunLoopObserver`（`CFRunLoopObserverGetTypeID`）
- `9014` = `CFNotificationCenter`（`CFNotificationCenterGetTypeID`）

所有对象首字段为 `struct cf_object base`，用 `calloc(1, sizeof(...))` 分配后调 `cf_publish(&obj->base, (enum cf_kind)kind, finalize_fn)`；`finalize` 只释放内部成员（slot 数组、mode CFString 拷贝、context info 引用、Block 引用、`pthread_cond_destroy` 等），**绝不 `free(obj)`**（由 `cf_release` 在 `finalize` 返回后统一 `free`）。`cf_lookup`/`cf_release`/`CFGetTypeID` 均按整数 `kind` 比较，无需改动 `cf_internal.h`（对 `cf_internal.h` 的包含在 `.cpp` 内用 `extern "C"` 包裹以匹配 C 链接）。

---

## 3. 内部设计与锁纪律（回调时零持锁）

### 3.1 单锁模型与条件变量

- 全局一把非递归互斥锁 `g_mu`（`pthread_mutex_t`）保护：所有 loop 列表字段（`current_mode`、`waiting`、`stop_requested`、timer/source/observer slot 数组、block FIFO 队列）、timer 状态（`valid`/`firing`/`next_mono`）、source 状态（`valid`/`signaled`）、observer 状态、context box（`uses`/`owned`/`release_pending`）、全局存活 loop 双向链表 `g_loops_head`、通知中心 `entries` 及每条目的 `active` 标志。
- 每个 loop 拥有自己的 `pthread_cond_t cv`，用 `pthread_condattr_setclock(CLOCK_MONOTONIC)` 初始化；所有定时截止时间与等待上限统一使用 `CLOCK_MONOTONIC` 单调时钟计算（`clock_gettime(CLOCK_MONOTONIC)`），不依赖墙钟跳变。timer 的 `next_mono` 在创建时用 `mono_now() + (fireDate - CFAbsoluteTimeGetCurrent())` 换算成单调时间；`CFRunLoopTimerGetNextFireDate` / `CFRunLoopGetNextTimerFireDate` 再按当前偏移换算回 `CFAbsoluteTime` 返回。
- **严格锁纪律**：持有 `g_mu` 时绝不调用任何来宾回调或释放外部引用。唯一允许在 `g_mu` 内调用的跨模块函数是 `cf_lookup(..., retain=true)`/`CFRetain`（`cf_object.c` 的 `cf_release` 在释放其自身注册表锁后才调用 `finalize`，因此锁顺序 `g_mu → cf_registry_lock` 不会形成回边，不会重入 `g_mu`）和纯内存读取比较 `CFEqual`（仅比较 CFString 长度与 UTF-16 缓冲，不回调）。
- 所有来宾回调一律在 `g_mu` **释放后**调用，包括：timer `callout` 与 handler block、source `perform`/`schedule`/`cancel`、observer `callout` 与 handler block、context `retain`（在对象发布前的 `Create` 中调用）与 `release`、通知 `CFNotificationCallback`、以及所有 `_Block_release` 和槽位移除后的 `CFRelease`。
- Block 调用方式照搬 `threading.cpp`：不依赖 `-fblocks` 编译宿主模块，使用 `Block_layout` 的 `invoke` 函数指针调用（无参 block `layout->invoke(b)`；timer handler `layout->invoke(b, timer)`；observer handler `layout->invoke(b, observer, activity)`）。提交时用 `_Block_copy` 复制，执行后或清理时 `_Block_release`。宿主测试文件本身用 `clang++ -fblocks` 编译真实 block 字面量测试。

### 3.2 回调期间 info 生命周期与精确一次 release（`CtxBox`）

timer/source/observer 各内嵌一个 `CtxBox { info, release_fn, uses, owned, release_pending }`：
- 回调在 `g_mu` 下先 `ctxbox_acquire_locked` 将 `uses++` 取出 `info`，再在锁外执行回调；结束后在锁内 `ctxbox_end_use_locked` 减 `uses`。
- `Invalidate`（或 `finalize`）在锁内将 `owned=false`/`release_pending` 标记；若 `uses == 0` 立即返回 `release_fn`/`info` 供**锁外**调用；若回调正在执行（`uses > 0`）则推迟到回调结束 `end_use` 中触发释放。
- 因此：**`context->release(info)` 恰好调用一次**（`ctx_owned`/`owned` 标志保证幂等，重复 `Invalidate` 或随后 `CFRelease` 不会重复释放），且即使另一线程并发 `Invalidate` 也不会在回调执行途中释放 `info`。
- 同理，timer 触发前用 `cf_lookup(..., retain=true)` 持有 timer 强引用并在锁内 `_Block_copy` 一份 handler block 到局部变量，执行完后再 `_Block_release`；source `perform` 前持有 source 强引用。回调结束后检查 `t->valid` 才重排重复 timer，若回调内 `Invalidate` 则绝不重排。

### 3.3 Timer 规则

- `interval` 原样保存；`CFRunLoopTimerDoesRepeat` 返回 `interval > 0`（负值或 0 视为不重复）。
- `CFRunLoopTimerCreate` 初始 `next_mono` 由 `fireDate`（CFAbsoluteTime）换算为单调时钟时间；`flags` 参数接收但不启用特殊标志（记录为限制，见第 7 节），`order` 保存并在多个 timer 同时到期时按 `next_mono` 早者优先、同刻 `order` 小者优先选取；`GetOrder` 返回保存值。
- 重复 timer 在回调结束后重排为 `next_mono = mono_now() + interval`（符合任务书规则）；一次性 timer（`interval <= 0`）触发后自动调 `CFRunLoopTimerInvalidate`（标无效、从所有 loop 移除、释放 context info 与 handler block，幂等）。
- `CFRunLoopTimerInvalidate`：标 `valid=false`、从全部存活 loop 的 timer 列表移除并广播各 loop `cv` 唤醒重算 deadline；释放 context info 一次与 timer block 一次；重复调用立即返回。`CFRunLoopTimerGetContext` 将保存的 `ctx`（含 `version` 与 `info` 及回调指针）拷回调用者 buffer，调用者不需要也不应该 `release` 拷回的 `info`。
- `CFRunLoopTimerSetNextFireDate` 更新单调 `next_mono` 并广播包含该 timer 的 loop；`CFRunLoopTimerGetNextFireDate` 返回换算后的绝对时间；`CFRunLoopGetNextTimerFireDate(rl, mode)` 返回指定 mode 下有效 timer 的最早触发绝对时间（无则 0）。

### 3.4 Source0 规则

- `CFRunLoopSourceCreate` 拷贝 context（`context == NULL` 时清零回调），若 `context->retain` 非空则在锁外调用一次并保存返回的 `info`。
- `AddSource` 对 `(source 指针, mode 相等)` 去重（重复添加不重复调 `schedule`），成功后持有 source 与 `CFStringCreateCopy` 的 mode 副本，广播 loop `cv`，随后在**锁外**调用 `schedule(info, rl, mode)`。
- `RemoveSource` 移除匹配 `(source, mode)` 的槽位并释放槽位引用，在**锁外**对每个被移除关联调用 `context.cancel(info, rl, mode)`；`SourceInvalidate` 对所有存活 loop 移除该 source 的全部 `(loop, mode)` 关联（去重调用次数：每个关联调一次 `cancel`），随后释放 context info 恰好一次；所有 `cancel` 回调同样在锁外执行。
- `SourceSignal` 若 `valid` 则置 `signaled = true` 并广播所有包含该 source 的 loop 的 `cv`（即使 source 尚未 AddSource 也先记录 `signaled` 标志，AddSource 后运行 loop 立即处理）。`perform` 处理时在锁内清 `signaled=false`，锁外调 `perform(info)`（`perform == NULL` 时仍算处理了源并返回 `HandledSource` 而不崩溃）。
- 全局 `g_loops_head` 双向链表在 `finalize_rl` 中先解锁前摘链，因此跨线程 `SourceSignal`/`Invalidate` 扫描链表永远不会碰到已释放 loop；链表查找只在 `g_mu` 内进行。

### 3.5 线程与 loop 生命周期、`RunInMode` 精确返回规则

- 每线程懒创建 loop：非主线程通过宿主 `pthread_key_t` 存取，线程正常退出（含来宾 `pthread_exit` 经 D11 `_longjmp` 回到宿主帧正常返回）时 glibc 运行 TSD 析构调用 `CFRelease(rl)`，触发 `finalize_rl` 释放全部槽位和未执行 block。
- 主 loop 由全局 `g_main_loop` 保存 +1 引用（进程生命周期内有效，`g_main_host_tid` 在 ELF constructor 记录主线程 `pthread_self()`）；主线程的 `CFRunLoopGetCurrent()` 与任意线程的 `CFRunLoopGetMain()` 返回同一指针（若主 loop 尚未创建则先创建）；若从非主线程先调 `CFRunLoopGetMain()` 也能安全懒创建。
- `GetCurrent`/`GetMain` 均返回借用引用（测试中对 Get 结果不额外 `CFRelease`）。
- `CFRunLoopIsWaiting(rl)` 只在 loop 线程即将进入 `pthread_cond_timedwait` 前于锁内将 `waiting=true`、返回后于锁内清 `false` 时为真，反映真实阻塞在条件变量上的状态；`CFRunLoopWakeUp` 只广播 `cv`，不置停止标志也不产生 handled-source 事件（loop 醒来后重查工作，无工作则继续等到原 deadline 或超时）。

**`CFRunLoopRunInMode(mode, seconds, returnAfterSourceHandled)` 精确返回规则**（在本模块代码与测试中固定一致）：

| 场景 | 返回值 | 数值 |
|---|---|---|
| 运行中或回调内调用 `CFRunLoopStop` 置位停止标志（优先于 HandledSource；回调刚执行完也会先查停止标志） | `kCFRunLoopRunStopped` | **2** |
| 处理了一个 timer/source，或 `returnAfterSourceHandled != 0` 时执行了一个已排队 block，且未要求 Stop | `kCFRunLoopRunHandledSource` | **4** |
| `seconds > 0` 到达单调时钟 deadline（即使期间源已 signal 但未处理完、或 timer 被取消导致 mode 变空） | `kCFRunLoopRunTimedOut` | **3** |
| `seconds <= 0` 非阻塞轮询：未超时等待；处理了 timer/source 返回 4；若只执行了排队 block 且无 `returnAfter` 则排空队列后返回 `HandledSource`（4）（`handled_any` 规则）；没有任何工作可处理时返回 `kCFRunLoopRunFinished` | `4` 或 `kCFRunLoopRunFinished` | **4 / 1** |

- `CFRunLoopRun()` 使用 `kCFRunLoopDefaultMode` 和 `forever` 模式运行，返回规则为：被 `CFRunLoopStop` 停止后返回，或当 default mode 内已没有任何 timer/source/observer/block 槽位时以内部 `Finished` 退出返回（不会空循环挂死也不会忙等）。
- 每次进入 `run_loop_common`（`Run`/`RunInMode` 顶层）会将 `stop_requested` 清零并开始一次新的运行会话（类似 Apple 每次 run 使用新 `_per_run_data`）；退出前清除标志。因此**限制**：在 loop 尚未运行时提前调 `CFRunLoopStop` 不会作为持久停止状态保留到下一次 `Run`（已在第 7 节列出）。
- `current_mode` 在 `run_loop_common` 进入时保存原值并设置 `CFStringCreateCopy` 副本，退出时恢复原指针并释放副本（支持嵌套 `RunInMode` 正确恢复外层 mode）；`CFRunLoopCopyCurrentMode` 返回当前 mode 的 `CFStringCreateCopy`（retain+1），未在运行返回 NULL。

---

## 4. 本地 `CFNotificationCenter` 语义与快照规则

1. **单例**：`CFNotificationCenterGetLocalCenter(void)` 通过 `pthread_once` 懒创建一次 `cf_publish`（kind 9014）对象并存入静态全局指针 `g_local_center`（初始引用由进程生命周期静态变量持有，LSan 视为可达而非泄漏）。返回借用指针，多次调用（含跨线程）返回**完全相等**指针；`GetDistributedCenter` **未实现也未绑定**。
2. **观察者条目**：`NotifEntry` 保存 `observer` 原始指针值（不透明 key，**不 retain**，SDK 约定调用者保证回调期间该上下文有效）、`callBack` 指针、`name` 的 `CFStringCreateCopy` 拷贝（NULL 表示任意通知名）、`object` 过滤指针（NULL 表示任意 object；非 NULL 按指针地址相等匹配，与本地通知 object 语义一致并在测试验证）、`suspensionBehavior` 与 `active`。
3. **同步派发**：`CFNotificationCenterPostNotification` 在**调用 `PostNotification` 的线程上同步执行**所有匹配回调（本地 center 从不进入后台挂起状态，因此 `Drop`/`Coalesce`/`Hold`/`DeliverImmediately` 与 `deliverImmediately` 参数都不造成挂起延迟，全部立即同步派发）。若从后台线程 Post，回调就在后台线程执行（测试中验证回调内 `pthread_self()` 等于后台 worker 线程且不等于主线程）。需要“后台读取后在主线程更新状态”的场景由 `CFRunLoopPerformBlock` 或主 loop 上的 Source `Signal` 完成（均有专门跨线程测试覆盖）。
4. **匹配规则**：注册 `name == NULL` 匹配任意已 Post 的非 NULL 通知名；非 NULL 注册 `name` 用 `CFEqual` 比较（同字符串内容不同指针也匹配）。注册 `object == NULL` 匹配任意 post `object`；非 NULL 注册 `object` 只匹配指针相同的 post `object`。传给回调的参数为本次 Post 的 `center`、注册时的 `observer`、Post 的 `name` 原指针、`object` 原指针与 `userInfo` 原指针（测试逐项精确断言）。
5. **顺序**：按注册先后（FIFO）顺序调用。同一 `(observer, name, object)` 允许多次注册（每条独立，`RemoveObserver`/`RemoveEveryObserver` 一次性移除所有匹配项）。同一 `AddObserver` 完全重复调用不去重（每次产生独立回调，符合常规 CF 语义）；测试断言了确定性 FIFO 顺序。
6. **移除与快照 + active 二次检查（不崩溃、不死锁、不误发已移除项）**：
   - `RemoveObserver` / `RemoveEveryObserver` 在锁内把匹配项的 `active` 置为 `false`（tombstone 留在 `nc->entries` 数组中直到 `finalize_nc` 才统一释放内存与 `name` 拷贝——因为 local center 进程常驻，tombstone 总数受注册次数限制，不会产生内存泄漏）。tombstone 不释放内存避免了快照指针悬垂（UAF）。
   - `PostNotification` 先在锁内收集匹配的 `NotifEntry*` 快照 vector，随后解锁逐个处理：每个回调前先用极短锁重新读取 `e->active`，确认仍为真后在**零持锁**下调用回调。回调内部调用 `RemoveObserver`（移除排在后面尚未执行的观察者或移除自己）或 `RemoveEveryObserver` 都安全无死锁，且**已在本轮快照后段、尚未调用的被移除项不会再被回调**。
   - 来宾测试精确断言：O1 回调移除自身与后续 O2 后，第一次 Post O1 收到 1 次、O2 收到 **0** 次、O3 收到 1 次；第二次 Post O1 仍 1 次（自移除持久生效）、O2 仍 0 次、O3 累计 2 次；`RemoveEveryObserver` 后 Post 新增回调数为 **0**。

---

## 5. `CFRunLoopPerformBlock` 细节

- `CFRunLoopPerformBlock(rl, mode, block)` 用 `_Block_copy` 复制 block 并复制 `mode` CFString，`g_mu` 下尾插 FIFO 队列并广播 `cv` 唤醒 loop；`mode == NULL` 按 default mode 处理。
- loop 每次迭代在锁内弹出匹配当前运行 mode 的队首 block，解锁后 `invoke` 再 `_Block_release`。同 mode 下串行严格 FIFO（测试 5 个 block 精确执行 0,1,2,3,4，执行完后再 `RunInMode` 返回 `TimedOut` 且计数不增加）。当 `returnAfterSourceHandled` 为真时，处理 1 个 block 后即返回 `kCFRunLoopRunHandledSource`（4）；为假时继续排空队列直至无更多立即工作。
- 未执行完的剩余 block 在 loop 释放时由 `finalize_rl` 全部 `_Block_release`（测试：worker 线程向自己 loop 投递 2 个 block 不运行 loop 即退出，join 后计数器保持 0；宿主 ASan+LSan 测试投递 10 个 block 未执行随 loop 析构全部释放，0 泄漏）。
- 限制：不同 mode 的 block 严格按 mode 字符串相等匹配，不特殊展开 `kCFRunLoopCommonModes` 公共模式集合。

---

## 6. 测试证据与真实运行结果

### 6.1 来宾测试构建与运行方式

`tests/compat/cfrunloop/run.sh [runner路径]`（默认 `$root/build/compat/macho-run`，不修改 runner）：
- 在临时 `$work` 中由根 `tests/compat/CoreFoundation.tbd` 的全部 symbols 加 `bindings.txt` 中 54 个符号合成去重后的 `CoreFoundationExtra.tbd`（实测 `base=164 added=54 total=218`）。
- 用 `clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fblocks -fno-stack-protector -std=c11 -O1 -Wall -Wextra -Werror` 编译 7 个来宾 C 程序，链接合成 CF TBD 和根 `tests/compat/libSystem.tbd`（pthread 用 D11 已绑定的真实 `pthread_create`/`pthread_join`/`pthread_mutex_*`/`pthread_cond_*`/`pthread_self` 等）。
- 来宾测试包含 SDK 头文件对应的 `tests/compat/cfrunloop/include/CoreFoundation/CFRunLoop.h` 与 `CFNotificationCenter.h` 精确声明。
- 来宾测试直接调用 `darwin_thread.h` 声明的 D11 guest pthread API（`CLOCK_MONOTONIC` = 6 经 D10 `clock_gettime` 适配映射到宿主单调时钟）。

### 6.2 私有 GCC / Clang runner 测试结果

私有快照构建（两套均 `-j2` 独立 `OUT`，`cf_runloop_min.cpp` 在 GCC 与 Clang 下 `-Wall -Wextra` 零警告；额外用 `-Werror` 单独编译验证也零警告）：

```bash
bash logs/prepare-agent2.sh R
# 私有 compat-src 加入 cf_runloop_min.cpp/.h、bindings.txt 中 BIND 行与 Makefile OBJS 后：
make -C logs/agent-R/compat-src OUT=/home/mf/MSOffice4Linux/logs/agent-R/out-gcc -j2 CXX=g++ CC=gcc
make -C logs/agent-R/compat-src OUT=/home/mf/MSOffice4Linux/logs/agent-R/out-clang -j2 CXX=clang++ CC=clang
```

运行结果（两套 runner 输出完全一致的真实 PASS 集合）：

```text
$ bash tests/compat/cfrunloop/run.sh logs/agent-R/out-gcc/macho-run
TBD synthesized base=164 added=54 total=218
exports rows=1110 missing_bound=0 forbidden_present=0
PASS cfrunloop_exports
PASS cfrunloop_timer_basic
PASS cfrunloop_timer_repeat
PASS cfrunloop_source_local
PASS cfrunloop_source_cross
PASS cfrunloop_blocks_perf
PASS cfrunloop_notify_local
PASS cfrunloop_observer_loop
D5_CF_STRONG module_bindings=54 word_strong_rl_nc=33 hits=32 missing=['_CFNotificationCenterGetDistributedCenter'] data_strong_hits=1/2
SUMMARY cfrunloop passed=8 failed=0

$ bash tests/compat/cfrunloop/run.sh logs/agent-R/out-clang/macho-run
# 同样 8/8 PASS：SUMMARY cfrunloop passed=8 failed=0
```

- **GCC runner：8/8 PASS（0 failed）**；**Clang runner：8/8 PASS（0 failed）**。此外稳定性重复测试：两套 runner 各连续运行 `run.sh` **5 次，10/10 全部 `passed=8 failed=0`**。
- 用脚本核对 54 个绑定符号：**53 个函数每一个都在来宾测试源码中被直接调用**（`_kCFRunLoopDefaultMode` 在 timer/mode 测试中使用），没有只绑不测的符号。
- `--exports` 审计：私有 runner 共 1110 条导出，`--exports | sort | uniq -d` 行数为 **0**；54 个绑定在 `--exports` 中按完整安装名精确出现；与仓库现有 `build/compat/macho-run --exports` 基线导出集合的交集为 **0**（无重复绑定）；未导出 `_CFNotificationCenterGetDistributedCenter`、`_CFMessagePort*` 等未实现符号。
- 宿主全量既有回归（为严格不触碰 `build/compat/macho-run`，在 `logs/agent-R/` 下复制 `tests/test_compat.sh` 仅去掉 `make -C compat` 并把 runner 指向私有 runner 运行）：GCC 私有 runner **`^PASS` 计数 399，`COMPAT_RESULT PASS`，退出码 0**；Clang 私有 runner 同样 **399/399 `COMPAT_RESULT PASS`（退出码 0）**。证明本模块合入并绑定 54 个符号后既有功能零回归。

### 6.3 各来宾用例覆盖的精确断言

1. `timer_basic`：单次 timer `interval=0` 恰好触发 1 次、`info` 透传一致、`DoesRepeat==false`、触发时 `IsValid==true`、回调内 `CopyCurrentMode` 等于 default mode、返回精确 `HandledSource`(4)、触发后自动失效且 `ContainsTimer` 为 false；`CFRunLoopGetTypeID`/`TimerGetTypeID` 与 `CFGetTypeID` 一致；`TimerContext`（`version=7`）`Create` 后 `retain` 恰好 1 次、`release` 0 次，`GetContext` 版本/info/回调一致，`AddTimer` 后未触发即 `Invalidate` → `release` 恰好 1 次、`IsValid==false`、运行 `0.06s` 返回精确 `TimedOut`(3) 且回调 **0** 次，再次 `Invalidate` 和 `CFRelease` 后 `release` 仍为 **1**。
2. `timer_repeat`：重复 timer `interval=0.01` 在第 3 次回调中 `CFRunLoopTimerInvalidate(timer)` + `CFRunLoopStop`（另有 0.8s 兜底 watchdog timer 调 `CFRunLoopStop` 防死等），`RunInMode` 精确返回 `Stopped`(2)、`watchdog_fired==0`（证明未靠超时兜底、约几十毫秒完成）、触发次数精确 3、三次触发时间戳单调非递减（`t2-t0 >= 0.012` 证明真实间隔计时而非忙转）；随后再 `RunInMode(0.06)` 返回 `TimedOut` 且计数仍 3（取消后无额外回调）；`GetInterval`/`GetOrder`/`CFRunLoopGetNextTimerFireDate` 断言；`TimerCreateWithHandler` block 版在第 2 次自 `Invalidate`，精确触发 2 次且回调收到正确 `timer` 指针；`SetNextFireDate`/`GetNextFireDate` 更新后提前触发且恰好 1 次；`RemoveTimer`/`ContainsTimer` 一致。
3. `source_local`：`SourceGetTypeID`/`GetOrder`/`GetContext`/`IsValid`；`schedule`/`cancel`/`perform` 锁外执行（回调内调用 `CFRunLoopIsWaiting`/`CopyCurrentMode` 验证无锁重入不死锁）与精确次数；`SourceSignal` 后 `RunInMode(mode, 1.0, true)` 立即返回精确枚举 **4**（实测 dt < 0.5s）且 `perform` 1 次；不 signal 时 `0.05s` 返回精确枚举 **3**；`seconds=0` 立即源轮询返回 4；`SourceInvalidate` 后 `IsValid==false`、`ContainsSource==false`、活动关联 `cancel` 与 `release` 各恰好一次，二次 `Invalidate` 不重复；`SourceSignal` 在 AddSource 之前调用仍可在 AddSource 后立即处理 1 次；`context == NULL` 源 signal 可触发 `HandledSource` 而不崩溃。
4. `source_cross`：后台 guest pthread 先等 barrier 再观察到主 loop `CFRunLoopIsWaiting(main_rl)` 为真后 `CFRunLoopSourceSignal`，主线程 `CFRunLoopRun()` 被唤醒并执行 `perform` 更新状态 `1234`、在回调内 `CFRunLoopStop` 后正常退出；`pthread_join` 验证 worker 成功；断言 `perform` 在正确的主 loop 线程（`pthread_equal` 与 loop 指针双重断言）、`dt < 2.0s`、source 仍有效后手动 Invalidate 清理。另测 worker 观察 `IsWaiting` 后调 `CFRunLoopWakeUp` 唤醒主 loop，主 loop 不把 WakeUp 当作 handled source 而继续等待到原 deadline 返回 `TimedOut`（总耗时在 `[0.15, 1.5)` 秒内）。worker 线程验证自身 `GetCurrent` 不同于主 loop 且 `GetMain` 等于主 loop。
5. `blocks_perf`：5 个 block 精确 FIFO 0..4 后返回 `TimedOut` 且不重复执行；跨线程 `PerformBlock` 投递“更新共享状态为 42 + `CFRunLoopStop`”到主 loop，主 loop 中保留 idle source 使 `CFRunLoopRun` 保持运行，后台投递唤醒主 loop 在主线程执行更新并正常退出（断言 `pthread_self` 一致、耗时 < 2s）；跨线程 `PerformBlock` + `RunInMode(2.0, true)` 返回精确 `HandledSource`(4) 且状态更新；worker loop 未执行即退出时剩余 block 不执行且被释放；worker 全新空 loop 的 `CFRunLoopRun` 立即返回不挂死。
6. `notify_local`：两次 `GetLocalCenter` 指针相等、`GetTypeID`/`CFGetTypeID` 一致；回调参数 `(center, observer, name, object, userInfo)` 全部精确传递且 `CFDictionaryGetValue` 取到正确值；指定 `name` 过滤与 `NULL` 通配、`object` 指定与通配匹配、Drop/DeliverImmediately 本地均投递；FIFO 注册顺序断言；`RemoveObserver` 指定 name 与 `NULL` name 区别；回调内移除自身和后续 O2 不死锁、O2 后续收不到、O3 继续收到；`RemoveEveryObserver` 幂等且之后 Post **0** 回调；后台线程 Post 同步在后台线程执行回调。
7. `observer_loop`：context 版 Observer 的 `Entry`/`Exit` 精确各 1 次、`BeforeTimers >= 1`、`DoesRepeat`/`GetActivities`/`GetOrder`/`GetContext`/`IsValid`/`Add`/`Contains`/`Remove`/`Invalidate` 一致；Block 版非重复 Observer 在 `kCFRunLoopEntry` 触发 1 次后自动失效并从 loop 移除；Block 版重复 Observer 在 `BeforeSources` 多次迭代下触发且收到正确 observer/activity 后 Invalidate；嵌套 `RunInMode` 内层返回 `TimedOut`(3)、外层恢复 `CopyCurrentMode` 并返回 `HandledSource`(4)；非运行态 `CopyCurrentMode` 为 NULL。

### 6.4 宿主 ASan+UBSan+LSan 与 TSan 结果

`tests/compat/cfrunloop/run_host_asan.sh` 一键编译真实 `cf_runloop_min.cpp` + `host_asan.cpp` + 完整 CF 源文件 + Blocks runtime（全部源文件均带对应 sanitizer 插桩），运行限制 30s 超时、独立 `HOME`/`TMPDIR`、`ulimit -c 0`、`</dev/null`。

实测输出：

```text
$ bash tests/compat/cfrunloop/run_host_asan.sh
HOST_STATS retain=1603 release=1603 timer_cb=2997 source_cb=270 notif_cb=91588 errors=0
PASS cfrunloop_host_asan
HOST_STATS retain=1603 release=1603 timer_cb=162956 source_cb=274 notif_cb=91306 errors=0
PASS cfrunloop_host_tsan
```

- **ASan + UBSan + LeakSanitizer**：`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1`、`UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`、`-fno-sanitize-recover=all`，退出码 0，0 泄漏 0 报告。context `retain` 用 `malloc` 新副本、`release` 用 `free` 释放，结束时 `retain == release == 1603`（全部 context 引用精确一次释放、零泄漏）且回调读取校验错误数为 0。压力内容覆盖：4 个 worker loop 线程同时运行 `RunInMode`，4 个生产者线程跨线程并发 Add/Remove/Invalidate timer、Add/Remove/Invalidate/Signal source、跨线程 `PerformBlock`、并发 Add/Remove/RemoveEvery/Post 通知；4 个通知压力线程并发操作后 `RemoveEveryObserver` 全部 token 再 Post 回调增量精确为 0；worker 线程 loop 未运行即退出，TLS 析构链把遗留 timer（含 Block handler）、source（含 malloc context info）、observer（含 handler block）和 10 个未执行 block 全部释放（证明无主 loop/无 loop 泄漏）。
- **ThreadSanitizer（环境可用，已真实运行）**：全部源文件以 `-fsanitize=thread` 编译，`TSAN_OPTIONS=halt_on_error=1` 下退出码 0，0 条 `WARNING: ThreadSanitizer`。额外手工重复运行 TSan 二进制 3 次（加上脚本 1 次共 4/4）全部 0 警告通过。

---

## 7. 未实现清单与明确限制边界

以下符号/能力**未绑定、未实现或未完全对齐完整 macOS**，保留阻塞或留待后续模块（绝不绑假桩）：

1. **分布式 / Darwin 通知与端口**：`CFNotificationCenterGetDistributedCenter`（需要跨进程服务，Word 强导入中唯一未覆盖的 NC 函数）、`CFNotificationCenterGetDarwinNotifyCenter`、`CFNotificationCenterPostNotificationWithOptions`（未绑）、`CFMessagePort*`、`CFRunLoopSourceContext1`（Mach 端口源）。未绑任何 `kCFNotificationAnyName`/`AnyObject` 特殊哨兵常量。
2. **`kCFRunLoopCommonModes` 公共模式集合语义未绑定**：源文件中定义了 `kCFRunLoopCommonModes` 字符串变量但未加入 `bindings.txt`（Word 的 `_kCFRunLoopCommonModes` 强导入**未命中**，共 2 个 `kCFRunLoop` 数据强导入中只命中 `_kCFRunLoopDefaultMode`）。`CFRunLoopAddCommonMode`/`CFRunLoopCopyAllModes` 未实现未绑。所有 `Add*`/`Remove*`/`Contains*`/`RunInMode` 均只按 mode CFString 精确匹配，不会自动映射到 common modes。
3. **`CFRunLoopStop` 跨会话标志**：在 loop 未运行时提前调用 `CFRunLoopStop` 设置的标志会在下一次 `Run`/`RunInMode` 开始时被清零（采用每次运行会话独立 stop 状态的最小模型），与完整 CF 的部分边界行为存在差异；正常在回调或运行期间跨线程调 `CFRunLoopStop` 均可靠停止当前运行（有测试覆盖）。多线程同时运行同一个 loop 不作为支持用法（与 Apple 约定一致）。
4. **`CFRunLoopObserver` 子集限制**：支持 `kCFRunLoopEntry`（每次 `Run`/`RunInMode` 进入 1 次）、`BeforeTimers`（mode 含有效 timer 的迭代步）、`BeforeSources`（mode 含源槽位的迭代步）、`BeforeWaiting`（进入 cond_timedwait 前一次）、`AfterWaiting`（`cond_timedwait` 实际醒来后一次）、`Exit`（每次运行退出 1 次），按 `order` 升序调用；同一时刻到期多个事件不会展开完整 mach 消息循环阶段机。不支持 observer 自定义 context `equal`/`hash`/`copyDescription` 用于集合行为（保存并在 `GetContext` 拷回，但不按 observer 相等性合并）。
5. **Timer 其他可选接口未绑**：`CFRunLoopTimerGetTolerance`/`SetTolerance` 未实现；非 0 `flags` 不启用特殊语义（如服务唤醒/重复对齐标志仅忽略）；`CFRunLoopTimerDoesRepeat` 仅以 `interval > 0` 判断；非重复 timer 触发后会被自动 `Invalidate`（`IsValid` 变 false、`GetContext` 仍返回保存的 context 结构）。
6. **通知中心本地限制**：`observer` 不 retain（调用者负责 token 生命周期，移除匹配按指针相等）；注册 `object` 过滤用指针地址相等（非 `CFEqual`）；`deliverImmediately` 参数在本地中心不改变同步立即投递行为；移除观察者产生的 tombstone 条目保留在内存中直到 center 析构（本地单例进程生命周期内不析构，因此内存占用与历史累计注册次数成正比、无回调泄漏，LSan 视单例可达不构成泄漏）。若极大量重复注册/移除（百万级）长期运行，tombstone 常驻是本最小实现的已知取舍。
7. **Source `cancel` 调用次数与并发 `perform` 边界**：`AddSource` 同一 `(source, mode)` 去重；`SourceInvalidate` 对每个仍关联的 `(loop, mode)` 调一次 `cancel` 并释放 context info 一次。若另一线程已先从 `SourceInvalidate` 完成（`valid=false`、`signaled=false`、槽位已移除），则之后运行 loop 不会再启动该源的回调；若 loop 线程已在锁内抢先取走信号（清除 `signaled` 并持有 source 强引用与 ctxbox `uses`）开始处理，则这次已开始的 `perform` 会执行完（其 `info` 在回调期间由 `uses` 计数保护不被释放），完成后释放 `info`，之后再无新回调。

---

## 8. Word（D5 `Word.json`）CF 强导入命中统计

数据来源（只读历史元数据）：`logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports` 数组，安装名 `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation`，筛选 `not weak`（强导入）。

- `_CFRunLoop*` 强导入共 **27** 个，本模块绑定并行为测试 **27/27 全部命中**：
  - 含 `_CFRunLoopAddObserver` 与 `_CFRunLoopObserverCreateWithHandler`（这两个均在本模块绑定列表中）；
  - 其余 25 个：`AddSource`, `AddTimer`, `ContainsSource`, `CopyCurrentMode`, `GetCurrent`, `GetMain`, `IsWaiting`, `PerformBlock`, `RemoveSource`, `RemoveTimer`, `Run`, `RunInMode`, `SourceCreate`, `SourceInvalidate`, `SourceIsValid`, `SourceSignal`, `Stop`, `TimerCreate`, `TimerCreateWithHandler`, `TimerDoesRepeat`, `TimerGetContext`, `TimerInvalidate`, `TimerIsValid`, `TimerSetNextFireDate`, `WakeUp`（均带 `_CFRunLoop` 前缀）。
- `_CFNotificationCenter*` 强导入共 **6** 个，本模块命中 **5/6**：`AddObserver`, `GetLocalCenter`, `PostNotification`, `RemoveEveryObserver`, `RemoveObserver`；唯一未命中 `_CFNotificationCenterGetDistributedCenter`（按任务书要求明确不绑分布式中心）。
- **前缀 `_CFRunLoop*` + `_CFNotificationCenter*` 的 Word 强导入命中数 K = 32（分母 33，命中率 32/33）**，唯一缺口是故意不实现的分布式通知中心。
- 若把数据常量强导入也计入 Word 的 RunLoop/NotificationCenter 相关强导入：`_kCFRunLoopDefaultMode` 也是 Word 强导入且已被本模块绑定并测试，因此 Word CoreFoundation 强导入命中总数为 **33**（`CFRunLoop`/`CFNotificationCenter` 相关强导入含数据常量的总分母为 **35**，另外 2 个未命中为 `_CFNotificationCenterGetDistributedCenter` 和 `_kCFRunLoopCommonModes`）。
- 当前仓库基线 `bindings.cpp` 与现有 `macho-run --exports` 原先对以上 `_CFRunLoop*`/`_CFNotificationCenter*` 强导入绑定数为 **0**，因此这 32 个（含数据常量则 33 个）全部是新增有效命中，无重复占位。

---

## 9. 精确合入片段（供主集成者合入）

### 9.1 `compat/Makefile` 合入片段

完整片段也已写入 `tests/compat/cfrunloop/Makefile-snippet.txt`（recipe 行使用真实 Tab）：

```make
OBJS += $(OUT)/cf_runloop_min.o

$(OUT)/cf_runloop_min.o: cf_runloop_min.cpp cf_runloop_min.h | $(OUT)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(WARN) $(LLVM_CXXFLAGS) -fexceptions -pthread -MMD -MP -c $< -o $@
```

（`macho-run` 链接规则末尾已有 `-pthread`，链接 `blocks_runtime/runtime.o`、`data.o` 提供 `_Block_copy`/`_Block_release`，无需改链接库列表。）

### 9.2 `compat/bindings.cpp` 合入片段

1. 文件顶部 include 区加一行：
   `#include "cf_runloop_min.h"`
2. 将 `tests/compat/cfrunloop/bindings.txt` 的全部 54 行逐字粘贴进 `const Binding bindings[] = { ... };` 内。`bindings.txt` 每行均为 `BIND("完整安装名", "_MachO符号名", &C函数或变量)` 格式，安装名全字符串：
   - 安装名统一为 `"/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation"`；
   - 含数据常量行 `BIND("/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation", "_kCFRunLoopDefaultMode", &kCFRunLoopDefaultMode),`；
   - 无 `BIND` 指向未实现符号，与现有 `bindings` 数组 0 重叠（已用 `--exports` 和基线导出集合验证）。
3. 根 `tests/compat/CoreFoundation.tbd` 合入时，把 `bindings.txt` 中 54 个 `_` 前缀符号并入 `symbols:` 去重即可（本任务未修改根 `.tbd`）。

### 9.3 合入后复验命令

```bash
bash tests/compat/cfrunloop/run.sh                 # 默认使用 build/compat/macho-run，预期 SUMMARY cfrunloop passed=8 failed=0
bash tests/compat/cfrunloop/run_host_asan.sh       # 预期 PASS cfrunloop_host_asan 与 PASS cfrunloop_host_tsan
```

（注意默认 `run.sh` 指向 `build/compat/macho-run`，只有主集成者把模块正式合入官方 runner 后才能用默认路径跑出上述 PASS；当前已用两套私有 runner 全量验证通过。）
