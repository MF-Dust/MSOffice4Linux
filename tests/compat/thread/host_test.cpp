// D11 host stress & race test driver for compat/threading.cpp and BlocksRuntime.
// Linked directly on Linux host (clang++ -fblocks) and run under:
//   1) -fsanitize=thread (TSan)
//   2) -fsanitize=address,undefined (ASan + UBSan + LeakSanitizer)
// Exercises wrap_* entry points directly.  Returns 0 and prints HOST_ALL_OK.
#include "threading.h"
#include "Block.h"
#include "Block_private.h"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <pthread.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

using namespace guest_threading;

#define HCHECK(cond, code) do { if (!(cond)) { std::fprintf(stderr, "HOST_TEST_FAIL line %d code %d\n", __LINE__, (code)); std::fflush(stderr); return (code); } } while (0)

typedef void (^VoidBlock)(void);
typedef int (^IntBlock)(int);

static timespec abs_after_ms(long ms) {
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    return ts;
}

static int count_open_fds() {
    DIR *d = opendir("/proc/self/fd");
    if (!d) return -1;
    int n = 0;
    while (readdir(d)) n++;
    closedir(d);
    return n - 2; // exclude "." ".." and opendir's own fd
}

// --- Test 0: self-dispatch_sync deadlock detection aborts cleanly in child ---
static void noop_c(void *p) { (void)p; }
static void self_sync_task_on_q(void *p) {
    void *q = *static_cast<void **>(p);
    wrap_dispatch_sync_f(q, nullptr, noop_c); // already on q's worker -> aborts
}

static int test_self_sync_abort() {
    pid_t pid = fork();
    if (pid < 0) return 1;
    if (pid == 0) {
        void *sq = wrap_dispatch_queue_create("child.self.sync", nullptr);
        if (!sq) _exit(98);
        wrap_dispatch_sync_f(sq, &sq, self_sync_task_on_q);
        _exit(99);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) != pid) return 2;
    return (WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT) ? 0 : 3;
}

// --- Test 1: mutex and once stress ---
struct RawMutex { long sig; char opaque[56]; };
struct RawOnce { long sig; char opaque[8]; };

static RawMutex m_raw = {0x32AAABA7L, {0}};
static RawMutex m_dyn;
static RawOnce once_raw = {0x30B1BCBAL, {0}};
static int m_counter = 0;
static std::atomic<int> once_calls{0};

static void *mutex_worker(void *arg) {
    long iters = static_cast<long>(reinterpret_cast<intptr_t>(arg));
    for (long i = 0; i < iters; ++i) {
        if (wrap_pthread_mutex_lock(&m_raw) != 0) return reinterpret_cast<void *>(1);
        m_counter++;
        if (wrap_pthread_mutex_unlock(&m_raw) != 0) return reinterpret_cast<void *>(2);
    }
    return nullptr;
}

static void once_init_cb(void) {
    once_calls.fetch_add(1, std::memory_order_relaxed);
    for (volatile int i = 0; i < 50000; ++i) (void)i;
}
static void *once_worker(void *) {
    wrap_pthread_once(&once_raw, once_init_cb);
    return nullptr;
}

static int test_mutex_once_stress() {
    HCHECK(wrap_pthread_mutex_init(&m_dyn, nullptr) == 0, 1);
    HCHECK(wrap_pthread_mutex_destroy(&m_dyn) == 0, 2);

    pthread_t th[16];
    for (long i = 0; i < 8; ++i)
        HCHECK(pthread_create(&th[i], nullptr, mutex_worker, reinterpret_cast<void *>(static_cast<intptr_t>(20000))) == 0, 3);
    for (int i = 0; i < 8; ++i) {
        void *rv = nullptr;
        pthread_join(th[i], &rv);
        HCHECK(rv == nullptr, 4);
    }
    HCHECK(m_counter == 160000, 5);
    HCHECK(wrap_pthread_mutex_destroy(&m_raw) == 0, 6);

    for (int i = 0; i < 16; ++i)
        HCHECK(pthread_create(&th[i], nullptr, once_worker, nullptr) == 0, 7);
    for (int i = 0; i < 16; ++i) pthread_join(th[i], nullptr);
    HCHECK(once_calls.load() == 1, 8);
    return 0;
}

