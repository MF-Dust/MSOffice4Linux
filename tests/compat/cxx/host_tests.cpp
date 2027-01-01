// Host unit tests for compat/cxx_abi.cpp (D12 subset).
// Links cxx_abi.cpp directly; safe to run under ASan+LSan.
// Usage: host_tests [all | <group> | --subcase <name>]
#include "cxx_abi.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <poll.h>
#include <queue>
#include <signal.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <vector>

namespace {

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

std::string g_self_path;

struct StartGate {
    std::atomic<int> arrived{0};
    std::atomic<bool> go{false};
    void arrive_and_wait(int total) {
        if (arrived.fetch_add(1, std::memory_order_acq_rel) + 1 == total)
            go.store(true, std::memory_order_release);
        while (!go.load(std::memory_order_acquire))
            std::this_thread::yield();
    }
};

struct ChildResult {
    int status = 0;
    bool timed_out = false;
    bool exec_failed = false;
    std::string stderr_text;
};

ChildResult run_subcase(const std::string &name, int timeout_ms = 5000) {
    int fds[2];
    CHECK(pipe(fds) == 0);
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        close(fds[0]);
        if (dup2(fds[1], STDERR_FILENO) < 0)
            _exit(125);
        close(fds[1]);
        alarm(static_cast<unsigned int>(timeout_ms / 1000 + 2));
        execl("/proc/self/exe", g_self_path.c_str(), "--subcase", name.c_str(), static_cast<char *>(nullptr));
        _exit(126);
    }

    close(fds[1]);
    ChildResult res;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char buf[4096];
    for (;;) {
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            res.timed_out = true;
            break;
        }
        int remaining_ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()) + 1;
        struct pollfd pfd { fds[0], POLLIN | POLLHUP, 0 };
        int pr = poll(&pfd, 1, remaining_ms > 200 ? 200 : remaining_ms);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pr == 0)
            continue;
        ssize_t n = read(fds[0], buf, sizeof(buf));
        if (n > 0) {
            res.stderr_text.append(buf, static_cast<size_t>(n));
        } else if (n == 0) {
            break; // pipe closed (exec child exited/aborted)
        }
    }
    close(fds[0]);

    int status = 0;
    bool reaped = false;
    for (int i = 0; i < 50; ++i) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            reaped = true;
            break;
        }
        if (res.timed_out)
            break;
        usleep(10000);
    }
    if (!reaped) {
        kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        res.timed_out = true;
    }
    res.status = status;
    res.exec_failed = !reaped ? false : (WIFEXITED(status) && WEXITSTATUS(status) == 126 && res.stderr_text.empty());
    return res;
}

void expect_sigabrt_with(const std::string &subcase, const std::string &needle) {
    ChildResult r = run_subcase(subcase, 6000);
    if (r.timed_out || !WIFSIGNALED(r.status) || WTERMSIG(r.status) != SIGABRT ||
        r.stderr_text.find(needle) == std::string::npos) {
        std::fprintf(stderr, "subcase %s failed: timed_out=%d status=0x%x stderr=[%s]\n",
                     subcase.c_str(), r.timed_out ? 1 : 0, r.status, r.stderr_text.c_str());
        std::abort();
    }
}

// Simulated guest object with non-atomic payload for visibility tests.
struct Payload {
    uint64_t words[8];
};

uint64_t expected_word(size_t round, int k) {
    return 0x9e3779b97f4a7c15ULL * (round + 1) + static_cast<uint64_t>(k) * 0x100000001b3ULL + 7;
}

