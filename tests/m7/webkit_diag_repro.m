/*
 * M7 diagnostic repro for WebView blank/hang on Microsoft Sign-In HRD URL.
 *
 * Logs:
 *  - WebFrameLoadDelegate lifecycle callbacks
 *  - WebResourceLoadDelegate request/response/finish/fail pairing
 *  - WebUIDelegate console messages & JS alerts
 *  - NSHTTPCookieStorage state
 *  - Periodic main-thread liveness probe + DOM snapshot
 *  - SIGALRM / SIGUSR1 dump of ALL Mach threads (RIP, RSP, RBP + dladdr stack walk)
 */
#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <mach/mach.h>
#include <mach/thread_act.h>
#include <mach/thread_status.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _DARWIN_C_SOURCE
#include <sys/ucontext.h>
#include <unistd.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static volatile int g_dumping = 0;
static volatile int g_main_ticks = 0;
static uint64_t g_start_ms = 0;
static mach_port_t g_main_mach_thread = 0;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static void raw_write(const char *s) {
    size_t n = strlen(s);
    while (n > 0) {
        ssize_t r = write(STDERR_FILENO, s, n);
        if (r <= 0) break;
        s += r;
        n -= r;
    }
}

static void dump_addr(const char *prefix, uint64_t addr) {
    char buf[512];
    Dl_info di = {};
    if (dladdr((void *)addr, &di) && di.dli_fname) {
        const char *slash = strrchr(di.dli_fname, '/');
        const char *base = slash ? slash + 1 : di.dli_fname;
        snprintf(buf, sizeof(buf), "%s0x%llx %s+0x%llx (%s+0x%llx)\n",
                 prefix,
                 (unsigned long long)addr,
                 base,
                 (unsigned long long)(addr - (uintptr_t)di.dli_fbase),
                 di.dli_sname ? di.dli_sname : "?",
                 di.dli_saddr ? (unsigned long long)(addr - (uintptr_t)di.dli_saddr) : 0ULL);
    } else {
        snprintf(buf, sizeof(buf), "%s0x%llx ?\n", prefix, (unsigned long long)addr);
    }
    raw_write(buf);
}

static void dump_stack_from_regs(const char *label, uint64_t rip, uint64_t rsp, uint64_t rbp) {
    char hdr[256];
    snprintf(hdr, sizeof(hdr), "--- %s RIP=0x%llx RSP=0x%llx RBP=0x%llx ---\n",
             label, (unsigned long long)rip, (unsigned long long)rsp, (unsigned long long)rbp);
    raw_write(hdr);
    dump_addr("  #00 ", rip);

    /* Frame-pointer walk */
    uint64_t fp = rbp;
    for (int i = 1; i < 32; i++) {
        if (fp < 0x10000ULL || (fp & 7ULL) != 0) break;
        if (fp < rsp || fp > rsp + 0x800000ULL) break;
        uint64_t next_fp = ((uint64_t *)fp)[0];
        uint64_t ret = ((uint64_t *)fp)[1];
        if (ret < 0x10000ULL) break;
        char p[16];
        snprintf(p, sizeof(p), "  #%02d ", i);
        dump_addr(p, ret);
        if (next_fp <= fp) break;
        fp = next_fp;
    }

    /* Raw RSP scan if frame walk stopped early */
    raw_write("  [rsp scan]\n");
    if (rsp > 0x10000ULL && (rsp & 7ULL) == 0) {
        uint64_t *sp = (uint64_t *)rsp;
        int printed = 0;
        for (int i = 0; i < 128 && printed < 20; i++) {
            uint64_t v = sp[i];
            if (v < 0x100000000ULL || v > 0x7fffffffffffULL) continue;
            Dl_info di = {};
            if (dladdr((void *)v, &di) && di.dli_fname && di.dli_sname) {
                char p[32];
                snprintf(p, sizeof(p), "  [sp+0x%03x] ", i * 8);
                dump_addr(p, v);
                printed++;
            }
        }
    }
}

