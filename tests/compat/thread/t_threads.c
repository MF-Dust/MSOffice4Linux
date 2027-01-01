// D11 guest fixture: create/join/exit/detach lifecycle and attr coverage.
#include "darwin_thread.h"
#include <stdio.h>
#include <string.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "threads FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

static pthread_mutex_t w_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t w_cv = PTHREAD_COND_INITIALIZER;
static int w_arrived = 0;
static int w_go = 0;
static int w_wave = 0;
static int w_main_bad = 0;
static pthread_t w_tids[20];

static void *wave_worker(void *arg) {
    int idx = (int)(intptr_t)arg; // 0..19 index in this wave
    pthread_mutex_lock(&w_mu);
    w_tids[idx] = pthread_self();
    if (pthread_main_np() != 0)
        w_main_bad = 1;
    w_arrived++;
    pthread_cond_broadcast(&w_cv);
    while (!w_go)
        pthread_cond_wait(&w_cv, &w_mu);
    pthread_mutex_unlock(&w_mu);
    return (void *)(intptr_t)(w_wave * 100000 + idx * 13 + 5);
}

static pthread_key_t k_exit;
static int tsd_exit_dtor_calls = 0;
static pthread_mutex_t tsd_cnt_mu = PTHREAD_MUTEX_INITIALIZER;

static void exit_key_dtor(void *p) {
    // p must equal the exact pointer set by the worker.
    int v = (int)(intptr_t)p;
    pthread_mutex_lock(&tsd_cnt_mu);
    if (v != 777)
        tsd_exit_dtor_calls = -1000;
    else
        tsd_exit_dtor_calls++;
    pthread_mutex_unlock(&tsd_cnt_mu);
}

static void *exit_lvl4(void *p) {
    pthread_exit(p); // nested 4 frames deep
    return 0;
}
static void *exit_lvl3(void *p) { return exit_lvl4(p); }
static void *exit_lvl2(void *p) { return exit_lvl3(p); }
static void *exit_lvl1(void *p) { return exit_lvl2(p); }

static void *exit_worker(void *p) {
    pthread_setspecific(k_exit, (void *)(intptr_t)777);
    return exit_lvl1(p);
}

// Detach & gate helpers
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static int gate_open = 0;
static int gate_done = 0;
static int detached_tsd_done = 0;
static pthread_key_t k_det;

static void det_tsd_dtor(void *p) {
    (void)p;
    pthread_mutex_lock(&g_mu);
    detached_tsd_done++;
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
}

static void *gated_detached(void *arg) {
    pthread_setspecific(k_det, (void *)(intptr_t)1);
    pthread_mutex_lock(&g_mu);
    while (!gate_open)
        pthread_cond_wait(&g_cv, &g_mu);
    gate_done++;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mu);
    return arg;
}

static void *self_join_worker(void *arg) {
    (void)arg;
    // Self join must return Darwin EDEADLK (11), never hang.
    int rc = pthread_join(pthread_self(), 0);
    return (void *)(intptr_t)rc;
}

static void *small_stack_worker(void *arg) {
    volatile long sum = 0;
    for (int i = 0; i < 1000; ++i) sum += i;
    return (void *)(intptr_t)(sum == 499500 ? 99 : -1);
}

