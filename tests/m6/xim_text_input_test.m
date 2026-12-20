/*
 * M6 guest unit test: XIM / locale / UTF-8 Chinese & mixed text input.
 *
 * Verifies:
 *  1. Locale initialization (LC_CTYPE "" / "C.UTF-8") and libX11 XSupportsLocale,
 *     XSetLocaleModifiers("@im=none"), XOpenIM, XCloseIM when DISPLAY is set.
 *  2. NSTextInputContext / NSTextView full Chinese/English mixed input flow:
 *     - setMarkedText:selectedRange:replacementRange: (preedit composition)
 *     - update/cancel composition (unmarkText / empty marked text)
 *     - insertText:replacementRange: (CJK + ASCII + emoji surrogate pairs)
 *     - deleteBackward: (backspace across CJK & ASCII)
 *     - cursor movement (moveLeft:, moveRight:, moveToBeginningOfLine:, moveToEndOfLine:)
 *     - copy/paste round-trip via NSPasteboard generalPasteboard (UTF-8 CJK)
 *  3. Optional M6_HOLD=1 keeps the NSTextView window mapped briefly so Xvfb
 *     screenshots can capture rendered Chinese/English mixed text.
 */

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;

static void assert_ok(int ok, const char *name, const char *detail) {
    g_checks++;
    if (!ok) {
        g_fails++;
        printf("TEST_FAIL: %s (%s)\n", name, detail ? detail : "");
    } else {
        printf("TEST_OK: %s\n", name);
    }
}

