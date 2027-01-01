// Repeating timer self-invalidation after 3 fires, monotonic fire order,
// watchdog timer fallback, TimerCreateWithHandler blocks, next fire date setters.
#include "t_common.h"

struct RepState {
    CFRunLoopRef rl;
    int count;
    double times[8];
    int watchdog_fired;
};

static void repeat_cb(CFRunLoopTimerRef timer, void *info) {
    struct RepState *st = (struct RepState *)info;
    if (st->count < 8)
        st->times[st->count] = mono_sec();
    st->count++;
    if (st->count == 3) {
        CFRunLoopTimerInvalidate(timer);
        CFRunLoopStop(st->rl);
    }
}

static void watchdog_cb(CFRunLoopTimerRef timer, void *info) {
    struct RepState *st = (struct RepState *)info;
    (void)timer;
    st->watchdog_fired = 1;
    CFRunLoopStop(st->rl);
}

static int next_date_calls = 0;
static void next_date_cb(CFRunLoopTimerRef timer, void *info) {
    (void)timer; (void)info;
    next_date_calls++;
}

int main(void) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    struct RepState st;
    memset(&st, 0, sizeof(st));
    st.rl = rl;

    CFRunLoopTimerContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.version = 0;
    ctx.info = &st;
    CFRunLoopTimerRef rep = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.01, 0.01, 0, 5, repeat_cb, &ctx);
    T_CHECK(rep != NULL && CFRunLoopTimerGetOrder(rep) == 5, 2);
    T_CHECK(CFRunLoopTimerGetInterval(rep) > 0.009 && CFRunLoopTimerGetInterval(rep) < 0.011, 3);
    T_CHECK(CFRunLoopTimerDoesRepeat(rep), 4);

    CFRunLoopTimerRef wd = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.8, 0.0, 0, 9,
                                               watchdog_cb, &ctx);
    T_CHECK(wd != NULL, 5);
    CFRunLoopAddTimer(rl, rep, kCFRunLoopDefaultMode);
    CFRunLoopAddTimer(rl, wd, kCFRunLoopDefaultMode);
    T_CHECK(CFRunLoopGetNextTimerFireDate(rl, kCFRunLoopDefaultMode) > 0, 6);

    CFRunLoopRunResult r = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 2.0, 0);
    T_CHECK(r == kCFRunLoopRunStopped, 7); // stopped by 3rd fire, NOT by watchdog
    T_CHECK(st.count == 3 && st.watchdog_fired == 0, 8);
    T_CHECK(st.times[1] >= st.times[0] && st.times[2] >= st.times[1], 9);
    T_CHECK(st.times[2] - st.times[0] >= 0.012, 10); // real interval spacing, no busy spin
    T_CHECK(!CFRunLoopTimerIsValid(rep) && !CFRunLoopContainsTimer(rl, rep, kCFRunLoopDefaultMode), 11);

    // Cleanup watchdog before post-invalidation timeout run.
    CFRunLoopRemoveTimer(rl, wd, kCFRunLoopDefaultMode);
    T_CHECK(!CFRunLoopContainsTimer(rl, wd, kCFRunLoopDefaultMode), 12);
    CFRunLoopTimerInvalidate(wd);
    CFRelease(wd);
    CFRelease(rep);

    CFRunLoopRunResult r2 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.06, 0);
    T_CHECK(r2 == kCFRunLoopRunTimedOut && st.count == 3, 13); // no extra callbacks after invalidate

    // Blocks-based timer: CreateWithHandler.
    __block int bcalls = 0;
    __block CFRunLoopTimerRef self_seen = NULL;
    CFRunLoopTimerRef bt = CFRunLoopTimerCreateWithHandler(NULL, CFAbsoluteTimeGetCurrent() + 0.005, 0.01, 0, 1,
                                                          ^(CFRunLoopTimerRef t) {
                                                              bcalls++;
                                                              self_seen = t;
                                                              if (bcalls == 2)
                                                                  CFRunLoopTimerInvalidate(t);
                                                          });
    T_CHECK(bt != NULL, 14);
    CFRunLoopAddTimer(rl, bt, kCFRunLoopDefaultMode);
    CFRunLoopRunResult r3 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 1);
    T_CHECK(r3 == kCFRunLoopRunHandledSource && bcalls == 1, 15);
    int guard = 0;
    while (CFRunLoopTimerIsValid(bt) && guard < 20) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, 0);
        guard++;
    }
    T_CHECK(bcalls == 2 && self_seen == bt && guard < 20, 16);
    CFRunLoopRunResult r4 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.03, 0);
    T_CHECK(r4 == kCFRunLoopRunTimedOut && bcalls == 2, 17);
    CFRelease(bt);

    // TimerSetNextFireDate / GetNextFireDate + callback function timer fired once.
    double target = CFAbsoluteTimeGetCurrent() + 0.5;
    CFRunLoopTimerRef nt = CFRunLoopTimerCreate(NULL, target, 0, 0, 0, next_date_cb, NULL);
    T_CHECK(nt != NULL, 18);
    double got = CFRunLoopTimerGetNextFireDate(nt);
    T_CHECK(got > target - 0.05 && got < target + 0.05, 19);
    double soon = CFAbsoluteTimeGetCurrent() + 0.01;
    CFRunLoopTimerSetNextFireDate(nt, soon);
    double got2 = CFRunLoopTimerGetNextFireDate(nt);
    T_CHECK(got2 < target - 0.2, 20);
    next_date_calls = 0;
    CFRunLoopAddTimer(rl, nt, kCFRunLoopDefaultMode);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.5, 0);
    T_CHECK(next_date_calls == 1, 21);
    CFRelease(nt);

    printf("TIMER_REPEAT_OK\n");
    return 0;
}
