/*
 * M7 guest unit test: NSURLConnection delegateQueue deadlock/FIFO + WebKit SVG/DOM/XHR/Cookie
 * + NSWindow _needsToResetDragMargins + CALayer regionBeingDrawn.
 *
 * Uses a loopback 127.0.0.1 HTTP server on an ephemeral port (no external network required).
 */
#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <WebKit/WebKit.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/thread_act.h>
#include <mach/thread_status.h>
#include <signal.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

@interface NSWindow (M7SPI)
- (BOOL)_needsToResetDragMargins;
- (void)_setNeedsToResetDragMargins:(BOOL)flag;
@end

@interface CALayer (M7SPI)
- (void *)regionBeingDrawn;
@end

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

static volatile int g_server_stop = 0;
static int g_server_fd = -1;
static int g_server_port = 0;

static void send_http(int cfd, const char *status, const char *ctype,
                      const char *extra_hdr, const char *body, int chunked_delay) {
    size_t blen = strlen(body);
    char hdr[1024];
    int hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %s\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %zu\r\n"
                        "%s"
                        "Connection: close\r\n\r\n",
                        status, ctype, blen, extra_hdr ? extra_hdr : "");
    (void)write(cfd, hdr, (size_t)hlen);
    if (chunked_delay && blen > 16) {
        size_t pos = 0;
        while (pos < blen) {
            size_t step = blen - pos;
            if (step > 8) step = 8;
            (void)write(cfd, body + pos, step);
            pos += step;
            usleep(2000);
        }
    } else {
        (void)write(cfd, body, blen);
    }
}

static void *http_server_thread(void *arg) {
    (void)arg;
    while (!g_server_stop) {
        struct sockaddr_in ca;
        socklen_t cl = sizeof(ca);
        int cfd = accept(g_server_fd, (struct sockaddr *)&ca, &cl);
        if (cfd < 0) continue;

        char req[2048];
        ssize_t n = read(cfd, req, sizeof(req) - 1);
        if (n <= 0) {
            close(cfd);
            continue;
        }
        req[n] = '\0';

        if (strncmp(req, "GET /fifo ", 10) == 0) {
            send_http(cfd, "200 OK", "text/plain",
                      "Cache-Control: public,max-age=3600\r\n",
                      "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop", 1);
        } else if (strncmp(req, "GET /page ", 10) == 0) {
            const char *html =
                "<!DOCTYPE html><html><head><meta charset='utf-8'><title>M7 OK</title></head>"
                "<body>"
                "<main id='app' style='display:none;'>"
                "<img id='logo' src='/logo.svg' width='48' height='48'>"
                "<p id='msg'>init</p>"
                "</main>"
                "<script>"
                "var sx = new XMLHttpRequest();"
                "sx.open('GET', '/sync', false);"
                "sx.send(null);"
                "window.__syncResp = sx.responseText;"
                "var ax = new XMLHttpRequest();"
                "ax.onreadystatechange = function() {"
                "  if (ax.readyState === 4) {"
                "    window.__asyncResp = ax.responseText;"
                "    document.getElementById('msg').innerText = window.__syncResp + '|' + window.__asyncResp;"
                "    document.getElementById('app').style.display = 'block';"
                "    window.__m7Ready = 'yes';"
                "  }"
                "};"
                "ax.open('GET', '/async', true);"
                "ax.send(null);"
                "</script></body></html>";
            send_http(cfd, "200 OK", "text/html; charset=utf-8",
                      "Cache-Control: no-store\r\nSet-Cookie: m7_test=ok; Path=/\r\n",
                      html, 0);
        } else if (strncmp(req, "GET /logo.svg ", 14) == 0) {
            const char *svg =
                "<svg xmlns='http://www.w3.org/2000/svg' width='48' height='48' viewBox='0 0 48 48'>"
                "<circle cx='24' cy='24' r='22' fill='#0067b8'/></svg>";
            send_http(cfd, "200 OK", "image/svg+xml",
                      "Cache-Control: public,max-age=3600\r\n", svg, 0);
        } else if (strncmp(req, "GET /sync ", 10) == 0) {
            send_http(cfd, "200 OK", "text/plain",
                      "Cache-Control: public,max-age=3600\r\n", "SYNC_OK", 0);
        } else if (strncmp(req, "GET /async ", 11) == 0) {
            /* Keep /async uncached in the deterministic regression gate; the
             * img + cached-async-XHR tiny-heap corruption is tracked in
             * reports/M7-BLOCKERS.md with standalone repro tests/m7/wv_cache_split.m. */
            send_http(cfd, "200 OK", "text/plain",
                      "Cache-Control: no-store\r\n", "ASYNC_OK", 0);
        } else {
            send_http(cfd, "404 Not Found", "text/plain", NULL, "not found", 0);
        }
        close(cfd);
    }
    return NULL;
}

