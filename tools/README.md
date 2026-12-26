# tools/ 工具集说明

本目录包含 MSOffice4Linux 的静态依赖分析、运行时裁剪、崩溃符号化、桌面启动与 X11 辅助脚本。

## 工具一览

| 工具 | 用途 | 常用命令 |
|---|---|---|
| `macho_scan.py` | 纯标准库 Mach-O 静态依赖、导入/导出符号与闭包分析（schema v2） | `python3 tools/macho_scan.py "<App>.app" --arch x86_64 --darling-root opt/darling-m2/libexec/darling --json out.json --tsv out.tsv --tsv-libraries libs.tsv` |
| `prune_runtime.py` | 审计并基于 Btrfs reflink 生成精简运行层 `opt/darling-slim` | `python3 tools/prune_runtime.py --source opt/darling-m2 --output opt/darling-slim --runtime-log logs/m6/word-webview-crash.log --scan-tsv logs/m5/full/20-scan-word-libs.tsv --manifest logs/slim-manifest.json`（加 `--apply` 实际执行） |
| `run_office_desktop.sh` | 在宿主 KDE Plasma（X11/XWayland）桌面启动 Word/Excel/PowerPoint，透传 DISPLAY/locale/XIM | `tools/run_office_desktop.sh word [--slim] [--prefix dprefix-m7] [--dry-run] [-- <doc>]` |
| `m3_symbolize.py` | 离线符号化 `libm3crash.dylib` 产出的 guest 崩溃报告（DWARF + Office 基址偏移） | `python3 tools/m3_symbolize.py logs/crash.log` |
| `m1_analyze.py` | 汇总三应用 `macho_scan` JSON 与 Darling 符号目录，输出 `reports/m1/M1-*.tsv` | `python3 tools/m1_analyze.py` |
| `m2_diff.py` | 对比 M1 基线与当前 `macho_scan` 报告，刷新 `reports/m2/M2-SYMBOL-DIFF.tsv` | `python3 tools/m2_diff.py --m1-dir logs/m1 --m2-dir logs/m5/full --tsv reports/m2/M2-SYMBOL-DIFF.tsv` |
| `m2_jsc_verify.py` | 校验已安装 `JavaScriptCore.framework` 导出符号完整性 | `python3 tools/m2_jsc_verify.py --root opt/darling-m2/libexec/darling --json logs/jsc-verify.json` |
| `darling_symbol_catalog.py` | 构建 Darling stub 框架与 abort-on-call 符号清单 | `python3 tools/darling_symbol_catalog.py --darling-src upstream/darling --installed-root opt/darling-m2/libexec/darling` |
| `framework_inventory.py` | 清点目标 macOS 框架在 Darling 中的架构、导出计数与头文件 | `python3 tools/framework_inventory.py --darling-root opt/darling-m2/libexec/darling` |
| `x11_list_windows.py` | 轻量枚举 X11 顶层窗口 ID、几何尺寸与标题（无 `xwininfo`/`xdotool` 依赖） | `python3 tools/x11_list_windows.py :98` |
| `x11_click.py` | 通过 XTEST 向指定 X11 坐标发送鼠标左键点击（用于自动化 UI 冒烟） | `python3 tools/x11_click.py :98 640 670` |

---

## `macho_scan.py` 详解 — Mach-O 静态依赖分析工具

纯 Python 3 标准库实现（无第三方依赖），直接解析 Mach-O 元数据（header、load commands、
symbol table、dyld export trie、chained fixups imports、Objective-C classlist），不反汇编代码。

> M1 起 schema 升级为 `darlingoffice.macho_scan/2`，新增特性见文末“M1 增强”。

## 用法

```sh
python3 tools/macho_scan.py <APP_OR_MACHO> \
    [--arch all|x86_64|arm64|i386|...] [--arch-list x86_64,arm64] \
    [--darling-root <installed Darling tree>] \
    [--json report.json] [--tsv report.tsv] [--tsv-libraries libs.tsv] \
    [--pretty] [--quiet]
```

- `<APP_OR_MACHO>`：`.app` 目录、任意目录或单个 Mach-O 文件。目录会递归扫描，跳过符号链接。
- `--arch`：默认 `all`（扫描所有 slice）；`x86_64` 等则只扫描匹配架构的 slice。
- `--darling-root`：Darling 安装树（包含 `System/Library/Frameworks/...`、`usr/lib/...`）。
  默认依次查找：`PATH` 上 `darling` 启动器对应的 `<prefix>/libexec/darling`、
  `/opt/darling/libexec/darling`、`<repo>/opt/darling/libexec/darling`。
- `--json`：输出完整 JSON。
- `--tsv`：输出明细 TSV（`file` / `dylib` / `import` / `export` / `library` / `missing` 行）。
- `--tsv-libraries`：输出库级汇总 TSV（每个库一行）。

## 解析内容

对每个 Mach-O slice：

