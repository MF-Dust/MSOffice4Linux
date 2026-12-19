# M2 — Patch Inventory and Provenance

## Repository commits

### Project repository (`/home/mf/MSOffice4Linux`, branch `m2`)

| Commit | Description |
|---|---|
| `d533609` | Add storage audit for M2 with Btrfs CoW analysis and space budget (rewritten from pre-filter-repo `5886397`) |
| `32bd68e` | M2: add JSC/framework verification tests, symbol diff tool and regression driver (rewritten from `c7f3a1c`) |
| `c8b4700` | M2 reports and `reports/M2-SYMBOL-DIFF.tsv` (rewritten from `d07fbf4`) |

Project tests/tools added by `32bd68e`:

- `tools/m2_jsc_verify.py` — framework structure, Mach-O arch/install_name, exports,
  Office JS symbols, recursive dependency closure
- `tools/m2_diff.py` — M1/M2 scan metric/symbol diff generator
- `tests/run_m2.sh` — full M2 regression driver (M0/M1 regression, JSC, all M2 API tests,
  three-app scans, diff, independent launches, X11 window detection)
- `tests/guest/`:
  - `jsc_test.c`
  - `coretext_font_names_test.m`
  - `coreimage_constants_test.m`
  - `coregraphics_pdf_keys_test.m`
  - `addressbook_c_api_test.m`
  - `coremedia_textmarkup_test.c`
  - `avfoundation_media_constants_test.m`
  - `nsfontcollection_coretext_test.m`
  - `coreservices_symbols_test.c`
  - `cf_boundpair_url_test.c`

### Darling main repository (`upstream/darling`, branch `darlingoffice/m2`)

| Commit | Description |
|---|---|
| `2bafb9b1e` | Update cocotron: CoreText `CTFontManagerCopyAvailablePostScriptNames` implementation (existing M2 commit) |
| `8fa927618` | CoreImage: add missing filter and sampler constants required by Office |
| `6136470c2` | WebKit: add `WebArchivePboardType` and DOM HTML classes required by Office |
| `3734af868` | AddressBook: add C API entry points and missing property/label constants |
| `606d454e4` | CoreMedia: add `CMTextMarkup` constants required by PowerPoint |
| `3812d55b4` | AVFoundation: add subtitle/closed-caption media types and characteristics |
| `87cf0b270` | CoreServices: implement `AEObjectInit` and missing TEC encoding/sniffer entry points |
| `021a6b4fa` | CoreServices: implement `CSIdentity` current-user query and UUID objects |
| `05035e204` | Update cocotron for CoreGraphics PDF keys, AppKit speech constants and CoreText `NSFontCollection` |
| `5cb242cf7` | Update corefoundation for `CFStreamCreateBoundPair` and CFURL symbol fixes |

### Cocotron submodule (`upstream/darling/src/external/cocotron`)

| Commit | Description |
|---|---|
| `47206dfe0` | CoreText: implement `CTFontManagerCopyAvailablePostScriptNames` from installed font faces |
| `b4f0d5ff9` | CoreGraphics: add `kCGPDFContextAllowsCopying` and `kCGPDFContextAllowsPrinting` |
| `d29e6e928` | AppKit: add `NSSpeechStatusProperty` and `NSSpeechStatusOutputPaused` constants |
| `9c3575dd5` | CoreText: export `NSFontCollection` and `NSMutableFontCollection` from CoreText |

### CoreFoundation submodule (`upstream/darling/src/external/corefoundation`)

| Commit | Description |
|---|---|
| `f666493` | CFStream: implement `CFStreamCreateBoundPair` |
| `54ad288` | CFURL: add `kCFURLVolumeIsEncryptedKey` and alias-record bookmark conversion |

## New / changed source by logical area

