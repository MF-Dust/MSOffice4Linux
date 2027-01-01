// CFRunLoopObserver callbacks, non-repeat auto-invalidate, handler blocks,
// nested RunInMode and CopyCurrentMode restoration.
#include "t_common.h"

static int entry_n = 0, exit_n = 0, before_t = 0;
static int cb_bad = 0;
static void *expected_obs_info = NULL;

static void obs_cb(CFRunLoopObserverRef obs, CFRunLoopActivity act, void *info) {
    if (info != expected_obs_info) cb_bad = 1;
    if (!CFRunLoopObserverIsValid(obs)) cb_bad = 2;
    if (act & kCFRunLoopEntry) entry_n++;
    if (act & kCFRunLoopExit) exit_n++;
    if (act & kCFRunLoopBeforeTimers) before_t++;
}

static void noop_timer_cb(CFRunLoopTimerRef timer, void *info) {
    int *fired = (int *)info;
    (void)timer;
    (*fired)++;
}

static int nested_inner_result = 0;
static CFStringRef nested_mode;
static int outer_timer_calls = 0;

static void outer_timer_cb(CFRunLoopTimerRef timer, void *info) {
    (void)info;
    outer_timer_calls++;
    CFStringRef cur = CFRunLoopCopyCurrentMode(CFRunLoopGetCurrent());
    if (!cur || !CFEqual(cur, kCFRunLoopDefaultMode)) cb_bad = 3;
    if (cur) CFRelease(cur);
    nested_inner_result = (int)CFRunLoopRunInMode(nested_mode, 0.02, 0);
    CFStringRef after = CFRunLoopCopyCurrentMode(CFRunLoopGetCurrent());
    if (!after || !CFEqual(after, kCFRunLoopDefaultMode)) cb_bad = 4;
    if (after) CFRelease(after);
    CFRunLoopTimerInvalidate(timer);
}

struct HState {
    CFRunLoopObserverRef seen_obs;
    CFRunLoopActivity last_act;
    int n;
};