static void dump_all_threads(int sig, ucontext_t *uctx) {
    if (__sync_lock_test_and_set(&g_dumping, 1)) return;
    char hdr[256];
    snprintf(hdr, sizeof(hdr), "\n=== DUMP sig=%d elapsed=%llums main_ticks=%d ===\n",
             sig, (unsigned long long)(now_ms() - g_start_ms), g_main_ticks);
    raw_write(hdr);

    if (uctx) {
        dump_stack_from_regs(
            "SIGNAL_THREAD",
            uctx->uc_mcontext->__ss.__rip,
            uctx->uc_mcontext->__ss.__rsp,
            uctx->uc_mcontext->__ss.__rbp);
    }

    mach_port_t self_thread = mach_thread_self();
    thread_act_array_t threads = NULL;
    mach_msg_type_number_t count = 0;
    kern_return_t kr = task_threads(mach_task_self(), &threads, &count);
    snprintf(hdr, sizeof(hdr), "task_threads kr=%d count=%u self=%u main=%u\n",
             kr, count, self_thread, g_main_mach_thread);
    raw_write(hdr);

    if (kr == KERN_SUCCESS) {
        for (mach_msg_type_number_t i = 0; i < count; i++) {
            if (threads[i] == self_thread) continue;
            x86_thread_state64_t st;
            mach_msg_type_number_t sc = x86_THREAD_STATE64_COUNT;
            thread_suspend(threads[i]);
            kern_return_t sr = thread_get_state(threads[i], x86_THREAD_STATE64, (thread_state_t)&st, &sc);
            if (sr == KERN_SUCCESS) {
                char lbl[64];
                snprintf(lbl, sizeof(lbl), "THREAD[%u] port=%u%s",
                         i, threads[i], threads[i] == g_main_mach_thread ? " (MAIN)" : "");
                dump_stack_from_regs(lbl, st.__rip, st.__rsp, st.__rbp);
            } else {
                char lbl[64];
                snprintf(lbl, sizeof(lbl), "THREAD[%u] port=%u get_state_kr=%d\n", i, threads[i], sr);
                raw_write(lbl);
            }
            thread_resume(threads[i]);
        }
        vm_deallocate(mach_task_self(), (vm_address_t)threads, count * sizeof(thread_act_t));
    }

    raw_write("=== END DUMP ===\n");
    if (sig == SIGALRM || sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGABRT) {
        _exit(sig == SIGALRM ? 124 : 128 + sig);
    }
    __sync_lock_release(&g_dumping);
}

static void on_sig(int sig, siginfo_t *info, void *uctx) {
    (void)info;
    dump_all_threads(sig, (ucontext_t *)uctx);
}

static void log_line(const char *fmt, ...) {
    char buf[2048];
    uint64_t dt = now_ms() - g_start_ms;
    int n = snprintf(buf, sizeof(buf), "[%6llums] ", (unsigned long long)dt);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s\n", buf);
    fflush(stderr);
}

@interface DiagDelegate : NSObject <WebFrameLoadDelegate, WebResourceLoadDelegate, WebUIDelegate> {
    NSMutableDictionary *_resNames;
    int _resTotal;
    int _resFinished;
    int _resFailed;
    int _loadFinished;
}
@property (assign) WebView *webView;
@property (assign) int resFinished;
@property (assign) int resFailed;
@property (assign) int loadFinished;
@end

@implementation DiagDelegate
- (id)init {
    self = [super init];
    if (self) {
        _resNames = [[NSMutableDictionary alloc] init];
    }
    return self;
}
- (void)dealloc {
    [_resNames release];
    [super dealloc];
}

/* WebFrameLoadDelegate */
- (void)webView:(WebView *)sender didStartProvisionalLoadForFrame:(WebFrame *)frame {
    log_line("FRAME didStartProvisionalLoad main=%d url=%s",
             frame == [sender mainFrame],
             [[[[frame provisionalDataSource] request] URL] absoluteString] ? [[[[[frame provisionalDataSource] request] URL] absoluteString] UTF8String] : "(nil)");
}
- (void)webView:(WebView *)sender didCommitLoadForFrame:(WebFrame *)frame {
    log_line("FRAME didCommitLoad main=%d url=%s",
             frame == [sender mainFrame],
             [[[[frame dataSource] request] URL] absoluteString] ? [[[[[frame dataSource] request] URL] absoluteString] UTF8String] : "(nil)");
}
- (void)webView:(WebView *)sender didReceiveTitle:(NSString *)title forFrame:(WebFrame *)frame {
    log_line("FRAME didReceiveTitle main=%d title='%s'",
             frame == [sender mainFrame],
             title ? [title UTF8String] : "(nil)");
}
- (void)webView:(WebView *)sender didFinishLoadForFrame:(WebFrame *)frame {
    log_line("FRAME didFinishLoad main=%d", frame == [sender mainFrame]);
    if (frame == [sender mainFrame]) {
        _loadFinished = 1;
    }
}
- (void)webView:(WebView *)sender didFailProvisionalLoadWithError:(NSError *)error forFrame:(WebFrame *)frame {
    log_line("FRAME didFailProvisionalLoad main=%d err=%s",
             frame == [sender mainFrame],
             [[error description] UTF8String]);
}
- (void)webView:(WebView *)sender didFailLoadWithError:(NSError *)error forFrame:(WebFrame *)frame {
    log_line("FRAME didFailLoad main=%d err=%s",
             frame == [sender mainFrame],
             [[error description] UTF8String]);
}
- (void)webView:(WebView *)sender didClearWindowObject:(id)windowObject forFrame:(WebFrame *)frame {
    (void)windowObject;
    log_line("FRAME didClearWindowObject main=%d", frame == [sender mainFrame]);
}

