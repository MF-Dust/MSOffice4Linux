// D11 guest fixture: serial dispatch queues, FIFO order, dispatch_sync,
// cross-queue sync from workers, reentrant async (no lock held in callbacks).
#include "darwin_thread.h"
#include "dispatch_min.h"
#include <stdio.h>
#include <stdint.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "dispatch_serial FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

static void *q1_global = 0;

static int order100[100];
static int pos100 = 0;

struct ItemCtx { int idx; int tag; };
static struct ItemCtx q1_ctx[30], q2_ctx[30];
static int q1_expected = 0, q2_expected = 0;
static int q1_ok = 1, q2_ok = 1;
static void *seq_sem = 0;

static void ordered_work(void *p) {
    struct ItemCtx *c = (struct ItemCtx *)p;
    volatile int spin = 0;
    for (int i = 0; i < 30000; ++i) spin += i; // overlap work on q1 and q2, no sleep
    (void)spin;
    if (c->tag == 1) {
        if (c->idx != q1_expected) q1_ok = 0;
        q1_expected++;
    } else {
        if (c->idx != q2_expected) q2_ok = 0;
        q2_expected++;
    }
    dispatch_semaphore_signal(seq_sem);
}

static void set_int_cb(void *p) {
    *(int *)p = 88;
}

static void *worker_sync_to_serial(void *arg) {
    (void)arg;
    __block int v = 0;
    dispatch_sync(q1_global, ^{ v = 77; });
    return (void *)(intptr_t)v;
}

static int reentrant_inner_ran = 0;
static void *re_sem_global = 0;

int main(void) {
    q1_global = dispatch_queue_create("d11.serial.one", DISPATCH_QUEUE_SERIAL);
    void *q2 = dispatch_queue_create("d11.serial.two", 0);
    CHECK(q1_global != 0 && q2 != 0 && q1_global != q2, 10);
    CHECK(dispatch_queue_create("d11.bad.attr", (void *)0x1) == 0, 11);

    void *done_sem = dispatch_semaphore_create(0);
    CHECK(done_sem != 0, 12);

    // 1. 100 tasks strictly in FIFO submission order on serial queue
    for (int i = 0; i < 100; ++i) {
        dispatch_async(q1_global, ^{
            order100[i] = pos100;
            pos100++;
            dispatch_semaphore_signal(done_sem);
        });
    }
    for (int k = 0; k < 100; ++k)
        CHECK(dispatch_semaphore_wait(done_sem, DISPATCH_TIME_FOREVER) == 0, 13);
    CHECK(pos100 == 100, 14);
    for (int i = 0; i < 100; ++i)
        CHECK(order100[i] == i, 15);

    // 2. Two serial queues progress independently while each keeps own order
    seq_sem = dispatch_semaphore_create(0);
    CHECK(seq_sem != 0, 16);
    for (int i = 0; i < 30; ++i) {
        q1_ctx[i].idx = i; q1_ctx[i].tag = 1;
        q2_ctx[i].idx = i; q2_ctx[i].tag = 2;
        dispatch_async_f(q1_global, &q1_ctx[i], ordered_work);
        dispatch_async_f(q2, &q2_ctx[i], ordered_work);
    }
    for (int k = 0; k < 60; ++k)
        CHECK(dispatch_semaphore_wait(seq_sem, 5000000000ULL) == 0, 17);
    CHECK(q1_ok && q2_ok && q1_expected == 30 && q2_expected == 30, 18);

    // 3. dispatch_sync / dispatch_sync_f block until complete and return result
    __block int sync_val = 0;
    dispatch_sync(q1_global, ^{ sync_val = 42; });
    CHECK(sync_val == 42, 19);
    int sf_val = 0;
    dispatch_sync_f(q2, &sf_val, set_int_cb);
    CHECK(sf_val == 88, 20);

    // 4. Worker pthread calling dispatch_sync onto a serial queue blocks properly
    pthread_t wt;
    CHECK(pthread_create(&wt, 0, worker_sync_to_serial, 0) == 0, 21);
    void *wrv = 0;
    CHECK(pthread_join(wt, &wrv) == 0 && wrv == (void *)(intptr_t)77, 22);

    // 5. Cross-queue nested dispatch_sync (q1 task syncs onto q2)
    __block int cross_res = 0;
    void *cross_sem = dispatch_semaphore_create(0);
    dispatch_async(q1_global, ^{
        dispatch_sync(q2, ^{
            cross_res = 99;
        });
        dispatch_semaphore_signal(cross_sem);
    });
    CHECK(dispatch_semaphore_wait(cross_sem, 5000000000ULL) == 0, 23);
    CHECK(cross_res == 99, 24);

    // 6. Callback reentrant submission to SAME queue: must NOT hold queue lock.
    re_sem_global = dispatch_semaphore_create(0);
    CHECK(re_sem_global != 0, 25);
    dispatch_async(q1_global, ^{
        // If queue mutex were held across block invoke, this nested dispatch_async
        // would deadlock on q1->mu and outer `timeout 10` would fail the test.
        dispatch_async(q1_global, ^{
            reentrant_inner_ran = 1;
            dispatch_semaphore_signal(re_sem_global);
        });
    });
    CHECK(dispatch_semaphore_wait(re_sem_global, 5000000000ULL) == 0, 26);
    CHECK(reentrant_inner_ran == 1, 27);

    // 7. retain/release balance and release teardown with no residual execution
    dispatch_retain(q1_global);
    dispatch_release(q1_global); // still has our creator ref -> must stay usable
    __block int after_retain = 0;
    dispatch_sync(q1_global, ^{ after_retain = 55; });
    CHECK(after_retain == 55, 28);

    dispatch_release(q2);
    // q2 released (worker joined inside release).  q1 continues unaffected.
    dispatch_sync(q1_global, ^{ });
    CHECK(after_retain == 55, 29);

    dispatch_release(q1_global);
    dispatch_semaphore_release(done_sem);
    dispatch_semaphore_release(seq_sem);
    dispatch_semaphore_release(cross_sem);
    dispatch_semaphore_release(re_sem_global);
    printf("DISPATCH_SERIAL_OK\n");
    fflush(0);
    return 0;
}
