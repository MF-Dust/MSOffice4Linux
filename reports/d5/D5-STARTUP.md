# D5｜不用 Darling 启动 Office 还缺什么？

**三款主程序首先都会被 D4 的弱定义检查拒绝。** 这是从 Mach-O 头和 [`Image::parse`](../../compat/macho_run.cpp) 的检查顺序推导的，不是启动日志。Word 还声明了终止器，Excel 和 PowerPoint 有线程局部存储。即使实现这几项，三者仍需要版本化 Framework、循环依赖处理和大量系统接口。仅增加若干 CoreFoundation 绑定不能让它们进入 `main`。

分析对象：本地 Word、Excel、PowerPoint **16.16.27**，x86_64。只读包内元数据，未执行应用、初始化器或 Darling。基准为当前工作区 D4 的 `macho-run --exports`，423 行，SHA-256 `bee192994c6ea5710dcd28cd1b3d9c2e4436652e5eac74f4769c1b26c6eec3fe`。下表不代表 macOS 或 Darling 的兼容性。

## 一、先看 Word 的加载路径

1. `Contents/Info.plist` 指向 `Contents/MacOS/Microsoft Word`。它是薄的双层命名空间 PIE，有 `LC_MAIN`，但头部 `0x218085` 含 `MH_WEAK_DEFINES`。D4 在遍历加载命令前就拒绝该位；其 `weak_bind_size` 也不为零。弱定义合并与“缺失弱导入可以置空”是不同机制。
2. 主程序直接声明 27 个系统库和 42 个包内框架。首个系统库是 `/usr/lib/libz.1.dylib`，D4 没有提供；接着是 `/usr/lib/libsqlite3.dylib`。首个包内库 `@rpath/COMBase.framework/Versions/A/COMBase` 能从包内定位，但不符合 [D4 的单文件名 `.dylib` 规则](../../compat/macho_path.cpp)。**能找到文件不等于能加载。**
3. `OPF` 和 `OfficeAddressBook` 都引用 `@rpath/OPF.framework/Resources/OPF_Common.dylib`。`Resources → Versions/Current/Resources`，`Versions/Current → A`。静态清单把两条边归到同一个已扫描文件，不误报缺库。D4 仍不接受这类路径或软链接。
4. 主程序之外，强依赖路径可达 **65** 个包内库，已经超过 D4 的 64 库限制。计入现存的弱依赖 `MsgrLibClient` 后为 **66** 个。检查了设备号和 inode，没有把同一硬链接文件重复计数。总映射估计仅 207.33 MiB，不触及 1 GiB 限制。
5. 三款应用均发现相同的 4 条 DFS 回边：`rpcrt4 → COMBase`、`OLE → COMBase`、`OLEAutomation → OLE` 和 `OLEAutomation → COMBase`。这是回边数，不是互不相交的环数。D4 会拒绝环，不能简单删除检测后继续按原后序执行构造函数。

## 二、从主程序出发，而不是把整个包当作启动依赖

| x86_64 静态范围 | Word | Excel | PowerPoint |
|---|---:|---:|---:|
| 全包映像 | 201 | 177 | 178 |
| 主程序直接声明：包内 / 系统 | 42 / 27 | 45 / 24 | 45 / 26 |
| 仅沿非弱、非 lazy 边可达的映像，含主程序 | 66 | 58 | 59 |
| 启动候选映像，含主程序和可定位的弱库 | 67 | 58 | 60 |
| 未纳入启动候选的映像 | 134 | 119 | 118 |
| 未解析包内强 / 弱引用边 | 0 / 0 | 0 / 1 | 0 / 0 |
| 声明的系统库：强路径 / 仅弱路径 | 44 / 1 | 44 / 1 | 44 / 1 |
| 按 4 KiB 页估算映射，MiB | 207.33 | 237.84 | 186.02 |

`mso99` 弱加载 `MsgrLibClient`。Excel 包内没有解析到它，不能算作必需库缺失；Word 和 PowerPoint 有这个库。三者对 Metal 都只有弱加载。**D4 仍会拒绝未知绝对安装名和不支持的框架路径**，不能把所有弱加载都理解为“当前运行器可跳过”。

