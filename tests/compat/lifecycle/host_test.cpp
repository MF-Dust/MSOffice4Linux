// Host unit tests for guest_lifecycle (links compat/lifecycle.cpp directly).
#include "lifecycle.h"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace guest_lifecycle;

namespace {

int g_passed = 0;
int g_failed = 0;

#define CHECK(cond)                                                                               \
    do {                                                                                          \
        if (!(cond))                                                                              \
            throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) + ": " #cond); \
    } while (0)

void fresh() {
    set_code_validator(nullptr);
    set_image_base_resolver(nullptr);
    enable_trace(false);
    reset();
}

std::vector<long> g_seq;

void cxa_rec(void *p) { g_seq.push_back(static_cast<long>(reinterpret_cast<intptr_t>(p))); }

void std_owner_a() { g_seq.push_back(101); }
void std_owner_b() { g_seq.push_back(102); }
void std_fallback() { g_seq.push_back(103); }

void test_lifo_and_repeat() {
    fresh();
    CHECK(pending_count() == 0);
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(1), reinterpret_cast<void *>(0x11)) == 0);
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(2), reinterpret_cast<void *>(0x11)) == 0);
    CHECK(guest_lifecycle::atexit(std_owner_a) == 0);
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(1), reinterpret_cast<void *>(0x11)) == 0);
    CHECK(pending_count() == 4);

    cxa_finalize(reinterpret_cast<void *>(0x999)); // nothing matches
    CHECK(pending_count() == 4);
    CHECK(g_seq.empty());

    cxa_finalize(nullptr);
    CHECK((g_seq == std::vector<long>{1, 101, 2, 1}));
    CHECK(pending_count() == 0);
    cxa_finalize(nullptr);
    CHECK(g_seq.size() == 4);

    int r = finish_normal_exit(23);
    CHECK(r == 23);
    CHECK(g_seq.size() == 4);
    CHECK(last_exit_kind() == ExitKind::NormalReturn);
    CHECK(last_exit_status() == 23);
}

bool allow_only_rec(uintptr_t addr) { return addr == reinterpret_cast<uintptr_t>(&cxa_rec); }

void test_null_and_validator() {
    fresh();
    CHECK(cxa_atexit(nullptr, nullptr, nullptr) != 0);
    CHECK(guest_lifecycle::atexit(nullptr) != 0);
    CHECK(pending_count() == 0);

    g_seq.clear();
    set_code_validator(&allow_only_rec);
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(5), nullptr) == 0);
    CHECK(guest_lifecycle::atexit(std_owner_a) != 0); // rejected by validator
    CHECK(pending_count() == 1);
    // reset() preserves validator configuration.
    reset();
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(6), nullptr) == 0);
    CHECK(guest_lifecycle::atexit(std_owner_a) != 0);
    cxa_finalize(nullptr);
    CHECK(g_seq == std::vector<long>{6});
    g_seq.clear();
    set_code_validator(nullptr);
}

void test_selective_dso_and_atexit_owner() {
    fresh();
    const uintptr_t img_a_base = 0x70001000, img_b_base = 0x70002000, img_c_base = 0x70003000;
    int tok_a, tok_a2, tok_b;
    void *da = &tok_a, *da_other = &tok_a2, *db = &tok_b;

    set_image_base_resolver([=](uintptr_t fn) -> uintptr_t {
        if (fn == reinterpret_cast<uintptr_t>(&std_owner_a))
            return img_a_base;
        if (fn == reinterpret_cast<uintptr_t>(&std_owner_b))
            return img_b_base;
        return 0;
    });

    g_seq.clear();
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(11), da) == 0);
    CHECK(guest_lifecycle::atexit(std_owner_a) == 0); // dso = img_a_base via resolver
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(12), db) == 0);
    CHECK(guest_lifecycle::atexit(std_owner_b) == 0); // dso = img_b_base via resolver
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(13), da) == 0);
    CHECK(cxa_atexit(cxa_rec, reinterpret_cast<void *>(14), da_other) == 0);
    enter_image(reinterpret_cast<void *>(img_c_base));
    CHECK(guest_lifecycle::atexit(std_fallback) == 0); // resolver 0 -> fallback dso = img_c_base
    leave_image();
    CHECK(pending_count() == 7);

    cxa_finalize(da); // exact dso match only: 13 then 11 (not std_owner_a, not da_other)
    CHECK(g_seq == std::vector<long>({13, 11}));
    CHECK(pending_count() == 5);

    cxa_finalize(reinterpret_cast<void *>(img_a_base)); // matches atexit item by resolver base
    CHECK((g_seq == std::vector<long>{13, 11, 101}));
    CHECK(pending_count() == 4);
    cxa_finalize(reinterpret_cast<void *>(img_a_base)); // idempotent
    CHECK(g_seq.size() == 3);

    cxa_finalize(reinterpret_cast<void *>(img_c_base)); // fallback owner matched
    CHECK(g_seq.back() == 103 && g_seq.size() == 4);
    CHECK(pending_count() == 3);

    cxa_finalize(db); // matches cxa 12, NOT std_owner_b (dso = img_b_base)
    CHECK(g_seq.back() == 12 && g_seq.size() == 5);
    CHECK(pending_count() == 2);

    // Remaining: seq for 14 (higher) and std_owner_b (lower) -> LIFO: 14 then 102.
    cxa_finalize(nullptr);
    CHECK((g_seq == std::vector<long>{13, 11, 101, 103, 12, 14, 102}));
    CHECK(pending_count() == 0);
    g_seq.clear();
}

