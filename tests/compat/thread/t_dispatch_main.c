// D11 guest fixture: main queue affinity — tasks submitted to dispatch_get_main_queue()
// run ONLY on the main thread (pthread_main_np() == 1, pthread_self() == main tid),
// in FIFO order, when main enters dispatch_main().  Verified by real process rc=0.
#include "darwin_thread.h"
#include "dispatch_min.h"
#include <stdio.h>

static pthread_t main_tid;
static int seq = 0;

static void fail_exit(int code) {
    printf("MAIN_QUEUE_FAIL %d\n", code);
    fflush(0);
    exit(code);
}

int main(void) {
    if (pthread_main_np() != 1) return 50;
    main_tid = pthread_self();
    void *mq = dispatch_get_main_queue();
    if (!mq) return 51;

    dispatch_async(mq, ^{
        if (pthread_main_np() != 1 || !pthread_equal(pthread_self(), main_tid)) fail_exit(61);
        if (seq != 0) fail_exit(62);
        seq++;
    });
    dispatch_async(mq, ^{
        if (pthread_main_np() != 1 || !pthread_equal(pthread_self(), main_tid)) fail_exit(63);
        if (seq != 1) fail_exit(64);
        seq++;
    });
    dispatch_async(mq, ^{
        if (pthread_main_np() != 1 || !pthread_equal(pthread_self(), main_tid)) fail_exit(65);
        if (seq != 2) fail_exit(66);
        seq++;
        printf("MAIN_QUEUE_MAIN_THREAD_OK\n");
        fflush(0);
        exit(0);
    });

    dispatch_main(); // runs queued main-queue blocks on this main thread; never returns
    return 0;
}
