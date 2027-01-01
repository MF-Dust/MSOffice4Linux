// D11 + D9.2 joint fixture: C++ thread_local with non-trivial ctor/dtor.
// Clang -target x86_64-apple-macos10.15 lowers thread_local dynamic init/dtor to
// TLV descriptors (__tlv_bootstrap) + __thread guard byte + __tlv_atexit dtor
// registration (verified via llvm-nm -u: ___dso_handle, __tlv_atexit,
// __tlv_bootstrap; no ___cxa_guard_* symbols).  This verifies that per-thread
// C++ thread_local destructors run EXACTLY ONCE at thread exit via our bound
// __tlv_atexit, and each new thread gets a freshly constructed instance.
#include "darwin_thread.h"
#include <stdint.h>
// freestanding stdio.h has no extern "C" guard -> declare C symbols directly.
extern "C" int printf(const char *, ...);
extern "C" int fflush(void *);
// LLD's internal start object already defines __dso_handle (verified by link).

static int g_ctors = 0;
static int g_dtors = 0;
static int g_bad_dtor = 0;

struct TlsObj {
    int v;
    int tag;
    TlsObj() : v(7), tag(0x55) {
        __atomic_add_fetch(&g_ctors, 1, __ATOMIC_SEQ_CST);
    }
    ~TlsObj() {
        if (tag != 0x55)
            __atomic_add_fetch(&g_bad_dtor, 1, __ATOMIC_SEQ_CST);
        __atomic_add_fetch(&g_dtors, 1, __ATOMIC_SEQ_CST);
    }
};

static thread_local TlsObj tl_obj;

extern "C" uintptr_t tl_addr() { return reinterpret_cast<uintptr_t>(&tl_obj); }
extern "C" int tl_v() { return tl_obj.v; }
extern "C" int tl_tag() { return tl_obj.tag; }
extern "C" void tl_set_v(int v) { tl_obj.v = v; }

static pthread_mutex_t b_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t b_cv = PTHREAD_COND_INITIALIZER;
static int b_in = 0, b_phase = 0;
static int b_target = 6;

static void sync_all(int n) {
    (void)n;
    pthread_mutex_lock(&b_mu);
    int target = b_target;
    int ph = b_phase;
    b_in++;
    if (b_in == target) {
        b_in = 0;
        b_phase++;
        pthread_cond_broadcast(&b_cv);
    } else {
        while (b_phase == ph)
            pthread_cond_wait(&b_cv, &b_mu);
    }
    pthread_mutex_unlock(&b_mu);
}

static uintptr_t g_addrs[8];

static void *cpp_tl_worker(void *arg) {
    int id = static_cast<int>(reinterpret_cast<intptr_t>(arg)) % 6; // slots 0..5 in g_addrs
    uintptr_t a = tl_addr(); // first touch constructs TlsObj on this thread
    if (tl_v() != 7 || tl_tag() != 0x55)
        return reinterpret_cast<void *>(1);
    tl_set_v(500 + id);
    sync_all(6); // 6 threads simultaneously alive with independent instances
    if (tl_v() != 500 + id || tl_tag() != 0x55 || tl_addr() != a)
        return reinterpret_cast<void *>(2);
    g_addrs[id] = a; // written to distinct array slot, no race
    return nullptr;
}

extern "C" int main(void) {
    pthread_t ts[6];
    for (int i = 0; i < 6; ++i) {
        int rc = pthread_create(&ts[i], nullptr, cpp_tl_worker,
                                reinterpret_cast<void *>(static_cast<intptr_t>(i)));
        if (rc != 0) return 10;
    }
    for (int i = 0; i < 6; ++i) {
        void *rv = nullptr;
        if (pthread_join(ts[i], &rv) != 0 || rv != nullptr) return 11;
    }
    for (int i = 0; i < 6; ++i)
        for (int j = i + 1; j < 6; ++j)
            if (g_addrs[i] == 0 || g_addrs[i] == g_addrs[j]) return 12;
    // Main thread never touched tl_obj, so exactly 6 objects constructed and
    // all 6 destructors must have run during worker thread exit.
    if (g_ctors != 6 || g_dtors != 6 || g_bad_dtor != 0) {
        printf("cpp_tl counts ctor=%d dtor=%d bad=%d\n", g_ctors, g_dtors, g_bad_dtor);
        return 13;
    }

    // Second wave of 5 fresh threads: each sees freshly constructed v==7 again.
    pthread_mutex_lock(&b_mu);
    b_target = 5;
    pthread_mutex_unlock(&b_mu);
    pthread_t t2[5];
    for (int i = 0; i < 5; ++i) {
        if (pthread_create(&t2[i], nullptr, cpp_tl_worker,
                           reinterpret_cast<void *>(static_cast<intptr_t>(i))) != 0)
            return 14;
    }
    for (int i = 0; i < 5; ++i)
        if (pthread_join(t2[i], nullptr) != 0) return 15;
    if (g_ctors != 11 || g_dtors != 11 || g_bad_dtor != 0)
        return 16;

    printf("CPP_THREAD_LOCAL_OK\n");
    fflush(0);
    return 0;
}
