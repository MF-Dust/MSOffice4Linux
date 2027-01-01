// D11 guest fixture: concurrent pthread_once and TSD isolation + destructors.
#include "darwin_thread.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "once_tsd FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static int once_calls = 0;
static int in_init = 0;
static int overlap = 0;
static int recursive_once_rc = -1;

static pthread_mutex_t start_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t start_cv = PTHREAD_COND_INITIALIZER;
static int arrived = 0;
static int go = 0;
static int after_once_ok = 0;

static void do_once_init(void) {
    if (__sync_lock_test_and_set(&in_init, 1) != 0)
        overlap = 1;
    once_calls++;
    volatile int spin = 0;
    for (int i = 0; i < 200000; ++i) spin += i; // widen overlap window, no sleep
    (void)spin;
    // Recursive pthread_once on the same control object from init_routine must
    // not deadlock: our implementation returns Darwin EDEADLK (11).
    recursive_once_rc = pthread_once(&s_once, do_once_init);
    __sync_lock_release(&in_init);
}

static void *once_thread(void *arg) {
    (void)arg;
    pthread_mutex_lock(&start_mu);
    arrived++;
    pthread_cond_broadcast(&start_cv);
    while (!go)
        pthread_cond_wait(&start_cv, &start_mu);
    pthread_mutex_unlock(&start_mu);

    int rc = pthread_once(&s_once, do_once_init);
    pthread_mutex_lock(&start_mu);
    if (rc == 0 && once_calls == 1)
        after_once_ok++;
    pthread_mutex_unlock(&start_mu);
    return 0;
}

// TSD isolation test: 8 threads each own 2 malloc'd cells; 5 barrier rounds
// verify no cross-thread bleed; even threads return, odd threads pthread_exit.
#define TSD_THREADS 8
#define TSD_ROUNDS 5
static pthread_key_t k1, k2;
static int d1_calls = 0, d2_calls = 0;
static int dtor_bad_ptr = 0;

static void d1_fn(void *p) {
    int *cell = (int *)p;
    if (!cell || cell[0] != 0x11 || cell[1] < 0 || cell[1] >= TSD_THREADS) dtor_bad_ptr++;
    pthread_mutex_lock(&start_mu);
    d1_calls++;
    pthread_mutex_unlock(&start_mu);
    free(cell);
}
static void d2_fn(void *p) {
    int *cell = (int *)p;
    if (!cell || cell[0] != 0x22 || cell[1] < 0 || cell[1] >= TSD_THREADS) dtor_bad_ptr++;
    pthread_mutex_lock(&start_mu);
    d2_calls++;
    pthread_mutex_unlock(&start_mu);
    free(cell);
}

static pthread_mutex_t b_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t b_cv = PTHREAD_COND_INITIALIZER;
static int b_in = 0, b_phase = 0;

static void sync_all(int n) {
    pthread_mutex_lock(&b_mu);
    int my_phase = b_phase;
    b_in++;
    if (b_in == n) {
        b_in = 0;
        b_phase++;
        pthread_cond_broadcast(&b_cv);
    } else {
        while (b_phase == my_phase)
            pthread_cond_wait(&b_cv, &b_mu);
    }
    pthread_mutex_unlock(&b_mu);
}

static int tsd_failed = 0;