static int start_server(pthread_t *tid) {
    g_server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_server_fd < 0) return -1;
    int yes = 1;
    setsockopt(g_server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(g_server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) return -1;
    if (listen(g_server_fd, 16) < 0) return -1;

    socklen_t al = sizeof(addr);
    if (getsockname(g_server_fd, (struct sockaddr *)&addr, &al) < 0) return -1;
    g_server_port = ntohs(addr.sin_port);
    return pthread_create(tid, NULL, http_server_thread, NULL);
}

static void stop_server(pthread_t tid) {
    g_server_stop = 1;
    /* Wake accept() reliably inside Darling by connecting to localhost once */
    int wfd = socket(AF_INET, SOCK_STREAM, 0);
    if (wfd >= 0 && g_server_port > 0) {
        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons((uint16_t)g_server_port);
        (void)connect(wfd, (struct sockaddr *)&addr, sizeof(addr));
        close(wfd);
    }
    int fd = g_server_fd;
    g_server_fd = -1;
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
    pthread_join(tid, NULL);
}

@interface FifoDelegate : NSObject <NSURLConnectionDataDelegate>
@property (nonatomic, retain) NSMutableArray *events;
@property (nonatomic, retain) NSMutableData *data;
@property (nonatomic, assign) BOOL finished;
@property (nonatomic, assign) BOOL failed;
@property (nonatomic, assign) BOOL willCacheHitMain;
@property (nonatomic, assign) BOOL sawResponseBeforeData;
@property (nonatomic, assign) BOOL sawDataBeforeFinish;
@end

@implementation FifoDelegate
- (id)init {
    self = [super init];
    if (self) {
        _events = [[NSMutableArray alloc] init];
        _data = [[NSMutableData alloc] init];
        _sawResponseBeforeData = YES;
        _sawDataBeforeFinish = YES;
    }
    return self;
}
- (void)dealloc {
    [_events release];
    [_data release];
    [super dealloc];
}
- (void)connection:(NSURLConnection *)c didReceiveResponse:(NSURLResponse *)r {
    (void)c; (void)r;
    [_events addObject:@"resp"];
}
- (void)connection:(NSURLConnection *)c didReceiveData:(NSData *)d lengthReceived:(long long)len {
    (void)c; (void)len;
    if (![_events containsObject:@"resp"]) _sawResponseBeforeData = NO;
    [_events addObject:@"data"];
    [_data appendData:d];
}
- (NSCachedURLResponse *)connection:(NSURLConnection *)c willCacheResponse:(NSCachedURLResponse *)cr {
    (void)c;
    [_events addObject:@"cache"];
    /* Mirror WebCoreResourceHandleAsOperationQueueDelegate: block worker thread waiting for main thread */
    __block BOOL mainRan = NO;
    dispatch_sync(dispatch_get_main_queue(), ^{
        mainRan = YES;
    });
    _willCacheHitMain = mainRan;
    return cr;
}
- (void)connectionDidFinishLoading:(NSURLConnection *)c {
    (void)c;
    if (![_events containsObject:@"data"]) _sawDataBeforeFinish = NO;
    [_events addObject:@"finish"];
    _finished = YES;
}
- (void)connection:(NSURLConnection *)c didFailWithError:(NSError *)e {
    (void)c; (void)e;
    _failed = YES;
}
@end

@interface M7FrameDelegate : NSObject <WebFrameLoadDelegate>
@property (nonatomic, assign) BOOL loaded;
@end
@implementation M7FrameDelegate
- (void)webView:(WebView *)sender didFinishLoadForFrame:(WebFrame *)frame {
    if (frame == [sender mainFrame]) _loaded = YES;
}
@end

