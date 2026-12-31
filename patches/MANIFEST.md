# MSOffice4Linux Patch Series Manifest

本目录包含自 Darling M0 上游基线（`9d3e7fc337a4533cb6337d222e682cbb32b81914`）起至 `M11`（含 SysV SHM/MIT-SHM、Onyx2D SSE2/BGRA8 优化、Linux 原生 WebKit2GTK 4.1 WebView 与补丁模块化重整）的全部 **38 个**补丁序列。
所有补丁已按仓库分层导出（`darling` 主树仅含源码补丁，不含纯子模块指针提交；`cocotron` 已按 5 个顶层模块重整为零重叠补丁），并沿用对应 Darling 上游开源许可证。
导出时已将补丁头作者字段匿名化为 `DarlingOffice Contributor <dev@local>`。

Darling 的 `0010` 从 [compat/vimage.c](../compat/vimage.c) 编译八个图像接口，移除 `vImageLegacy.c` 中的通道置换占位函数、旧盒式卷积、双线性缩放及其专用辅助代码，并更新 `Accelerate/tests/vImageTest.c` 的置换和缩放断言。下表的 Darling 目标 SHA 记录调整前的导出来源。构建时请保留 `compat/`，非默认目录布局需[指定源码路径](../compat/README.md#与现有-office-运行时共用源码)。

使用 [tools/apply_patches.sh](../tools/apply_patches.sh) 可一键校验或应用：

```bash
tools/apply_patches.sh /path/to/darling --check   # 仅检查可应用性
tools/apply_patches.sh /path/to/darling           # 检出基线并应用全部补丁（git am）
```

## 总览

| 组件 | 子模块路径 | 上游基线 SHA | 当前目标 SHA | 补丁数量 |
|---|---|---|---|---:|
| `darling` | `.` | `9d3e7fc337a4533cb6337d222e682cbb32b81914` | `d0aad3812a05aa9e1415e87c03991af5aad1d99c` | 12 |
| `cocotron` | `src/external/cocotron` | `2fb1598630608a4f25a621e1ba874b7f26c6324a` | `d03ec34e52124ab6430e1b7ed36b4944a2f9e40f` | 5 |
| `corefoundation` | `src/external/corefoundation` | `9564df47895561b4f7123f3ce811ea8b86a45643` | `3e2b05bcb87a92c6fd06aa99d2484e3277a6d7ad` | 6 |
| `foundation` | `src/external/foundation` | `58057aefa3e815a5d6c977bccb039cb2c386c57b` | `21dbe645710b691aa943411e649a76c614477a2b` | 6 |
| `cfnetwork` | `src/external/cfnetwork` | `8ea2501dafdac2e26b1615560d0b8bfa4efb1543` | `32c533f8a0f7f58ec578f6b1ae320347f849f1a2` | 3 |
| `objc4` | `src/external/objc4` | `284fe58b2355b71f8e20dd9d5576ec147f9e16f3` | `7aa85e1e6a5f27b539c53c66a1de38c43eab13d3` | 3 |
| `xnu` | `src/external/xnu` | `3dbd1bfc9e060655b6afb3a2471accc6cbf44d30` | `61e2eebd15141f08d57e62c4fa3a0b71eeea345e` | 2 |
| `security` | `src/external/security` | `5e4f4b44e71a1c298ea1cfe90b61f3ddf96e42ed` | `005ab827aaf888d5658fe01df9d35d1f9e2c2736` | 1 |

## `darling` (`.`, 12 patches)

- 上游基线：`9d3e7fc337a4533cb6337d222e682cbb32b81914`
- `0001-CoreImage-add-missing-filter-and-sampler-constants-r.patch` — [PATCH 01/11] CoreImage: add missing filter and sampler constants
- `0002-WebKit-add-WebArchivePboardType-and-DOM-HTML-classes.patch` — [PATCH 02/11] WebKit: add WebArchivePboardType and DOM HTML classes
- `0003-AddressBook-add-C-API-entry-points-and-missing-prope.patch` — [PATCH 03/11] AddressBook: add C API entry points and missing
- `0004-CoreMedia-add-CMTextMarkup-constants-required-by-Pow.patch` — [PATCH 04/11] CoreMedia: add CMTextMarkup constants required by
- `0005-AVFoundation-add-subtitle-closed-caption-media-types.patch` — [PATCH 05/11] AVFoundation: add subtitle/closed-caption media types
- `0006-CoreServices-implement-AEObjectInit-and-missing-TEC-.patch` — [PATCH 06/11] CoreServices: implement AEObjectInit and missing TEC
- `0007-CoreServices-implement-CSIdentity-current-user-query.patch` — [PATCH 07/11] CoreServices: implement CSIdentity current-user query
- `0008-LaunchServices-make-database-schema-creation-transac.patch` — [PATCH 08/11] LaunchServices: make database schema creation
- `0009-hostcerts-use-unique-temporary-files-and-keep-anchor.patch` — [PATCH 09/11] hostcerts: use unique temporary files and keep anchor
- `0010-Update-cocotron-corefoundation-and-foundation-for-Of.patch` — 共用独立 vImage 实现并添加登录钥匙串代理
- `0011-Fix-PPT-Ribbon-tracking-shadow-surface-alpha-and-GL_.patch` — [PATCH 11/11] Fix PPT Ribbon tracking, shadow surface alpha, and
- `0012-WebKit-add-Linux-native-WebKit2GTK-4.1-helper-and-br.patch` — [PATCH] WebKit: add Linux native WebKit2GTK 4.1 helper and bridge for WebView/WKWebView

## `cocotron` (`src/external/cocotron`, 5 consolidated module patches)

- 上游基线：`2fb1598630608a4f25a621e1ba874b7f26c6324a`
- `0001-CoreText-Office-2016-font-enumeration-collection-and.patch` — [PATCH 1/5] CoreText: Office 2016 font enumeration, collection, and descriptor caching
- `0002-Onyx2D-Office-2016-font-fallback-color-LUT-BGRA8-SSE.patch` — [PATCH 2/5] Onyx2D: Office 2016 font fallback, color LUT/BGRA8, SSE2 blit/blend, and fast bilinear scaling
- `0003-QuartzCore-CALayer-lifetime-drag-margin-and-flipped-.patch` — [PATCH 3/5] QuartzCore: CALayer lifetime, drag margin, and flipped CATextLayer rendering
- `0004-CoreGraphics-X11-backend-XIM-EWMH-event-coalescing-a.patch` — [PATCH 4/5] CoreGraphics: X11 backend XIM, EWMH, event coalescing, and MIT-SHM presentation
- `0005-AppKit-Office-2016-UI-controls-layout-tracking-dirty.patch` — [PATCH 5/5] AppKit: Office 2016 UI controls, layout, tracking, dirty rects, and launch lifecycle

## `corefoundation` (`src/external/corefoundation`, 6 patches)

- 上游基线：`9564df47895561b4f7123f3ce811ea8b86a45643`
- `0001-CFStream-implement-CFStreamCreateBoundPair.patch` — [PATCH 1/6] CFStream: implement CFStreamCreateBoundPair
- `0002-CFURL-add-kCFURLVolumeIsEncryptedKey-and-alias-recor.patch` — [PATCH 2/6] CFURL: add kCFURLVolumeIsEncryptedKey and alias-record
- `0003-CFDateFormatter-reject-NULL-formatter-string-or-outp.patch` — [PATCH 3/6] CFDateFormatter: reject NULL formatter, string or output
- `0004-CFCalendar-serialize-UCalendar-and-metadata-access-w.patch` — [PATCH 4/6] CFCalendar: serialize UCalendar and metadata access with
- `0005-CoreFoundation-implement-CFSocket-backed-RunLoop-eve.patch` — [PATCH 5/6] CoreFoundation: implement CFSocket-backed RunLoop events
- `0006-CFURL-report-resourceReadError-when-volumeInfoForURL.patch` — [PATCH 6/6] CFURL: report resourceReadError when volumeInfoForURL

## `foundation` (`src/external/foundation`, 6 patches)

- 上游基线：`58057aefa3e815a5d6c977bccb039cb2c386c57b`
- `0001-Foundation-add-__NSAtom-tagged-pointer-class.patch` — [PATCH 1/6] Foundation: add __NSAtom tagged-pointer class
- `0002-NSDateFormatter-dateFromString-with-a-nil-string-ret.patch` — [PATCH 2/6] NSDateFormatter: dateFromString: with a nil string
- `0003-Foundation-guard-object_setClass-in-NSCopyObject-aga.patch` — [PATCH 3/6] Foundation: guard object_setClass in NSCopyObject against
- `0004-NSFileManager-handle-EXDEV-in-replaceItemAtURL-via-s.patch` — [PATCH 4/6] NSFileManager: handle EXDEV in replaceItemAtURL via
- `0005-Foundation-index-NSNotificationCenter-by-name-and-ob.patch` — [PATCH 5/6] Foundation: index NSNotificationCenter by name and
- `0006-Foundation-grow-NSConcreteMutableData-exponentially-.patch` — [PATCH 6/6] Foundation: grow NSConcreteMutableData exponentially in

## `cfnetwork` (`src/external/cfnetwork`, 3 patches)

- 上游基线：`8ea2501dafdac2e26b1615560d0b8bfa4efb1543`
- `0001-CFHTTPMessage-ignore-missing-header-when-removing-a-.patch` — [PATCH 1/3] CFHTTPMessage: ignore missing header when removing a
- `0002-CFNetwork-support-WebKitLegacy-NSURLConnection-priva.patch` — [PATCH 2/3] CFNetwork: support WebKitLegacy NSURLConnection private
- `0003-CFURLConnection-NSURLConnection-fix-delegateQueue-de.patch` — [PATCH 3/3] CFURLConnection/NSURLConnection: fix delegateQueue

## `objc4` (`src/external/objc4`, 3 patches)

- 上游基线：`284fe58b2355b71f8e20dd9d5576ec147f9e16f3`
- `0001-runtime-prevent-optimizer-from-folding-tagged-pointe.patch` — [PATCH 1/3] runtime: prevent optimizer from folding tagged-pointer
- `0002-objc4-prevent-size-underflow-in-_object_copyFromZone.patch` — [PATCH 2/3] objc4: prevent size underflow in _object_copyFromZone
- `0003-objc4-retain-dead-cache_t-buckets-on-Darling-to-prev.patch` — [PATCH 3/3] objc4: retain dead cache_t buckets on Darling to prevent

## `xnu` (`src/external/xnu`, 2 patches)

- 上游基线：`3dbd1bfc9e060655b6afb3a2471accc6cbf44d30`
- `0001-libsystem_kernel-map-macOS-MADV_DONTNEED-to-non-dest.patch` — [PATCH 1/2] libsystem_kernel: map macOS MADV_DONTNEED to non-destructive
- `0002-libsystem_kernel-emulate-SysV-SHM-syscalls-shmget-sh.patch` — [PATCH 2/2] libsystem_kernel: emulate SysV SHM syscalls (shmget, shmat, shmdt, shmctl)

## `security` (`src/external/security`, 1 patches)

- 上游基线：`5e4f4b44e71a1c298ea1cfe90b61f3ddf96e42ed`
- `0001-trustd-client-use-ordinary-service-lookup-under-Darl.patch` — [PATCH] trustd client: use ordinary service lookup under Darling