### CoreImage (`8fa927618`)
- `src/frameworks/CoreImage/include/CoreImage/CIFilter.h`
- `src/frameworks/CoreImage/include/CoreImage/CISampler.h`
- `src/frameworks/CoreImage/src/CIFilter.m`
- `src/frameworks/CoreImage/src/CISampler.m`
- Added 14 constants:
  - Apply options: `kCIApplyOptionExtent = @"extent"`,
    `kCIApplyOptionUserInfo = @"userInfo"`
  - Attribute: `kCIAttributeIdentity = @"CIAttributeIdentity"`,
    `kCIAttributeTypeInteger = @"CIAttributeTypeInteger"`,
    `kCIAttributeTypeCount = @"CIAttributeTypeCount"`,
    `kCIAttributeTypeOpaqueColor = @"CIAttributeTypeOpaqueColor"`,
    `kCIAttributeTypeGradient = @"CIAttributeTypeGradient"`
  - Category: `kCICategoryColorAdjustment = @"CICategoryColorAdjustment"`
  - Sampler: `kCISamplerFilterMode = @"CISamplerFilterMode"`,
    `kCISamplerFilterNearest = @"CISamplerFilterNearest"`,
    `kCISamplerFilterLinear = @"CISamplerFilterLinear"`,
    `kCISamplerWrapMode = @"CISamplerWrapMode"`,
    `kCISamplerWrapBlack = @"CISamplerWrapBlack"`,
    `kCISamplerWrapClamp = @"CISamplerWrapClamp"`

### WebKit (`6136470c2`)
- `src/frameworks/WebKit/include/WebKit/WebArchive.h`, `src/WebArchive.m`:
  `WebArchivePboardType = @"Apple Web Archive pasteboard type"`
- New DOM classes/headers:
  `DOMHTMLButtonElement.{h,m}`, `DOMHTMLLabelElement.{h,m}`, `DOMText.{h,m}`
- `src/frameworks/WebKit/CMakeLists.txt` updated.

### AddressBook (`3734af868`)
- `src/frameworks/AddressBook/src/ABAddressBookC.m` (new)
- `src/frameworks/AddressBook/include/AddressBook/ABAddressBookC.h`
- `src/frameworks/AddressBook/include/AddressBook/ABGlobals.h`
- `src/frameworks/AddressBook/src/ABGlobals.m`
- `src/frameworks/AddressBook/CMakeLists.txt`
- Added 9 C API functions and 21 constants (address keys, email/phone/address/homepage
  labels, spouse/anniversary labels, note/related names properties).
- Values/provenance: PureDarwin AddressBook implementation and phracker MacOSX10.15 SDK
  declarations; labels use `_$!<...>!$_` format.

### CoreMedia (`606d454e4`)
- `src/frameworks/CoreMedia/include/CoreMedia/CMTextMarkup.h` (new)
- `src/frameworks/CoreMedia/src/CMTextMarkup.c` (new)
- `src/frameworks/CoreMedia/include/CoreMedia/CoreMedia.h`
- `src/frameworks/CoreMedia/CMakeLists.txt`
- Implements 40 public `CMTextMarkup` constants, including all 33 PowerPoint missing
  symbols. Values follow WinObjC's MIT-licensed `CoreMedia/CMTextMarkup.mm`; public
  declarations/types follow the MacOSX SDK `CMTextMarkup.h`.

### AVFoundation (`3812d55b4`)
- `src/frameworks/AVFoundation/constants.m`
- `src/frameworks/AVFoundation/include/AVFoundation/AVMediaFormat.h`
- Added `AVMediaTypeClosedCaption = @"clcp"`, `AVMediaTypeSubtitle = @"sbtl"`,
  `AVMediaCharacteristicLegible = @"AVMediaCharacteristicLegible"`,
  `AVMediaCharacteristicContainsOnlyForcedSubtitles = @"public.subtitles.forced-only"`.
- Values verified against WebKit `AVFoundationSoftLinkTest.mm` and public SDK header
  documentation.

