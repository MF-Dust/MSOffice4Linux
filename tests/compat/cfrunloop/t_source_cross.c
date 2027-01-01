// Cross-thread source signal waking main CFRunLoopRun, IsWaiting and WakeUp.
#include "t_common.h"

static CFRunLoopRef main_rl;
static CFRunLoopSourceRef cross_src;
static pthread_t main_tid;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int ready_go = 0;

struct CrossState {
    int perform_calls;
    int state_val;
    pthread_t perform_thread;
    CFRunLoopRef perform_loop;
};

static struct CrossState cs;

static void cross_perform(void *info) {
    struct CrossState *st = (struct CrossState *)info;
    st->perform_calls++;
    st->state_val = 1234;
    st->perform_thread = pthread_self();
    st->perform_loop = CFRunLoopGetCurrent();
    CFRunLoopStop(main_rl); // inside callback, loop lock must NOT be held
}

static void *signaler_thread(void *arg) {
    (void)arg;
    CFRunLoopRef wloop = CFRunLoopGetCurrent();
    if (wloop == main_rl || CFRunLoopGetMain() != main_rl)
        return (void *)(intptr_t)101;
    pthread_mutex_lock(&mu);
    while (!ready_go)
        pthread_cond_wait(&cv, &mu);
    pthread_mutex_unlock(&mu);

    // Bounded observation of main loop entering its blocking wait (no fixed sleep).
    double deadline = mono_sec() + 2.0;
    while (!CFRunLoopIsWaiting(main_rl) && mono_sec() < deadline) {
        // spin briefly on condition state protected by g_mu
    }
    if (!CFRunLoopIsWaiting(main_rl))
        return (void *)(intptr_t)102;
    CFRunLoopSourceSignal(cross_src);
    return NULL;
}

struct IdleState {
    int observed_waiting;
};

static void *wakeup_thread(void *arg) {
    CFRunLoopRef m = (CFRunLoopRef)arg;
    double deadline = mono_sec() + 2.0;
    while (!CFRunLoopIsWaiting(m) && mono_sec() < deadline) {
    }
    if (CFRunLoopIsWaiting(m)) {
        CFRunLoopWakeUp(m);
        return (void *)(intptr_t)1;
    }
    return NULL;
}

int main(void) {
    main_rl = CFRunLoopGetMain();
    main_tid = pthread_self();
    T_CHECK(main_rl != NULL && main_rl == CFRunLoopGetCurrent(), 1);

    memset(&cs, 0, sizeof(cs));
    CFRunLoopSourceContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.version = 0;
    ctx.info = &cs;
    ctx.perform = cross_perform;
    cross_src = CFRunLoopSourceCreate(NULL, 0, &ctx);
    T_CHECK(cross_src != NULL, 2);
    CFRunLoopAddSource(main_rl, cross_src, kCFRunLoopDefaultMode);
    T_CHECK(CFRunLoopContainsSource(main_rl, cross_src, kCFRunLoopDefaultMode), 3);

    pthread_t tid;
    T_CHECK(pthread_create(&tid, NULL, signaler_thread, NULL) == 0, 4);
    pthread_mutex_lock(&mu);
    ready_go = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);

    double t0 = mono_sec();
    CFRunLoopRun(); // returns when cross_perform calls CFRunLoopStop(main_rl)
    double dt = mono_sec() - t0;
    void *tret = NULL;
    T_CHECK(pthread_join(tid, &tret) == 0, 5);
    T_CHECK(tret == NULL, 6);
    T_CHECK(cs.perform_calls == 1 && cs.state_val == 1234, 7);
    T_CHECK(pthread_equal(cs.perform_thread, main_tid) && cs.perform_loop == main_rl, 8);
    T_CHECK(dt < 2.0, 9); // bounded total wait
    T_CHECK(CFRunLoopSourceIsValid(cross_src), 10); // signal did not invalidate source

    CFRunLoopSourceInvalidate(cross_src);
    T_CHECK(!CFRunLoopSourceIsValid(cross_src) && !CFRunLoopContainsSource(main_rl, cross_src, kCFRunLoopDefaultMode), 11);
    CFRelease(cross_src);

    // Idle unsignaled source + CFRunLoopWakeUp: wakes from wait, keeps looping until deadline.
    CFRunLoopSourceRef idle_src = CFRunLoopSourceCreate(NULL, 0, NULL);
    T_CHECK(idle_src != NULL, 12);
    CFRunLoopAddSource(main_rl, idle_src, kCFRunLoopDefaultMode);
    T_CHECK(pthread_create(&tid, NULL, wakeup_thread, main_rl) == 0, 13);
    double t1 = mono_sec();
    CFRunLoopRunResult r = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, 0);
    double dt2 = mono_sec() - t1;
    void *wret = NULL;
    T_CHECK(pthread_join(tid, &wret) == 0, 14);
    T_CHECK(wret == (void *)(intptr_t)1, 15); // worker observed IsWaiting true and woke it
    T_CHECK(r == kCFRunLoopRunTimedOut, 16); // wakeup alone is not a handled source
    T_CHECK(dt2 >= 0.15 && dt2 < 1.5, 17);
    T_CHECK(!CFRunLoopIsWaiting(main_rl), 18);

    CFRunLoopRemoveSource(main_rl, idle_src, kCFRunLoopDefaultMode);
    CFRunLoopSourceInvalidate(idle_src);
    CFRelease(idle_src);
    printf("SOURCE_CROSS_OK\n");
    return 0;
}