// Simulated terminator slots.
static void term_rec(long id) { g_seq.push_back(id); }
#define TERM_FN(name, id) static void name() { term_rec(id); }
TERM_FN(ta1, 1001)
TERM_FN(ta2, 1002)
TERM_FN(tc1, 2001)
TERM_FN(tc2, 2002)
TERM_FN(tc3, 2003)
TERM_FN(td1, 3001)
TERM_FN(te1, 4001)
#undef TERM_FN

void test_terminator_tables_order() {
    fresh();
    char img_a, img_b, img_c, img_d, img_e;
    void *a = &img_a, *b = &img_b, *c = &img_c, *d = &img_d, *e = &img_e;

    // Registration order intentionally differs from completion order; D never initialized;
    // E entered (enter_image) but never marked initialized.
    register_terminators(d, {reinterpret_cast<uintptr_t>(&td1)});
    register_terminators(e, {reinterpret_cast<uintptr_t>(&te1)});
    register_terminators(a, {reinterpret_cast<uintptr_t>(&ta1), reinterpret_cast<uintptr_t>(&ta2)});
    register_terminators(b, {}); // empty table image
    register_terminators(c, {reinterpret_cast<uintptr_t>(&tc1), reinterpret_cast<uintptr_t>(&tc2),
                             reinterpret_cast<uintptr_t>(&tc3)});

    g_seq.clear();
    // Completion order: C, A, B (B has zero initializers/terms yet marked initialized).
    enter_image(c); leave_image(); mark_image_initialized(c);
    enter_image(a); leave_image(); mark_image_initialized(a);
    enter_image(b); leave_image(); mark_image_initialized(b);
    enter_image(d); // never finished initializing
    enter_image(e); leave_image(); // entered/left without mark_image_initialized

    cxa_atexit(cxa_rec, reinterpret_cast<void *>(77), a);
    cxa_atexit(cxa_rec, reinterpret_cast<void *>(78), a);

    // Non-NULL finalize must NEVER trigger static terminator sentinel, even for image a's token.
    cxa_finalize(a);
    CHECK((g_seq == std::vector<long>{78, 77}));
    CHECK(g_seq.size() == 2);

    // First NULL finalize: callbacks first (none left), then static terminators:
    // reverse completion (B empty -> skip, A reversed: ta2, ta1, C reversed: tc3, tc2, tc1).
    // Uninitialized D and E excluded.
    cxa_finalize(nullptr);
    CHECK((g_seq == std::vector<long>{78, 77, 1002, 1001, 2003, 2002, 2001}));
    CHECK(pending_count() == 0);

    // Idempotent across repeated finalize and finish_normal_exit.
    cxa_finalize(nullptr);
    finish_normal_exit(0);
    CHECK(g_seq.size() == 7);

    // Partial initialization scenario (like exit(5) during a later ctor).
    fresh();
    g_seq.clear();
    register_terminators(a, {reinterpret_cast<uintptr_t>(&ta1), reinterpret_cast<uintptr_t>(&ta2)});
    register_terminators(c, {reinterpret_cast<uintptr_t>(&tc1), reinterpret_cast<uintptr_t>(&tc2)});
    register_terminators(d, {reinterpret_cast<uintptr_t>(&td1)});
    mark_image_initialized(c);
    mark_image_initialized(a);
    enter_image(d); // d's ctor calls exit -> cxa_finalize(nullptr) path
    cxa_finalize(nullptr);
    CHECK((g_seq == std::vector<long>{1002, 1001, 2002, 2001}));
}

