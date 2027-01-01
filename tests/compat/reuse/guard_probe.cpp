/* __cxa_guard_acquire/release/abort semantics, abort retry, thread once, throwing ctor retry. */
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

extern "C" int __cxa_guard_acquire(unsigned long long *guard);
extern "C" void __cxa_guard_release(unsigned long long *guard);
extern "C" void __cxa_guard_abort(unsigned long long *guard);

static std::atomic<int> ctor_calls{0};

struct Flaky {
    int v;
    Flaky() {
        int n = ctor_calls.fetch_add(1) + 1;
        if (n == 1) throw 99;
        v = 123;
    }
    ~Flaky() {}
};

static int call_flaky() {
    static Flaky f;
    return f.v;
}

static int failures = 0;
#define CHECK(c, name) do { \
    printf("PASS_%s=%d\n", name, (c) ? 1 : 0); \
    if (!(c)) failures++; \
} while (0)

int main() {
    unsigned long long g = 0;
    int r1 = __cxa_guard_acquire(&g);
    unsigned long long after_acq = g;
    __cxa_guard_abort(&g);
    unsigned long long after_abort = g;
    int r_retry = __cxa_guard_acquire(&g);
    __cxa_guard_release(&g);
    unsigned long long after_rel = g;
    int r_after_init = __cxa_guard_acquire(&g);
    printf("guard_single_initial=%d\n", r1);
    printf("guard_hex_after_acquire=0x%016llx\n", (unsigned long long)after_acq);
    printf("guard_hex_after_abort=0x%016llx\n", (unsigned long long)after_abort);
    printf("guard_acquire_after_abort=%d\n", r_retry);
    printf("guard_hex_after_release=0x%016llx\n", (unsigned long long)after_rel);
    unsigned char b0[8], b1[8], b2[8];
    std::memcpy(b0, &after_acq, 8); std::memcpy(b1, &after_abort, 8); std::memcpy(b2, &after_rel, 8);
    printf("guard_bytes8_after_acquire="); for (int i=0;i<8;i++) printf("%02x", b0[i]); printf("\n");
    printf("guard_bytes8_after_abort="); for (int i=0;i<8;i++) printf("%02x", b1[i]); printf("\n");
    printf("guard_bytes8_after_release="); for (int i=0;i<8;i++) printf("%02x", b2[i]); printf("\n");
    printf("guard_acquire_after_release=%d\n", r_after_init);
    CHECK(r1 == 1 && after_abort == 0 && r_retry == 1 && (after_rel & 0xffULL) == 1 && r_after_init == 0,
          "single_thread_acquire_abort_retry_release");

    unsigned long long mg = 0;
    std::atomic<int> ready{0};
    std::atomic<int> init_count{0};
    std::atomic<int> zero_returns{0};
    std::thread threads[8];
    for (int i = 0; i < 8; i++) {
        threads[i] = std::thread([&]() {
            ready.fetch_add(1);
            while (ready.load() < 8) std::this_thread::yield();
            int r = __cxa_guard_acquire(&mg);
            if (r != 0) {
                init_count.fetch_add(1);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                __cxa_guard_release(&mg);
            } else {
                zero_returns.fetch_add(1);
            }
        });
    }
    for (auto &t : threads) t.join();
    printf("threads_init_count=%d\nthreads_zero_returns=%d\n", (int)init_count.load(), (int)zero_returns.load());
    CHECK(init_count.load() == 1 && zero_returns.load() == 7, "multithread_once");

    int caught_first = 0;
    int v_after = -1, v_third = -1;
    try {
        (void)call_flaky();
    } catch (int code) {
        caught_first = (code == 99);
    }
    try {
        v_after = call_flaky();
        v_third = call_flaky();
    } catch (...) {
        v_after = -99;
    }
    printf("ctor_throwing_caught_first=%d\n", caught_first);
    printf("ctor_after_throw_value=%d\n", v_after);
    printf("ctor_third_call_value=%d\n", v_third);
    printf("ctor_calls_total=%d\n", (int)ctor_calls.load());
    CHECK(caught_first == 1 && v_after == 123 && v_third == 123 && ctor_calls.load() == 2, "ctor_exception_guard_retry");

    printf("FAILURES=%d\nRESULT=%s\n", failures, failures == 0 ? "PASS" : "FAIL");
    fflush(stdout);
    return failures == 0 ? 0 : 1;
}