static void *tsd_worker(void *arg) {
    int id = (int)(intptr_t)arg;
    int *a = (int *)malloc(2 * sizeof(int));
    int *b = (int *)malloc(2 * sizeof(int));
    if (!a || !b) return (void *)1;
    a[0] = 0x11; a[1] = id;
    b[0] = 0x22; b[1] = id;
    if (pthread_setspecific(k1, a) != 0 || pthread_setspecific(k2, b) != 0)
        return (void *)2;

    for (int r = 0; r < TSD_ROUNDS; ++r) {
        sync_all(TSD_THREADS);
        // All 8 threads are simultaneously inside barrier holding their values.
        int *ga = (int *)pthread_getspecific(k1);
        int *gb = (int *)pthread_getspecific(k2);
        if (ga != a || gb != b || ga[0] != 0x11 || ga[1] != id || gb[0] != 0x22 || gb[1] != id) {
            pthread_mutex_lock(&start_mu);
            tsd_failed++;
            pthread_mutex_unlock(&start_mu);
        }
        // Repeated same-thread lookup yields identical pointer
        if (pthread_getspecific(k1) != ga) {
            pthread_mutex_lock(&start_mu);
            tsd_failed++;
            pthread_mutex_unlock(&start_mu);
        }
        sync_all(TSD_THREADS);
    }

    if (id == 0) {
        // Replacing TSD value does NOT call destructor on old value (POSIX):
        int *a2 = (int *)malloc(2 * sizeof(int));
        a2[0] = 0x11; a2[1] = id;
        pthread_setspecific(k1, a2);
        if (pthread_getspecific(k1) != a2) tsd_failed++;
        free(a); // caller owns replaced old pointer
    }
    sync_all(TSD_THREADS); // keep all threads alive until checks complete

    if (id % 2 == 1)
        pthread_exit((void *)(intptr_t)(100 + id)); // odd: pthread_exit path
    return (void *)(intptr_t)(200 + id); // even: normal return path
}

int main(void) {
    // 1. 16 threads race into pthread_once simultaneously
    pthread_t ts[16];
    for (int i = 0; i < 16; ++i)
        CHECK(pthread_create(&ts[i], 0, once_thread, 0) == 0, 10);
    pthread_mutex_lock(&start_mu);
    while (arrived < 16)
        pthread_cond_wait(&start_cv, &start_mu);
    go = 1;
    pthread_cond_broadcast(&start_cv);
    pthread_mutex_unlock(&start_mu);
    for (int i = 0; i < 16; ++i)
        CHECK(pthread_join(ts[i], 0) == 0, 11);
    CHECK(once_calls == 1, 12);
    CHECK(overlap == 0, 13);
    CHECK(after_once_ok == 16, 14);
    CHECK(recursive_once_rc == D_EDEADLK, 15);

    // Invalid once control signature -> EINVAL
    pthread_once_t bad_once;
    bad_once.__sig = 0x12345678;
    CHECK(pthread_once(&bad_once, do_once_init) == D_EINVAL, 16);
    CHECK(once_calls == 1, 17);

    // 2. TSD creation, isolation, destructors on return and pthread_exit
    CHECK(pthread_key_create(&k1, d1_fn) == 0, 20);
    CHECK(pthread_key_create(&k2, d2_fn) == 0, 21);
    CHECK(k1 != k2, 22);

    // Invalid keys are rejected without touching host internals.
    CHECK(pthread_getspecific(0xDEADBEEFULL) == 0, 23);
    CHECK(pthread_setspecific(0xDEADBEEFULL, (void *)1) == D_EINVAL, 24);
    CHECK(pthread_key_delete(0xDEADBEEFULL) == D_EINVAL, 25);
    uint64_t oversized = (1ULL << 32) | k1;
    CHECK(pthread_getspecific(oversized) == 0, 26);

    pthread_t wts[TSD_THREADS];
    for (int i = 0; i < TSD_THREADS; ++i)
        CHECK(pthread_create(&wts[i], 0, tsd_worker, (void *)(intptr_t)i) == 0, 27);
    for (int i = 0; i < TSD_THREADS; ++i) {
        void *rv = 0;
        CHECK(pthread_join(wts[i], &rv) == 0, 28);
        long expected = (i % 2 == 1) ? (100 + i) : (200 + i);
        CHECK((long)(intptr_t)rv == expected, 29);
    }
    CHECK(d1_calls == TSD_THREADS, 30); // destructor once per thread despite overwrite of old ptr
    CHECK(d2_calls == TSD_THREADS, 31);
    CHECK(dtor_bad_ptr == 0, 32);
    CHECK(tsd_failed == 0, 33);

    CHECK(pthread_key_delete(k1) == 0, 34);
    CHECK(pthread_key_delete(k2) == 0, 35);
    CHECK(pthread_setspecific(k1, (void *)1) == D_EINVAL, 36); // deleted key -> EINVAL

    printf("ONCE_TSD_OK\n");
    fflush(0);
    return 0;
}