std::vector<long> reentrant_log;

void test_reentrant_callbacks() {
    fresh();
    reentrant_log.clear();
    struct Local {
        static void x(void *) { reentrant_log.push_back(10); }
        static void w(void *) { reentrant_log.push_back(40); }
        static void z2(void *) { reentrant_log.push_back(60); }
        static void y(void *) {
            reentrant_log.push_back(20);
            // While y runs, uncalled items are w(40) and x(10) -> 2 pending.
            CHECK(pending_count() == 2);
            // Nested finalize drains w then x, LIFO, without touching y (already called).
            cxa_finalize(0);
            reentrant_log.push_back(21);
            // Now register a new callback after nested finalize: it must run next (top of stack).
            cxa_atexit(z2, nullptr, nullptr);
        }
    };
    cxa_atexit(Local::x, nullptr, nullptr); // bottom
    cxa_atexit(Local::w, nullptr, nullptr); // middle (40)
    cxa_atexit(Local::y, nullptr, nullptr); // top -> runs first
    cxa_finalize(nullptr);
    // Expected: y enters (20), nested finalize runs w(40) then x(10), y pushes 21, registers z2(60);
    // outer loop finds z2 -> 60.
    CHECK((reentrant_log == std::vector<long>{20, 40, 10, 21, 60}));
    cxa_finalize(nullptr);
    CHECK(reentrant_log.size() == 5);

    // Also verify pure registration-inside-callback without nested finalize:
    fresh();
    struct Outer {
        static void a(void *) { reentrant_log.push_back(1); }
        static void b(void *p) {
            reentrant_log.push_back(2);
            cxa_atexit(a_cb, p, nullptr);
        }
        static void a_cb(void *) { reentrant_log.push_back(3); }
    };
    reentrant_log.clear();
    cxa_atexit(Outer::a, nullptr, nullptr);
    cxa_atexit(Outer::b, nullptr, nullptr);
    cxa_finalize(nullptr);
    CHECK((reentrant_log == std::vector<long>{2, 3, 1}));
}

void throwing_cxa(void *p) {
    (void)p;
    g_seq.push_back(999);
    throw std::runtime_error("guest-ish callback failure");
}
void throwing_std() {
    g_seq.push_back(888);
    throw 42;
}

void test_exception_safety() {
    fresh();
    g_seq.clear();
    cxa_atexit(cxa_rec, reinterpret_cast<void *>(1), nullptr); // runs after thrower
    cxa_atexit(throwing_cxa, nullptr, nullptr);                 // runs first (LIFO), throws

    bool caught = false;
    try {
        cxa_finalize(nullptr);
    } catch (const std::runtime_error &) {
        caught = true;
    }
    CHECK(caught);
    CHECK(g_seq == std::vector<long>({999}));

    // Lock must be free: another thread can register and finalize promptly.
    std::atomic<bool> thread_done{false};
    std::thread t([&] {
        cxa_atexit(cxa_rec, reinterpret_cast<void *>(5), nullptr);
        pending_count();
        thread_done.store(true);
    });
    t.join();
    CHECK(thread_done.load());

    // Repeating finalize must NOT re-run the throwing item, and must run remaining item 1 and 5.
    cxa_finalize(nullptr);
    CHECK((g_seq == std::vector<long>{999, 5, 1}));
    cxa_finalize(nullptr);
    CHECK(g_seq.size() == 3);

    // Throwing atexit callback under selective finalize.
    g_seq.clear();
    cxa_atexit(cxa_rec, reinterpret_cast<void *>(7), reinterpret_cast<void *>(0x99));
    guest_lifecycle::atexit(throwing_std); // registered later, dso = nullptr
    try {
        cxa_finalize(reinterpret_cast<void *>(0x77)); // matches neither dso 0x99 nor nullptr
    } catch (...) {
        CHECK(false);
    }
    CHECK(g_seq.empty());
    bool caught_int = false;
    try {
        cxa_finalize(nullptr); // LIFO: atexit (dso nullptr) runs first & throws
    } catch (int v) {
        caught_int = (v == 42);
    }
    CHECK(caught_int);
    cxa_finalize(nullptr); // throwing item already marked called -> only cxa 7 runs
    CHECK((g_seq == std::vector<long>{888, 7}));
}