1. **架构**：cputype/cpusubtype → `i386` / `x86_64` / `x86_64h` / `arm64` / `arm64e` /
   `armv7` / `ppc` 等；支持 thin 与 fat（`FAT_MAGIC`、`FAT_MAGIC_64`）。
2. **最低系统版本**：`LC_BUILD_VERSION`（platform、minos、sdk）或
   `LC_VERSION_MIN_MACOSX/IPHONEOS/TVOS/WATCHOS`；输出 `platform`、`min_os`、`sdk`。
3. **动态库依赖**（按 load command 顺序记录 ordinal）：
   - `LC_LOAD_DYLIB` → `strong`
   - `LC_LOAD_WEAK_DYLIB` → `weak`
   - `LC_REEXPORT_DYLIB` → `reexport`
   - `LC_LAZY_LOAD_DYLIB` → `lazy`
   - `LC_LOAD_UPWARD_DYLIB` → `upward`
   - 另有 `LC_ID_DYLIB`（`install_name`）和 `LC_RPATH`（`rpaths`）。
4. **未定义（导入）符号**：来自 `LC_SYMTAB` 的 `N_UNDF|N_EXT` 条目：
   - `N_WEAK_REF (0x40)` → `weak`（弱引用）；否则 `strong`（强引用）。
   - `n_desc` 高 8 位为 library ordinal，解析为具体 dylib 路径；
     特殊值：`0` → `@unbound`，`0xfe` → `@dynamic_lookup`，`0xff` → `@executable`。
5. **导出符号**：优先解析 dyld export trie（`LC_DYLD_INFO_ONLY` / `LC_DYLD_EXPORTS_TRIE`），
   否则回退到 `LC_SYMTAB` 的已定义外部符号。区分：
   - `regular` / `thread_local` / `absolute`
   - `weak_definition`（`EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION`）
   - `reexport`（`EXPORT_SYMBOL_FLAGS_REEXPORT`，附带 `reexport_library` / `reexport_name`）
6. **对照 Darling 导出符号**：
   - 对 `/System/...`、`/usr/lib/...` 系统库，在 Darling 安装树中按 install name 定位文件，
     解析其对应架构 slice 的导出符号，并**递归跟随 `LC_REEXPORT_DYLIB` 与 trie 重导出**
     （记录 `origin` 与 `via` 链）。
   - 库缺失 → `library_missing`；库存在但缺符号 → `symbol_missing`；找到 → `ok`。
   - 库内依赖（`@rpath` / `@loader_path` / `@executable_path`）与扫描到的
     `LC_ID_DYLIB` 匹配，对照其自身导出符号，标记为 `bundle`。
   - 每个缺失符号区分**强引用**（任一 importer 为强引用）与**弱引用**（全部 importer 为弱引用）。
   - 同一符号在不同架构上的缺失按架构记录（`archs` 字段）。

## JSON 结构（schema `darlingoffice.macho_scan/1`）

```
{
  "schema": "darlingoffice.macho_scan/1",
  "tool": "macho_scan.py", "tool_version": "1.0.0",
  "generated_at": "...",
  "target": "<absolute path>",
  "arch_filter": ["all"],
  "darling_root": "<path>",
  "summary": {
    "files_scanned": N, "macho_slices": N,
    "architectures": {"x86_64": N, ...},
    "libraries_total": N, "libraries_present": N, "libraries_missing": N,
    "libraries_incomplete": N, "libraries_ok": N,
    "libraries_bundle": N, "libraries_bundle_unknown": N,
    "imports_total": N, "imports_satisfied": N,
    "imports_missing_strong": N, "imports_missing_weak": N, "imports_unknown": N,
    "errors": N
  },
  "files": [
    {
      "path": "...", "relative_path": "...",
      "arch": "x86_64", "cputype": 16777223, "cpusubtype": 3,
      "filetype": 2, "filetype_name": "MH_EXECUTE",
      "bits": 64, "endianness": "little", "flags": ...,
      "install_name": "...", "platform": "macOS",
      "min_os": "10.15.0", "sdk": "10.15.0",
      "dylibs": [{"install_name": "...", "load_type": "strong", "ordinal": 1}],
      "rpaths": ["..."],
      "imports": [{"symbol": "_foo", "weak": false, "ref_kind": "strong",
                    "ordinal": 1, "library": "/usr/lib/libfoo.dylib",
                    "status": "ok|symbol_missing|library_missing|bundle_unknown",
                    "darling_origin": "...", "darling_via": ["..."]}],
      "exports": [{"symbol": "_bar", "kind": "regular|weak_definition|reexport",
                    "weak_def": false,
                    "reexport_library": "...", "reexport_name": "..."}],
      "has_export_trie": true, "error": null
    }
  ],
  "libraries": [
    {
      "install_name": "/usr/lib/libfoo.dylib",
      "category": "system|bundle_or_other|special",
      "load_types": ["strong", "weak", "reexport", ...],
      "users": ["Contents/MacOS/App"],
      "imports_total": N, "satisfied": N,
      "missing_strong": [{"symbol": "_x", "users": ["..."], "archs": ["x86_64"]}],
      "missing_weak":   [{"symbol": "_y", "users": ["..."], "archs": ["x86_64"]}],
      "status": "ok|incomplete|missing|arch_missing|bundle|bundle_unknown|special",
      "present": true, "darling_path": "...",
      "darling_arch_available": {"x86_64": true},
      "export_origins": ["..."],
      "bundle_path": "..."
    }
  ],
  "errors": [{"path": "...", "arch": "...", "error": "..."}]
}
```

