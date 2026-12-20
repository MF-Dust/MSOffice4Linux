# M6 — XIM Chinese Input & UTF-8 Text Pipeline

## Investigation Findings

### Root Cause of `Failed to open XIM, falling back to im=none`
Probing inside Darling (`dprefix-m6`) against both the live KDE Plasma / XWayland desktop (`DISPLAY=:0` with Fcitx5 running) and headless `Xvfb :98` revealed:
1. **`darling shell` already passes through locale and IM variables**: `LANG=zh_CN.UTF-8`, `XMODIFIERS=@im=fcitx`, `DISPLAY=:0`, and `XAUTHORITY` all reach guest processes intact.
2. **On live desktop `DISPLAY=:0` (Fcitx5 active), `XOpenIM` already succeeds**:
   - `XSupportsLocale()` = `1`
   - `XSetLocaleModifiers("")` → `"@im=fcitx"`
   - `XOpenIM()` → valid `XIM` handle (`XLocaleOfIM=zh_CN.UTF-8`)
   - Fcitx5 advertises 5 input styles: `0x0104`, `0x0404` (`XIMPreeditNothing | XIMStatusNothing`), `0x0804`, `0x0408`, `0x0808`. `CGSX11InputMethod`'s `createInputContext()` cleanly falls back from `XIMPreeditCallbacks` to `0x0404` (`XIMPreeditNothing | XIMStatusNothing`).
3. **Why M4/M5 logs printed `Failed to open XIM, falling back to im=none`**:
   - Headless `Xvfb :98` has no XIM daemon (Fcitx5/IBus) running, yet inherited `XMODIFIERS=@im=fcitx` from the host shell, causing `XOpenIM` to fail and fall back to `@im=none`.

### Real Defects Found & Fixed in `CGSX11InputMethod.m` / `NSCGSInputMethod.m`
1. **`CoreGraphics/X11.backend/CGSX11InputMethod.m`**:
   - Called `setlocale(LC_CTYPE, "")` (with `"C.UTF-8"` fallback) before `XSetLocaleModifiers("")` so Darwin's own `LC_CTYPE` matches the host UTF-8 locale.
   - Checked `XSupportsLocale()` explicitly and logged `localeSupported=%d modifiers=%s` on fallback so headless vs desktop failures are unambiguous.
   - Fixed `preeditDrawCallback` to honor `draw->text->length` (`wcsnlen` / `strnlen` + `initWithBytes:length:encoding:`) instead of assuming NUL-terminated `XIMText` strings.
   - Fixed signed addition overflow check in `preeditReplaceCharactersFrom:` (`(NSUInteger)length > count - (NSUInteger)first`).
2. **`AppKit/NSCGSInputMethod.m`**:
   - Guarded `firstResponderChanged` and `candidateRectChanged` against querying non-modal windows while `[NSApp modalWindow]` is active (preventing premature `firstRectForCharacterRange:actualRange:` callbacks into Word's `mso40ui` during KWin focus delivery behind modal activation sheets).
3. **`tests/run_tests.sh`**:
   - Set `XMODIFIERS=@im=none` explicitly for headless `Xvfb :98` runs so automated CI logs reflect the intentional headless environment instead of noisy host-IM fallback warnings.

### Verified Event Dispatch Chain (UTF-8 Chinese)
- `CGSConnectionX11.m`: passes non-key events through `XFilterEvent(&event, None)`.
- `CGSX11Keyboard.m`: passes key events through `XFilterEvent(ev, None)`, handles forwarded synthetic commits via `textForKeyEvent:keySym:` → `CGSWindowX11` → `CGSX11InputContext` → `Xutf8LookupString()` (with `XBufferOverflow` dynamic resize) → UTF-8 `NSString`.
- `AppKit/NSTextInput.m`: `isInsertableText()` accepts CJK BMP and surrogate pair emoji characters; dispatches `insertText:replacementRange:` and `setMarkedText:selectedRange:replacementRange:` to `NSTextInputClient` (`NSTextView`).

## Guest Verification & Screenshots
- **Unit test**: `tests/m6/xim_text_input_test.m` — **`checks=20 fails=0`**:
  - `setlocale_lc_ctype`, `dlopen_native_libX11`, `libX11_xim_symbols`, `XOpenDisplay`, `XSupportsLocale`, `XOpenIM_fallback_none`
  - Preedit marked text (`nihao` → `你好`), commit, cancel (`@""`)
  - Mixed CJK/ASCII insertion (`"你好 World! 世界 2026"`)
  - Cursor movement (`moveToBeginningOfLine:`, `moveToEndOfLine:`, `moveRight:`) & backspace across ASCII and CJK
  - Emoji surrogate pair (`"🎉"`) insertion
  - `NSPasteboard` UTF-8 CJK round-trip & `NSTextView paste:`
- **Rendered screenshots (`logs/m6/`)**:
  - `logs/m6/xim-textview.png`: `NSTextView` rendering `"你好 World! 世界 2026 🎉"` and `"剪贴板中文测试 Paste OK"`.
  - `logs/m6/textedit-zh.png`: `TextEdit.app` opening `samples/m6/zh_test.txt`, rendering `"DarlingOffice M6 中文测试"`, `"Hello 你好世界 2026!"`, `"中英文混排与复制粘贴验证。"`.
