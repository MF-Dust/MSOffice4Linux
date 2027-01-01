// D11 guest fixture: concurrent global pool parallelism, exactly-once blocks,
// suspend/resume semantics, semaphore edge cases, release without bg leftovers.
#include "darwin_thread.h"
#include "dispatch_min.h"
#include <stdio.h>
#include <stdint.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "dispatch_conc FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

static pthread_mutex_t bar_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t bar_cv = PTHREAD_COND_INITIALIZER;
static int bar_in = 0;
static void *par_sem = 0;

static void parallel_probe(void) {
    pthread_mutex_lock(&bar_mu);
    bar_in++;
    if (bar_in == 4) {
        pthread_cond_broadcast(&bar_cv);
    } else {
        while (bar_in < 4)
            pthread_cond_wait(&bar_cv, &bar_mu);
    }
    pthread_mutex_unlock(&bar_mu);
    dispatch_semaphore_signal(par_sem);
}

static int done_flags[100];
static int once_total = 0;
static void *many_sem = 0;

static void af_work(void *ctx) {
    intptr_t n = (intptr_t)ctx;
    __atomic_add_fetch(&once_total, (int)n, __ATOMIC_SEQ_CST);
    dispatch_semaphore_signal(many_sem);
}

static int s_count = 0;
static int s_order[5];
static void *s_sem = 0;
static void *other_sem = 0;
static int other_done = 0;

static void other_task(void) {
    volatile int spin = 0;
    for (int i = 0; i < 5000; ++i) spin += i;
    (void)spin;
    __atomic_add_fetch(&other_done, 1, __ATOMIC_SEQ_CST);
    dispatch_semaphore_signal(other_sem);
}

static int sem_forever_worker_rc = -1;
static void *sem_forever_waiter(void *arg) {
    sem_forever_worker_rc = (int)dispatch_semaphore_wait(arg, DISPATCH_TIME_FOREVER);
    return 0;
}