int main(void) {
    CHECK(pthread_main_np() == 1, 10);
    CHECK(pthread_is_threaded_np() == 0, 11); // before any pthread_create in process
    void *ms = 0;
    CHECK(pthread_join(pthread_self(), &ms) == D_EDEADLK, 12);

    // 1. 10 waves x 20 threads = 200 joinable threads with exact pointer results
    pthread_t wave_tids[20];
    for (int w = 0; w < 10; ++w) {
        for (int i = 0; i < 20; ++i)
            CHECK(pthread_create(&wave_tids[i], 0, wave_worker, (void *)(intptr_t)i) == 0, 20);
        pthread_mutex_lock(&w_mu);
        while (w_arrived < 20)
            pthread_cond_wait(&w_cv, &w_mu);
        // All 20 threads simultaneously alive -> pthread_t handles pairwise distinct
        for (int i = 0; i < 20; ++i) {
            CHECK(w_tids[i] != pthread_self() && w_tids[i] != 0, 21);
            for (int j = i + 1; j < 20; ++j)
                CHECK(w_tids[i] != w_tids[j], 22);
        }
        CHECK(w_main_bad == 0, 23);
        w_go = 1;
        pthread_cond_broadcast(&w_cv);
        pthread_mutex_unlock(&w_mu);

        for (int i = 0; i < 20; ++i) {
            void *rv = 0;
            CHECK(pthread_join(wave_tids[i], &rv) == 0, 24);
            CHECK(rv == (void *)(intptr_t)(w * 100000 + i * 13 + 5), 25);
        }
        // Double join on a retired handle safely returns EINVAL (tombstone).
        CHECK(pthread_join(wave_tids[0], 0) == D_EINVAL, 26);
        CHECK(pthread_detach(wave_tids[0]) == D_EINVAL, 27);
        pthread_mutex_lock(&w_mu);
        w_arrived = 0;
        w_go = 0;
        w_wave++;
        pthread_mutex_unlock(&w_mu);
    }
    CHECK(pthread_is_threaded_np() != 0, 28);

    // 2. pthread_exit from nested frames preserves exact pointer & runs TSD dtor
    CHECK(pthread_key_create(&k_exit, exit_key_dtor) == 0, 30);
    pthread_t te;
    CHECK(pthread_create(&te, 0, exit_worker, (void *)(intptr_t)0xABCDEF12) == 0, 31);
    void *exit_ret = 0;
    CHECK(pthread_join(te, &exit_ret) == 0, 32);
    CHECK(exit_ret == (void *)(intptr_t)0xABCDEF12, 33);
    pthread_mutex_lock(&tsd_cnt_mu);
    CHECK(tsd_exit_dtor_calls == 1, 34);
    pthread_mutex_unlock(&tsd_cnt_mu);

    // 3. Detach API semantics while target thread is still alive on gate
    CHECK(pthread_key_create(&k_det, det_tsd_dtor) == 0, 40);
    pthread_attr_t at;
    int ds = 0;
    CHECK(pthread_attr_init(&at) == 0, 41);
    CHECK(pthread_attr_getdetachstate(&at, &ds) == 0 && ds == PTHREAD_CREATE_JOINABLE, 42);
    CHECK(pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED) == 0, 43);
    CHECK(pthread_attr_getdetachstate(&at, &ds) == 0 && ds == PTHREAD_CREATE_DETACHED, 44);
    CHECK(pthread_attr_setdetachstate(&at, 99) == D_EINVAL, 45);

    pthread_t dt;
    CHECK(pthread_create(&dt, &at, gated_detached, (void *)(intptr_t)55) == 0, 46);
    CHECK(pthread_detach(dt) == D_EINVAL, 47); // already detached
    CHECK(pthread_join(dt, 0) == D_EINVAL, 48); // join on detached rejected

    // Open gate and wait for thread function + its TSD destructor to complete.
    pthread_mutex_lock(&g_mu);
    gate_open = 1;
    pthread_cond_signal(&g_cv);
    struct timespec far_future = {4102444800L, 0};
    while (detached_tsd_done < 1)
        CHECK(pthread_cond_timedwait(&g_cv, &g_mu, &far_future) == 0, 49);
    CHECK(gate_done == 1, 50);
    pthread_mutex_unlock(&g_mu);

    // 4. 20 detached threads via default attr + detach() after create; all exit cleanly
    int saved_det_before = 0;
    pthread_mutex_lock(&g_mu);
    saved_det_before = detached_tsd_done;
    pthread_mutex_unlock(&g_mu);
    pthread_t dts[20];
    for (int i = 0; i < 20; ++i) {
        CHECK(pthread_create(&dts[i], 0, gated_detached, (void *)(intptr_t)i) == 0, 51);
        CHECK(pthread_detach(dts[i]) == 0, 52);
    }
    pthread_mutex_lock(&g_mu);
    while (detached_tsd_done - saved_det_before < 20)
        CHECK(pthread_cond_timedwait(&g_cv, &g_mu, &far_future) == 0, 53);
    pthread_mutex_unlock(&g_mu);

    // 5. Self-join from worker returns EDEADLK=11
    pthread_t sj;
    CHECK(pthread_create(&sj, 0, self_join_worker, 0) == 0, 60);
    void *sj_ret = 0;
    CHECK(pthread_join(sj, &sj_ret) == 0 && sj_ret == (void *)(intptr_t)D_EDEADLK, 61);

    // 6. Stacksize attr: 64KB works for simple worker; below minimum rejected.
    size_t ss = 0;
    CHECK(pthread_attr_setstacksize(&at, 65536) == 0, 62);
    CHECK(pthread_attr_getstacksize(&at, &ss) == 0 && ss == 65536, 63);
    CHECK(pthread_attr_setstacksize(&at, 1024) == D_EINVAL, 64);
    CHECK(pthread_attr_setdetachstate(&at, PTHREAD_CREATE_JOINABLE) == 0, 65);
    pthread_t st;
    CHECK(pthread_create(&st, &at, small_stack_worker, 0) == 0, 66);
    void *stv = 0;
    CHECK(pthread_join(st, &stv) == 0 && stv == (void *)99, 67);
    CHECK(pthread_attr_destroy(&at) == 0, 68);
    CHECK(pthread_attr_getstacksize(&at, &ss) == D_EINVAL, 69);

    // 7. Invalid create arguments
    CHECK(pthread_create(0, 0, small_stack_worker, 0) == D_EINVAL, 70);
    CHECK(pthread_create(&st, 0, 0, 0) == D_EINVAL, 71);

    CHECK(pthread_key_delete(k_exit) == 0, 72);
    CHECK(pthread_key_delete(k_det) == 0, 73);
    printf("THREADS_LIFECYCLE_OK\n");
    fflush(0);
    return 0;
}
