// CFRunLoopPerformBlock FIFO order, cross-thread delivery, Stop and loop cleanup.
#include "t_common.h"

struct Rec { int seq[16]; int n; };

static CFRunLoopRef main_rl;
static int shared_state = 0;
static pthread_t block_tid;
static int block_mode_run_count = 0;

static void *poster_stop_thread(void *arg) {
    (void)arg;
    CFRunLoopPerformBlock(main_rl, kCFRunLoopDefaultMode, ^{
        shared_state = 42;
        block_tid = pthread_self();
        CFRunLoopStop(main_rl);
    });
    return NULL;
}

static void *poster_value_thread(void *arg) {
    (void)arg;
    CFRunLoopPerformBlock(main_rl, kCFRunLoopDefaultMode, ^{
        shared_state = 77;
        block_mode_run_count++;
    });
    return NULL;
}

static void *worker_empty_loop_thread(void *arg) {
    int *counter = (int *)arg;
    CFRunLoopRef wloop = CFRunLoopGetCurrent();
    if (!wloop || wloop == main_rl || CFRunLoopGetMain() != main_rl)
        return (void *)(intptr_t)50;
    // Fresh empty mode CFRunLoopRun must return without hanging (no sources/timers).
    double t0 = mono_sec();
    CFRunLoopRun();
    if (mono_sec() - t0 > 1.0)
        return (void *)(intptr_t)51;
    // Now queue blocks on a loop that is not run again; thread exit -> TLS loop release.
    CFRunLoopPerformBlock(wloop, kCFRunLoopDefaultMode, ^{ (*counter) += 100; });
    CFRunLoopPerformBlock(wloop, kCFRunLoopDefaultMode, ^{ (*counter) += 200; });
    return NULL;
}

int main(void) {
    main_rl = CFRunLoopGetCurrent();
    T_CHECK(main_rl != NULL, 1);

    // 1. Strict FIFO order 0..4, then TimedOut without re-execution.
    struct Rec rec;
    memset(&rec, 0, sizeof(rec));
    struct Rec *rp = &rec;
    for (int i = 0; i < 5; ++i) {
        CFRunLoopPerformBlock(main_rl, kCFRunLoopDefaultMode, ^{
            if (rp->n < 16)
                rp->seq[rp->n++] = i;
        });
    }
    CFRunLoopRunResult r1 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, 0);
    T_CHECK(r1 == kCFRunLoopRunTimedOut, 2);
    T_CHECK(rec.n == 5, 3);
    for (int i = 0; i < 5; ++i)
        T_CHECK(rec.seq[i] == i, 4);

    CFRunLoopRunResult r2 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, 0);
    T_CHECK(r2 == kCFRunLoopRunTimedOut && rec.n == 5, 5);

    // 2. Cross-thread PerformBlock updates shared state on main thread and Stops CFRunLoopRun.
    // Keep an idle source in default mode so CFRunLoopRun does not exit before the worker posts.
    CFRunLoopSourceRef keep_src = CFRunLoopSourceCreate(NULL, 0, NULL);
    T_CHECK(keep_src != NULL, 20);
    CFRunLoopAddSource(main_rl, keep_src, kCFRunLoopDefaultMode);
    pthread_t tid;
    T_CHECK(pthread_create(&tid, NULL, poster_stop_thread, NULL) == 0, 6);
    double t0 = mono_sec();
    CFRunLoopRun();
    double dt = mono_sec() - t0;
    T_CHECK(pthread_join(tid, NULL) == 0, 7);
    CFRunLoopRemoveSource(main_rl, keep_src, kCFRunLoopDefaultMode);
    CFRunLoopSourceInvalidate(keep_src);
    CFRelease(keep_src);
    if (!(shared_state == 42 && block_tid == pthread_self() && dt < 2.0)) fprintf(stderr, "dbg shared=%d tid_eq=%d dt=%f\n", shared_state, block_tid == pthread_self(), dt);
    T_CHECK(shared_state == 42 && block_tid == pthread_self() && dt < 2.0, 8);

    // 3. Cross-thread PerformBlock + RunInMode(returnAfter=true) -> HandledSource (4).
    shared_state = 0;
    T_CHECK(pthread_create(&tid, NULL, poster_value_thread, NULL) == 0, 9);
    CFRunLoopRunResult r3 = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 2.0, 1);
    T_CHECK(pthread_join(tid, NULL) == 0, 10);
    T_CHECK(r3 == kCFRunLoopRunHandledSource && shared_state == 77 && block_mode_run_count == 1, 11);

    // 4. Leftover queued blocks on exited worker loop are not executed.
    int counter = 0;
    T_CHECK(pthread_create(&tid, NULL, worker_empty_loop_thread, &counter) == 0, 12);
    void *wret = NULL;
    T_CHECK(pthread_join(tid, &wret) == 0, 13);
    T_CHECK(wret == NULL && counter == 0, 14);

    printf("BLOCKS_PERF_OK\n");
    return 0;
}
