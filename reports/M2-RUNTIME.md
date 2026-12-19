# M2 — Runtime Launch Report

## Environment

- Host: CachyOS x86_64, AMD Ryzen 5 1600X, 31 GiB RAM
- Display: `Xvfb :98 -screen 0 1280x800x24 -nolisten tcp`
- Backend: `DARLING_APPKIT_BACKEND=x11`
- Darling: `opt/darling-m2`, rootless (`DARLING_ROOTLESS=1`), `DARLING_DISABLE_PTRAUTH=1`
- Independent prefixes: `dprefix-m2-word`, `dprefix-m2-excel`, `dprefix-m2-powerpoint`
- Launch timeout: `timeout -s KILL 45`; logging: `DYLD_PRINT_LIBRARIES=1`,
  `DYLD_PRINT_INITIALIZERS=1`

Final evidence produced by `tests/run_m2.sh`:

- `logs/m2/launch-summary.tsv`
- `logs/m2/launch-{word,excel,powerpoint}-summary.txt`
- Compressed full logs: `logs/m2/launch-{word,excel,powerpoint}.txt.zst`

## Final launch results

| App | Exit | Loaded libs | Initializer lines | Windows mapped | Deepest observed stage | First unresolved fatal error |
|---|---:|---:|---:|---:|---|---|
| Microsoft Word | 139 (SIGSEGV) | 269 | 41,563 | 0 | All recursive libraries loaded; CoreFoundation `-init` and initializers ran through LDAP; last logged initializer is `ADAL.framework/Versions/A/ADAL` | SIGSEGV with no dyld/symbol message, during/after ADAL initializer; last non-dyld message `Cannot find font Fonts/ in resources` |
| Microsoft Excel | 139 (SIGSEGV) | 260 | 44,421 | 0 | All recursive libraries loaded; initializers ran through `LDAP.framework/Versions/A/LDAP` | SIGSEGV with no dyld/symbol message, during/after LDAP initializer; last non-dyld message `Cannot find font Fonts/ in resources` |
| Microsoft PowerPoint | 139 (SIGSEGV) | 256 | 102,694 | 1 | Passed dynamic loading, AE/CF initialization, AppKit/X11 initialization; logged `Failed to open XIM, falling back to im=none`; created X11 window `0x200004`, `map_state=2`, geometry `350,105 580x695`, title `PowerPoint 2016 for Mac` | SIGSEGV after window mapping, with no dyld/symbol message |

No application reached a usable editing UI or remained alive to timeout. The PowerPoint
window is the deepest runtime progress recorded in M2.

### PowerPoint window evidence

From `logs/m2/launch-powerpoint-windows.txt`:

```
window=0x200004 map_state=2 geometry=350,105 580x695 title='PowerPoint 2016 for Mac'
total_children=2 listed=2
```

### Library loading evidence

All three apps now complete dyld loading with no missing library and no missing strong
symbol abort:

- Word: 269 loaded libraries
- Excel: 260 loaded libraries
- PowerPoint: 256 loaded libraries

Earlier attempts had stopped with `dyld: Symbol not found` or `Library not loaded`; those
blockers were resolved sequentially (see below). The final failure is a runtime SIGSEGV,
not a dyld symbol-resolution failure.

## Blockers resolved during M2 launch iteration

In order of discovery:

1. **JavaScriptCore missing** — built real JavaScriptCore (see `M2-JSC.md`); Word loaded
   203 -> 249 libraries after JSC.
2. **`_WebArchivePboardType` and DOM classes** — added WebKit `WebArchivePboardType` plus
   `DOMHTMLButtonElement`, `DOMHTMLLabelElement`, `DOMText`.
3. **CoreImage constants** — added 14 missing filter/sampler constants (apply options,
   attribute identity/types, color adjustment category, sampler filter/wrap modes).
4. **CoreGraphics PDF context keys** — added `kCGPDFContextAllowsCopying` and
   `kCGPDFContextAllowsPrinting` (`CFSTR("kCGPDFContextAllowsCopying")` /
   `CFSTR("kCGPDFContextAllowsPrinting")`).
5. **AddressBook symbols** — added 9 C entry points (`ABGetSharedAddressBook`, `ABGetMe`,
   `ABCopyArrayOfAllPeople/Groups`, `ABCopyRecordForUniqueId`, `ABRecordCopyValue`,
   `ABGroupCopyArrayOfAllMembers/Subgroups`, `ABCreateFormattedAddressFromDictionary`)
   and 21 constants (address keys, labels, note/related names properties).
6. **AppKit speech constants** — added `NSSpeechStatusProperty = @"stat"` and
   `NSSpeechStatusOutputPaused = @"NSSpeechStatusOutputPaused"`.
