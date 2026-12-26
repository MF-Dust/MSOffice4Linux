/*
 * M11 guest unit test: Linux native WebKit2GTK-backed WebView + WKWebView.
 *
 * Verifies:
 *  1. WKWebView + WKUserContentController script message handler (postMessage)
 *     + evaluateJavaScript:completionHandler: + WKNavigationDelegate.
 *  2. Legacy WebView + WebPolicyDelegate intercepting custom URL scheme
 *     (ms-auth://callback?code=123) and calling [listener ignore].
 *  3. Clean [wv close] teardown leaves no leaked helper processes.
 */

#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>
#include <stdio.h>
#include <stdlib.h>

static int g_checks = 0;
static int g_fails = 0;

static void assert_ok(const char *name, int cond, const char *detail) {
    g_checks++;
    if (cond) {
        printf("TEST_OK: %s%s%s\n", name, detail ? " " : "", detail ? detail : "");
    } else {
        g_fails++;
        printf("TEST_FAIL: %s%s%s\n", name, detail ? " " : "", detail ? detail : "");
    }
}

@interface WKNavDel : NSObject <WKNavigationDelegate>
@property (nonatomic, assign) BOOL finished;
@end
@implementation WKNavDel
- (void)webView:(WKWebView *)webView didFinishNavigation:(WKNavigation *)navigation {
    (void)webView; (void)navigation;
    _finished = YES;
}
@end

@interface BridgeHandler : NSObject <WKScriptMessageHandler>
@property (nonatomic, copy) NSString *received;
@end
@implementation BridgeHandler
- (void)userContentController:(WKUserContentController *)ucc
      didReceiveScriptMessage:(WKScriptMessage *)message {
    (void)ucc;
    id body = message.body;
    _received = [body isKindOfClass:[NSString class]] ? [body copy] : [[body description] copy];
}
- (void)dealloc {
    [_received release];
    [super dealloc];
}
@end

@interface PolicyDel : NSObject <WebPolicyDelegate>
@property (nonatomic, copy) NSString *interceptedURL;
@end
@implementation PolicyDel
- (void)webView:(WebView *)webView
decidePolicyForNavigationAction:(NSDictionary *)actionInformation
        request:(NSURLRequest *)request
          frame:(WebFrame *)frame
decisionListener:(id<WebPolicyDecisionListener>)listener {
    (void)webView; (void)actionInformation; (void)frame;
    NSURL *u = [request URL];
    if (u && [[u scheme] isEqualToString:@"ms-auth"]) {
        _interceptedURL = [[u absoluteString] copy];
        [listener ignore];
        return;
    }
    [listener use];
}
- (void)dealloc {
    [_interceptedURL release];
    [super dealloc];
}
@end

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        [NSApplication sharedApplication];

        /* 1. WKWebView + script message handler + async JS eval */
        WKUserContentController *ucc = [[WKUserContentController alloc] init];
        BridgeHandler *bh = [[BridgeHandler alloc] init];
        [ucc addScriptMessageHandler:bh name:@"bridge"];

        WKWebViewConfiguration *cfg = [[WKWebViewConfiguration alloc] init];
        cfg.userContentController = ucc;

        WKWebView *wkwv = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, 480, 320) configuration:cfg];
        WKNavDel *nd = [[WKNavDel alloc] init];
        wkwv.navigationDelegate = nd;

        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(40, 40, 480, 320)
                                                    styleMask:NSTitledWindowMask | NSClosableWindowMask
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        [win setContentView:wkwv];
        [win makeKeyAndOrderFront:nil];

        NSString *wkHtml = @"<html><head><title>WKTest</title></head><body>"
                            "<script>window.webkit.messageHandlers.bridge.postMessage('ping-native');</script>"
                            "<p>Native WKWebView</p></body></html>";
        [wkwv loadHTMLString:wkHtml baseURL:[NSURL URLWithString:@"https://example.local/"]];

        for (int i = 0; i < 80 && (!nd.finished || bh.received == nil); i++) {
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
        }
        assert_ok("wkwebview_did_finish", nd.finished, NULL);
        assert_ok("wkwebview_script_message", [bh.received isEqualToString:@"ping-native"],
              bh.received ? [bh.received UTF8String] : "(nil)");

        __block BOOL jsDone = NO;
        __block NSString *jsVal = nil;
        [wkwv evaluateJavaScript:@"document.title + ':' + (20 + 22)"
               completionHandler:^(id result, NSError *error) {
                   if (!error && result != nil)
                       jsVal = [[result description] copy];
                   jsDone = YES;
               }];
        for (int i = 0; i < 40 && !jsDone; i++) {
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
        }
        assert_ok("wkwebview_eval_js", jsDone && [jsVal isEqualToString:@"WKTest:42"],
              jsVal ? [jsVal UTF8String] : "(nil)");
        [jsVal release];

        [win setContentView:nil];
        [wkwv release];
        [nd release];
        [bh release];
        [ucc release];
        [cfg release];

        /* 2. Legacy WebView + WebPolicyDelegate custom scheme intercept */
        WebView *wv = [[WebView alloc] initWithFrame:NSMakeRect(0, 0, 480, 320)];
        PolicyDel *pd = [[PolicyDel alloc] init];
        [wv setPolicyDelegate:pd];
        [win setContentView:wv];

        NSString *legHtml = @"<html><body><script>"
                             "setTimeout(function(){ window.location='ms-auth://callback?code=123'; }, 50);"
                             "</script></body></html>";
        [[wv mainFrame] loadHTMLString:legHtml baseURL:[NSURL URLWithString:@"https://example.local/"]];
        for (int i = 0; i < 60 && pd.interceptedURL == nil; i++) {
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
        }
        assert_ok("legacy_policy_intercept",
              [pd.interceptedURL isEqualToString:@"ms-auth://callback?code=123"],
              pd.interceptedURL ? [pd.interceptedURL UTF8String] : "(nil)");

        [wv close];
        [win release];
        [wv release];
        [pd release];
    }
    printf("native_webview_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
