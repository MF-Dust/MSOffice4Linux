# M1-SAMPLE.md — Office 2016 16.16.20101200 样本获取与静态解包

> 阶段：M1 — Office 实体依赖分析与首次启动
> 样本目录：`samples/office2016/`（已加入 `.gitignore`，**不提交专有二进制**）
> 原始日志：`logs/m1/00-url-headers.txt`、`logs/m1/01-download.txt`、`logs/m1/05-sample-integrity.txt`、`logs/m1/06-pkg-toc.txt`、`logs/m1/07-pkg-7z-list.txt`、`logs/m1/08-xar-extract.txt`、`logs/m1/09-xar-toc.xml`、`logs/m1/10-payload-extract.txt`、`logs/m1/11-postinstall-copy-map.json`、`logs/m1/12-assemble-installed.txt`、`logs/m1/13-signature-verification.txt`、`logs/m1/14-libntlm-lipo.txt`

## 1. 来源与下载

| 项目 | 值 |
|---|---|
| 产品 | Microsoft Office 2016 for Mac，16.16.27 (build 16.16.20101200) |
| URL | `https://officecdn.microsoft.com/pr/C1297A47-86C4-4C1F-97FA-950631F94777/MacAutoupdate/Microsoft_Office_16.16.20101200_Installer.pkg` |
| 检查结果 | HTTP/1.1 200 OK，`Content-Type: application/octet-stream`，`Last-Modified: Tue, 13 Oct 2020 15:13:50 GMT`，`ETag: "0x27F190119AF4BABA2B74446009F921B03A91760A26E9A14D72CF821284F58A6D"` |
| 声明长度 | 1,823,931,384 字节 |
| 实际大小 | **1,823,931,384 字节**（一致） |
| 保存位置 | `samples/office2016/Microsoft_Office_16.16.20101200_Installer.pkg`（gitignore） |
| 下载结果 | `CURL_EXIT=0`（`logs/m1/01-download.txt`） |

## 2. 完整性摘要

| 摘要 | 值 |
|---|---|
| SHA-256 | `f108918241da7bd1442b97e42c6f9c3d9241202461c2f8ea0fc4e8abb2a1c581` |
| MD5 | `084ec7949869406b449ea81725c1dcc7` |
| 文件类型 | `xar archive compressed TOC: 13267, SHA-1 checksum` |
| XAR TOC 创建时间 | `2020-10-12T12:31:44` |
| XAR header | magic `xar!`，version 1，compressed TOC 13,267 字节，uncompressed TOC 95,337 字节，checksum alg 1 (SHA-1) |
| TOC 解压校验 | 95,337 == 95,337 |

## 3. 签名验证情况

`pkgutil`/`xar` 未安装；使用 Python 解析 XAR header/TOC + OpenSSL 验证，详见 `logs/m1/13-signature-verification.txt`。

1. **XAR TOC 校验和**：堆起始 20 字节为 `a55246a094df89f465887d8188e73e9cb31858ce`，与压缩 TOC 的 SHA-1 一致（YES）。
2. **RSA 签名验证**：TOC `<signature style="RSA">` 指向堆偏移 20、长度 256 字节；用 TOC 中签者证书公钥执行
   `openssl dgst -sha1 -verify` 验证压缩 TOC → **`Verified OK`**。
3. **签名证书链**：TOC 含 6 个 X509Certificate 条目（两条重复的 3 级链）：
   - Leaf（重复两份）：`UID=UBF8T346G9, CN=Developer ID Installer: Microsoft Corporation (UBF8T346G9), OU=UBF8T346G9, O=Microsoft Corporation, C=US`
     - Issuer: `CN=Developer ID Certification Authority, OU=Apple Certification Authority, O=Apple Inc., C=US`
     - Serial `33971721EEDF61DF`，有效期 `2017-02-14 03:08:42` – `2022-02-15 03:08:42`
     - SHA-256 指纹 `42:8E:5A:C0:98:76:FD:02:05:03:3C:87:CE:41:48:4A:7F:E4:0D:AB:98:84:3E:43:CD:20:09:B5:3E:6B:EE:6E`
   - Intermediate：`CN=Developer ID Certification Authority, OU=Apple Certification Authority, O=Apple Inc., C=US`
     - Issuer: `C=US, O=Apple Inc., OU=Apple Certification Authority, CN=Apple Root CA`
     - 有效期 `2012-02-01` – `2027-02-01`
   - Root：`C=US, O=Apple Inc., OU=Apple Certification Authority, CN=Apple Root CA`（自签，有效期 2006-04-25 – 2035-02-09，
     SHA-256 指纹 `B0:B1:73:0E:CB:C7:FF:45:05:14:2C:49:F1:29:5E:6E:DA:6B:CA:ED:7E:2C:68:C5:BE:91:B5:A1:10:01:F0:24`）
   - 链验证：`openssl verify -ignore_critical -attime 1602500000 -CAfile AppleRootCA -untrusted DeveloperID_CA leaf` → **`OK`**
     （签名时间 2020-10-12 在证书有效期内）。默认 `openssl verify` 报 `unhandled critical extension`（Apple 私有 critical OID）；
     当前日期（2026-12）下 leaf 证书已过期（2022-02-15），这是证书生命周期现象，不代表签名无效。
