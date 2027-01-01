// Source0 create/context/schedule/cancel/signal/invalidate semantics.
#include "t_common.h"

static CFRunLoopRef main_rl;
static CFStringRef test_mode;
static void *expected_info;
static int s_retain = 0, s_release = 0, s_sched = 0, s_cancel = 0, s_perf = 0;
static int cb_err = 0;

static const void *sc_retain(const void *p) { s_retain++; return p; }
static void sc_release(const void *p) {
    if (p != expected_info) cb_err = 201;
    s_release++;
}
static void sc_schedule(void *info, CFRunLoopRef rl, CFRunLoopMode mode) {
    // Must not be called under the run loop's internal lock: IsWaiting takes it.
    Boolean w = CFRunLoopIsWaiting(rl);
    (void)w;
    if (info != expected_info || rl != main_rl || !CFEqual(mode, test_mode)) cb_err = 202;
    s_sched++;
}
static void sc_cancel(void *info, CFRunLoopRef rl, CFRunLoopMode mode) {
    (void)CFRunLoopIsWaiting(rl); // lock-free check
    if (info != expected_info || rl != main_rl || !CFEqual(mode, test_mode)) cb_err = 203;
    s_cancel++;
}
static void sc_perform(void *info) {
    if (info != expected_info) cb_err = 204;
    CFStringRef cur = CFRunLoopCopyCurrentMode(CFRunLoopGetCurrent());
    if (!cur || !CFEqual(cur, test_mode)) cb_err = 205;
    if (cur) CFRelease(cur);
    s_perf++;
}

int main(void) {
    main_rl = CFRunLoopGetCurrent();
    test_mode = CFStringCreateWithCString(NULL, "cfrl.test.mode", kCFStringEncodingUTF8);
    int token = 77;
    expected_info = &token;
    T_CHECK(test_mode != NULL, 30);

    CFRunLoopSourceContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.version = 3;
    ctx.info = &token;
    ctx.retain = sc_retain;
    ctx.release = sc_release;
    ctx.schedule = sc_schedule;
    ctx.cancel = sc_cancel;
    ctx.perform = sc_perform;

    CFRunLoopSourceRef src = CFRunLoopSourceCreate(NULL, 4, &ctx);
    T_CHECK(src != NULL && s_retain == 1, 1);
    T_CHECK(CFGetTypeID(src) == CFRunLoopSourceGetTypeID(), 2);
    T_CHECK(CFRunLoopSourceGetOrder(src) == 4 && CFRunLoopSourceIsValid(src), 3);
    CFRunLoopSourceContext got;
    memset(&got, 0, sizeof(got));
    CFRunLoopSourceGetContext(src, &got);
    T_CHECK(got.version == 3 && got.info == &token && got.perform == sc_perform, 4);

    T_CHECK(!CFRunLoopContainsSource(main_rl, src, test_mode), 5);
    CFRunLoopAddSource(main_rl, src, test_mode);
    T_CHECK(CFRunLoopContainsSource(main_rl, src, test_mode) && s_sched == 1, 6);
    CFRunLoopAddSource(main_rl, src, test_mode); // idempotent
    T_CHECK(s_sched == 1, 7);

    CFRunLoopRemoveSource(main_rl, src, test_mode);
    T_CHECK(!CFRunLoopContainsSource(main_rl, src, test_mode) && s_cancel == 1, 8);
    CFRunLoopAddSource(main_rl, src, test_mode);
    T_CHECK(CFRunLoopContainsSource(main_rl, src, test_mode) && s_sched == 2, 9);

    // Signal then RunInMode immediately handles source -> exact enum 4, perform once.
    double t0 = mono_sec();
    CFRunLoopSourceSignal(src);
    CFRunLoopRunResult r1 = CFRunLoopRunInMode(test_mode, 1.0, 1);
    double dt = mono_sec() - t0;
    T_CHECK(r1 == kCFRunLoopRunHandledSource, 10);
    T_CHECK(s_perf == 1 && cb_err == 0 && dt < 0.5, 11);

    // Unsignaled source + seconds=0.05 -> exact TimedOut enum 3, perform unchanged.
    CFRunLoopRunResult r2 = CFRunLoopRunInMode(test_mode, 0.05, 1);
    T_CHECK(r2 == kCFRunLoopRunTimedOut, 12);
    T_CHECK(s_perf == 1, 13);

    // seconds == 0 non-blocking poll handles signaled source once -> HandledSource.
    CFRunLoopSourceSignal(src);
    CFRunLoopRunResult r3 = CFRunLoopRunInMode(test_mode, 0.0, 0);
    T_CHECK(r3 == kCFRunLoopRunHandledSource && s_perf == 2, 14);

    // Invalidate: cancel active association once, release context info exactly once.
    CFRunLoopSourceInvalidate(src);
    T_CHECK(!CFRunLoopSourceIsValid(src) && !CFRunLoopContainsSource(main_rl, src, test_mode), 15);
    T_CHECK(s_cancel == 2 && s_release == 1 && s_retain == 1, 16);
    CFRunLoopSourceInvalidate(src); // idempotent
    T_CHECK(s_cancel == 2 && s_release == 1, 17);
    CFRunLoopSourceSignal(src); // no-op on invalid source
    CFRunLoopRunResult r4 = CFRunLoopRunInMode(test_mode, 0.05, 1);
    T_CHECK(r4 == kCFRunLoopRunTimedOut && s_perf == 2, 18);
    CFRelease(src);
    T_CHECK(s_release == 1, 19);

    // context == NULL minimal source.
    CFRunLoopSourceRef plain = CFRunLoopSourceCreate(NULL, 0, NULL);
    T_CHECK(plain != NULL && CFRunLoopSourceIsValid(plain), 20);
    CFRunLoopAddSource(main_rl, plain, kCFRunLoopDefaultMode);
    CFRunLoopSourceSignal(plain);
    CFRunLoopRunResult r5 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 1);
    T_CHECK(r5 == kCFRunLoopRunHandledSource, 21);
    CFRunLoopSourceInvalidate(plain);
    CFRelease(plain);

    // Signal before AddSource still handled once added.
    CFRunLoopSourceContext ctx2 = ctx;
    ctx2.info = &token;
    CFRunLoopSourceRef pre = CFRunLoopSourceCreate(NULL, 1, &ctx2);
    T_CHECK(pre != NULL && s_retain == 2, 22);
    CFRunLoopSourceSignal(pre);
    CFRunLoopAddSource(main_rl, pre, test_mode);
    CFRunLoopRunResult r6 = CFRunLoopRunInMode(test_mode, 0.5, 1);
    T_CHECK(r6 == kCFRunLoopRunHandledSource && s_perf == 3, 23);
    CFRunLoopSourceInvalidate(pre);
    T_CHECK(s_release == 2, 24);
    CFRelease(pre);

    CFRelease(test_mode);
    printf("SOURCE_LOCAL_OK\n");
    return cb_err ? 95 : 0;
}