// --- Test 1b: CLOCK_MONOTONIC condattr real clock base verification ---
struct RawCond { long sig; char opaque[40]; };

static int test_cond_clocks() {
    struct RawCAttr { long sig; char opaque[8]; } ca;
    HCHECK(wrap_pthread_condattr_init(&ca) == 0, 1);
    HCHECK(wrap_pthread_condattr_setclock(&ca, 6) == 0, 2); // Darwin CLOCK_MONOTONIC=6
    int got_clk = -1;
    HCHECK(wrap_pthread_condattr_getclock(&ca, &got_clk) == 0 && got_clk == 6, 3);

    RawCond mc;
    std::memset(&mc, 0, sizeof(mc));
    HCHECK(wrap_pthread_cond_init(&mc, &ca) == 0, 4);
    HCHECK(wrap_pthread_condattr_destroy(&ca) == 0, 5);

    RawMutex m = {0x32AAABA7L, {0}};
    HCHECK(wrap_pthread_mutex_lock(&m) == 0, 6);
    // Compute abstime from host CLOCK_MONOTONIC + 60ms: if host cond were on
    // CLOCK_REALTIME it would see an abstime near 1970 epoch and return ETIMEDOUT
    // in <1ms.  A ~60ms measured wait proves host cond uses CLOCK_MONOTONIC.
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    timespec abst = now;
    abst.tv_nsec += 60000000L;
    if (abst.tv_nsec >= 1000000000L) { abst.tv_sec++; abst.tv_nsec -= 1000000000L; }
    timespec start_ts = now;
    int rc = wrap_pthread_cond_timedwait(&mc, &m, &abst);
    timespec end_ts;
    clock_gettime(CLOCK_MONOTONIC, &end_ts);
    long elapsed_ms = (end_ts.tv_sec - start_ts.tv_sec) * 1000L +
                      (end_ts.tv_nsec - start_ts.tv_nsec) / 1000000L;
    HCHECK(rc == 60, 7); // Darwin ETIMEDOUT = 60
    HCHECK(elapsed_ms >= 45 && elapsed_ms < 2000, 8);
    HCHECK(wrap_pthread_mutex_unlock(&m) == 0, 9);
    HCHECK(wrap_pthread_mutex_destroy(&m) == 0, 10);
    HCHECK(wrap_pthread_cond_destroy(&mc) == 0, 11);
    std::puts("PASS host_cond_monotonic_clock");
    return 0;
}

// --- Test 2: thread lifecycle, pthread_exit, TSD dtors, detach no-leak ---
static std::atomic<int> g_tsd_dtors{0};
static pthread_mutex_t mon_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mon_cv = PTHREAD_COND_INITIALIZER;
static uint64_t shared_key = 0;

static void tsd_free_count_dtor(void *p) {
    std::free(p);
    g_tsd_dtors.fetch_add(1, std::memory_order_acq_rel);
    pthread_mutex_lock(&mon_mu);
    pthread_cond_signal(&mon_cv);
    pthread_mutex_unlock(&mon_mu);
}

static void *exit_deep2(void *p) { wrap_pthread_exit(p); return nullptr; }
static void *exit_deep1(void *p) { return exit_deep2(p); }

static void *lc_worker(void *arg) {
    long id = static_cast<long>(reinterpret_cast<intptr_t>(arg));
    int *mem = static_cast<int *>(std::malloc(96));
    if (!mem) return reinterpret_cast<void *>(0xBAD);
    wrap_pthread_setspecific(shared_key, mem);
    if (id % 2 == 1)
        return exit_deep1(reinterpret_cast<void *>(0x700000000ULL + id));
    return reinterpret_cast<void *>(0x700000000ULL + id);
}

