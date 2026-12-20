# M4 — Main Window, Document Opening and the Sign-In Page

M3 stopped at the Office sign-in screen. M4 gets past it into the application
itself: all three applications reach their main window, and Word opens a local
`.docx` and renders a document window.

## 1. What the "Sign In to Activate Office" page really offers

M3 recorded the sign-in page as a dead end. It is not: Office ships a legitimate
"skip" path, and it is present in the shipped resources.

From `setupui_bundle.bundle/Contents/Resources/en.lproj/LocalizableGemini.strings`
(an Apple binary plist, 513 keys):

| Key | Value |
|---|---|
| `GetStarted/SubtitleSignIn` | `Sign In to Activate Office` |
| `GetStarted/DescriptionSignIn` | `Sign in with the Microsoft account that you used to purchase Office or with the account assigned to you by your work or school.` |
| `GetStarted/ButtonSkip` | `Skip sign in` |
| `GetStarted/ButtonSkipBuyLater` | `Skip for now` |
| `GetStarted/ButtonBuy` | `Buy Office 365` |
| `Button_Title/SignIn` | `Sign In` |
| `BuyUse/LinkButtonSkip` | `Skip for now` |
| `SignIn/UseForFree` | `Sign in later` |
| `ActivateBuy/ActivateViewForFree` | `View for Free` |

The panel that a given Office build shows is chosen by
`-[GetStartedViewController GetGetStartedPanelMappingNameFromVariant]` in `mso99`,
whose 11-entry jump table resolves to:

```
variant  1 -> GetStarted_VL
variant  2 -> GetStarted_BuySignIn
variant  3 -> GetStarted_BuySignIn_InApp
variant  4 -> GetStarted_BuySignIn_InApp_Outlook
variant  5 -> GetStarted_BuySignIn_InApp_AppStore
variant  6 -> GetStarted_BuySignIn_InApp_AppStore_Outlook
variant  7 -> GetStarted_RenewSignIn
variant  8 -> GetStarted_RenewSignIn_Outlook
variant  9 -> GetStarted_SignInCreateOnly
variant 10 -> GetStarted_SignInCreateOneNote
variant 11 -> GetStarted_SignInCreateOneNote_E1
default    -> GetStarted_SignIn          <- the variant this install takes
```

`-[GetStartedViewController updateContent:]` then fills the panel from
`GetStarted/SubtitleSignIn`, `GetStarted/DescriptionSignIn` and
`Button_Title/SignIn` for that variant, which is exactly the page M3 saw.

### Why the skip button was invisible, and the fix

The sign-in panel is `LayoutView.nib`. Its three buttons (`button1` = Sign In,
`button2`, `linkButton`) are drawn with a **three-part image** (a stretched
centre between two caps). Darling's `NSDrawThreePartImage` was:

```c
void NSDrawThreePartImage(...) { NSUnimplementedFunction(); }
void NSDrawNinePartImage(...)  { NSUnimplementedFunction(); }
```

So the two cap images were drawn and the centre fill never was, which is why the
M3 screenshots show two thin blue bars where buttons should be
(`logs/m4/word-signin.png`).

Both functions are now implemented in `AppKit/NSCell.m`
(cocotron `b530b090c`, declaration of the nine-part form in `5a06a4923`), with a
guest test: `tests/m4/nsdrawparts_test.m` draws into an offscreen bitmap and
checks the pixels — caps, centre, edges and corners, plus the degenerate cases
(a frame smaller than both caps, a nil image). 13 checks pass
(`logs/m4/run-nsdrawparts.txt`).

## 2. Reaching the main window

With the keychain fixed (`M4-KEYCHAIN.md`) the applications no longer stall on
`SecItemAdd`, and with `NSDrawThreePartImage` implemented the panels draw
completely. All three now reach their main window and the sign-in page:

| App | Main window | Screenshot |
|---|---|---|
| Microsoft Word | `0x400004 map_state=2 geometry=350,105 580x695 title='Word 2016 for Mac'` | `logs/m4/word-onboarding.png` (What's New), `logs/m4/word-signin.png` (sign-in) |
| Microsoft Excel | same geometry, `title='Excel 2016 for Mac'` | `logs/m3/regress-excel-onboarding.png`, `logs/m3/regress-excel-signin.png` |
| Microsoft PowerPoint | same geometry, `title='PowerPoint 2016 for Mac'` | `logs/m3/regress-powerpoint-onboarding.png`, `logs/m3/regress-powerpoint-signin.png` |

The window is the Office first-run flow, not a blank frame: the onboarding page
lists the release features with their icons, the title is localised, and the
sign-in page shows the Office logo, the heading and the instructions. The UI was
also dumped object by object (`tests/m4/ui_probe.mm`, `M4_UI_DUMP`) to confirm
what is on screen is real AppKit views, e.g.:

```
WINDOW class=NSWindow title="Word 2016 for Mac" frame=350.0,224.0 580.0x695.0 visible=1 key=1 main=1
  controller=SetupWindowController
    NSTextField string="What's New in Word"
    NSButton    action=clickStartButton: target=WhatsNewSubViewController axlabel="Get started"
    RolloverButton action=backButtonClicked: target=SetupWindowController axlabel="Back"
```

### Advancing past the first screen

`tools/x11_click.py` sends an XTEST click at the "Get started" button
(root coordinates 638,676). The window then switches to the sign-in panel; the
two screenshots differ, which is what `tests/run_m3.sh` asserts
(`app_*_signin_transition`).

### Skipping sign-in is not reachable in this build

`Skip sign in` / `Skip for now` exist as localised strings, but the panel this
install selects (`GetStarted_SignIn`, the default variant) does not put them on
screen: the UI dump of `LayoutView` shows `button1` ("Sign In") visible and the
`button2` / `linkButton` controls **hidden** with the placeholder title
`!!! Missing localized strings here !!!`. Clicking where they would be does
nothing. So there is no legitimate on-screen skip entry for this variant, and M4
does not fake one: the sign-in gate is left as Office intends.

## 3. Opening a document

Word is started with a locally built, minimal but valid `.docx`
(`samples/m4/sample.docx`: `[Content_Types].xml`, `_rels/.rels`,
`word/document.xml` with one paragraph). No Office binary is modified and no
licensing state is touched.

Result: **the document window opens and renders**, then the process dies in a
use-after-free that is still unresolved (section 5). The window evidence:

```
window=0x400004 map_state=2 geometry=0,33 800x600 title='Window'
window=0x400017 map_state=2 geometry=0,0 1280x22 title=''
```

`logs/m4/doc-window.png` shows it: the macOS menu bar with the real Word menus
(`Microsoft Word · File · Edit · View · Insert · Format · Tools · Table · Window ·
Help`), the window chrome with the traffic lights, the **Share** control and its
collapse chevron, the blue document background, and — importantly — the
**`Activate` bar** on both sides of the window, which is Office reporting that the
document is open but not licensed. The first-run "What's New in Word" page is
drawn over it because the run also enters the setup flow.

So the document was read: Office opened the package, found the main document
part, created a document window and laid out its chrome. What it did not get to
is the page content itself.

Reproduction rate: the window appears in roughly one run in four. In the other
runs Word dies in the nib-loading use-after-free before mapping a window, so
`tests/m4_doc_open.sh` tries up to three times and records the attempt count. The
regression passes when a window is mapped and its detail carries the crash flag,
so both facts stay visible (`logs/m4/run-summary.tsv`:

```
doc_open_word  PASS  window=1 crash=1 attempts=1 screenshot=logs/m4/doc-open.png
```

## 4. Defects fixed on the way

Each has a guest test; see `M4-PATCHES.md` for the commits.

| Defect | Symptom | Fix |
|---|---|---|
| `NSDrawThreePartImage` / `NSDrawNinePartImage` unimplemented | sign-in buttons drew as two thin bars | implemented in `NSCell.m` |
| `-[NSControl setBaseWritingDirection:]` missing | `-[CUINSTextField setBaseWritingDirection:]: unrecognized selector`, raised during `SetupUI_ShowUIFlow` and fatal | added, delegating to the cell |
| `NSControl ignoresMultiClick` missing | `-[CUICircularFlyoutAnchor setIgnoresMultiClick:]: unrecognized selector` while building the ribbon | added (stored on `NSControlAuxiliary`) |
| `NSMatrix addRowWithCells:` missing | `-[FileUINavMatrix addRowWithCells:]: unrecognized selector` | added |
| `-[NSDateFormatter dateFromString:]` with nil | SIGSEGV in `CFStringGetLength` from `SetupUI_ShouldShowEndOfSupportMsgBar` | nil returns nil; `CFDateFormatterGetAbsoluteTimeFromString` rejects NULL |
| `updateTrackingAreas` recursion | 128-frame stack overflow (`ud2` inside `MsoReleasePDFObj`), PowerPoint/Word startup | re-entrancy guard in `NSButton`; the cell's value setter no longer asks for another update |
| vImage operations missing | `Symbol not found: _vImageDilate_ARGBFFFF` | premultiply/unpremultiply, vertical reflect, histogram, dilate implemented |
| crash harness frame walk | handler itself faulted on Office's `rbp = 0x8`, losing the real report | walk bounded by the thread's stack |

## 5. The unresolved failure

Opening a document (and, intermittently, plain PowerPoint startup) ends in a
use-after-free while a nib is being instantiated:

```
#0  libobjc.A.dylib   objc_release+0x40
#1  libobjc.A.dylib   AutoreleasePoolPage::releaseUntil(objc_object**)+0x148
#2  libobjc.A.dylib   AutoreleasePoolPage::pop(void*)+0xc8
#3  Foundation        -[NSAutoreleasePool drain]+0x12
#4  AppKit            -[NSNib _instantiateWithNameTable]+0xaff
#5  AppKit            -[NSNib instantiateNibWithExternalNameTable:]+0x2a
#6  AppKit            +[NSBundle(NSNibLoading) loadNibFile:externalNameTable:withZone:]+0x1a8
#7  AppKit            -[NSWindowController loadWindow]+0x100
```

`objc_release` is called on an object whose `isa` has been overwritten
(`RDI = 0x7f…` but `RAX`/`RCX` hold a garbage `isa` such as `0x88080000`), so the
pool holds a pointer to freed memory. Details and what has been ruled out are in
`M4-BLOCKERS.md`.

A second, separate crash appears once that one is out of the way: `NSCopyObject`
→ `_objectCopyFromZone` while `-[NSGraphicsContext saveGraphicsState]` copies the
graphics state (`O2GStateCopyWithZone` → `O2ClipStateCreateCopy`).

## 6. Evidence index

| Path | What it shows |
|---|---|
| `logs/m4/word-onboarding.png` | Word main window, "What's New in Word" |
| `logs/m4/word-signin.png` | Word sign-in page (before the three-part image fix) |
| `logs/m4/word-ui-fixed-signin.png` | the same page after it |
| `logs/m4/doc-window.png` | **document window open**, menu bar, Share, Activate bar |
| `logs/m4/doc-open-windows.txt` | the X11 geometry of that window |
| `logs/m4/doc-open-crash.log` | the use-after-free that follows |
| `logs/m4/word-docarg*-crash.log` | the crash sequence across the fixes |
| `logs/m4/run-nsdrawparts.txt`, `run-appkit_m4.txt` | guest tests for the AppKit fixes |
| `logs/m4/run-summary.tsv` | the regression result |
