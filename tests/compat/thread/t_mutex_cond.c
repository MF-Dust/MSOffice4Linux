// D11 guest fixture: mutex types, signatures, cond clocks/timedwait, rwlock.
#include "darwin_thread.h"
#include <stdio.h>
#include <string.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "mutex_cond FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

static pthread_mutex_t sm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sc = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t ctrl_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ctrl_cv = PTHREAD_COND_INITIALIZER;

static int try_rc = -1;
static int m_locked = 0;

static void *trylocker(void *arg) {
    (void)arg;
    int rc = pthread_mutex_trylock(&sm);
    pthread_mutex_lock(&ctrl_mu);
    try_rc = rc;
    pthread_cond_signal(&ctrl_cv);
    pthread_mutex_unlock(&ctrl_mu);
    pthread_mutex_lock(&sm);
    m_locked = 1;
    pthread_mutex_unlock(&sm);
    return (void *)0x1234;
}

// Ping-pong producer/consumer state (strict turn alternation via condvars).
static pthread_mutex_t pp_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pp_cv = PTHREAD_COND_INITIALIZER;
static int turn = 0; // 0..999 shared ping-pong counter
static int pp_bad = 0;

static void *pong(void *arg) {
    (void)arg;
    for (int i = 0; i < 500; ++i) {
        pthread_mutex_lock(&pp_mu);
        while (turn % 2 != 1)
            pthread_cond_wait(&pp_cv, &pp_mu);
        if (turn < 0) pp_bad = 1;
        turn++;
        pthread_cond_signal(&pp_cv);
        pthread_mutex_unlock(&pp_mu);
    }
    return 0;
}

static void *ping(void *arg) {
    (void)arg;
    for (int i = 0; i < 500; ++i) {
        pthread_mutex_lock(&pp_mu);
        while (turn % 2 != 0)
            pthread_cond_wait(&pp_cv, &pp_mu);
        turn++;
        pthread_cond_signal(&pp_cv);
        pthread_mutex_unlock(&pp_mu);
    }
    return 0;
}

// Broadcast test
static pthread_mutex_t bc_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t bc_ready = PTHREAD_COND_INITIALIZER;
static pthread_cond_t bc_go = PTHREAD_COND_INITIALIZER;
static int bc_ready_n = 0;
static int bc_go_flag = 0;
static int bc_ok_n = 0;

static void *bc_waiter(void *arg) {
    (void)arg;
    pthread_mutex_lock(&bc_mu);
    bc_ready_n++;
    pthread_cond_signal(&bc_ready);
    while (!bc_go_flag)
        pthread_cond_wait(&bc_go, &bc_mu);
    if (bc_go_flag == 1)
        bc_ok_n++;
    pthread_mutex_unlock(&bc_mu);
    return 0;
}

// Timedwait handshake worker
static pthread_mutex_t tw_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tw_cv = PTHREAD_COND_INITIALIZER;
static int tw_flag = 0;

static void *tw_signaler(void *arg) {
    (void)arg;
    // Locking tw_mu blocks until main's cond_timedwait atomically releases it.
    pthread_mutex_lock(&tw_mu);
    tw_flag = 1;
    pthread_cond_signal(&tw_cv);
    pthread_mutex_unlock(&tw_mu);
    return 0;
}

// Rwlock concurrency check
static pthread_rwlock_t srw = PTHREAD_RWLOCK_INITIALIZER;
static pthread_mutex_t rw_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t rw_cv = PTHREAD_COND_INITIALIZER;
static int rw_readers_in = 0;
static int rw_readers_done = 0;
static int rw_all_four = 0;

static void *reader_worker(void *arg) {
    (void)arg;
    if (pthread_rwlock_rdlock(&srw) != 0) return (void *)1;
    pthread_mutex_lock(&rw_mu);
    rw_readers_in++;
    if (rw_readers_in == 4) rw_all_four = 1;
    pthread_cond_broadcast(&rw_cv);
    while (rw_readers_done == 0)
        pthread_cond_wait(&rw_cv, &rw_mu);
    pthread_mutex_unlock(&rw_mu);
    int urc = pthread_rwlock_unlock(&srw);
    return (void *)(uintptr_t)urc;
}

static int rw_tryrd = -1, rw_trywr = -1;
static void *rw_try_worker(void *arg) {
    (void)arg;
    int a = pthread_rwlock_tryrdlock(&srw);
    if (a == 0) pthread_rwlock_unlock(&srw);
    int b = pthread_rwlock_trywrlock(&srw);
    if (b == 0) pthread_rwlock_unlock(&srw);
    pthread_mutex_lock(&rw_mu);
    rw_tryrd = a;
    rw_trywr = b;
    pthread_cond_signal(&rw_cv);
    pthread_mutex_unlock(&rw_mu);
    return 0;
}