/* WebResourceLoadDelegate */
- (id)webView:(WebView *)sender identifierForInitialRequest:(NSURLRequest *)request fromDataSource:(WebDataSource *)dataSource {
    (void)sender; (void)dataSource;
    _resTotal++;
    NSNumber *ident = [NSNumber numberWithInt:_resTotal];
    NSString *url = [[request URL] absoluteString] ?: @"(nil)";
    [_resNames setObject:url forKey:ident];
    log_line("RES[%d] INIT %s", _resTotal, [url UTF8String]);
    return ident;
}
- (NSURLRequest *)webView:(WebView *)sender resource:(id)identifier willSendRequest:(NSURLRequest *)request redirectResponse:(NSURLResponse *)redirectResponse fromDataSource:(WebDataSource *)dataSource {
    (void)sender; (void)dataSource;
    if (redirectResponse) {
        NSInteger code = [redirectResponse respondsToSelector:@selector(statusCode)] ? [(NSHTTPURLResponse *)redirectResponse statusCode] : 0;
        log_line("RES[%s] REDIR %ld -> %s",
                 [[identifier description] UTF8String], (long)code,
                 [[[request URL] absoluteString] UTF8String]);
    }
    return request;
}
- (void)webView:(WebView *)sender resource:(id)identifier didReceiveResponse:(NSURLResponse *)response fromDataSource:(WebDataSource *)dataSource {
    (void)sender; (void)dataSource;
    NSInteger code = [response respondsToSelector:@selector(statusCode)] ? [(NSHTTPURLResponse *)response statusCode] : 0;
    long long cl = [response expectedContentLength];
    NSString *mime = [response MIMEType] ?: @"(nil)";
    log_line("RES[%s] RESP status=%ld mime=%s expected=%lld",
             [[identifier description] UTF8String], (long)code, [mime UTF8String], cl);
}
- (void)webView:(WebView *)sender resource:(id)identifier didFinishLoadingFromDataSource:(WebDataSource *)dataSource {
    (void)sender; (void)dataSource;
    _resFinished++;
    NSString *url = [_resNames objectForKey:identifier] ?: @"?";
    log_line("RES[%s] FINISH (%d/%d) %s", [[identifier description] UTF8String], _resFinished, _resTotal, [url UTF8String]);
}
- (void)webView:(WebView *)sender resource:(id)identifier didFailLoadingWithError:(NSError *)error fromDataSource:(WebDataSource *)dataSource {
    (void)sender; (void)dataSource;
    _resFailed++;
    NSString *url = [_resNames objectForKey:identifier] ?: @"?";
    log_line("RES[%s] FAIL %s err=%s", [[identifier description] UTF8String], [url UTF8String], [[error description] UTF8String]);
}

/* WebUIDelegate */
- (void)webView:(WebView *)webView addMessageToConsole:(NSDictionary *)message {
    (void)webView;
    log_line("CONSOLE %s", [[message description] UTF8String]);
}
- (void)webView:(WebView *)sender addMessageToConsole:(NSDictionary *)message withSource:(NSString *)source {
    (void)sender;
    log_line("CONSOLE(%s) %s", source ? [source UTF8String] : "?", [[message description] UTF8String]);
}
- (void)webView:(WebView *)sender runJavaScriptAlertPanelWithMessage:(NSString *)message initiatedByFrame:(WebFrame *)frame {
    (void)sender; (void)frame;
    log_line("JS_ALERT %s", message ? [message UTF8String] : "(nil)");
}