static int wait_until_all_done(int target_dtors) {
    struct timespec deadline = abs_after_ms(5000);
    pthread_mutex_lock(&mon_mu);
    while (g_tsd_dtors.load(std::memory_order_acquire) < target_dtors ||
           wrap_guest_thread_live_count() != 0) {
        if (pthread_cond_timedwait(&mon_cv, &mon_mu, &deadline) == ETIMEDOUT) {
            pthread_mutex_unlock(&mon_mu);
            return 1;
        }
    }
    pthread_mutex_unlock(&mon_mu);
    return 0;
}

static int test_lifecycle_tsd() {
    int fds_before = count_open_fds();
    HCHECK(wrap_pthread_key_create(&shared_key, tsd_free_count_dtor) == 0, 10);

    for (int b = 0; b < 25; ++b) {
        void *tids[20];
        for (int i = 0; i < 20; ++i) {
            long id = b * 20 + i;
            HCHECK(wrap_pthread_create(&tids[i], nullptr, lc_worker, reinterpret_cast<void *>(id)) == 0, 11);
        }
        for (int i = 0; i < 20; ++i) {
            long id = b * 20 + i;
            void *rv = nullptr;
            HCHECK(wrap_pthread_join(tids[i], &rv) == 0, 12);
            HCHECK(rv == reinterpret_cast<void *>(0x700000000ULL + id), 13);
        }
    }
    HCHECK(wrap_guest_thread_live_count() == 0, 14);
    HCHECK(g_tsd_dtors.load() == 500, 15);

    for (int i = 0; i < 100; ++i) {
        void *t = nullptr;
        HCHECK(wrap_pthread_create(&t, nullptr, lc_worker, reinterpret_cast<void *>(500 + i)) == 0, 16);
        HCHECK(wrap_pthread_detach(t) == 0, 17);
    }
    HCHECK(wait_until_all_done(600) == 0, 18);
    HCHECK(wrap_pthread_key_delete(shared_key) == 0, 19);

    int fds_after = count_open_fds();
    HCHECK(fds_before == fds_after, 20);
    return 0;
}

// --- Test 3: dispatch queue concurrency + Blocks heap/byref lifetime ---
static std::atomic<int> q_counter{0};
static void *q_sem = nullptr;

static void af_count_one(void *p) {
    q_counter.fetch_add(*static_cast<int *>(p), std::memory_order_relaxed);
    wrap_dispatch_semaphore_signal(q_sem);
}

static void *submit_blocks_thread(void *arg) {
    void **qptr = static_cast<void **>(arg);
    void *q = qptr[0];
    // Concurrent producers submit blocks to same serial queue.
    for (int i = 0; i < 500; ++i) {
        VoidBlock b = ^{ q_counter.fetch_add(1, std::memory_order_relaxed); wrap_dispatch_semaphore_signal(q_sem); };
        wrap_dispatch_async(q, b); // stack block -> wrap_dispatch_async copies it
    }
    return nullptr;
}

static IntBlock make_pair_block(int seed) {
    __block int acc = seed;
    IntBlock inner = Block_copy(^(int v) { acc += v; return acc; });
    IntBlock outer = Block_copy(^(int v) { return inner(v) + inner(v + 1); });
    Block_release(inner);
    return outer; // heap block owning inner and byref storage
}

static IntBlock g_stress_block = nullptr;
static std::atomic<int> blk_errs{0};

static void *block_stress_thread(void *) {
    for (int i = 0; i < 2000; ++i) {
        IntBlock c = Block_copy(g_stress_block);
        int got = c(i);
        if (got != i * 7 + 3) blk_errs.fetch_add(1, std::memory_order_relaxed);
        Block_release(c);
        IntBlock heap = make_pair_block(5);
        // seed 5: first call inner(1)->6 + inner(2)->8 = 14
        if (heap(1) != 14) blk_errs.fetch_add(1, std::memory_order_relaxed);
        Block_release(heap);
    }
    return nullptr;
}