## TSV 列

明细 TSV（`--tsv`）列固定为：

```
record  file  arch  library  symbol  kind  status  detail
```

- `record=file`：`kind` 为文件类型（`MH_EXECUTE` 等），`detail` 含 min_os/sdk/platform/bits/cputype。
- `record=dylib`：`library` 为依赖路径，`kind` 为 `strong/weak/reexport/lazy/upward`。
- `record=import`：`kind` 为 `strong/weak`，`status` 为 `ok/symbol_missing/library_missing/bundle_unknown`。
- `record=export`：`kind` 为 `regular/weak_definition/reexport`。
- `record=library`：库级汇总（`kind` 为 category，`status` 为库状态）。
- `record=missing`：缺失符号行（`kind` 为 `strong/weak`）。

库级 TSV（`--tsv-libraries`）列：`library category status present load_types users imports_total satisfied missing_strong missing_weak darling_path export_origins`。

## 验证

`tests/test_macho_scan.sh` 用宿主 clang + `ld64.lld` 生成合成 Mach-O（普通 dylib、
`LC_REEXPORT_DYLIB`、弱引用、缺失库/缺失符号、假 Darling 根目录），断言 JSON/TSV 输出。
真实 `.app` 验证在 M0 构建安装后对 Darling 自带的 TextEdit.app / Finder.app 进行（见
`reports/m0/COMPATIBILITY.md` 与 `logs/`）。


## M1 增强（schema `darlingoffice.macho_scan/2`）

在 M0 能力基础上新增/验证：

- **加载路径解析**：`@rpath`、`@loader_path`、`@executable_path`、`LC_RPATH`（含 `@loader_path`/`@executable_path`
  展开），沿加载链继承 rpath（图像自身 rpath → 父加载链 rpath），用真实路径（realpath）解析符号链接；
  未解析依赖记录在 `files[].unresolved_dependencies` 与顶层 `unresolved_dependencies`，不会静默丢弃。
- **依赖闭包**：`Info.plist`（`CFBundleIdentifier`/`CFBundleExecutable`/`LSMinimumSystemVersion` 等）解析为
  `bundle`/`bundles`；从主可执行文件计算 `dependency_closure.direct` / `recursive`；按加载链标记
  `files[].role`（`main_executable` / `reachable_from_main` / `nested_app_*` / `plugin_or_bundle_unreachable` /
  `bundled_dylib_unreachable` 等）与 `reachable_from_main`。
- **Chained fixups**：解析 `LC_DYLD_CHAINED_FIXUPS`（`dyld_chained_fixups_header` + imports formats 1/2/3 + zlib symbols），
  与 `LC_SYMTAB` 导入合并（ordinal/weak 以 chained fixups 为准），输出 `files[].chained_fixups` 与 `has_chained_fixups`。
- **Two-level / flat namespace**：输出 `two_level`、每个导入的 `namespace`（`two_level`/`flat`/`object`）及
  `ordinal_valid`；无效 ordinal 记录到 `errors`。
- **ObjC class/metaclass**：对 `_OBJC_CLASS_$_*` / `_OBJC_METACLASS_$_*` / `_OBJC_IVAR_$_*` / `_OBJC_PROTOCOL_$_*` /
  `_OBJC_CATEGORY_*` 分类；解析 `__objc_classlist`/`__objc_nlclslist`（class_ro_t 名称、superclass、metaclass），
  chained fixups 下的 classlist 不解码并明确记录 `unsupported`，绝不猜测为零。
- **解析失败标注**：每个 slice 有 `parse_status`（`ok`/`partial`/`error`）、`errors`、`unsupported`；
  summary 增加 `parse_failures`、`files_with_parse_errors`、`unsupported_features`、
  `libraries_parse_error`、`libraries_arch_missing`、`imports_parse_errors`、`imports_arch_missing`、
  `imports_bundle_unresolved`；解析失败不会被统计成“0 缺失”。
- **符号状态**：库状态 `missing`/`incomplete`/`arch_missing`/`parse_error`/`ok`/`bundle_unresolved`，
  缺失项带 `reason`（`library_missing`/`symbol_missing`/`arch_missing`/`parse_error`/`bundle_unresolved` 等）；
  TSV 增加 `rpath`/`unresolved_dep` 行与 `reason` detail。
- 测试：`tests/test_macho_scan.sh`（M0 回归）与 `tests/test_macho_scan_m1.sh`（M1 新特性：rpath/loader/executable、
  继承、闭包、chained fixups、weak import、two-level、ObjC、fat x86_64 slice、解析失败计数）。
