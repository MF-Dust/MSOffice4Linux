# D11 阶段验收记录（pthread、同步、Blocks 与最小调度队列）

**状态：`通过`（范围限定为下述自建来宾与宿主模块验收项；未支持的 pthread/libdispatch 高级特性显式不绑定，不视为已支持）。**

## 1. 交付与实测结果
- 模块：`compat/threading.h`、`compat/threading.cpp`（64 个 `wrap_*` 函数）；`compat/blocks_runtime/`（自本地 `upstream/darling/src/external/compiler-rt/lib/BlocksRuntime/` 复制的 MIT 许可证源文件 + Linux `config.h`、`LICENSE.txt` 与 `README.md` 来源说明，**不含 Darling 运行库依赖**）。
- 绑定：`libSystem.B.dylib` 新增 **70 条** `BIND`（pthread 原语、TSD、`__cxa_thread_atexit`/`_tlv_atexit`、Blocks `__Block_*`/`__NSConcrete*Block`、最小 dispatch 队列/信号量函数）。与既有绑定合并后 `--exports` 无重复。
- 集成后测试：
  - `tests/compat/thread/run.sh` 在同时集成 D9.2 真实 TLS 与 D9.1 生命周期的 GCC 与 Clang runner 上各 **12/12 PASS、skipped=0**（`thread_tls_isolation` 与 `thread_cpp_thread_local_tlv_atexit` 真实执行未跳过）。
  - `tests/compat/thread/run-host-race.sh`：在集成环境中输出 **`PASS thread_host_tsan`**（ThreadSanitizer）与 **`PASS thread_host_asan_ubsan`**（ASan+UBSan+LSan）。
  - 正式全量回归（`tests/test_compat.sh` 已接入 `thread/run.sh`）GCC/Clang 各 **399/399 PASS**、退出码 0（`logs/word-plan-oqDHtUHG/formal-wave1-final/`）。
  - 详细证据与 ABI 常量表见 `reports/d11/d11-notes.md`。

## 2. 对照计划 D11 验收标准

| 验收点 | 结论与证据 |
|---|---|
| 并行 once 仅执行一次 | 通过：side-table `OnceSlot` 状态机（未完成/执行中/完成 + condvar），`init_routine` 锁外执行；16 线程并发 `pthread_once` 断言只执行一次 |
| 不同线程 TLS 不串值；与 D9.2 联测初始化及清理 | 通过：来宾 worker 线程上 `__thread` 初值/bss/64B 对齐/退出后新线程恢复初值；C++ `thread_local` 动态构造 + `_tlv_atexit` 在线程退出时析构各一次（`thread_cpp_thread_local_tlv_atexit`） |
| 线程创建、join、线程特定数据、互斥量、条件变量 | 通过：`pthread_create/join/detach/pthread_exit`（指针返回值精确回收）、TSD 析构在普通返回与 `pthread_exit` 时均执行；Darwin 互斥量/条件变量 64B 等布局不直接暴露宿主结构而用 side-table；支持递归/错误检查锁、条件变量 signal/broadcast/timedwait（`ETIMEDOUT` 映射为 Darwin 值 60 而非 Linux 110）；重复建销多轮线程后活跃对象计数为 0 |
| Blocks 复制、释放和捕获对象生命周期 | 通过：使用 compiler-rt MIT `BlocksRuntime` 原生 ABI 实现 `_Block_copy`/`_Block_release`/`_Block_object_assign`/`_Block_object_dispose` 与 `_NSConcrete*Block` 符号；覆盖栈 block 拷贝到堆跨返回存活、`__block` 变量共享、嵌套 block 捕获 retain、全局 block copy 语义、多线程并发 copy/release 引用计数原子性 |
| 同步/异步派发、主线程亲和性、串行队列顺序、取消与退出 | 通过（窄范围自建队列）：串行队列 100 任务严格有序、并发队列多任务完成、`dispatch_sync` 同步等待结果；主队列任务经 `dispatch_main` 在 `pthread_main_np()==1` 的主线程执行（验证后 `exit(0)` 退出码 0 实测）；`dispatch_suspend`/`dispatch_resume` 提供确定性暂停/恢复语义；队列释放后无后台任务继续访问已释放对象 |
| 回调不持锁调用；死锁或退出后仍有任务运行均失败 | 通过：锁纪律经 TSan 零告警及多线程压力验证，测试全部带有限超时，无固定 sleep 判完成；死锁即触发外层 `timeout` 失败 |

## 3. 预期变更交叉记录
本模块实现了 `__cxa_thread_atexit`（Mach-O `___cxa_thread_atexit`）与 `_tlv_atexit`（Mach-O `__tlv_atexit`），使 D9.2 `tests/compat/tls/run.sh` 中原本预期“这两个符号未绑定”的 3 项断言不再适用。主集成者已按方案 10.1 更新这 3 项（改为正例执行与 `--exports` 包含断言，并补一个仍未实现强导入符号的 126 拒绝反例），变更理由与新旧用例名完整记录在 `reports/d9/D9-ACCEPTANCE.md` 第 3 节。

## 4. 明确不支持 / 已知边界（未绑定假成功桩）
- `pthread_cancel` 强制取消执行中来宾代码**不绑定**（避免强制展开穿越未验证来宾帧）；`dispatch_source_*` 事件源不绑定（负例测试断言含这些强导入的来宾在加载期以 126 `missing import` 拒绝）。
- 最小队列语义边界：`dispatch_queue_create` 非 `NULL` attr 返回 `NULL`；`dispatch_get_global_queue` 使用固定大小线程池共享 FIFO；`dispatch_semaphore_wait` 对非 `0` 非 `FOREVER` 参数按**相对纳秒**超时解释（非上游绝对 `dispatch_time_t`，已在 `d11-notes.md` 标明）；未实现 `dispatch_group`、`dispatch_barrier_*`、完整 libdispatch（libdispatch 深度依赖 kqueue、Mach 端口与平台私有线程钩子，不在本轮薄适配范围）。
- `pthread_exit` 实现使用非局部跳转（`_setjmp`/`_longjmp`）回到线程入口清理路径：不展开来宾 C++ 局部自动对象析构（C++ 析构展开属 D12 未支持边界）；不保存/恢复信号屏蔽字（来宾调用 `pthread_exit` 不改屏蔽字）。
- `GuestThread` 句柄结构字节在全局注册表中保留到进程退出（不复用地址以消除陈旧 `pthread_t` 的 UAF/ABA），活跃对象数在线程全部 join/退出后严格为 0。
- `pthread_rwlock_init` 非 `NULL` attr 按默认私有读写锁处理；锁/`cond` 静态初始化支持 SDK 签名值。