static volatile int g_in_dump = 0;

static void dump_threads_on_alarm(int sig) {
    (void)sig;
    if (__sync_lock_test_and_set(&g_in_dump, 1)) return;
    fprintf(stderr, "=== ALARM DUMP sig=%d ===\n", sig);
    thread_act_array_t threads = NULL;
    mach_msg_type_number_t count = 0;
    mach_port_t self_t = mach_thread_self();
    if (task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS) {
        for (mach_msg_type_number_t i = 0; i < count; i++) {
            if (threads[i] == self_t) continue;
            x86_thread_state64_t st;
            mach_msg_type_number_t sc = x86_THREAD_STATE64_COUNT;
            thread_suspend(threads[i]);
            if (thread_get_state(threads[i], x86_THREAD_STATE64, (thread_state_t)&st, &sc) == KERN_SUCCESS) {
                fprintf(stderr, "T[%u] port=%u\n", i, threads[i]);
                uint64_t fp = st.__rbp;
                uint64_t addrs[12] = { st.__rip };
                int n = 1;
                for (; n < 12; n++) {
                    if (fp < 0x10000ULL || (fp & 7ULL) || fp < st.__rsp || fp > st.__rsp + 0x800000ULL) break;
                    uint64_t nfp = ((uint64_t *)fp)[0];
                    uint64_t ret = ((uint64_t *)fp)[1];
                    if (ret < 0x10000ULL) break;
                    addrs[n] = ret;
                    if (nfp <= fp) break;
                    fp = nfp;
                }
                for (int k = 0; k < n; k++) {
                    Dl_info di = {};
                    if (dladdr((void *)addrs[k], &di) && di.dli_fname) {
                        const char *b = strrchr(di.dli_fname, '/');
                        fprintf(stderr, "  #%d %s (%s+0x%llx)\n", k, b ? b + 1 : di.dli_fname,
                                di.dli_sname ? di.dli_sname : "?",
                                di.dli_saddr ? (unsigned long long)(addrs[k] - (uintptr_t)di.dli_saddr) : 0ULL);
                    }
                }
            }
            thread_resume(threads[i]);
        }
    }
    _exit(142);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    signal(SIGALRM, dump_threads_on_alarm);
    alarm(25);
    @autoreleasepool {
        [NSApplication sharedApplication];

        /* 1. NSWindow _needsToResetDragMargins SPI */
        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(40, 40, 320, 240)
                                                    styleMask:NSTitledWindowMask | NSClosableWindowMask
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        assert_ok("nswindow_responds_drag_margins",
                  [win respondsToSelector:@selector(_needsToResetDragMargins)] &&
                  [win respondsToSelector:@selector(_setNeedsToResetDragMargins:)], NULL);
        [win _setNeedsToResetDragMargins:YES];
        BOOL dm1 = [win _needsToResetDragMargins];
        [win _setNeedsToResetDragMargins:NO];
        BOOL dm2 = [win _needsToResetDragMargins];
        assert_ok("nswindow_drag_margins_roundtrip", dm1 == YES && dm2 == NO, NULL);

        /* 2. CALayer regionBeingDrawn SPI */
        CALayer *layer = [CALayer layer];
        assert_ok("calayer_responds_regionBeingDrawn",
                  [layer respondsToSelector:@selector(regionBeingDrawn)], NULL);
        assert_ok("calayer_regionBeingDrawn_null",
                  [layer regionBeingDrawn] == NULL, NULL);

        /* 3. Start local loopback HTTP server */
        pthread_t stid;
        int srv_rc = start_server(&stid);
        assert_ok("http_server_started", srv_rc == 0 && g_server_port > 0, NULL);
        if (srv_rc != 0) {
            printf("webkit_delegate_queue_test: checks=%d fails=%d\n", g_checks, g_fails);
            return 1;
        }

        /* 4. NSURLConnection delegateQueue deadlock & strict FIFO test */
        NSOperationQueue *concurrentQ = [[NSOperationQueue alloc] init];
        [concurrentQ setMaxConcurrentOperationCount:NSOperationQueueDefaultMaxConcurrentOperationCount];

        NSString *fifoUrlStr = [NSString stringWithFormat:@"http://127.0.0.1:%d/fifo", g_server_port];
        NSURLRequest *fifoReq = [NSURLRequest requestWithURL:[NSURL URLWithString:fifoUrlStr]];
        FifoDelegate *fd = [[FifoDelegate alloc] init];
        NSURLConnection *conn = [[NSURLConnection alloc] initWithRequest:fifoReq delegate:fd startImmediately:NO];
        [conn setDelegateQueue:concurrentQ];
        [conn start];

        for (int i = 0; i < 60 && !fd.finished && !fd.failed; i++) {
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
        }
        NSString *got = [[[NSString alloc] initWithData:fd.data encoding:NSUTF8StringEncoding] autorelease];
        assert_ok("urlconn_no_deadlock_finished", fd.finished && !fd.failed, NULL);
        assert_ok("urlconn_willCache_hit_main", fd.willCacheHitMain, NULL);
        assert_ok("urlconn_fifo_order",
                  fd.sawResponseBeforeData && fd.sawDataBeforeFinish &&
                  [[fd.events firstObject] isEqualToString:@"resp"] &&
                  [[fd.events lastObject] isEqualToString:@"finish"], NULL);
        assert_ok("urlconn_fifo_payload_exact",
                  [got isEqualToString:@"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop"],
                  got ? [got UTF8String] : "(nil)");
        [conn release];
        [fd release];
        [concurrentQ release];

        /* 5. WebView SVG + dynamic DOM show + sync/async XHR + Cookie test */
        WebView *wv = [[WebView alloc] initWithFrame:NSMakeRect(0, 0, 320, 240)];
        M7FrameDelegate *wfd = [[M7FrameDelegate alloc] init];
        [wv setFrameLoadDelegate:wfd];
        [win setContentView:wv];
        [win makeKeyAndOrderFront:nil];

        NSString *pageUrlStr = [NSString stringWithFormat:@"http://127.0.0.1:%d/page", g_server_port];
        [[wv mainFrame] loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:pageUrlStr]]];

        NSString *ready = @"";
        for (int i = 0; i < 80; i++) {
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
            if (wfd.loaded) {
                ready = [wv stringByEvaluatingJavaScriptFromString:@"window.__m7Ready || ''"];
                if ([ready isEqualToString:@"yes"]) break;
            }
        }
        assert_ok("webview_load_finished", wfd.loaded, NULL);
        assert_ok("webview_sync_async_xhr", [ready isEqualToString:@"yes"], NULL);

        NSString *msg = [wv stringByEvaluatingJavaScriptFromString:
            @"document.getElementById('msg') ? document.getElementById('msg').innerText : ''"];
        assert_ok("webview_dom_xhr_text", [msg isEqualToString:@"SYNC_OK|ASYNC_OK"],
                  msg ? [msg UTF8String] : "(nil)");

        NSString *disp = [wv stringByEvaluatingJavaScriptFromString:
            @"window.getComputedStyle(document.getElementById('app')).display"];
        assert_ok("webview_dynamic_dom_visible", [disp isEqualToString:@"block"],
                  disp ? [disp UTF8String] : "(nil)");

        NSString *svgLoaded = [wv stringByEvaluatingJavaScriptFromString:
            @"(function(){var i=document.getElementById('logo');return (i&&i.complete&&i.naturalWidth>0)?'ok':'fail';})()"];
        assert_ok("webview_svg_loaded", [svgLoaded isEqualToString:@"ok"],
                  svgLoaded ? [svgLoaded UTF8String] : "(nil)");

        NSArray *cookies = [[NSHTTPCookieStorage sharedHTTPCookieStorage]
            cookiesForURL:[NSURL URLWithString:pageUrlStr]];
        BOOL sawCookie = NO;
        for (NSHTTPCookie *c in cookies) {
            if ([[c name] isEqualToString:@"m7_test"] && [[c value] isEqualToString:@"ok"]) {
                sawCookie = YES;
            }
        }
        assert_ok("cookie_storage_roundtrip", sawCookie, NULL);

        [win release];
        [wv release];
        [wfd release];
        stop_server(stid);
    }
    printf("webkit_delegate_queue_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
#pragma clang diagnostic pop