### 加载器与运行时特性

下表除注明外按候选映像计数，一份映像可能出现在多行，不可相加。

| 特性 | Word | Excel | PowerPoint |
|---|---:|---:|---:|
| 主程序 flags | `0x218085` | `0xa18085` | `0xa18085` |
| 主程序弱绑定流字节 | 28,856 | 12,112 | 12,744 |
| 主程序初始化槽 / 终止槽 | 3,647 / 1 | 6,683 / 0 | 64,956 / 0 |
| 全部候选初始化槽 / 终止槽 | 41,451 / 10 | 44,309 / 6 | 102,586 / 6 |
| `MH_WEAK_DEFINES` / 非空弱绑定流 | 28 / 62 | 25 / 54 | 25 / 55 |
| D4 不接受的导出标志（仅 dylib） | 31 | 27 | 27 |
| 其中含重导出项 | 8 | 7 | 7 |
| 超出 D4 规则的 `LC_RPATH` | 58 | 49 | 51 |
| TLS / 终止器 | 11 / 8 | 12 / 4 | 12 / 4 |
| 有 `__objc_*` 节 | 60 | 54 | 56 |
| `LC_DYLD_CHAINED_FIXUPS` | 0 | 0 | 0 |

槽数不等于独立函数数，也不说明已验证地址或调用约定。三份主程序由 REA `inspect-native-initializers` 独立核对：分别检查了 3,648、6,683、64,956 个条目，均与上述初始化加终止槽总数一致。只返回前两个条目的细节。Evidence ID（按上表列序）：

- Word：`ev_add824d0abc384b19c4e2439cf8eeeabc06baf80dcb103fbd210c69d7a891e4d`
- Excel：`ev_c59ac4888fad9e926347d328f1f3e721844db7d0236dbf0f1ff12c52a26ec078`
- PowerPoint：`ev_a893e856410691efa34edecc85adc0615124efb36124022da88323ac407e55b9`

## 三、系统接口缺口

按完整安装名与符号名二元组去重。同一范围内强引用优先。**下表只比较系统导入，不把包内符号混入分母。** 命中 D4 导出表不代表行为正确；未命中也不证明启动时一定会执行该函数。D4 会预绑定普通及延迟导入，但这里的导入来源是静态符号表和可解析的链式修复元数据，并非完整重放 dyld 绑定流。

| 系统导入：已绑定强 / 全部强 | Word | Excel | PowerPoint |
|---|---:|---:|---:|
| 仅主程序 | 177 / 954 | 171 / 1,101 | 173 / 1,136 |
| 仅强路径可达映像 | 382 / 3,944 | 373 / 3,607 | 373 / 3,723 |
| **启动候选** | **382 / 3,957** | **373 / 3,607** | **373 / 3,738** |
| 全包（含插件和辅助程序） | 389 / 4,188 | 387 / 4,070 | 388 / 4,277 |
| **候选中未绑定强导入** | **3,575** | **3,234** | **3,365** |
| 其中：整库无绑定 / 已有库仍缺接口 | 2,440 / 1,135 | 2,159 / 1,075 | 2,280 / 1,085 |
| 候选中已绑定弱 / 仅弱导入 | 0 / 71 | 0 / 70 | 0 / 77 |

三款应用各声明 45 个系统库，D4 各只提供 4 个安装名；余下 41 个中 40 个有强加载路径。三者共同未绑定的强导入有 **3,143** 对。完整 [48 个系统安装名清单（TSV）](D5-SYSTEM-LIBRARIES.tsv) 按应用列出加载类型及强弱统计。`-` 表示该应用未声明，`0` 表示声明了但对应计数为零。即使没有直接符号引用，`LC_LOAD_DYLIB` 也可能要求库存在，例如 Cocoa。

