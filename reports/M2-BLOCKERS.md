# M2 — Blockers and Remaining Gaps

## Resolved blockers

| # | Blocker | Resolution | Commit(s) | Evidence |
|---:|---|---|---|---|
| 1 | Word missing `JavaScriptCore.framework` (M1 P0) | Built real x86_64 JSC from Darling WebKit; 22,521 exports, 57/57 Office JS symbols, runtime test PASS | Build config in `M2-JSC.md`; local `upstream/third-party` toolroot (ignored); no Office/Darling source patch required for JSC | `logs/m2/05-jsc-verify.txt`, `logs/m2/08-jsc-runtime.txt` |
| 2 | Word `Symbol not found: _WebArchivePboardType`; missing DOM classes | Added `WebArchivePboardType` and `DOMHTMLButtonElement`/`DOMHTMLLabelElement`/`DOMText` | darling `6136470c2` | `logs/m2/launch-word-attempt2.txt.zst`; final scans |
| 3 | Word missing 14 CoreImage constants | Added apply/attribute/category/sampler constants with verified values | darling `8fa927618` | `logs/m2/run-m2_coreimage_constants.txt` |
| 4 | Word missing `_kCGPDFContextAllowsCopying` / `_kCGPDFContextAllowsPrinting` | Added both PDF context key constants | cocotron `b4f0d5ff9` | `logs/m2/run-m2_coregraphics_pdf_keys.txt` |
| 5 | Word missing 30 AddressBook symbols (`_kABAddressCityKey` first) | Added 9 C API functions and 21 property/label constants | darling `3734af868` | `logs/m2/run-m2_addressbook_c_api.txt` |
| 6 | Word missing `_NSSpeechStatusOutputPaused` | Added `NSSpeechStatusProperty` and `NSSpeechStatusOutputPaused` in AppKit | cocotron `d29e6e928` | final Word scan (AppKit missing strong = 0) |
| 7 | PowerPoint missing 33 CoreMedia `CMTextMarkup` symbols (`_kCMTextMarkupAlignmentType_End` first) | Added full 40-constant `CMTextMarkup` family | darling `606d454e4` | `logs/m2/run-m2_coremedia_textmarkup.txt` |
| 8 | PowerPoint missing 4 AVFoundation media constants (`_AVMediaCharacteristicContainsOnlyForcedSubtitles` first) | Added media types/characteristics with verified values | darling `3812d55b4` | `logs/m2/run-m2_avfoundation_media_constants.txt` |
| 9 | PowerPoint missing `_OBJC_CLASS_$_NSFontCollection` expected in CoreText | Moved `NSFontCollection`/`NSMutableFontCollection` implementation to CoreText with dynamic `NSFontDescriptor` lookup | cocotron `9c3575dd5`, darling `05035e204` | `logs/m2/run-m2_nsfontcollection.txt` |
| 10 | PowerPoint lazy `_AEObjectInit` missing in CoreServices | Implemented `AEObjectInit`; also completed TEC internet-name/sniffer entry points | darling `87cf0b270` | `logs/m2/run-m2_coreservices_symbols.txt` |
| 11 | CoreServices `CSIdentity` query/UUID symbols missing | Implemented CF-backed current-user identity/query objects | darling `021a6b4fa` | `logs/m2/run-m2_coreservices_symbols.txt` |
| 12 | PowerPoint lazy `_CFStreamCreateBoundPair` missing in CoreFoundation | Implemented socket-pair backed bound stream pair; also `kCFURLVolumeIsEncryptedKey` and alias-record bookmark conversion | corefoundation `f666493`, `54ad288`, darling `5cb242cf7` | `logs/m2/run-m2_cf_boundpair_url.txt` |

## Current unresolved fatal error (M2 endpoint)

All three applications now complete dyld loading and run library initializers, then
terminate with **SIGSEGV (exit 139)** and **no dyld `Symbol not found` message**:

- **Word**: 269 libraries loaded; last logged initializer is
  `ADAL.framework/Versions/A/ADAL`; crashes during/after that initializer. Last non-dyld
  line: `Cannot find font Fonts/ in resources`.
- **Excel**: 260 libraries loaded; last logged initializer is
  `LDAP.framework/Versions/A/LDAP`; crashes during/after that initializer. Last non-dyld
  line: `Cannot find font Fonts/ in resources`.
- **PowerPoint**: 256 libraries loaded; passes AE/CF initialization and AppKit/X11 startup
  (`Failed to open XIM, falling back to im=none`), maps an X11 window
  `0x200004` (`350,105 580x695`, title `PowerPoint 2016 for Mac`), then SIGSEGV.
  This is the deepest startup stage reached in M2.