void test_guard_once() {
    struct alignas(8) Shared {
        uint64_t guard = 0;
        std::atomic<int> inits{0};
        Payload payload{};
    } shared;
    CHECK(reinterpret_cast<uintptr_t>(&shared.guard) % 8 == 0);

    constexpr int kThreads = 12; // >= 8
    std::vector<int> results(kThreads, -1);
    StartGate gate;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t]() {
            gate.arrive_and_wait(kThreads);
            int r = guest_cxx::wrap_cxa_guard_acquire(&shared.guard);
            results[t] = r;
            if (r == 1) {
                // Deliberate delay while others queue; NO lock is held by wrapper now.
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                for (int k = 0; k < 8; ++k)
                    shared.payload.words[k] = 1000 + k;
                shared.inits.fetch_add(1, std::memory_order_relaxed);
                guest_cxx::wrap_cxa_guard_release(&shared.guard);
            }
        });
    }
    for (auto &th : threads)
        th.join();

    int ones = 0, zeros = 0;
    for (int r : results) {
        if (r == 1) ++ones;
        else if (r == 0) ++zeros;
    }
    CHECK(ones == 1 && zeros == kThreads - 1);
    CHECK(shared.inits.load() == 1);
    for (int k = 0; k < 8; ++k)
        CHECK(shared.payload.words[k] == static_cast<uint64_t>(1000 + k));
    // Post-release acquire returns 0 (fast path and underlying byte state).
    CHECK(guest_cxx::wrap_cxa_guard_acquire(&shared.guard) == 0);
    const auto *raw = reinterpret_cast<const unsigned char *>(&shared.guard);
    CHECK(raw[0] == 1);
    std::printf("PASS host_guard_once\n");
}

void test_guard_abort_retry() {
    alignas(8) uint64_t guard = 0;
    std::atomic<int> phase{0};
    std::atomic<int> t1_rc{-1};
    std::atomic<int> t2_rc{-1};
    std::atomic<bool> t2_entering{false};
    int payload = 0;
    std::atomic<int> registrations{0}; // models __cxa_atexit registrations

    std::thread t1([&]() {
        t1_rc.store(guest_cxx::wrap_cxa_guard_acquire(&guard), std::memory_order_release);
        payload = 111; // partial/failed construction attempt
        phase.store(1, std::memory_order_release);
        while (!t2_entering.load(std::memory_order_acquire))
            std::this_thread::yield();
        // Give t2 time to block inside acquire.
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        // Failure rollback BEFORE any __cxa_atexit registration (matches Clang order).
        guest_cxx::wrap_cxa_guard_abort(&guard);
    });

    std::thread t2([&]() {
        while (phase.load(std::memory_order_acquire) < 1)
            std::this_thread::yield();
        t2_entering.store(true, std::memory_order_release);
        // Must block while t1 pending, get woken by abort, and win retry (rc == 1).
        int rc = guest_cxx::wrap_cxa_guard_acquire(&guard);
        t2_rc.store(rc, std::memory_order_release);
        if (rc == 1) {
            payload = 222; // successful construction
            registrations.fetch_add(1, std::memory_order_relaxed); // __cxa_atexit once
            guest_cxx::wrap_cxa_guard_release(&guard);
        }
    });

    t1.join();
    t2.join();
    CHECK(t1_rc.load() == 1);
    CHECK(t2_rc.load() == 1); // woken waiter retried initialization
    CHECK(payload == 222);
    CHECK(registrations.load() == 1); // failed attempt registered nothing; success once
    CHECK(guest_cxx::wrap_cxa_guard_acquire(&guard) == 0);
    CHECK(registrations.load() == 1); // later acquires never re-register

    // Subsequent threads all get 0 and see committed data.
    std::vector<std::thread> later;
    for (int i = 0; i < 4; ++i) {
        later.emplace_back([&]() {
            CHECK(guest_cxx::wrap_cxa_guard_acquire(&guard) == 0);
            CHECK(payload == 222);
        });
    }
    for (auto &th : later)
        th.join();
    std::printf("PASS host_guard_abort_retry\n");
}

struct NestedCtx {
    alignas(8) uint64_t ga = 0;
    alignas(8) uint64_t gb = 0;
    alignas(8) uint64_t gc = 0;
    int va = 0, vb = 0, vc = 0; // non-atomic, published by guard release
    std::atomic<int> ia{0}, ib{0}, ic{0};
};

