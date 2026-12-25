# M2 — CoreText Font Support

## Scope

M2.3 implements `CTFontManagerCopyAvailablePostScriptNames` and the related CoreText
`NSFontCollection` class relocation required when PowerPoint lazy-binds
`_OBJC_CLASS_$_NSFontCollection` from `CoreText.framework`.

## 1. `CTFontManagerCopyAvailablePostScriptNames`

Implementation is in the cocotron submodule (`upstream/darling/src/external/cocotron`),
commit `47206dfe0`:

- Files:
  - `CoreText/CTFontManager.m` (+21 lines)
  - `CoreText/include/CoreText/CTFontManager.h` (+2 lines)
  - `CoreText/CTNotImplemented.c` (-1 stub entry)
- Behaviour:
  - Calls `O2FontCopyInstalledFaces(nil, nil, nil, nil)` to enumerate installed faces.
  - Reads each face's `postScriptName`; ignores missing/empty/non-string names.
  - Deduplicates case-insensitively while preserving the first display spelling.
  - Returns a sorted immutable `CFArray` of `CFString` PostScript names (+1 ownership).
- No empty stub or fake data is used; names come from the installed font enumeration
  backend used by CoreText/Onyx2D.

Darling pointer commit: `2bafb9b1e` (`Update cocotron: CoreText CTFontManagerCopyAvailablePostScriptNames implementation`).

## 2. `NSFontCollection` exported from CoreText

PowerPoint loads with a two-level binding that expects `_OBJC_CLASS_$_NSFontCollection`
in `CoreText.framework`. Apple's `CoreText.tbd` lists `NSFontCollection` and
`NSMutableFontCollection` as CoreText Objective-C classes. Previously Darling compiled
the implementation into AppKit only.

Implementation in cocotron commit `9c3575dd5`:

- Moved `AppKit/NSFontCollection.m` to `CoreText/NSFontCollection.m`.
- Removed `NSFontCollection.m` from AppKit's CMake source list and added it to CoreText's
  source list (with AppKit/QuartzCore header search paths for the existing public
  `NSFontCollection.h` declarations and `NS_EXTRA` layout macros).
- Removed the duplicate five `NSFontCollection*` constants from `CoreText/CTSPIConstants.c`;
  `CoreText/NSFontCollection.m` now defines the complete constant set in CoreText.
- Avoided a CoreText -> AppKit link-time dependency for `NSFontDescriptor`:
  `NSFontDescriptor` is resolved with `NSClassFromString(@"NSFontDescriptor")` and
  `objc_msgSend` for `fontDescriptorWithFontAttributes:`/`fontAttributes`. This keeps
  the framework dependency direction AppKit -> CoreText while preserving descriptor
  conversion when AppKit is loaded.
- CoreText now exports:
  - `_OBJC_CLASS_$_NSFontCollection`
  - `_OBJC_CLASS_$_NSMutableFontCollection`
  - `NSFontCollectionAllFonts`, `NSFontCollectionUser`, `NSFontCollectionFavorites`,
    `NSFontCollectionRecentlyUsed`, `NSFontCollectionDidChangeNotification`, and the
    other `NSFontCollection*` option/action/user-info constants.
- AppKit's existing `ApplicationServices` re-export already exposes CoreText to
  AppKit-only clients, so existing clients linking only AppKit still resolve the class.

Darling pointer commit: `05035e204`.

## Tests and evidence

### CoreText font enumeration (`tests/guest/coretext_font_names_test.m`)

Run in the M2 prefix (`logs/m2/run-m2_coretext_fonts.txt`, also `logs/m2/10-coretext-runtime.txt`):

- `CTFontManagerCopyAvailablePostScriptNames()` returns a non-NULL `CFArray`.
- Enumerated **1119** PostScript names; all are non-empty `CFString`s.
- No case-insensitive duplicates.
- Includes Chinese and Helvetica/known installed fonts (`contains_chinese=1`,
  `contains_helvetica=1`, `contains_known=1`).
- Names are accepted by `CTFontCreateWithName` and resolve back to the enumerated name
  (including Chinese font `MicrosoftYaHei`).
- 30 repeated calls return the same count; max RSS delta 768 KB.
- Marker: `CORETEXT_FONT_NAMES_TEST_OK fails=0`.

### `NSFontCollection` from CoreText (`tests/guest/nsfontcollection_coretext_test.m`)

Run in the M2 prefix (`logs/m2/run-m2_nsfontcollection.txt`, `logs/m2/23-nsfontcollection-runtime.txt`):

- `NSClassFromString(@"NSFontCollection")` and `@"NSMutableFontCollection"` are non-Nil.
- All `NSFontCollection*` string constants have expected values.
- `fontCollectionWithAllAvailableDescriptors` returns a collection; `matchingDescriptors`
  lists **1298** descriptors and elements are `NSFontDescriptor`.
- `fontCollectionWithName:NSFontCollectionAllFonts` resolves.
- `mutableCopy` returns `NSMutableFontCollection`; all-available collection has nil
  query descriptors; explicit query collection exposes its query descriptors.
- `allFontCollectionNames` includes `NSFontCollectionAllFonts`.
- Marker: `NSFONTCOLLECTION_CORETEXT_TEST_OK fails=0`.

The test binary links `-framework AppKit -framework Foundation` (no explicit CoreText),
confirming AppKit's re-export chain resolves the CoreText class.

## Provenance

- Existing `NSFontCollection` string values were already documented in the AppKit source
  as black-box observations on macOS 26.7.3/10.14.4; the relocation preserves those values.
- The new `NSFontDescriptor` dynamic lookup does not introduce new constants or guessed
  values.
- `CTFontManagerCopyAvailablePostScriptNames` uses the existing O2Font enumeration data;
  no hard-coded font list was added.