- (void)dumpDOMAndCookies:(const char *)tag {
    if (!self.webView) return;
    NSString *js = @"(function(){"
        "var b=document.body;"
        "var vis=b?(window.getComputedStyle(b).display+'/'+window.getComputedStyle(b).visibility):'nobod';"
        "return 'ready='+document.readyState+' title='+document.title+' bodyLen='+(b?b.innerHTML.length:-1)+' textLen='+(b&&b.innerText?b.innerText.length:-1)+' vis='+vis+' text='+JSON.stringify(b&&b.innerText?b.innerText.slice(0,200):'');"
        "})()";
    NSString *res = [self.webView stringByEvaluatingJavaScriptFromString:js];
    log_line("DOM(%s) %s", tag, res ? [res UTF8String] : "(nil)");

    NSHTTPCookieStorage *cs = [NSHTTPCookieStorage sharedHTTPCookieStorage];
    NSArray *cookies = [cs cookies];
    log_line("COOKIES(%s) count=%lu policy=%lu", tag, (unsigned long)[cookies count], (unsigned long)[cs cookieAcceptPolicy]);
    for (NSHTTPCookie *c in cookies) {
        log_line("  cookie %s=%s domain=%s path=%s",
                 [[c name] UTF8String],
                 [[c value] length] > 20 ? "(long)" : [[c value] UTF8String],
                 [[c domain] UTF8String],
                 [[c path] UTF8String]);
    }
}
@end

static void *watchdog_thread(void *arg) {
    int timeoutSec = *(int *)arg;
    sleep((unsigned int)timeoutSec);
    log_line("WATCHDOG fired after %ds (main_ticks=%d)", timeoutSec, g_main_ticks);
    dump_all_threads(SIGALRM, NULL);
    return NULL;
}

int main(int argc, char **argv) {
    g_start_ms = now_ms();
    g_main_mach_thread = mach_thread_self();

    const char *urlStr = argc > 1 ? argv[1] :
        "https://odc.officeapps.live.com/odc/v2.0/hrd?accelerated=1&lcid=1033&syslcid=2052&uilcid=1033&app=0&ver=16&build=16.16.1012&p=7&a=0&hm=5&fpEnabled=1";
    static int timeoutSec = 25;
    if (argc > 2) timeoutSec = atoi(argv[2]);

    struct sigaction sa = {};
    sa.sa_sigaction = on_sig;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGALRM, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);

    pthread_t wd;
    pthread_create(&wd, NULL, watchdog_thread, &timeoutSec);
    pthread_detach(wd);

    log_line("START url=%s timeout=%ds pid=%d", urlStr, timeoutSec, getpid());

    @autoreleasepool {
        [NSApplication sharedApplication];
        WebView *wv = [[WebView alloc] initWithFrame:NSMakeRect(0, 0, 580, 660)];
        DiagDelegate *del = [[DiagDelegate alloc] init];
        del.webView = wv;
        [wv setFrameLoadDelegate:del];
        [wv setResourceLoadDelegate:del];
        [wv setUIDelegate:del];

        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 50, 580, 660)
                                                    styleMask:NSTitledWindowMask | NSClosableWindowMask
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        [win setTitle:@"M7 WebKit Diag"];
        [win setContentView:wv];
        [win makeKeyAndOrderFront:nil];

        NSURL *url = [NSURL URLWithString:[NSString stringWithUTF8String:urlStr]];
        NSURLRequest *req = [NSURLRequest requestWithURL:url];
        [[wv mainFrame] loadRequest:req];

        int maxTicks = (timeoutSec - 3) * 4;
        for (int i = 0; i < maxTicks; i++) {
            g_main_ticks = i + 1;
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
            if (i == 19 || i == 39 || i == 59) {
                log_line("TICK %d loadFinished=%d resFin=%d resFail=%d",
                         i + 1, del.loadFinished, del.resFinished, del.resFailed);
                [del dumpDOMAndCookies:"tick"];
            }
            if (del.loadFinished && i >= 12) {
                log_line("DONE loadFinished at tick %d", i + 1);
                [del dumpDOMAndCookies:"final"];
                [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:3.0]];
                break;
            }
        }
        alarm(0);
        log_line("EXIT_CLEAN main_ticks=%d loadFinished=%d resFin=%d resFail=%d",
                 g_main_ticks, del.loadFinished, del.resFinished, del.resFailed);
        [win release];
        [wv release];
        [del release];
    }
    return 0;
}
#pragma clang diagnostic pop