4. **尾部 7,606 字节**：XAR 物理末尾之后附有 Apple Software Ticket 数据（magic `t8lr`/`s8ch`，大小 7606 字节），
   内含 `Apple System Integration CA 4`、`Software Ticket Signing`、`Apple Root CA - G3` 等证书 DN。已识别存在；
   未对其做完整密码学验证（不属于 XAR TOC 的 Microsoft 安装包签名）。
5. **结论**：XAR 包体签名由 Microsoft Developer ID Installer 签发，RSA 签名在压缩 TOC 上验证通过，
   证书链在签名时间点有效且可链接到 Apple Root CA；包未损坏。

## 4. PKG 静态解包（不运行安装脚本）

未运行 `installer`、未执行任何 `postinstall`/`preinstall` 脚本；仅用 `bsdtar`/`7z` 与文件复制。

1. 列出 XAR 目录：`logs/m1/06-pkg-toc.txt`、`logs/m1/07-pkg-7z-list.txt`。
   顶层条目：`Distribution`、`Resources/`、以及 11 个内嵌 pkg：
   - 已解出 Payload 到 `samples/office2016/raw/`：
     `Microsoft_Word_Internal.pkg`、`Microsoft_Excel_Internal.pkg`、`Microsoft_PowerPoint_Internal.pkg`、
     `Office_frameworks.pkg`、`Office_proofing.pkg`、`Office_fonts.pkg`、`Office16_all_licensing.pkg`、`Office16_all_autoupdate.pkg`
   - 仅保留在 `samples/office2016/xar/`（不解 Payload）：`Microsoft_OneNote_Internal.pkg`、`Microsoft_Outlook_Internal.pkg`、`OneDrive.pkg`
2. XAR 解包：`bsdtar -xf ... -C samples/office2016/xar`（1.8 GiB，165 项）。
3. Payload 解包：各 pkg 的 `Payload` 为 gzip 数据（gzip-cpio），`bsdtar -xpf Payload -C raw/<name>`
   保留目录、权限位与符号链接。全部 `rc=0`（`logs/m1/10-payload-extract.txt`），耗时约 25 秒。
4. `Scripts` 文件单独解出到 `raw/scripts/<pkg>/`（仅阅读，未执行）；`PackageInfo`/`Bom` 在 `xar/<pkg>/`
   仅用于元数据解析。
5. 原始与重建目录：
   - `raw/word/` 578 MiB、`raw/excel/` 404 MiB、`raw/powerpoint/` 280 MiB；
   - `raw/frameworks/` 927 MiB、`raw/proofing/` 562 MiB、`raw/fonts/` 482 MiB；
   - `raw/licensing/` 1.9 MiB、`raw/autoupdate/` 17 MiB、`raw/scripts/` 1.5 MiB。
6. 原样统计：
   - Word.app 22,360 文件 / 10 符号链接；Excel.app 11,271 / 9；PowerPoint.app 7,403 / 10。
   - 这三个原始 app 的 `Contents/Frameworks` 目录为空（`0` 个顶层项）；共享 Framework 由
     `Office_frameworks.pkg` 的 `postinstall` 在安装时复制进入各 app。

## 5. 静态重建安装布局（不运行 postinstall）

`Office_frameworks/pkg` 的 `PackageInfo` 显示 `install-location="/private/tmp/com.microsoft.package.Frameworks"`，
`Office_proofing`/`Office_fonts` 同理；它们的 `postinstall` 脚本使用 `/usr/bin/ditto`
把暂存目录内容复制到已安装的 `Applications/*.app/Contents/...`。M1 **没有执行脚本**，而是解析脚本中的
`ditto "$2/<src>" "$3/Applications/<App>.app/Contents/<dest>"` 映射并静态模拟复制：

- 解析结果：`logs/m1/11-postinstall-copy-map.json`（stage 项目：Frameworks 81、Proofing Tools 120、Fonts 266、DFonts 4；缺失 0）。
- 应用映射数量（仅 Word/Excel/PowerPoint）：
  | App | Frameworks | Proofing Tools | Fonts | DFonts |
  |---|---:|---:|---:|---:|
  | Microsoft Word | 67 | 120 | 259 | 0 |
  | Microsoft Excel | 66 | 101 | 255 | 4 |
  | Microsoft PowerPoint | 66 | 101 | 259 | 0 |