The crash is a runtime/initialization failure (likely in an initializer's interaction with
a Darling framework stub or unimplemented behavior), not a missing symbol. Diagnosing it
requires an in-process Mach exception/backtrace or a guest lldb/gdb workflow; host gdb
following `darling` did not capture `mldr` because `mldr` is spawned by `darlingserver`
(`logs/m2/17-word-gdb.txt`).

## Remaining static symbol gaps (post-M2 scans)

All three apps have `libraries_missing: 0` and no new missing symbols compared with M1;
remaining gaps are shared frameworks not yet required by the current runtime path:

### Strong missing (14 shared + PowerPoint extras)

- **Accelerate (5)** — all apps:
  `_vImageDilate_ARGBFFFF`, `_vImageHistogramCalculation_ARGB8888`,
  `_vImagePremultiplyData_RGBA8888`, `_vImageUnpremultiplyData_RGBA8888`,
  `_vImageVerticalReflect_ARGB8888`
- **CoreGraphics (4)** — all apps:
  `_CGDisplayGetDrawingContext`, `_CGPDFPageGetTypeID`, `_CGPSConverterConvert`,
  `_CGPSConverterCreate`
- **PowerPoint CoreGraphics extras (5)**:
  `_CGBeginDisplayConfiguration`, `_CGCancelDisplayConfiguration`,
  `_CGCompleteDisplayConfiguration`, `_CGConfigureDisplayMirrorOfDisplay`,
  `_CGDisplayIsAlwaysInMirrorSet`
- **CFNetwork (2)** — all apps:
  `_CFNetDiagnosticCopyNetworkStatusPassively`, `_CFNetDiagnosticCreateWithURL`
- **libSystem (2)** — all apps:
  `_fegetexceptflag`, `_isnan`
- **SystemConfiguration (1)** — all apps: `_SCDynamicStoreCopyMultiple`

Totals: Word 18, Excel 18, PowerPoint 19 missing strong imports.

### Weak / unresolved

- Metal weak classes: `MTLArrayType`, `MTLAttributeDescriptor`,
  `MTLBufferLayoutDescriptor`, `MTLStageInputOutputDescriptor` (all apps)
- OLE weak symbols: `_CleanROTForApartment`, `_DragDropSetFDT` (all apps)
- PowerPoint weak AppKit class: `_OBJC_CLASS_$_NSScrubberSelectionView`
- Excel unresolved weak bundle: `MsgrLibClient.framework` class
  `_OBJC_CLASS_$_MsgrPresenceIconButton`

## Known implementation limits / risks

1. **Runtime SIGSEGV diagnosis** — primary blocker for usable Office windows; needs
   in-process backtrace or guest debugger, then fix the offending initializer path.
2. **`CFURLCreateBookmarkDataFromAliasRecord`** — supports Darling Alias Manager's
   simplified record format (path-bearing header/body) and returns NULL for legacy Apple
   variable alias records. If Office supplies real Mac alias records, this needs a real
   Carbon alias parser.
3. **`CSIdentity` UUID** — current-user UUID is stable (derived from POSIX user name +
   uid) but not sourced from an OpenDirectory GeneratedUID; Office licensing/telemetry
   that requires the directory UUID may differ from macOS.
4. **CoreMedia `CMTextMarkup` values** — taken from WinObjC's MIT implementation;
   types/declarations from public SDK header. If exact Apple runtime strings are needed,
   verify on a real macOS host.
5. **CoreGraphics / Accelerate / CFNetwork / SystemConfiguration gaps** — currently not
   needed for dyld load but may be called later; implement semantically before marking
   M3 complete.
6. **X11 font resource warning** — `Cannot find font Fonts/ in resources` from Office;
   likely harmless for startup but may affect rendering once the SIGSEGV is fixed.
7. **Submodule dirt** — `src/external/icu` and `src/external/swift` have pre-existing
   build-induced modifications (not part of M2 commits); `src/external/cocotron` and
   `src/external/corefoundation` are clean at the committed pointers.

## Suggested next steps (M3)

1. Obtain a guest-side crash backtrace for Word/Excel/PowerPoint (guest lldb or in-process
   signal/Mach exception handler); identify the initializer/AppKit call causing SIGSEGV.
2. Fix the first common runtime crash; iterate launches until all three reach a stable
   window/run loop.
3. Implement remaining strong symbols (Accelerate vImage, CoreGraphics display/PS/PDF
   page, CFNetwork diagnostics, libSystem math/FP, SystemConfiguration) and weak classes
   as needed.
4. Re-run `tests/run_m2.sh` (or M3 equivalent) and refresh `M2-SYMBOL-DIFF.tsv`/launch
   summaries after each fix.
