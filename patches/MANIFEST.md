# MSOffice4Linux Patch Series Manifest

本目录包含自 Darling M0 上游基线（`9d3e7fc337a4533cb6337d222e682cbb32b81914`）起至 `M10-P` 的全部补丁序列。
所有补丁已按仓库分层导出（`darling` 主树仅含源码补丁，不含纯子模块指针提交），并沿用对应 Darling 上游开源许可证。
导出时已将补丁头作者字段匿名化为 `DarlingOffice Contributor <dev@local>`，未改动任何 diff 内容。

使用 [tools/apply_patches.sh](../tools/apply_patches.sh) 可一键校验或应用：

```bash
tools/apply_patches.sh /path/to/darling --check   # 仅检查可应用性
tools/apply_patches.sh /path/to/darling           # 检出基线并应用全部补丁（git am）
```

## 总览

| 组件 | 子模块路径 | 上游基线 SHA | 当前目标 SHA | 补丁数量 |
|---|---|---|---|---:|
| `darling` | `.` | `9d3e7fc337a4533cb6337d222e682cbb32b81914` | `956612bbfd477ac818d0b0f2fd97ce9fac6832b3` | 11 |
| `cocotron` | `src/external/cocotron` | `2fb1598630608a4f25a621e1ba874b7f26c6324a` | `5226798709084e785f7b6526eb3a302d960ee5d2` | 43 |
| `corefoundation` | `src/external/corefoundation` | `9564df47895561b4f7123f3ce811ea8b86a45643` | `3e2b05bcb87a92c6fd06aa99d2484e3277a6d7ad` | 6 |
| `foundation` | `src/external/foundation` | `58057aefa3e815a5d6c977bccb039cb2c386c57b` | `21dbe645710b691aa943411e649a76c614477a2b` | 6 |
| `cfnetwork` | `src/external/cfnetwork` | `8ea2501dafdac2e26b1615560d0b8bfa4efb1543` | `32c533f8a0f7f58ec578f6b1ae320347f849f1a2` | 3 |
| `objc4` | `src/external/objc4` | `284fe58b2355b71f8e20dd9d5576ec147f9e16f3` | `7aa85e1e6a5f27b539c53c66a1de38c43eab13d3` | 3 |
| `xnu` | `src/external/xnu` | `3dbd1bfc9e060655b6afb3a2471accc6cbf44d30` | `d6a2410f3d6e4b07b7dd4b7d5ab7aa8f13c6033a` | 1 |
| `security` | `src/external/security` | `5e4f4b44e71a1c298ea1cfe90b61f3ddf96e42ed` | `005ab827aaf888d5658fe01df9d35d1f9e2c2736` | 1 |

## `darling` (`.`, 11 patches)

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
- `0010-Update-cocotron-corefoundation-and-foundation-for-Of.patch` — [PATCH 10/11] Update cocotron, corefoundation and foundation for
- `0011-Fix-PPT-Ribbon-tracking-shadow-surface-alpha-and-GL_.patch` — [PATCH 11/11] Fix PPT Ribbon tracking, shadow surface alpha, and

## `cocotron` (`src/external/cocotron`, 43 patches)

