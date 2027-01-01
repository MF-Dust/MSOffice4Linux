// One-shot timer, timer context retain/release/GetContext, early invalidation.
#include "t_common.h"

static int cb_failures = 0, last_cb_fail = 0;
static int one_shot_calls = 0;
static void *expected_info = NULL;

static void one_shot_cb(CFRunLoopTimerRef timer, void *info) {
    if (info != expected_info) {
        CB_FAIL(101);
        return;
    }
    if (CFRunLoopTimerDoesRepeat(timer)) {
        CB_FAIL(102);
        return;
    }
    CFRunLoopRef cur = CFRunLoopGetCurrent();
    CFStringRef mode = CFRunLoopCopyCurrentMode(cur);
    if (!mode || !CFEqual(mode, kCFRunLoopDefaultMode)) {
        if (mode) CFRelease(mode);
        CB_FAIL(103);
        return;
    }
    CFRelease(mode);
    if (CFRunLoopTimerIsValid(timer) == 0) {
        CB_FAIL(104); // valid while callout executing
        return;
    }
    one_shot_calls++;
}

static int retain_calls = 0, release_calls = 0, ret_timer_fires = 0;
static const void *ctx_retain(const void *p) {
    retain_calls++;
    return p;
}
static void ctx_release(const void *p) {
    if (p == expected_info)
        release_calls++;
}
static void ret_timer_cb(CFRunLoopTimerRef timer, void *info) {
    (void)timer; (void)info;
    ret_timer_fires++;
}

int main(void) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    T_CHECK(rl != NULL && rl == CFRunLoopGetCurrent(), 1);
    T_CHECK(CFGetTypeID(rl) == CFRunLoopGetTypeID(), 2);
    T_CHECK(CFRunLoopCopyCurrentMode(rl) == NULL, 3);
    T_CHECK(kCFRunLoopDefaultMode != NULL && CFGetTypeID(kCFRunLoopDefaultMode) == CFStringGetTypeID(), 4);

    // 1. One-shot timer with interval=0.
    int info_token = 42;
    expected_info = &info_token;
    CFRunLoopTimerContext once_ctx;
    memset(&once_ctx, 0, sizeof(once_ctx));
    once_ctx.version = 0;
    once_ctx.info = &info_token;
    CFRunLoopTimerRef once = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.005, 0.0, 0, 7,
                                                 one_shot_cb, &once_ctx);
    T_CHECK(once != NULL && CFGetTypeID(once) == CFRunLoopTimerGetTypeID(), 5);
    T_CHECK(!CFRunLoopTimerDoesRepeat(once) && CFRunLoopTimerIsValid(once), 6);
    CFRunLoopAddTimer(rl, once, kCFRunLoopDefaultMode);
    T_CHECK(CFRunLoopContainsTimer(rl, once, kCFRunLoopDefaultMode), 7);
    CFStringRef other_mode = CFStringCreateWithCString(NULL, "other.mode", kCFStringEncodingUTF8);
    T_CHECK(other_mode != NULL && !CFRunLoopContainsTimer(rl, once, other_mode), 8);
    CFRelease(other_mode);
    CFRunLoopRunResult r1 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 1);
    if (r1 != kCFRunLoopRunHandledSource) fprintf(stderr, "r1=%d one_shot_calls=%d cb_failures=%d last=%d\n", r1, one_shot_calls, cb_failures, last_cb_fail);
    T_CHECK(r1 == kCFRunLoopRunHandledSource, 9);
    T_CHECK(one_shot_calls == 1, 10);
    T_CHECK(!CFRunLoopTimerIsValid(once) && !CFRunLoopContainsTimer(rl, once, kCFRunLoopDefaultMode), 11);
    CFRunLoopTimerInvalidate(once); // idempotent after auto-invalidate
    CFRelease(once);
    T_CHECK(one_shot_calls == 1, 12);

    // 2. Timer context retain/release + GetContext + early invalidate -> 0 fires.
    retain_calls = release_calls = ret_timer_fires = 0;
    int ctx_obj = 99;
    expected_info = &ctx_obj;
    CFRunLoopTimerContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.version = 7;
    ctx.info = &ctx_obj;
    ctx.retain = ctx_retain;
    ctx.release = ctx_release;
    CFRunLoopTimerRef rt = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.05, 0.2, 0, 3,
                                               ret_timer_cb, &ctx);
    T_CHECK(rt != NULL, 13);
    T_CHECK(retain_calls == 1 && release_calls == 0, 14);
    T_CHECK(CFRunLoopTimerDoesRepeat(rt) && CFRunLoopTimerGetInterval(rt) > 0.19, 15);
    CFRunLoopTimerContext got;
    memset(&got, 0, sizeof(got));
    CFRunLoopTimerGetContext(rt, &got);
    T_CHECK(got.version == 7 && got.info == &ctx_obj && got.retain == ctx_retain && got.release == ctx_release, 16);

    CFRunLoopAddTimer(rl, rt, kCFRunLoopDefaultMode);
    T_CHECK(CFRunLoopContainsTimer(rl, rt, kCFRunLoopDefaultMode), 17);
    CFRunLoopTimerInvalidate(rt);
    T_CHECK(!CFRunLoopTimerIsValid(rt), 18);
    T_CHECK(!CFRunLoopContainsTimer(rl, rt, kCFRunLoopDefaultMode), 19);
    T_CHECK(release_calls == 1, 20);

    // Invalidate canceled timer before its fire date: must time out with 0 calls.
    CFRunLoopRunResult r2 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.06, 0);
    T_CHECK(r2 == kCFRunLoopRunTimedOut, 21);
    T_CHECK(ret_timer_fires == 0, 22);
    CFRunLoopTimerInvalidate(rt); // repeat invalidate -> still exactly one release
    T_CHECK(release_calls == 1, 23);
    CFRelease(rt);
    T_CHECK(release_calls == 1, 24);

    printf("TIMER_BASIC_OK\n");
    return cb_failures ? 90 : 0;
}