### CoreServices AE / TEC (`87cf0b270`)
- `src/frameworks/CoreServices/include/AE/AE.h`
- `src/frameworks/CoreServices/src/AE/AEEvents.c`:
  `AEObjectInit()` with `pthread_once` idempotent initialization.
- `src/frameworks/CoreServices/include/CarbonCore/TextEncodingConverter.h`
- `src/frameworks/CoreServices/src/CarbonCore/TextEncodingConverter.cpp`:
  - Shared internet-name table; new `TECGetTextEncodingInternetName` reverse mapping
    returning Pascal strings (`utf-8`, `us-ascii`, etc.).
  - `TECCountAvailableSniffers` / `TECGetAvailableSniffers`: honest
    `kTECMissingTableErr` with zero count because Darling has no sniffer statistics tables
    (same policy as existing `TECGetWebTextEncodings`/`TECCreateSniffer`).

### CoreServices CSIdentity (`021a6b4fa`)
- `src/frameworks/CoreServices/include/OSServices/CSIdentity.h` (new)
- `src/frameworks/CoreServices/include/OSServices/CSIdentityQuery.h` (new)
- `src/frameworks/CoreServices/src/OSServices/CSIdentity.c` (new)
- `src/frameworks/CoreServices/include/OSServices/OSServices.h`
- `src/frameworks/CoreServices/src/OSServices/CMakeLists.txt`
- Real CoreFoundation-backed objects for current POSIX user identity and query; stable
  UUID derived from POSIX user name + uid when directory-service GeneratedUID is absent;
  implements `CSIdentityQueryCreateForCurrentUser`, `CSIdentityQueryExecute`,
  `CSIdentityQueryCopyResults`, `CSIdentityGetUUID`, `CSIdentityGetTypeID`,
  `CSIdentityQueryGetTypeID`, `CSIdentityGetClass`, `CSIdentityGetFullName`,
  `CSIdentityGetPosixName`.

### Cocotron CoreGraphics / AppKit / CoreText
- CoreGraphics PDF context keys (`b4f0d5ff9`):
  `CoreGraphics/CGPDFContext.m`, `CoreGraphics/include/CoreGraphics/CGPDFContext.h`.
- AppKit speech status constants (`d29e6e928`):
  `AppKit/NSSpeechSynthesizer.m`, `AppKit/include/AppKit/NSSpeechSynthesizer.h`.
- CoreText `NSFontCollection` relocation (`9c3575dd5`):
  moved `AppKit/NSFontCollection.m` -> `CoreText/NSFontCollection.m`; adjusted
  `AppKit/CMakeLists.txt`, `CoreText/CMakeLists.txt`, `CoreText/CTSPIConstants.c`;
  runtime `NSClassFromString` lookup for `NSFontDescriptor`.

### CoreFoundation (`f666493`, `54ad288`)
- `src/external/corefoundation/CFSocketStream.c`: new `CFStreamCreateBoundPair` with
  V1 read/write stream callbacks backed by a `socketpair`, including buffer-size hints,
  blocking read/write, `poll`-based can-read/can-write, EOF and error reporting.
- `src/external/corefoundation/CFURLConstants.c`:
  `kCFURLVolumeIsEncryptedKey = @"NSURLVolumeIsEncryptedKey"`.
- `src/external/corefoundation/NSURL.m`:
  `CFURLCreateBookmarkDataFromAliasRecord` converts Darling Alias Manager records
  (6-byte header + 26-byte body + UTF-8 path) into bookmark data via
  `CFURLCreateBookmarkData`; invalid/unsupported records return NULL.

## Build artifacts and isolation

- All changes are in the project source tree or its ignored `upstream/` submodules; no
  system package was installed and no Office binary was modified.
- Only `build-m2` was used for incremental builds; installs go to `opt/darling-m2`.
- Tests use project-local `tests/bin-m2` and `dprefix-m2`/`dprefix-m2-*`.
- Large logs in `logs/m2/` are zstd-compressed (`*.zst`); reports reference the compressed
  files and the small summary logs.