void init_c(NestedCtx &c) {
    if (guest_cxx::wrap_cxa_guard_acquire(&c.gc) == 1) {
        c.vc = 30;
        c.ic.fetch_add(1, std::memory_order_relaxed);
        guest_cxx::wrap_cxa_guard_release(&c.gc);
    }
}

void init_b(NestedCtx &c) {
    if (guest_cxx::wrap_cxa_guard_acquire(&c.gb) == 1) {
        init_c(c); // nested guard C acquired while B pending
        c.vb = c.vc + 20;
        c.ib.fetch_add(1, std::memory_order_relaxed);
        guest_cxx::wrap_cxa_guard_release(&c.gb);
    }
}

void init_a(NestedCtx &c) {
    if (guest_cxx::wrap_cxa_guard_acquire(&c.ga) == 1) {
        init_b(c); // nested guard B acquired while A pending (must not deadlock)
        c.va = c.vb + 10;
        c.ia.fetch_add(1, std::memory_order_relaxed);
        guest_cxx::wrap_cxa_guard_release(&c.ga);
    }
}

void test_guard_nested() {
    NestedCtx c;
    constexpr int kThreads = 8;
    StartGate gate;
    std::atomic<int> bad{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&]() {
            gate.arrive_and_wait(kThreads);
            for (int iter = 0; iter < 500; ++iter) {
                init_a(c);
                if (c.va != 60 || c.vb != 50 || c.vc != 30)
                    bad.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto &th : threads)
        th.join();
    CHECK(bad.load() == 0);
    CHECK(c.ia.load() == 1 && c.ib.load() == 1 && c.ic.load() == 1);
    std::printf("PASS host_guard_nested\n");
}

void test_guard_visibility() {
    struct alignas(8) Round {
        uint64_t guard = 0;
        Payload payload{};
    };
    constexpr size_t kRounds = 3000;
    std::vector<Round> rounds(kRounds);
    for (const auto &r : rounds)
        CHECK(reinterpret_cast<uintptr_t>(&r.guard) % 8 == 0);

    constexpr int kThreads = 8;
    std::atomic<int> bad{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&]() {
            for (size_t r = 0; r < kRounds; ++r) {
                if (guest_cxx::wrap_cxa_guard_acquire(&rounds[r].guard) == 1) {
                    for (int k = 0; k < 8; ++k)
                        rounds[r].payload.words[k] = expected_word(r, k);
                    guest_cxx::wrap_cxa_guard_release(&rounds[r].guard);
                } else {
                    for (int k = 0; k < 8; ++k)
                        if (rounds[r].payload.words[k] != expected_word(r, k))
                            bad.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto &th : threads)
        th.join();
    CHECK(bad.load() == 0);
    for (size_t r = 0; r < kRounds; ++r) {
        CHECK(guest_cxx::wrap_cxa_guard_acquire(&rounds[r].guard) == 0);
        for (int k = 0; k < 8; ++k)
            CHECK(rounds[r].payload.words[k] == expected_word(r, k));
    }
    std::printf("PASS host_guard_visibility rounds=%zu\n", kRounds);
}

void test_guard_unaligned_and_lifecycle_edges() {
    // Unaligned guard (addr % 8 == 1): safe mutex path, byte-wide atomics only.
    unsigned char raw[24] = {};
    auto *ug = reinterpret_cast<uint64_t *>(raw + 1);
    CHECK(guest_cxx::wrap_cxa_guard_acquire(ug) == 1);
    guest_cxx::wrap_cxa_guard_release(ug);
    CHECK(guest_cxx::wrap_cxa_guard_acquire(ug) == 0);

    // Abort without any previous release then retry on fresh guard.
    alignas(8) uint64_t g2 = 0;
    CHECK(guest_cxx::wrap_cxa_guard_acquire(&g2) == 1);
    guest_cxx::wrap_cxa_guard_abort(&g2);
    CHECK(guest_cxx::wrap_cxa_guard_acquire(&g2) == 1);
    guest_cxx::wrap_cxa_guard_release(&g2);
    CHECK(guest_cxx::wrap_cxa_guard_acquire(&g2) == 0);
    std::printf("PASS host_guard_edges\n");
}

void test_guard_faults() {
    expect_sigabrt_with("reentrant-guard", "__cxa_guard_acquire detected recursive initialization");
    expect_sigabrt_with("null-guard", "null guard");
    std::printf("PASS host_guard_faults\n");
}

void fill_and_verify(unsigned char *p, size_t n, unsigned char seed) {
    // For n == 0 wrapper allocated 1 byte internally; still test 1 byte is safe.
    size_t span = n == 0 ? 1 : n;
    for (size_t i = 0; i < span; ++i)
        p[i] = static_cast<unsigned char>(seed + ((i * 17) & 0xff));
    for (size_t i = 0; i < span; ++i)
        CHECK(p[i] == static_cast<unsigned char>(seed + ((i * 17) & 0xff)));
}

void test_new_basic() {
    // size 0 returns distinct non-null live pointers.
    void *zeros[16];
    for (int i = 0; i < 16; ++i) {
        zeros[i] = guest_cxx::wrap_operator_new(0);
        CHECK(zeros[i] != nullptr);
        static_cast<unsigned char *>(zeros[i])[0] = static_cast<unsigned char>(i);
        for (int j = 0; j < i; ++j)
            CHECK(zeros[j] != zeros[i]);
    }
    for (int i = 0; i < 16; ++i)
        guest_cxx::wrap_operator_delete(zeros[i]);

    // 10,000 allocations sizes 0..64 KiB, varied delete entry points.
    for (int i = 0; i < 10000; ++i) {
        size_t n = static_cast<size_t>((static_cast<unsigned long long>(i) * 7919ULL) % 65537ULL);
        auto *p = static_cast<unsigned char *>(guest_cxx::wrap_operator_new(n));
        CHECK(p != nullptr);
        fill_and_verify(p, n, static_cast<unsigned char>(i));
        switch (i % 4) {
        case 0: guest_cxx::wrap_operator_delete(p); break;
        case 1: guest_cxx::wrap_operator_delete_sized(p, n); break;
        case 2: guest_cxx::wrap_operator_delete_nothrow(p, nullptr); break;
        default: guest_cxx::wrap_operator_delete(p); break;
        }
    }

    // Cross-thread allocation/free in both directions via mutex-protected queues.
    std::mutex q_mu;
    std::condition_variable q_cv;
    std::queue<std::pair<void *, size_t>> q_ab, q_ba;
    bool producer_done = false;

    std::thread alloc_thread([&]() {
        for (int i = 0; i < 20000; ++i) {
            size_t n = static_cast<size_t>((i * 97) % 4097);
            void *p = guest_cxx::wrap_operator_new(n);
            CHECK(p != nullptr);
            fill_and_verify(static_cast<unsigned char *>(p), n, static_cast<unsigned char>(i & 0x7f));
            {
                std::lock_guard<std::mutex> lk(q_mu);
                q_ab.emplace(p, n);
            }
            q_cv.notify_one();
            if (i % 2 == 0) {
                std::unique_lock<std::mutex> lk(q_mu);
                q_cv.wait(lk, [&]() { return !q_ba.empty(); });
                auto item = q_ba.front();
                q_ba.pop();
                lk.unlock();
                q_cv.notify_one();
                guest_cxx::wrap_operator_delete(item.first); // free B-allocated ptr in A thread
            }
        }
        {
            std::lock_guard<std::mutex> lk(q_mu);
            producer_done = true;
        }
        q_cv.notify_all();
    });

    std::thread free_thread([&]() {
        for (;;) {
            std::pair<void *, size_t> item{nullptr, 0};
            bool have = false, done = false;
            {
                std::unique_lock<std::mutex> lk(q_mu);
                q_cv.wait(lk, [&]() { return !q_ab.empty() || producer_done; });
                if (!q_ab.empty()) {
                    item = q_ab.front();
                    q_ab.pop();
                    have = true;
                }
                done = producer_done && q_ab.empty();
            }
            q_cv.notify_one();
            if (have) {
                // Allocate in B thread and hand to A thread via q_ba; free A's ptr here.
                size_t n = item.second;
                guest_cxx::wrap_operator_delete_sized(item.first, n);
                void *pb = guest_cxx::wrap_operator_new(n);
                {
                    std::lock_guard<std::mutex> lk(q_mu);
                    q_ba.emplace(pb, n);
                }
                q_cv.notify_one();
            }
            if (done) {
                // Drain remaining q_ba handoff items ourselves so none leak.
                std::lock_guard<std::mutex> lk(q_mu);
                while (!q_ba.empty()) {
                    guest_cxx::wrap_operator_delete(q_ba.front().first);
                    q_ba.pop();
                }
                break;
            }
        }
        // Final drain after producer exited.
        std::lock_guard<std::mutex> lk(q_mu);
        while (!q_ba.empty()) {
            guest_cxx::wrap_operator_delete(q_ba.front().first);
            q_ba.pop();
        }
    });

    alloc_thread.join();
    free_thread.join();

    // Drain leftover items in queues deterministically before returning (LSan clean).
    while (!q_ab.empty()) {
        guest_cxx::wrap_operator_delete(q_ab.front().first);
        q_ab.pop();
    }
    while (!q_ba.empty()) {
        guest_cxx::wrap_operator_delete(q_ba.front().first);
        q_ba.pop();
    }
    std::printf("PASS host_new_basic\n");
}

void test_new_align() {
    const size_t aligns[] = {1, 2, 4, 8, 16, 64, 128, 256, 512, 4096};
    for (size_t al : aligns) {
        void *p = guest_cxx::wrap_operator_new_aligned(777, al);
        CHECK(p != nullptr);
        size_t eff = al < sizeof(void *) ? sizeof(void *) : al;
        CHECK(reinterpret_cast<uintptr_t>(p) % eff == 0);
        std::memset(p, 0xab, 777);
        switch (static_cast<int>(eff % 3)) {
        case 0: guest_cxx::wrap_operator_delete_aligned(p, al); break;
        case 1: guest_cxx::wrap_operator_delete_aligned_sized(p, 777, al); break;
        default: guest_cxx::wrap_operator_delete_aligned_nothrow(p, al, nullptr); break;
        }
    }
    for (size_t al : {static_cast<size_t>(64), static_cast<size_t>(256)}) {
        void *p = guest_cxx::wrap_operator_new_aligned_nothrow(0, al, nullptr);
        CHECK(p != nullptr && reinterpret_cast<uintptr_t>(p) % al == 0);
        guest_cxx::wrap_operator_delete_aligned(p, al);
    }
    std::printf("PASS host_new_align\n");
}

void test_new_oom() {
    // Nothrow OOM returns NULL (errno ENOMEM), never aborts and never returns fake ptr.
    unsigned char tag_byte = 0;
    void *tag = &tag_byte;
    errno = 0;
    CHECK(guest_cxx::wrap_operator_new_nothrow(std::numeric_limits<size_t>::max(), tag) == nullptr);
    CHECK(errno == ENOMEM);
    errno = 0;
    CHECK(guest_cxx::wrap_operator_new_aligned_nothrow(std::numeric_limits<size_t>::max(), 64, tag) == nullptr);
    CHECK(errno == ENOMEM);

    // Invalid non-power-of-two alignment -> EINVAL (nothrow NULL, normal abort in subcase).
    errno = 0;
    CHECK(guest_cxx::wrap_operator_new_aligned_nothrow(64, 48, tag) == nullptr);
    CHECK(errno == EINVAL);
    // alignment < sizeof(void*) promotes to sizeof(void*) first (even non-power-of-2 3).
    void *small_al = guest_cxx::wrap_operator_new_aligned_nothrow(64, 3, tag);
    CHECK(small_al != nullptr && reinterpret_cast<uintptr_t>(small_al) % sizeof(void *) == 0);
    guest_cxx::wrap_operator_delete_aligned(small_al, 3);
    errno = 0;
    CHECK(guest_cxx::wrap_operator_new_aligned_nothrow(64, 24, tag) == nullptr);
    CHECK(errno == EINVAL);

    expect_sigabrt_with("oom-new", "macho-run: operator new allocation failed (exception path unsupported)");
    expect_sigabrt_with("oom-aligned", "macho-run: operator new allocation failed (exception path unsupported)");
    expect_sigabrt_with("bad-align-normal", "macho-run: operator new invalid alignment");
    std::printf("PASS host_new_oom\n");
}

void test_virtual_faults() {
    expect_sigabrt_with("pure-virtual", "macho-run: pure virtual method called");
    expect_sigabrt_with("deleted-virtual", "macho-run: deleted virtual method called");
    std::printf("PASS host_virtual_faults\n");
}

int run_subcase_body(const std::string &name) {
    if (name == "reentrant-guard") {
        alignas(8) uint64_t g = 0;
        if (guest_cxx::wrap_cxa_guard_acquire(&g) != 1)
            _exit(40);
        // Simulate constructor accessing its own static again on same thread.
        if (guest_cxx::wrap_cxa_guard_acquire(&g) != 0)
            _exit(41);
        guest_cxx::wrap_cxa_guard_release(&g);
    } else if (name == "null-guard") {
        guest_cxx::wrap_cxa_guard_acquire(nullptr);
    } else if (name == "oom-new") {
        void *p = guest_cxx::wrap_operator_new(std::numeric_limits<size_t>::max());
        if (p != nullptr)
            _exit(42); // must never silently return NULL or bogus pointer on normal OOM
    } else if (name == "oom-aligned") {
        guest_cxx::wrap_operator_new_aligned(std::numeric_limits<size_t>::max(), 256);
    } else if (name == "bad-align-normal") {
        guest_cxx::wrap_operator_new_aligned(64, 48);
    } else if (name == "pure-virtual") {
        guest_cxx::wrap_cxa_pure_virtual();
    } else if (name == "deleted-virtual") {
        guest_cxx::wrap_cxa_deleted_virtual();
    } else {
        _exit(43);
    }
    // Reached only if a noreturn wrapper unexpectedly returned.
    _exit(44);
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--subcase") == 0)
        return run_subcase_body(argv[2]);

    char resolved[4096];
    if (realpath(argv[0], resolved) != nullptr)
        g_self_path = resolved;
    else
        g_self_path = argv[0];

    // Required for ASan huge-size allocation failure tests and clean LSan reporting.
    setenv("ASAN_OPTIONS", "detect_leaks=1:allocator_may_return_null=1", 1);
    setenv("UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1", 1);

    const std::string mode = argc >= 2 ? argv[1] : "all";
    alarm(120); // never hang indefinitely on a concurrency regression

    if (mode == "all" || mode == "guard-once") test_guard_once();
    if (mode == "all" || mode == "guard-abort") test_guard_abort_retry();
    if (mode == "all" || mode == "guard-nested") test_guard_nested();
    if (mode == "all" || mode == "guard-visibility") test_guard_visibility();
    if (mode == "all" || mode == "guard-edges") test_guard_unaligned_and_lifecycle_edges();
    if (mode == "all" || mode == "guard-faults") test_guard_faults();
    if (mode == "all" || mode == "new-basic") test_new_basic();
    if (mode == "all" || mode == "new-align") test_new_align();
    if (mode == "all" || mode == "new-oom") test_new_oom();
    if (mode == "all" || mode == "virtual-faults") test_virtual_faults();

    if (mode != "all" && mode != "guard-once" && mode != "guard-abort" && mode != "guard-nested" &&
        mode != "guard-visibility" && mode != "guard-edges" && mode != "guard-faults" &&
        mode != "new-basic" && mode != "new-align" && mode != "new-oom" && mode != "virtual-faults") {
        std::fprintf(stderr, "unknown host_tests mode: %s\n", mode.c_str());
        return 2;
    }
    return 0;
}
