# DarlingOffice

在 Linux 上基于 [Darling](https://github.com/darlinghq/darling) 兼容层研究、调试与运行 **Microsoft Office 2016 for Mac（16.16.27，x86_64）** 的隔离实验仓库。

> 项目当前基线：**M9.5**（分支 `m9.5`，Darling 分支 `darlingoffice/m9.5`；前序标签 `m9` / `75dcd46`）。详细阶段报告见 [reports/INDEX.md](reports/INDEX.md)。

## Office 2016 兼容现状（M9.5 激活态）

| 应用 | 启动与主界面渲染 | 文档正文 / 公式 / 中文 | 编辑与保存 XML 校验 |
|---|---|---|---|
| **Microsoft Word** | 激活态全宽蓝色 Ribbon、工具栏、状态栏与圆形窗口按钮正常（无蓝条纹/无模态遮挡），冒烟 ~6.4s | 包内 487 MiB 字体（含 `Deng.ttf`）已加载，中英文与 OMML `x²+y²=r²` 全部锐利清晰 | 插入英文与粘贴中文后 `File -> Save` 原子落盘（`1,130 B → 11,844 B`），`word/document.xml` 完整保留新增内容与公式（偶发 `0x...391` 后台崩溃待 M10） |
| **Microsoft Excel** | 激活态全宽绿色 Ribbon、工具栏、公式栏 **`A1 \| fx 项目`**、完整网格与状态栏正常，冒烟 ~4.3s | 中文表头、`苹果`/`10`、`香蕉`/`25`、`合计`/`35`（`SUM(B2:B3)`）正确显示 | 自动恢复 `NSAlert` 弹窗 `Cancel` 点击未关闭，阻塞本轮自动化保存校验（待 M10） |
| **Microsoft PowerPoint** | 激活态全宽橙色 Ribbon、工具栏、缩略图、主画布、备注栏与 `File` 菜单正常，冒烟 ~6.4s | `DarlingOffice M9.5 中文测试` 与中英文混排清晰锐利；画布点击 `si_addr=0x8` 崩溃已修复 | `/Volumes/SystemRoot/...` 下打开仍为 `(Read-Only)`（`Save` 灰显），待 M10 排查文件锁/权限 |

- **精简运行层**：`opt/darling-slim` 表观体积 **`375.57 MiB`**（1,338 文件 / 1,501 符号链接，较 `opt/darling-m2` 的 `676.04 MiB` 节省 **`300.47 MiB / 44.4%`**；磁盘块占用 `385.07 MiB`），7 个变更组件校验和全部一致。
- **Btrfs 独占空间**：`12.63 GiB`（预算上限 `20 GiB`；详情见 [reports/STORAGE.md](reports/STORAGE.md)）。

## 核心 Darling 补丁汇总

| 里程碑 | 模块 | 修复内容 |
|---|---|---|
| M2 | `CoreFoundation` / `JavaScriptCore` | 构建真实 `JavaScriptCore.framework`；补齐 `CFStreamCreateBoundPair` 与 `CFURL` 符号 |
| M3 | `CoreServices` / `CFNetwork` / `hostcerts` | tagged pointer `NSAtom`、`LaunchServices` schema、`CFHTTPMessage` 与 `cert.pem` 并发原子更新 |
| M4 | `Security` / `Accelerate` / `AppKit` | `login.keychain` 守护进程持久化、`vImage`、追踪区域递归崩溃修复 |
| M4.5 | `objc4` / `Foundation` / `cocotron` | nib `NSColor` UAF 与 `NSGraphicsContext`/`NSCopyObject` 下溢修复 |
| M5 | `CoreFoundation` / `cocotron` | `CFCalendar` 与 `fontconfig` 多线程竞态修复（消除 `MsoReleasePDFObj` 与 `si_addr=0x8`） |
| M6 | `cocotron` / `CFNetwork` / `WebKit` | X11/XIM UTF-8 中文输入修复、构建并接入真实 `WebKit.framework` |
| M7 | `CFNetwork` / `cocotron` | 微软登录页 WebView 白屏/挂起根治（SVG + 异步 XHR 重绘） |
| M8 | `xnu` / `cocotron` | macOS `MADV_DONTNEED` → Linux `MADV_COLD` 消除堆损坏；`NSAccessibility` 方向与单位属性修复 PowerPoint `can't read` |
| M9 | `cocotron` (`Onyx2D`) | `O2Font_freetype.m` 拉丁/中文/数学分层字体回退，阻止 `zh_CN` locale 劫持拉丁标准字族 |
| M9.5 | `cocotron` / `Foundation` / `CoreFoundation` | `ATSApplicationFontsPath`、EWMH 拖动/缩放、右键菜单、退出卡死（`CFStreamCreateBoundPair`）、SSE2 渐变/遮罩与零拷贝图层池、`O2Context_builtin_FT`、`doubleClickInterval=0.5s`、`-[NSEvent context]`、`CATextLayer` 翻转页码、`MacWorkspace` 路径查询等 |

## 目录结构

```text
.
├── README.md                  # 项目总览与快速入口
├── .gitignore                 # 忽略大型构建产物、专有样本与运行前缀
├── reports/
│   ├── INDEX.md               # M0–M9 报告总索引与提交对照表
│   ├── STORAGE.md             # 磁盘瘦身与 Btrfs 空间审计
│   └── m0/ ... m9/            # 各里程碑报告与 TSV 数据（含 m4.5/）
├── tools/
│   ├── README.md              # 工具集总览与 macho_scan.py 详解
│   ├── run_office_desktop.sh  # KDE Plasma 实机桌面启动脚本
│   ├── prune_runtime.py       # opt/darling-slim 裁剪与同步工具
│   ├── macho_scan.py          # Mach-O 静态依赖扫描器
│   ├── m3_symbolize.py        # 崩溃日志离线符号化工具
│   └── ...                    # 辅助分析与 X11 脚本
├── tests/
│   ├── run_tests.sh           # 唯一主测试入口（--fast / --full / --soak）
│   ├── guest/                 # M0–M2 通用 guest 单元测试
│   ├── m3/ ... m9/            # 分里程碑单元测试与诊断复现程序
│   ├── test_macho_scan*.sh    # Mach-O 扫描器自测（--full 调用）
│   ├── legacy/                # 历史里程碑脚本归档（已由 run_tests.sh 取代）
│   └── build/                 # [gitignore] 统一 guest 编译输出目录
├── logs/                      # [gitignore] 截图与日志证据（>1 MiB 使用 zstd 压缩）
├── samples/                   # [gitignore] 合法 Office 2016 样本与测试文档
├── build-m2/                  # [gitignore / 固定路径] 增量构建目录，禁止移动或重命名
├── opt/darling-m2/            # [gitignore / 固定路径] 完整 Darling 安装前缀，禁止移动或重命名
├── opt/darling-slim/          # [gitignore / 固定路径] 精简运行层前缀，禁止移动或重命名
├── dprefix-m7/                # [gitignore] 统一复用的活跃 Darling 运行前缀
├── dprefix-slim/              # [gitignore] 精简运行层测试前缀
└── upstream/darling/          # [gitignore / 固定路径] Darling 源码树，禁止移动或重命名
```

> **安全边界**：切勿移动或重命名 `build-m2`、`opt/darling-m2`、`opt/darling-slim` 或 `upstream/darling`，以免破坏 CMake 绝对路径缓存与增量编译产物；请勿删除 `samples/office2016`。

## KDE Plasma 桌面启动

通过 [tools/run_office_desktop.sh](tools/run_office_desktop.sh) 在宿主 X11/XWayland 桌面启动，自动透传 `DISPLAY`、`XAUTHORITY`、`LANG`、`LC_CTYPE`、`XMODIFIERS`（不修改系统包或全局环境）：

```bash
# 查看将使用的环境变量与命令（不实际启动）
tools/run_office_desktop.sh word --dry-run

# 启动 Word / Excel / PowerPoint（可选 --slim 使用精简运行时）
tools/run_office_desktop.sh word
tools/run_office_desktop.sh excel --slim -- /path/to/file.xlsx
tools/run_office_desktop.sh powerpoint

# 结束当前前缀中的指定应用
tools/run_office_desktop.sh word --kill
```

## 测试运行

统一扁平主入口为 [tests/run_tests.sh](tests/run_tests.sh)：

```bash
tests/run_tests.sh --fast            # 日常回归：编译 + 单热容器运行全部 guest 测试 + 三应用快速冒烟（57/57，~40s）
tests/run_tests.sh --full            # 全量回归：追加 Mach-O 静态扫描、M1/M2 差异与 opt/darling-slim 冒烟（56/56，~181s）
tests/run_tests.sh --soak            # 稳定性压测：Word 10× 打开 .docx + PowerPoint 10× 启动
tests/run_tests.sh --fast --rebuild  # 强制重编全部 guest 测试二进制至 tests/build/
```

## 合规边界

- **禁止**修改 Microsoft Office 二进制文件。
- **禁止**绕过授权、激活或 DRM（测试均止步于合法 `"Sign In to Activate Office"` 界面，不输入真实凭据，不运行任何第三方破解或非官方批量许可工具）。
- **禁止**用内存泄漏、禁用缓存或无语义空实现掩盖崩溃。
- **保持项目隔离**：不安装宿主系统包，不将专有二进制、运行前缀或大体积日志提交至 Git。