static int test_queues_and_blocks() {
    void *q = wrap_dispatch_queue_create("host.stress.serial", nullptr);
    HCHECK(q != nullptr, 1);
    q_sem = wrap_dispatch_semaphore_create(0);
    HCHECK(q_sem != nullptr, 2);

    pthread_t pt[8];
    void *pair[2] = {q, q_sem};
    for (int i = 0; i < 8; ++i)
        HCHECK(pthread_create(&pt[i], nullptr, submit_blocks_thread, pair) == 0, 3);
    for (int i = 0; i < 8; ++i) pthread_join(pt[i], nullptr);

    struct AFArg { int v; } af_args[200];

    for (int k = 0; k < 4000; ++k)
        HCHECK(wrap_dispatch_semaphore_wait(q_sem, 5000000000ULL) == 0, 4);
    HCHECK(q_counter.load() == 4000, 5);

    // dispatch_async_f 200 tasks adding 1 each.
    q_counter.store(0);
    for (int i = 0; i < 200; ++i) {
        af_args[i].v = 1;
        wrap_dispatch_async_f(q, &af_args[i].v, af_count_one);
    }
    for (int k = 0; k < 200; ++k)
        HCHECK(wrap_dispatch_semaphore_wait(q_sem, 5000000000ULL) == 0, 6);
    HCHECK(q_counter.load() == 200, 7);

    // Global concurrent pool blocks.
    q_counter.store(0);
    void *gq = wrap_dispatch_get_global_queue(0, 0);
    HCHECK(gq != nullptr, 8);
    for (int i = 0; i < 1000; ++i) {
        VoidBlock b = ^{ q_counter.fetch_add(1, std::memory_order_relaxed); wrap_dispatch_semaphore_signal(q_sem); };
        wrap_dispatch_async(gq, b);
    }
    for (int k = 0; k < 1000; ++k)
        HCHECK(wrap_dispatch_semaphore_wait(q_sem, 5000000000ULL) == 0, 9);
    HCHECK(q_counter.load() == 1000, 10);

    // Blocks concurrent retain/release + byref/nested heap lifecycle (LSan checks).
    g_stress_block = Block_copy(^(int v) { return v * 7 + 3; });
    HCHECK(g_stress_block != nullptr, 11);
    pthread_t bt[8];
    for (int i = 0; i < 8; ++i)
        HCHECK(pthread_create(&bt[i], nullptr, block_stress_thread, nullptr) == 0, 12);
    for (int i = 0; i < 8; ++i) pthread_join(bt[i], nullptr);
    HCHECK(blk_errs.load() == 0, 13);
    Block_release(g_stress_block);
    g_stress_block = nullptr;

    // Release serial queue -> worker joined before returning; semaphore released.
    wrap_dispatch_release(q);
    wrap_dispatch_semaphore_release(q_sem);
    q_sem = nullptr;
    return 0;
}

int main() {
    int rc = test_self_sync_abort();
    if (rc != 0) { std::fprintf(stderr, "self_sync_abort failed rc=%d\n", rc); return 2; }
    std::puts("PASS host_self_sync_abort");

    HCHECK(test_mutex_once_stress() == 0, 20);
    std::puts("PASS host_mutex_once_stress");

    HCHECK(test_cond_clocks() == 0, 23);

    HCHECK(test_lifecycle_tsd() == 0, 21);
    std::puts("PASS host_thread_lifecycle_tsd");

    HCHECK(test_queues_and_blocks() == 0, 22);
    std::puts("PASS host_queues_blocks_lifecycle");

    std::printf("HOST_ALL_OK\n");
    std::fflush(stdout);
    return 0;
}