int main(void) {
    // 1. Global concurrent pool runs tasks in parallel (4-way barrier probe).
    void *gq = dispatch_get_global_queue(0, 0);
    CHECK(gq != 0, 10);
    CHECK(dispatch_get_global_queue(-2, 0) == gq, 11);
    par_sem = dispatch_semaphore_create(0);
    CHECK(par_sem != 0, 12);
    for (int i = 0; i < 4; ++i)
        dispatch_async(gq, ^{ parallel_probe(); }); // zero-capture -> global block literal
    for (int i = 0; i < 4; ++i)
        CHECK(dispatch_semaphore_wait(par_sem, 5000000000ULL) == 0, 13);

    // 2. 200 blocks via dispatch_async and dispatch_async_f: each runs once.
    many_sem = dispatch_semaphore_create(0);
    CHECK(many_sem != 0, 14);
    for (int i = 0; i < 100; ++i) {
        dispatch_async(gq, ^{
            done_flags[i] = 1;
            dispatch_semaphore_signal(many_sem);
        });
        dispatch_async_f(gq, (void *)(intptr_t)(i + 1), af_work);
    }
    for (int k = 0; k < 200; ++k)
        CHECK(dispatch_semaphore_wait(many_sem, 5000000000ULL) == 0, 15);
    int flag_sum = 0;
    for (int i = 0; i < 100; ++i) flag_sum += done_flags[i];
    CHECK(flag_sum == 100, 16);
    long expected_sum = 0;
    for (int i = 1; i <= 100; ++i) expected_sum += i;
    CHECK(once_total == expected_sum, 17);

    // 3. Suspend/resume on serial queue (no fixed sleeps anywhere).
    void *qs = dispatch_queue_create("d11.suspendable", DISPATCH_QUEUE_SERIAL);
    CHECK(qs != 0, 20);
    dispatch_sync(qs, ^{ }); // ensures qs idle before suspend
    s_sem = dispatch_semaphore_create(0);
    other_sem = dispatch_semaphore_create(0);
    CHECK(s_sem != 0 && other_sem != 0, 21);
    dispatch_suspend(qs);
    for (int i = 0; i < 5; ++i) {
        dispatch_async(qs, ^{
            s_order[s_count] = s_count;
            s_count++;
            dispatch_semaphore_signal(s_sem);
        });
    }
    // Deterministic immediate state assertion: suspended queue ran nothing.
    CHECK(dispatch_semaphore_wait(s_sem, DISPATCH_TIME_NOW) != 0, 22);
    CHECK(s_count == 0, 23);
    // Perform verifiable work elsewhere (bounded semaphore waits, no sleep) and
    // re-check that suspended tasks never started in the meantime.
    for (int i = 0; i < 40; ++i)
        dispatch_async(gq, ^{ other_task(); });
    for (int i = 0; i < 40; ++i)
        CHECK(dispatch_semaphore_wait(other_sem, 5000000000ULL) == 0, 24);
    CHECK(other_done == 40 && s_count == 0, 25);
    CHECK(dispatch_semaphore_wait(s_sem, DISPATCH_TIME_NOW) != 0, 26);

    dispatch_resume(qs);
    for (int i = 0; i < 5; ++i)
        CHECK(dispatch_semaphore_wait(s_sem, 5000000000ULL) == 0, 27);
    CHECK(s_count == 5, 28);
    for (int i = 0; i < 5; ++i)
        CHECK(s_order[i] == i, 29);

    // 4. Semaphore edge cases, relative timeout, FOREVER cross-thread wakeup.
    CHECK(dispatch_semaphore_create(-1) == 0, 30);
    void *s = dispatch_semaphore_create(2);
    CHECK(s != 0, 31);
    CHECK(dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) == 0, 32);
    CHECK(dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) == 0, 33);
    CHECK(dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) != 0, 34);
    dispatch_semaphore_signal(s);
    CHECK(dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) == 0, 35);
    CHECK(dispatch_semaphore_wait(s, 1000000ULL) != 0, 36); // 1ms relative timeout -> non-zero

    void *s2 = dispatch_semaphore_create(0);
    pthread_t sw;
    CHECK(pthread_create(&sw, 0, sem_forever_waiter, s2) == 0, 37);
    // Semaphore counting handles either signal-before-wait or wake-from-wait.
    intptr_t wake_ret = dispatch_semaphore_signal(s2);
    (void)wake_ret;
    CHECK(pthread_join(sw, 0) == 0, 38);
    CHECK(sem_forever_worker_rc == 0, 39);
    dispatch_semaphore_release(s);
    dispatch_release(s2); // dispatch_release also handles semaphore objects

    // 5. Release clean teardown: no background tasks running after release returns.
    void *qd = dispatch_queue_create("d11.release.test", DISPATCH_QUEUE_SERIAL);
    void *qd_sem = dispatch_semaphore_create(0);
    CHECK(qd != 0 && qd_sem != 0, 40);
    __block int qd_count = 0;
    for (int i = 0; i < 8; ++i) {
        dispatch_async(qd, ^{
            qd_count++;
            dispatch_semaphore_signal(qd_sem);
        });
    }
    for (int i = 0; i < 8; ++i)
        CHECK(dispatch_semaphore_wait(qd_sem, 5000000000ULL) == 0, 41);
    CHECK(qd_count == 8, 42);
    dispatch_release(qd); // joins worker before returning
    for (int i = 0; i < 20; ++i)
        dispatch_async(gq, ^{ other_task(); });
    // Wait remaining 20 other_task completions
    for (int i = 0; i < 20; ++i)
        CHECK(dispatch_semaphore_wait(other_sem, 5000000000ULL) == 0, 43);
    CHECK(qd_count == 8, 44); // no residual background task incremented counter

    // Suspended queue release: drops pending blocks cleanly and stops worker.
    void *qs2 = dispatch_queue_create("d11.suspended.release", DISPATCH_QUEUE_SERIAL);
    CHECK(qs2 != 0, 45);
    dispatch_suspend(qs2);
    __block int qs2_count = 0;
    for (int i = 0; i < 3; ++i) {
        dispatch_async(qs2, ^{
            qs2_count++;
        });
    }
    dispatch_release(qs2); // must return promptly, never hang on suspended items
    for (int i = 0; i < 10; ++i)
        dispatch_async(gq, ^{ other_task(); });
    for (int i = 0; i < 10; ++i)
        CHECK(dispatch_semaphore_wait(other_sem, 5000000000ULL) == 0, 46);
    CHECK(qs2_count == 0, 47);

    dispatch_release(qs);
    dispatch_semaphore_release(par_sem);
    dispatch_semaphore_release(many_sem);
    dispatch_semaphore_release(s_sem);
    dispatch_semaphore_release(other_sem);
    dispatch_semaphore_release(qd_sem);
    printf("DISPATCH_CONC_OK\n");
    fflush(0);
    return 0;
}