7. **CoreMedia text markup constants** — added the complete `CMTextMarkup` constant family
   (33 required by PowerPoint; 40 implemented), with values verified against WinObjC's
   MIT-licensed CoreMedia implementation.
8. **AVFoundation media constants** — added `AVMediaTypeSubtitle = @"sbtl"`,
   `AVMediaTypeClosedCaption = @"clcp"`, `AVMediaCharacteristicLegible =
   @"AVMediaCharacteristicLegible"`, and
   `AVMediaCharacteristicContainsOnlyForcedSubtitles = @"public.subtitles.forced-only"`
   (values cross-checked with WebKit `AVFoundationSoftLinkTest.mm` and SDK header docs).
9. **CoreText `NSFontCollection`** — moved implementation from AppKit to CoreText so
   PowerPoint's two-level binding resolves; see `M2-CORETEXT.md`.
10. **CoreServices missing symbols** — implemented `AEObjectInit`; added
    `TECGetTextEncodingInternetName`, `TECCountAvailableSniffers`,
    `TECGetAvailableSniffers`; implemented CoreFoundation `CSIdentity` current-user query
    and UUID objects (`CSIdentityQueryCreateForCurrentUser`, `CSIdentityQueryExecute`,
    `CSIdentityQueryCopyResults`, `CSIdentityGetUUID`, plus supporting class/name accessors).
11. **CoreFoundation lazy symbols** — implemented `CFStreamCreateBoundPair` (socket-pair
    backed bound streams), `kCFURLVolumeIsEncryptedKey`, and
    `CFURLCreateBookmarkDataFromAliasRecord` (converts Darling Alias Manager records to
    bookmark data).

## Remaining static gaps after M2 fixes

The final M2 scans still report missing strong imports (all in shared frameworks):

- **Word / Excel: 18 strong missing each**
  - Accelerate: 5 (`vImageDilate_ARGBFFFF`, `vImageHistogramCalculation_ARGB8888`,
    `vImagePremultiplyData_RGBA8888`, `vImageUnpremultiplyData_RGBA8888`,
    `vImageVerticalReflect_ARGB8888`)
  - CoreGraphics: 4 (`CGDisplayGetDrawingContext`, `CGPDFPageGetTypeID`,
    `CGPSConverterConvert`, `CGPSConverterCreate`)
  - CFNetwork: 2 (`CFNetDiagnosticCopyNetworkStatusPassively`,
    `CFNetDiagnosticCreateWithURL`)
  - libSystem: 2 (`fegetexceptflag`, `isnan`)
  - SystemConfiguration: 1 (`SCDynamicStoreCopyMultiple`)
  - Weak unresolved: Metal 4 classes, OLE 2 symbols (`CleanROTForApartment`,
    `DragDropSetFDT`); Excel also has unresolved weak `MsgrLibClient` class
    `MsgrPresenceIconButton`.
- **PowerPoint: 19 strong missing** (same 14 as Word/Excel plus 5 CoreGraphics display
  configuration symbols: `CGBeginDisplayConfiguration`, `CGCancelDisplayConfiguration`,
  `CGCompleteDisplayConfiguration`, `CGConfigureDisplayMirrorOfDisplay`,
  `CGDisplayIsAlwaysInMirrorSet`), plus weak Metal 4, OLE 2, and AppKit
  `NSScrubberSelectionView`.

None of these missing symbols currently blocks the first runtime failure (all three apps
finish dyld loading and reach runtime code); they remain the next static compatibility
targets.

## M2 regression results

`tests/run_m2.sh` completed with driver `RC=0`; all rows in `logs/m2/run-summary.tsv`
are PASS:

- M0 Mach-O scan regression: PASS
- M1 Mach-O scan regression: PASS
- JSC framework verify: PASS
- 15 guest test compilations: PASS (hello, Foundation, ObjC runtime, AppKit window,
  framework smoke, JSC, CoreText fonts, CoreImage constants, CoreGraphics PDF keys,
  AddressBook C API, CoreMedia text markup, AVFoundation media constants,
  NSFontCollection, CoreServices symbols, CF bound pair/URL)
- M0 runtime regression: PASS (hello, shell echo, Foundation, ObjC runtime, framework
  smoke, AppKit window)
- M2 runtime tests: PASS (JSC, CoreText fonts, CoreImage, CoreGraphics PDF keys,
  AddressBook C API, CoreMedia text markup, AVFoundation media constants,
  NSFontCollection, CoreServices symbols, CF bound pair/URL)
- Three-app static scans: PASS
- M1/M2 symbol diff: PASS (`reports/M2-SYMBOL-DIFF.tsv`)

See `logs/m2/run-summary.tsv` and `logs/m2/launch-summary.tsv` for machine-readable rows.