int main(void) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    T_CHECK(rl != NULL, 1);

    // 1. Context observer with Entry/BeforeTimers/Exit activities.
    int oinfo = 5;
    expected_obs_info = &oinfo;
    CFRunLoopObserverContext octx;
    memset(&octx, 0, sizeof(octx));
    octx.version = 11;
    octx.info = &oinfo;
    CFRunLoopObserverRef obs = CFRunLoopObserverCreate(NULL,
        kCFRunLoopEntry | kCFRunLoopBeforeTimers | kCFRunLoopExit, 1, 2, obs_cb, &octx);
    T_CHECK(obs != NULL && CFGetTypeID(obs) == CFRunLoopObserverGetTypeID(), 2);
    T_CHECK(CFRunLoopObserverGetActivities(obs) == (kCFRunLoopEntry | kCFRunLoopBeforeTimers | kCFRunLoopExit), 3);
    T_CHECK(CFRunLoopObserverDoesRepeat(obs) && CFRunLoopObserverGetOrder(obs) == 2, 4);
    CFRunLoopObserverContext og;
    memset(&og, 0, sizeof(og));
    CFRunLoopObserverGetContext(obs, &og);
    T_CHECK(og.version == 11 && og.info == &oinfo, 5);
    CFRunLoopAddObserver(rl, obs, kCFRunLoopDefaultMode);
    T_CHECK(CFRunLoopContainsObserver(rl, obs, kCFRunLoopDefaultMode), 6);

    int t_fired = 0;
    CFRunLoopTimerContext tctx;
    memset(&tctx, 0, sizeof(tctx));
    tctx.info = &t_fired;
    CFRunLoopTimerRef t = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.01, 0, 0, 0, noop_timer_cb, &tctx);
    T_CHECK(t != NULL, 7);
    CFRunLoopAddTimer(rl, t, kCFRunLoopDefaultMode);
    CFRunLoopRunResult r1 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 1);
    T_CHECK(r1 == kCFRunLoopRunHandledSource && t_fired == 1, 8);
    T_CHECK(entry_n == 1 && exit_n == 1 && before_t >= 1 && cb_bad == 0, 9);
    CFRunLoopRemoveObserver(rl, obs, kCFRunLoopDefaultMode);
    T_CHECK(!CFRunLoopContainsObserver(rl, obs, kCFRunLoopDefaultMode), 10);
    CFRunLoopObserverInvalidate(obs);
    T_CHECK(!CFRunLoopObserverIsValid(obs), 11);
    CFRelease(obs);
    CFRelease(t);

    // 2. Non-repeat observer on kCFRunLoopEntry invalidates after first callback.
    struct HState hs;
    memset(&hs, 0, sizeof(hs));
    struct HState *hsp = &hs;
    CFRunLoopObserverRef nrep = CFRunLoopObserverCreateWithHandler(NULL, kCFRunLoopEntry, 0, 0,
        ^(CFRunLoopObserverRef o, CFRunLoopActivity act) {
            hsp->seen_obs = o;
            hsp->last_act = act;
            hsp->n++;
        });
    T_CHECK(nrep != NULL && !CFRunLoopObserverDoesRepeat(nrep) && CFRunLoopObserverIsValid(nrep), 12);
    CFStringRef mode2 = CFStringCreateWithCString(NULL, "cfrl.obs.mode2", kCFStringEncodingUTF8);
    T_CHECK(mode2 != NULL, 13);
    CFRunLoopAddObserver(rl, nrep, mode2);
    CFRunLoopRunResult r2 = CFRunLoopRunInMode(mode2, 0.05, 0);
    T_CHECK(r2 == kCFRunLoopRunTimedOut, 14); // non-repeating observer does not keep mode busy; still times out at 0.05s
    T_CHECK(hs.n == 1 && hs.seen_obs == nrep && (hs.last_act & kCFRunLoopEntry), 15);
    T_CHECK(!CFRunLoopObserverIsValid(nrep) && !CFRunLoopContainsObserver(rl, nrep, mode2), 16);
    CFRelease(nrep);

    // 3. Repeating handler observer on BeforeSources with an idle source in mode.
    struct HState bs;
    memset(&bs, 0, sizeof(bs));
    struct HState *bsp = &bs;
    CFRunLoopObserverRef hobs = CFRunLoopObserverCreateWithHandler(NULL, kCFRunLoopBeforeSources, 1, 3,
        ^(CFRunLoopObserverRef o, CFRunLoopActivity act) {
            bsp->seen_obs = o;
            bsp->last_act = act;
            bsp->n++;
        });
    T_CHECK(hobs != NULL && CFRunLoopObserverGetOrder(hobs) == 3, 17);
    CFRunLoopSourceRef idle = CFRunLoopSourceCreate(NULL, 0, NULL);
    T_CHECK(idle != NULL, 18);
    CFRunLoopAddSource(rl, idle, mode2);
    CFRunLoopAddObserver(rl, hobs, mode2);
    CFRunLoopRunResult r3 = CFRunLoopRunInMode(mode2, 0.04, 0);
    T_CHECK(r3 == kCFRunLoopRunTimedOut && bs.n >= 1 && bs.seen_obs == hobs, 19);
    CFRunLoopObserverInvalidate(hobs);
    CFRelease(hobs);
    CFRunLoopRemoveSource(rl, idle, mode2);
    CFRunLoopSourceInvalidate(idle);
    CFRelease(idle);
    CFRelease(mode2);

    // 4. Nested RunInMode restores outer current mode and returns inner TimedOut.
    nested_mode = CFStringCreateWithCString(NULL, "cfrl.obs.nested", kCFStringEncodingUTF8);
    T_CHECK(nested_mode != NULL, 20);
    CFRunLoopTimerRef nt = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.01, 0, 0, 0, outer_timer_cb, NULL);
    T_CHECK(nt != NULL, 21);
    CFRunLoopAddTimer(rl, nt, kCFRunLoopDefaultMode);
    CFRunLoopRunResult outer_r = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.5, 1);
    T_CHECK(outer_r == kCFRunLoopRunHandledSource && outer_timer_calls == 1, 22);
    T_CHECK(nested_inner_result == kCFRunLoopRunTimedOut && cb_bad == 0, 23);
    T_CHECK(CFRunLoopCopyCurrentMode(rl) == NULL, 24);
    CFRelease(nt);
    CFRelease(nested_mode);

    printf("OBSERVER_LOOP_OK\n");
    return 0;
}