void test_trace() {
    fresh();
    enable_trace(true);
    int d1, d2;
    cxa_atexit(cxa_rec, reinterpret_cast<void *>(1), &d1);
    cxa_atexit(cxa_rec, reinterpret_cast<void *>(2), &d2);
    guest_lifecycle::atexit(std_owner_a);
    cxa_finalize(nullptr);

    auto snap = trace_snapshot();
    CHECK(!snap.empty());
    std::vector<long> called_seqs;
    for (const auto &line : snap) {
        CHECK(line.find("0x") == std::string::npos); // no raw hex addresses leaked
        const std::string key = "call cxa seq=";
        if (line.compare(0, key.size(), key) == 0)
            called_seqs.push_back(std::stol(line.substr(key.size())));
    }
    CHECK(called_seqs.size() == 2);
    CHECK(called_seqs[0] > called_seqs[1]); // LIFO registration sequence

    size_t before = trace_snapshot().size();
    enable_trace(false);
    cxa_atexit(cxa_rec, reinterpret_cast<void *>(3), nullptr);
    cxa_finalize(nullptr);
    CHECK(trace_snapshot().size() == before);

    reset();
    CHECK(trace_snapshot().empty());
}

std::atomic<int> mt_counts[200];
std::atomic<int> mt_term_count{0};
void mt_term_fn() { ++mt_term_count; }
void mt_cb(void *p) {
    long idx = reinterpret_cast<long>(p);
    mt_counts[idx].fetch_add(1, std::memory_order_relaxed);
}

void test_concurrent_register_and_finalize() {
    fresh();
    for (auto &c : mt_counts)
        c.store(0, std::memory_order_relaxed);
    mt_term_count.store(0, std::memory_order_relaxed);
    register_terminators(reinterpret_cast<void *>(0x1234), {reinterpret_cast<uintptr_t>(&mt_term_fn)});
    mark_image_initialized(reinterpret_cast<void *>(0x1234));

    std::vector<std::thread> producers;
    for (int t = 0; t < 4; ++t) {
        producers.emplace_back([t] {
            for (int i = 0; i < 50; ++i)
                cxa_atexit(mt_cb, reinterpret_cast<void *>(t * 50 + i), reinterpret_cast<void *>(0x1234));
        });
    }
    for (auto &p : producers)
        p.join();
    CHECK(pending_count() == 200);

    std::thread f1([] { cxa_finalize(nullptr); });
    std::thread f2([] { cxa_finalize(nullptr); });
    f1.join();
    f2.join();

    for (auto &c : mt_counts)
        CHECK(c.load() == 1);
    CHECK(mt_term_count.load() == 1);
    CHECK(pending_count() == 0);
}

void run_case(const char *name, void (*fn)()) {
    try {
        fn();
        ++g_passed;
        std::cout << "host_subtest PASS " << name << "\n";
    } catch (const std::exception &e) {
        ++g_failed;
        std::cout << "host_subtest FAIL " << name << ": " << e.what() << "\n";
    } catch (...) {
        ++g_failed;
        std::cout << "host_subtest FAIL " << name << ": unknown exception\n";
    }
}

} // namespace

int main() {
    run_case("lifo_and_repeat", test_lifo_and_repeat);
    run_case("null_and_validator", test_null_and_validator);
    run_case("selective_dso_and_atexit_owner", test_selective_dso_and_atexit_owner);
    run_case("terminator_tables_order", test_terminator_tables_order);
    run_case("reentrant_callbacks", test_reentrant_callbacks);
    run_case("exception_safety", test_exception_safety);
    run_case("trace", test_trace);
    run_case("concurrent_register_and_finalize", test_concurrent_register_and_finalize);
    std::cout << "host_test summary: passed=" << g_passed << " failed=" << g_failed << "\n";
    return g_failed == 0 ? 0 : 1;
}