- 重建目标：`samples/office2016/installed/Applications/{Microsoft Word,Microsoft Excel,Microsoft PowerPoint}.app`
  以及 `samples/office2016/installed/Library/{LaunchDaemons,PrivilegedHelperTools}`（来自 licensing payload）。
  重建使用 `shutil.copytree(..., symlinks=True)`/`copytree(dirs_exist_ok=True)`，保留符号链接与权限；
  未执行任何脚本、未修改 Office 二进制。结果（`logs/m1/12-assemble-installed.txt`）：
  | 目录 | 文件数 | 符号链接 | 顶层 Frameworks | dylib | 大小 |
  |---|---:|---:|---:|---:|---:|
  | Microsoft Word.app | 37,084 | 210 | 66 | 1 (`mbupdx2009.dylib`) | 2.2 GiB |
  | Microsoft Excel.app | 25,497 | 203 | 64 | 2 (`libntlm.dylib`, `mbupdx2009.dylib`) | 1.7 GiB |
  | Microsoft PowerPoint.app | 22,012 | 207 | 65 | 1 (`mbupdx2009.dylib`) | 1.6 GiB |
- `Office16_all_licensing` 解出文件已复制到运行 prefix 的 `/Library/PrivilegedHelperTools/com.microsoft.office.licensingV2.helper`
  和 `/Library/LaunchDaemons/com.microsoft.office.licensingV2.helper.plist`（未执行、未做任何授权/激活修改）。
- `Office16_all_autoupdate` 仅静态解到 `raw/autoupdate`，未部署/未启动（离线首启测试不需要）。

## 6. 架构、最低系统版本、SDK、Bundle ID

`Info.plist`（plistlib 解析）与 Mach-O header（`llvm-objdump` + `tools/macho_scan.py`）：

| 项目 | Microsoft Word | Microsoft Excel | Microsoft PowerPoint |
|---|---|---|---|
| CFBundleIdentifier | `com.microsoft.Word` | `com.microsoft.Excel` | `com.microsoft.Powerpoint`（注意 p 小写） |
| CFBundleName | Word | Excel | PowerPoint |
| CFBundleShortVersionString | 16.16.27 | 16.16.27 | 16.16.27 |
| CFBundleVersion | 16.16.20101200 | 16.16.20101200 | 16.16.20101200 |
| LSMinimumSystemVersion | 10.10 | 10.10 | 10.10 |
| CFBundleExecutable | `Microsoft Word` | `Microsoft Excel` | `Microsoft PowerPoint` |
| 主程序大小 | 39,051,040 B | 82,845,600 B | 30,072,704 B |
| 主程序架构 | x86_64 | x86_64 | x86_64 |
| 主程序 LC_VERSION_MIN_MACOSX | 10.10 | 10.10 | 10.10 |
| 主程序 SDK | 10.13 | 10.13 | 10.13 |
| two-level namespace | True | True | True |
| 扫描到的 Mach-O slice | 201（全部 x86_64） | 177（全部 x86_64） | 178（全部 x86_64） |
| fat 二进制 | 0 | 1：`Contents/Frameworks/libntlm.dylib`，`llvm-lipo` 仅 x86_64 slice | 0 |
| 解析失败/未支持 | 0 / 0 | 0 / 0 | 0 / 0 |
| minOS/SDK 分布（Top） | 198×10.10/10.13；1×10.9/10.13；1×10.10/10.12；1×10.10/10.11 | 173×10.10/10.13；1×10.9/10.13；1×10.10/10.12；1×10.10/10.11；1×无 LC_BUILD_VERSION/LC_VERSION_MIN（libntlm） | 175×10.10/10.13；1×10.9/10.13；1×10.10/10.12；1×10.10/10.11 |

## 7. 提取范围与约束

- 已提取：Word、Excel、PowerPoint 三个 app 及必要共享组件（Office_frameworks、Office_proofing、Office_fonts、
  Office16_all_licensing、Office16_all_autoupdate 作为静态参考）。
- 未提取 Payload：OneNote、Outlook、OneDrive（原包仍在 `xar/` 中，未删除）。
- 未运行安装脚本、未执行 Office 授权/激活、未修改任何 Office Mach-O/资源/签名；所有样本在
  `samples/`（gitignore）中，不进入仓库提交。
- `samples/office2016/installed/` 5.4 GiB 为静态重建目录，用于 M1 静态分析与 Word 首次启动测试。