- 上游基线：`2fb1598630608a4f25a621e1ba874b7f26c6324a`
- `0001-CoreText-implement-CTFontManagerCopyAvailablePostScr.patch` — [PATCH 01/43] CoreText: implement
- `0002-CoreGraphics-add-kCGPDFContextAllowsCopying-and-kCGP.patch` — [PATCH 02/43] CoreGraphics: add kCGPDFContextAllowsCopying and
- `0003-AppKit-add-NSSpeechStatusProperty-and-NSSpeechStatus.patch` — [PATCH 03/43] AppKit: add NSSpeechStatusProperty and
- `0004-CoreText-export-NSFontCollection-and-NSMutableFontCo.patch` — [PATCH 04/43] CoreText: export NSFontCollection and
- `0005-AppKit-add-NSControl-ignoresMultiClick-and-NSMatrix-.patch` — [PATCH 05/43] AppKit: add NSControl ignoresMultiClick and NSMatrix
- `0006-AppKit-implement-NSDrawThreePartImage-and-NSDrawNine.patch` — [PATCH 06/43] AppKit: implement NSDrawThreePartImage and
- `0007-AppKit-declare-NSDrawNinePartImage-in-NSCell.h.patch` — [PATCH 07/43] AppKit: declare NSDrawNinePartImage in NSCell.h
- `0008-AppKit-break-the-updateTrackingAreas-recursion-add-N.patch` — [PATCH 08/43] AppKit: break the updateTrackingAreas recursion, add
- `0009-AppKit-add-the-updateTrackingAreas-re-entrancy-flag-.patch` — [PATCH 09/43] AppKit: add the updateTrackingAreas re-entrancy flag to
- `0010-AppKit-make-named-constant-NSColors-immortal-singlet.patch` — [PATCH 10/43] AppKit: make named constant NSColors immortal
- `0011-Onyx2D-AppKit-serialize-O2FontSharedFontConfig-initi.patch` — [PATCH 11/43] Onyx2D/AppKit: serialize O2FontSharedFontConfig
- `0012-CoreGraphics-AppKit-set-LC_CTYPE-honor-XIMText-lengt.patch` — [PATCH 12/43] CoreGraphics/AppKit: set LC_CTYPE, honor XIMText
- `0013-AppKit-support-WebKitLegacy-NSView-NSWindow-contract.patch` — [PATCH 13/43] AppKit: support WebKitLegacy NSView/NSWindow contracts
- `0014-AppKit-QuartzCore-implement-NSWindow-drag-margin-SPI.patch` — [PATCH 14/43] AppKit/QuartzCore: implement NSWindow drag margin SPI
- `0015-AppKit-implement-accessibilityOrientation-and-horizo.patch` — [PATCH 15/43] AppKit: implement accessibilityOrientation and
- `0016-Onyx2D-prefer-Latin-stand-ins-and-math-fallback-font.patch` — [PATCH 16/43] Onyx2D: prefer Latin stand-ins and math fallback fonts
- `0017-M9.5-fix-bundled-Fonts-lookup-NSStackView-hugging-bu.patch` — [PATCH 17/43] M9.5: fix bundled Fonts/ lookup, NSStackView hugging,
- `0018-Onyx2D-QuartzCore-fix-24bpp-RGBX-decoding-CALayer-re.patch` — [PATCH 18/43] Onyx2D/QuartzCore: fix 24bpp RGBX decoding, CALayer
- `0019-QuartzCore-autorelease-self-in-CALayer-removeFromSup.patch` — [PATCH 19/43] QuartzCore: autorelease self in -[CALayer
- `0020-AppKit-decode-LZVN-MLEC-compression-3-bitmaps-in-NSA.patch` — [PATCH 20/43] AppKit: decode LZVN (MLEC compression=3) bitmaps in
- `0021-AppKit-Onyx2D-fix-NSSegmentedCell-drawInteriorWithFr.patch` — [PATCH 21/43] AppKit/Onyx2D: fix NSSegmentedCell
- `0022-AppKit-CoreGraphics-add-EWMH-8-way-resize-and-hidden.patch` — [PATCH 22/43] AppKit/CoreGraphics: add EWMH 8-way resize and
- `0023-AppKit-CoreGraphics-close-modal-windows-on-first-per.patch` — [PATCH 23/43] AppKit/CoreGraphics: close modal windows on first
- `0024-Fix-cell-tracking-local-coordinates-and-offscreen-sh.patch` — [PATCH 24/43] Fix cell tracking local coordinates and offscreen
- `0025-Onyx2D-AppKit-fix-flipped-synthetic-italic-glyphs-an.patch` — [PATCH 25/43] Onyx2D/AppKit: fix flipped synthetic italic glyphs and
- `0026-AppKit-fix-cell-less-NSControl-intrinsicContentSize-.patch` — [PATCH 26/43] AppKit: fix cell-less NSControl intrinsicContentSize
- `0027-AppKit-mark-non-opaque-NSButtonCell-bezel-styles-and.patch` — [PATCH 27/43] AppKit: mark non-opaque NSButtonCell bezel styles and
- `0028-AppKit-cache-NSStringDrawer-fittingInSize-layout-mea.patch` — [PATCH 28/43] AppKit: cache NSStringDrawer fittingInSize layout
- `0029-AppKit-CoreGraphics-fix-context-menu-menuWillOpen-po.patch` — [PATCH 29/43] AppKit/CoreGraphics: fix context menu menuWillOpen:
- `0030-Onyx2D-lazily-fetch-FreeType-glyph-advances-with-FT_.patch` — [PATCH 30/43] Onyx2D: lazily fetch FreeType glyph advances with
- `0031-AppKit-freeze-satisfied-priority-tiers-directly-and-.patch` — [PATCH 31/43] AppKit: freeze satisfied priority tiers directly and
- `0032-Onyx2D-AppKit-SSE2-solid-pattern-masked-fills-pooled.patch` — [PATCH 32/43] Onyx2D/AppKit: SSE2 solid/pattern/masked fills, pooled
- `0033-Onyx2D-CoreGraphics-use-O2Context_builtin_FT-for-poo.patch` — [PATCH 33/43] Onyx2D/CoreGraphics: use O2Context_builtin_FT for
- `0034-AppKit-implement-NSButtonCell-setAttributedAlternate.patch` — [PATCH 34/43] AppKit: implement NSButtonCell
- `0035-AppKit-implement-NSEvent-context-to-fix-Presenter-Vi.patch` — [PATCH 35/43] AppKit: implement -[NSEvent context] to fix Presenter
- `0036-QuartzCore-AppKit-fix-CATextLayer-flipped-text-rende.patch` — [PATCH 36/43] QuartzCore/AppKit: fix CATextLayer flipped text
- `0037-M10-A-font-enum-cache-NSAlert-NSTextInput-fix-launch.patch` — [PATCH 37/43] M10-A: font enum cache, NSAlert/NSTextInput fix, launch
- `0038-AppKit-implement-NSImageView-updateLayer-eager-NSCol.patch` — [PATCH 38/43] AppKit: implement NSImageView updateLayer, eager
- `0039-AppKit-implement-NSSavePanel-validateVisibleColumns-.patch` — [PATCH 39/43] AppKit: implement -[NSSavePanel validateVisibleColumns]
- `0040-Onyx2D-add-transfer-function-LUTs-and-cache-color-co.patch` — [PATCH 40/43] Onyx2D: add transfer-function LUTs and cache
- `0041-Onyx2D-add-16.16-fixed-point-direct-memory-fast-path.patch` — [PATCH 41/43] Onyx2D: add 16.16 fixed-point direct-memory fast path
- `0042-Onyx2D-SSE2-x86_64-blend-spans-font-smoothing-cache-.patch` — [PATCH 42/43] Onyx2D: SSE2 x86_64 blend spans, font-smoothing cache,
- `0043-AppKit-CoreGraphics-track-real-backing-dirty-rects-1.patch` — [PATCH 43/43] AppKit/CoreGraphics: track real backing dirty rects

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

## `xnu` (`src/external/xnu`, 1 patches)

- 上游基线：`3dbd1bfc9e060655b6afb3a2471accc6cbf44d30`
- `0001-libsystem_kernel-map-macOS-MADV_DONTNEED-to-non-dest.patch` — [PATCH] libsystem_kernel: map macOS MADV_DONTNEED to non-destructive

## `security` (`src/external/security`, 1 patches)

- 上游基线：`5e4f4b44e71a1c298ea1cfe90b61f3ddf96e42ed`
- `0001-trustd-client-use-ordinary-service-lookup-under-Darl.patch` — [PATCH] trustd client: use ordinary service lookup under Darling
