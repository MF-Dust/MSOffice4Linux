/*
 * M6 guest unit test: real WebKit.framework (WebCore + WebKitLegacy + JSC) smoke test.
 *
 * Verifies WebView initialization, NSWindow integration (displayRootView,
 * _setShouldPostEventNotifications:, _hasKeyAppearance, _enableScreenUpdatesIfNeeded,
 * _oldFirstResponderBeforeBecoming, setBackgroundColor:), HTML/UTF-8 CJK loading,
 * and JavaScript evaluation via stringByEvaluatingJavaScriptFromString:.
 */

#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>
#include <stdio.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

int main(void) {
    int checks = 0;
    int fails = 0;
    @autoreleasepool {
        [NSApplication sharedApplication];
        WebView *wv = [[WebView alloc] initWithFrame:NSMakeRect(0, 0, 640, 480)];
        checks++;
        if (wv == nil || [wv mainFrame] == nil) {
            printf("TEST_FAIL: WebView init/mainFrame nil\n");
            fails++;
        } else {
            printf("TEST_OK: WebView_init_mainFrame (%p/%p)\n", wv, [wv mainFrame]);
        }

        NSString *html = @"<html><body style=\"font-family:sans-serif\">"
                          "<h1>DarlingOffice M6 Real WebKit OK</h1>"
                          "<p>中文 WebKit 渲染测试</p></body></html>";
        [[wv mainFrame] loadHTMLString:html baseURL:nil];

        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 640, 480)
                                                    styleMask:NSTitledWindowMask | NSClosableWindowMask
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        [win setTitle:@"M6 Real WebKit Smoke"];
        [win setContentView:wv];
        [win makeKeyAndOrderFront:nil];

        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.5]];

        NSString *h1 = [wv stringByEvaluatingJavaScriptFromString:
            @"document.querySelector(\"h1\") ? document.querySelector(\"h1\").innerText : \"\""];
        checks++;
        if (![h1 isEqualToString:@"DarlingOffice M6 Real WebKit OK"]) {
            printf("TEST_FAIL: JS_H1 mismatch: %s\n", h1 ? [h1 UTF8String] : "(nil)");
            fails++;
        } else {
            printf("TEST_OK: JS_H1=%s\n", [h1 UTF8String]);
        }

        NSString *p = [wv stringByEvaluatingJavaScriptFromString:
            @"document.querySelector(\"p\") ? document.querySelector(\"p\").innerText : \"\""];
        checks++;
        if (![p isEqualToString:@"中文 WebKit 渲染测试"]) {
            printf("TEST_FAIL: JS_CJK mismatch: %s\n", p ? [p UTF8String] : "(nil)");
            fails++;
        } else {
            printf("TEST_OK: JS_CJK=%s\n", [p UTF8String]);
        }

        [win release];
        [wv release];
    }
    printf("webkit_smoke_test: checks=%d fails=%d\n", checks, fails);
    return fails == 0 ? 0 : 1;
}

#pragma clang diagnostic pop