static void check_x11_xim_if_display(void) {
    const char *dpy = getenv("DISPLAY");
    if (!dpy || !dpy[0]) {
        printf("TEST_SKIP: DISPLAY unset\n");
        return;
    }
    const char *sl = setlocale(LC_CTYPE, "");
    if (!sl) sl = setlocale(LC_CTYPE, "C.UTF-8");
    assert_ok(sl != NULL, "setlocale_lc_ctype", sl ? sl : "null");

    void *h = dlopen("/usr/lib/native/libX11.dylib", RTLD_LAZY);
    assert_ok(h != NULL, "dlopen_native_libX11", h ? "ok" : dlerror());
    if (!h) return;

    void *(*xopen)(const char *) = dlsym(h, "XOpenDisplay");
    int (*xclose)(void *) = dlsym(h, "XCloseDisplay");
    int (*xsup)(void) = dlsym(h, "XSupportsLocale");
    char *(*xmod)(const char *) = dlsym(h, "XSetLocaleModifiers");
    void *(*xim_open)(void *, void *, char *, char *) = dlsym(h, "XOpenIM");
    int (*xim_close)(void *) = dlsym(h, "XCloseIM");

    assert_ok(xopen && xclose && xsup && xmod && xim_open && xim_close,
          "libX11_xim_symbols", "required XIM functions resolved");
    if (!(xopen && xclose && xsup && xmod && xim_open && xim_close)) return;

    void *d = xopen(NULL);
    assert_ok(d != NULL, "XOpenDisplay", dpy);
    if (!d) return;

    assert_ok(xsup() != 0, "XSupportsLocale", "expected true for UTF-8 locale");

    // Verify @im=none always opens a valid XIM even without Fcitx5/IBus daemon.
    const char *ret = xmod("@im=none");
    void *im = xim_open(d, NULL, NULL, NULL);
    assert_ok(ret != NULL && im != NULL, "XOpenIM_fallback_none", ret ? ret : "null");
    if (im) xim_close(im);

    xclose(d);
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        check_x11_xim_if_display();

        NSRect frame = NSMakeRect(120, 120, 640, 320);
        NSWindow *win = [[NSWindow alloc]
            initWithContentRect:frame
                      styleMask:(NSTitledWindowMask | NSClosableWindowMask | NSResizableWindowMask)
                        backing:NSBackingStoreBuffered
                          defer:NO];
        [win setTitle:@"DarlingOffice M6 XIM/UTF-8 测试"];

        NSTextView *tv = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 640, 320)];
        NSFont *font = [NSFont fontWithName:@"Microsoft YaHei" size:20.0];
        if (!font) font = [NSFont systemFontOfSize:20.0];
        [tv setFont:font];
        [[win contentView] addSubview:tv];
        [win makeFirstResponder:tv];

        // 1. Preedit marked text (pinyin -> Chinese commit)
        [tv setMarkedText:@"nihao"
            selectedRange:NSMakeRange(5, 0)
         replacementRange:NSMakeRange(NSNotFound, 0)];
        assert_ok([tv hasMarkedText], "preedit_has_marked_text", "nihao");
        assert_ok([[tv string] isEqualToString:@"nihao"], "preedit_visible_string",
              [[tv string] UTF8String]);

        // Update preedit text
        [tv setMarkedText:@"你好"
            selectedRange:NSMakeRange(2, 0)
         replacementRange:NSMakeRange(NSNotFound, 0)];
        assert_ok([[tv string] isEqualToString:@"你好"], "preedit_updated_cjk",
              [[tv string] UTF8String]);

        // Commit composition (replaces marked text)
        [tv insertText:@"你好" replacementRange:NSMakeRange(NSNotFound, 0)];
        assert_ok(![tv hasMarkedText], "commit_clears_marked_text", "committed");
        assert_ok([[tv string] isEqualToString:@"你好"], "commit_cjk_string",
              [[tv string] UTF8String]);

        // 2. Cancel composition (empty marked text removes preedit)
        [tv setMarkedText:@"ceshi"
            selectedRange:NSMakeRange(5, 0)
         replacementRange:NSMakeRange(NSNotFound, 0)];
        [tv setMarkedText:@""
            selectedRange:NSMakeRange(0, 0)
         replacementRange:NSMakeRange(NSNotFound, 0)];
        assert_ok(![tv hasMarkedText], "cancel_clears_marked_text", "cancelled");
        assert_ok([[tv string] isEqualToString:@"你好"], "cancel_restores_text",
              [[tv string] UTF8String]);

        // 3. Mixed Chinese / English / punctuation insert
        [tv insertText:@" World! 世界 2026" replacementRange:NSMakeRange(NSNotFound, 0)];
        NSString *expected = @"你好 World! 世界 2026";
        assert_ok([[tv string] isEqualToString:expected], "mixed_cjk_ascii_insert",
              [[tv string] UTF8String]);

        // 4. Cursor movement + backspace
        [tv moveToEndOfLine:nil];
        [tv deleteBackward:nil]; // delete '6'
        assert_ok([[tv string] isEqualToString:@"你好 World! 世界 202"], "backspace_ascii",
              [[tv string] UTF8String]);

        [tv moveToBeginningOfLine:nil];
        [tv moveRight:nil];
        [tv moveRight:nil]; // after "你好"
        [tv deleteBackward:nil]; // delete '好'
        assert_ok([[tv string] isEqualToString:@"你 World! 世界 202"], "cursor_move_and_backspace_cjk",
              [[tv string] UTF8String]);
        [tv insertText:@"好" replacementRange:NSMakeRange(NSNotFound, 0)];
        assert_ok([[tv string] isEqualToString:@"你好 World! 世界 202"], "reinsert_cjk_middle",
              [[tv string] UTF8String]);

        // 5. Surrogate pair (UTF-16 length 2) insert & delete
        [tv moveToEndOfLine:nil];
        [tv insertText:@"6 🎉" replacementRange:NSMakeRange(NSNotFound, 0)];
        assert_ok([[tv string] isEqualToString:@"你好 World! 世界 2026 🎉"], "insert_emoji_surrogate",
              [[tv string] UTF8String]);

        // 6. Copy / Paste UTF-8 CJK round-trip via NSPasteboard
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        NSString *sample = @"剪贴板中文测试 Paste OK";
        BOOL wrote = [pb setString:sample forType:NSPasteboardTypeString];
        NSString *readBack = [pb stringForType:NSPasteboardTypeString];
        assert_ok(wrote && [sample isEqualToString:readBack], "pasteboard_utf8_cjk_roundtrip",
              readBack ? [readBack UTF8String] : "(nil)");

        // Paste directly into NSTextView
        [tv insertText:@"\n" replacementRange:NSMakeRange(NSNotFound, 0)];
        [tv paste:nil];
        assert_ok([[tv string] containsString:sample], "textview_paste_utf8_cjk",
              [[tv string] UTF8String]);

        // Keep window visible when M6_HOLD=1 for Xvfb screenshot verification
        if (getenv("M6_HOLD")) {
            [win makeKeyAndOrderFront:nil];
            [NSApp activateIgnoringOtherApps:YES];
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.5]];
        }

        [tv release];
        [win release];
    }

    printf("xim_text_input_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