| 启动候选：已绑定强 / 全部强 | Word | Excel | PowerPoint |
|---|---:|---:|---:|
| libSystem.B.dylib | 22 / 625 | 23 / 613 | 22 / 594 |
| CoreFoundation | 156 / 596 | 147 / 544 | 147 / 544 |
| CoreGraphics | 197 / 286 | 196 / 281 | 197 / 310 |
| Accelerate | 7 / 10 | 7 / 10 | 7 / 10 |
| libc++.1.dylib | 0 / 406 | 0 / 404 | 0 / 401 |
| libobjc.A.dylib | 0 / 93 | 0 / 94 | 0 / 93 |
| Foundation | 0 / 189 | 0 / 185 | 0 / 183 |
| AppKit | 0 / 485 | 0 / 463 | 0 / 495 |

共同缺口包含 `___cxa_atexit`、`___cxa_throw`、`_pthread_key_create`、`_dispatch_once`、`_dlopen`、`_objc_msgSend`、`_objc_retain`、`_objc_autoreleasePoolPush`、`_NSLog`、`_NSApplicationMain` 和 `_NSApp`。还需验证数据符号、对象布局、消息发送、异常和生命周期的实际语义，不能用统一返回零的桩替代。

## 四、建议顺序与可验证的下一步

1. **P0，D6 候选：弱定义与弱绑定。** 先用自建薄 Mach-O 覆盖主程序、两个框架替身和同名强弱定义，验证按规则选择的函数和数据地址一致、初始化前完成修复。保留缺失强导入失败、普通弱引用置空、未知导出标志拒绝。不要只删 `MH_WEAK_DEFINES` 检查。
2. **P0，依赖图。** 用自建 `Versions/A` 框架、包内别名、继承搜索路径与循环依赖验证定位、身份、重导出和初始化顺序。保持包外路径拒绝，重新评估库数预算而非取消上限。Word 的 65 个强路径库是明确的边界用例。
3. **P0，生命周期与基础 ABI。** 终止器、线程存储、C++ 异常和析构、libSystem 线程与调度接口需要独立行为测试，之后才考虑真实初始化器。链式修复不在本次候选集中，暂不作为第一项。
4. **P1，Objective-C → Foundation → AppKit。** 先验证类注册、消息发送和引用计数，再用最小自建应用验证事件循环和窗口。并行规划其他强依赖库及已提供库的缺口；P1 表示开发次序，不表示可以缺库启动。真实应用运行仍需另行确定隔离方案并获得授权。

## 五、复现与边界

仓库根目录下，先生成可信宿主运行器的导出快照。扫描器只读快照和指定包，不调用运行器、不搜索 Darling。把 JSON 保存在本地忽略目录，不提交应用包或逐符号清单。

```bash
set -eu
make -C compat
mkdir -p logs
out=$(mktemp -d logs/loader-d5-XXXXXXXX)
build/compat/macho-run --exports > "$out/exports.tsv"
for app in Word Excel PowerPoint; do
    python3 -B tools/compat_startup.py --exports "$out/exports.tsv" \
        "samples/office2016/installed/Applications/Microsoft $app.app" > "$out/$app.json"
    python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["summary"])' "$out/$app.json"
done
```

`images` 记录包内相对路径、强路径可达性和特性；`edges` 按引用方和 ordinal 记录安装名、加载类型、目标与问题。`edge_issues` 按边计数，不是缺库数。`excluded` 仅表示未从入口静态到达。`system_libraries` 为按安装名汇总，`system_imports` 是逐符号明细。解析错误返回非零；发现不支持项本身不属于扫描错误。

实现按声明顺序深度优先展开路径，首次访问决定继承搜索路径；只解析扫描清单内的相对链接，不通过同名库、安装名或宿主路径兜底。可定位的弱库纳入候选，不追 `LC_LAZY_LOAD_DYLIB`；强路径集合从已解析的图再筛选。按路径而非 inode 去重，映射估计不含系统库、堆栈或其他运行时分配。只检查已列出的格式特性，不验证所有重定位、包内符号绑定、动态加载、初始化器副作用、资源、授权服务或 GUI 行为。**没有发现阻塞项也不能据此判定可运行。**
