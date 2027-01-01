// D9.2 + D11 joint guest fixture: thread-local variables across real pthreads.
// Verifies per-thread isolation (simultaneously alive threads never share TLS),
// initial values and zero-fill, alignment, main-thread isolation, and fresh
// initial values in threads created AFTER earlier threads exited.
#include "darwin_thread.h"
#include <stdio.h>
#include <stdint.h>

#define CHECK(cond, code) do { if (!(cond)) { fprintf(stderr, "tls_isolation FAIL line %d code %d\n", __LINE__, (code)); return (code); } } while (0)

static __thread int tls_val = 1234;
static __thread int tls_bss;
static __thread unsigned char tls_buf[32] __attribute__((aligned(64)));

static pthread_mutex_t b_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t b_cv = PTHREAD_COND_INITIALIZER;
static int b_in = 0, b_phase = 0;

static void sync_all(int n) {
    pthread_mutex_lock(&b_mu);
    int ph = b_phase;
    b_in++;
    if (b_in == n) {
        b_in = 0;
        b_phase++;
        pthread_cond_broadcast(&b_cv);
    } else {
        while (b_phase == ph)
            pthread_cond_wait(&b_cv, &b_mu);
    }
    pthread_mutex_unlock(&b_mu);
}

static uintptr_t tls_addrs[4];
static int w_ok = 0;

static void *tls_worker(void *arg) {
    int id = (int)(intptr_t)arg;
    if (tls_val != 1234 || tls_bss != 0) return (void *)1;
    if ((uintptr_t)&tls_buf % 64 != 0) return (void *)2;
    if (tls_val != 1234) return (void *)3; // repeated lookup consistent

    tls_val = 1000 + id;
    tls_buf[0] = (unsigned char)(10 + id);
    tls_buf[31] = (unsigned char)(20 + id);
    uintptr_t my_addr = (uintptr_t)&tls_val;

    sync_all(4); // all 4 threads alive simultaneously with distinct values
    pthread_mutex_lock(&b_mu);
    tls_addrs[id] = my_addr;
    pthread_mutex_unlock(&b_mu);
    sync_all(4); // barrier keeps all 4 alive until addresses recorded

    if (tls_val != 1000 + id || tls_buf[0] != (unsigned char)(10 + id) ||
        tls_buf[31] != (unsigned char)(20 + id) || (uintptr_t)&tls_val != my_addr) {
        return (void *)4;
    }
    pthread_mutex_lock(&b_mu);
    w_ok++;
    pthread_mutex_unlock(&b_mu);
    return 0;
}

static int fresh_ok = 0;
static void *fresh_worker(void *arg) {
    (void)arg;
    if (tls_val == 1234 && tls_bss == 0) {
        tls_val = 5555; // dirty this new thread's TLS
        __sync_add_and_fetch(&fresh_ok, 1);
    }
    return 0;
}

int main(void) {
    CHECK(tls_val == 1234 && tls_bss == 0, 10);
    CHECK((uintptr_t)&tls_buf % 64 == 0, 11);
    tls_val = 999;

    pthread_t ts[4];
    for (int i = 0; i < 4; ++i)
        CHECK(pthread_create(&ts[i], 0, tls_worker, (void *)(intptr_t)i) == 0, 12);
    for (int i = 0; i < 4; ++i) {
        void *rv = 0;
        CHECK(pthread_join(ts[i], &rv) == 0 && rv == 0, 13);
    }
    CHECK(w_ok == 4, 14);
    for (int i = 0; i < 4; ++i) {
        CHECK(tls_addrs[i] != 0 && tls_addrs[i] != (uintptr_t)&tls_val, 15);
        for (int j = i + 1; j < 4; ++j)
            CHECK(tls_addrs[i] != tls_addrs[j], 16); // distinct addresses per thread
    }
    CHECK(tls_val == 999, 17); // workers never touched main thread's TLS

    // New threads after prior threads exited must see initial template values,
    // never a previous thread's leftover value (TLS cleanup on exit verified).
    pthread_t nts[3];
    for (int i = 0; i < 3; ++i)
        CHECK(pthread_create(&nts[i], 0, fresh_worker, 0) == 0, 18);
    for (int i = 0; i < 3; ++i)
        CHECK(pthread_join(nts[i], 0) == 0, 19);
    CHECK(fresh_ok == 3, 20);

    printf("TLS_ISOLATION_OK\n");
    fflush(0);
    return 0;
}