int main(void) {
    // 1. Static initializer lazy lock/unlock
    CHECK(pthread_mutex_lock(&sm) == 0, 10);
    CHECK(pthread_mutex_unlock(&sm) == 0, 11);
    CHECK(pthread_mutex_trylock(&sm) == 0, 12);
    CHECK(pthread_mutex_unlock(&sm) == 0, 13);

    // 2. Mutex attributes: RECURSIVE and ERRORCHECK (Darwin numbers 2 and 1)
    pthread_mutexattr_t ma;
    CHECK(pthread_mutexattr_init(&ma) == 0, 14);
    int mtype = -1;
    CHECK(pthread_mutexattr_gettype(&ma, &mtype) == 0 && mtype == PTHREAD_MUTEX_NORMAL, 15);
    CHECK(pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE) == 0, 16);
    CHECK(pthread_mutexattr_gettype(&ma, &mtype) == 0 && mtype == PTHREAD_MUTEX_RECURSIVE, 17);
    CHECK(pthread_mutexattr_settype(&ma, 99) == D_EINVAL, 18);

    pthread_mutex_t rec_m;
    CHECK(pthread_mutex_init(&rec_m, &ma) == 0, 19);
    CHECK(pthread_mutex_init(&rec_m, 0) == D_EBUSY, 20); // double init rejected
    CHECK(pthread_mutex_lock(&rec_m) == 0, 21);
    CHECK(pthread_mutex_lock(&rec_m) == 0, 22);
    CHECK(pthread_mutex_unlock(&rec_m) == 0, 23);
    CHECK(pthread_mutex_unlock(&rec_m) == 0, 24);
    CHECK(pthread_mutex_destroy(&rec_m) == 0, 25);

    CHECK(pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_ERRORCHECK) == 0, 26);
    pthread_mutex_t ec_m;
    CHECK(pthread_mutex_init(&ec_m, &ma) == 0, 27);
    CHECK(pthread_mutexattr_destroy(&ma) == 0, 28);
    CHECK(pthread_mutex_lock(&ec_m) == 0, 29);
    CHECK(pthread_mutex_lock(&ec_m) == D_EDEADLK, 30); // self lock on ERRORCHECK
    CHECK(pthread_mutex_trylock(&ec_m) == D_EBUSY, 31); // trylock busy -> EBUSY=16
    CHECK(pthread_mutex_unlock(&ec_m) == 0, 32);
    CHECK(pthread_mutex_destroy(&ec_m) == 0, 33);

    // 3. Garbage uninitialized lock -> Darwin EINVAL (22), not lazy lock
    pthread_mutex_t garbage;
    memset(&garbage, 0x5A, sizeof(garbage));
    CHECK(pthread_mutex_lock(&garbage) == D_EINVAL, 34);
    CHECK(pthread_mutex_trylock(&garbage) == D_EINVAL, 35);
    CHECK(pthread_mutex_destroy(&garbage) == D_EINVAL, 36);

    // 4. Contended trylock from another thread -> EBUSY(16)
    CHECK(pthread_mutex_lock(&sm) == 0, 37);
    pthread_t tt;
    CHECK(pthread_create(&tt, 0, trylocker, 0) == 0, 38);
    pthread_mutex_lock(&ctrl_mu);
    while (try_rc == -1)
        pthread_cond_wait(&ctrl_cv, &ctrl_mu);
    CHECK(try_rc == D_EBUSY, 39);
    pthread_mutex_unlock(&ctrl_mu);
    CHECK(m_locked == 0, 40); // worker blocked on sm until we release it
    CHECK(pthread_mutex_unlock(&sm) == 0, 41);
    void *trv = 0;
    CHECK(pthread_join(tt, &trv) == 0 && trv == (void *)0x1234, 42);
    CHECK(m_locked == 1, 43);

    // 5. Cond timedwait timeout returns Darwin ETIMEDOUT=60 (not Linux 110)
    CHECK(pthread_mutex_lock(&tw_mu) == 0, 44);
    struct timespec past = {1, 0}; // 1s after epoch: deterministically past
    CHECK(pthread_cond_timedwait(&tw_cv, &tw_mu, &past) == D_ETIMEDOUT, 45);
    CHECK(pthread_mutex_unlock(&tw_mu) == 0, 46); // still holds mutex after timeout

    CHECK(pthread_mutex_lock(&tw_mu) == 0, 47);
    struct timespec badts = {4102444800L, 1000000000L};
    CHECK(pthread_cond_timedwait(&tw_cv, &tw_mu, &badts) == D_EINVAL, 48);

    // 6. Timedwait future abstime woken by signal returns 0 with mutex reacquired
    tw_flag = 0;
    pthread_t twt;
    CHECK(pthread_create(&twt, 0, tw_signaler, 0) == 0, 49);
    struct timespec future = {4102444800L, 0}; // year 2100
    CHECK(pthread_cond_timedwait(&tw_cv, &tw_mu, &future) == 0, 50);
    CHECK(tw_flag == 1, 51);
    CHECK(pthread_mutex_unlock(&tw_mu) == 0, 52);
    CHECK(pthread_join(twt, 0) == 0, 53);

    // 7. Monotonic condattr (Darwin CLOCK_MONOTONIC = 6)
    pthread_condattr_t ca;
    int clk = -1;
    CHECK(pthread_condattr_init(&ca) == 0, 54);
    CHECK(pthread_condattr_getclock(&ca, &clk) == 0 && clk == CLOCK_REALTIME, 55);
    CHECK(pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0, 56);
    CHECK(pthread_condattr_getclock(&ca, &clk) == 0 && clk == CLOCK_MONOTONIC, 57);
    CHECK(pthread_condattr_setclock(&ca, 123) == D_EINVAL, 58);
    pthread_cond_t mc;
    CHECK(pthread_cond_init(&mc, &ca) == 0, 59);
    CHECK(pthread_condattr_destroy(&ca) == 0, 60);
    CHECK(pthread_mutex_lock(&tw_mu) == 0, 61);
    struct timespec mpast = {0, 1000}; // 1000ns after monotonic epoch -> past
    CHECK(pthread_cond_timedwait(&mc, &tw_mu, &mpast) == D_ETIMEDOUT, 62);
    CHECK(pthread_mutex_unlock(&tw_mu) == 0, 63);
    CHECK(pthread_cond_destroy(&mc) == 0, 64);

    // 8. 1000-step ping-pong between two threads via cond_signal/wait
    pthread_t t1, t2;
    CHECK(pthread_create(&t1, 0, ping, 0) == 0, 65);
    CHECK(pthread_create(&t2, 0, pong, 0) == 0, 66);
    CHECK(pthread_join(t1, 0) == 0 && pthread_join(t2, 0) == 0, 67);
    CHECK(turn == 1000 && pp_bad == 0, 68);

    // 9. Broadcast wakes all 6 waiters, each reacquires mutex
    pthread_t bts[6];
    for (int i = 0; i < 6; ++i)
        CHECK(pthread_create(&bts[i], 0, bc_waiter, 0) == 0, 69);
    pthread_mutex_lock(&bc_mu);
    while (bc_ready_n < 6)
        pthread_cond_wait(&bc_ready, &bc_mu);
    bc_go_flag = 1;
    pthread_cond_broadcast(&bc_go);
    pthread_mutex_unlock(&bc_mu);
    for (int i = 0; i < 6; ++i)
        CHECK(pthread_join(bts[i], 0) == 0, 70);
    CHECK(bc_ok_n == 6, 71);

    // 10. Rwlock: 4 simultaneous readers, exclusive writer, trywrlock EBUSY
    pthread_t rts[4];
    for (int i = 0; i < 4; ++i)
        CHECK(pthread_create(&rts[i], 0, reader_worker, 0) == 0, 72);
    pthread_mutex_lock(&rw_mu);
    while (!rw_all_four)
        pthread_cond_wait(&rw_cv, &rw_mu);
    pthread_mutex_unlock(&rw_mu);
    // trywrlock on separate static-initialized lock while readers hold rdlock:
    // signal readers to finish, then verify writer exclusion and destroy.
    pthread_mutex_lock(&rw_mu);
    rw_readers_done = 1;
    pthread_cond_broadcast(&rw_cv);
    pthread_mutex_unlock(&rw_mu);
    for (int i = 0; i < 4; ++i) {
        void *rv = 0;
        CHECK(pthread_join(rts[i], &rv) == 0 && rv == 0, 73);
    }
    CHECK(pthread_rwlock_wrlock(&srw) == 0, 74);
    pthread_t rwt;
    CHECK(pthread_create(&rwt, 0, rw_try_worker, 0) == 0, 75);
    pthread_mutex_lock(&rw_mu);
    while (rw_tryrd == -1)
        pthread_cond_wait(&rw_cv, &rw_mu);
    pthread_mutex_unlock(&rw_mu);
    CHECK(pthread_join(rwt, 0) == 0, 76);
    CHECK(rw_tryrd == D_EBUSY && rw_trywr == D_EBUSY, 78); // writer holds lock -> EBUSY(16)
    CHECK(pthread_rwlock_unlock(&srw) == 0, 79);
    CHECK(pthread_rwlock_tryrdlock(&srw) == 0, 80);
    CHECK(pthread_rwlock_unlock(&srw) == 0, 81);
    CHECK(pthread_rwlock_destroy(&srw) == 0, 77);

    printf("MUTEX_COND_OK\n");
    fflush(0);
    return 0;
}
