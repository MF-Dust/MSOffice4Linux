#include "eh_fixture.h"

extern "C" int pthread_create(unsigned long *thread, const void *attr,
                              void *(*start_routine)(void *), void *arg);
extern "C" int pthread_join(unsigned long thread, void **value_ptr);

namespace {

int g_go_flag = 0;

struct WorkerArg {
    int which; // 0 = mt_after_main_fail, 1 = fresh_after_abort, 2 = clean_concurrent
    int result_code; // 0 = success, else failure tag
    int caught_guard_code;
};

void *static_worker(void *p) {
    WorkerArg *wa = static_cast<WorkerArg *>(p);
    while (__atomic_load_n(&g_go_flag, __ATOMIC_ACQUIRE) == 0) {
        // spin until main releases all workers together
    }
    try {
        int v = 0;
        int expected = 0;
        if (wa->which == 0) {
            v = b_get_mt_static();
            expected = 0x5678;
        } else if (wa->which == 1) {
            v = b_get_fresh_after_abort();
            expected = 0xdef0;
        } else {
            v = b_get_clean_concurrent();
            expected = 0x9abc;
        }
        wa->result_code = (v == expected) ? 1 : -10;
        wa->caught_guard_code = 0;
    } catch (const GuardFail &g) {
        wa->result_code = -11;
        wa->caught_guard_code = g.code;
    } catch (...) {
        wa->result_code = -12;
        wa->caught_guard_code = -1;
    }
    return nullptr;
}

int run_thread_group(int which, int nthreads, unsigned long timeout_ms_unused) {
    (void)timeout_ms_unused;
    __atomic_store_n(&g_go_flag, 0, __ATOMIC_RELEASE);
    unsigned long tids[8] = {};
    WorkerArg was[8] = {};
    for (int i = 0; i < nthreads; ++i) {
        was[i].which = which;
        if (pthread_create(&tids[i], nullptr, static_worker, &was[i]) != 0)
            return -100;
    }
    __atomic_store_n(&g_go_flag, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < nthreads; ++i)
        pthread_join(tids[i], nullptr);
    for (int i = 0; i < nthreads; ++i) {
        if (was[i].result_code != 1) {
            printf("STAGE3 thread group=%d worker=%d rc=%d guard=%d\n",
                   which, i, was[i].result_code, was[i].caught_guard_code);
            return -1;
        }
    }
    return 1;
}

} // namespace

int main() {
    int failures = 0;

    // 1. Sequential retry after ctor throws out of a local static in libB.
    b_arm_static_failure();
    int caught_code = 0;
    try {
        b_get_static();
        printf("STAGE3 sequential first call unexpectedly succeeded\n");
        ++failures;
    } catch (const GuardFail &g) {
        caught_code = g.code;
    } catch (...) {
        caught_code = -1;
    }
    int after_retry = b_get_static();
    int third = b_get_static();
    printf("STAGE3 seq caught=%d after_retry=%#x attempts=%d\n",
           caught_code, after_retry, b_static_attempt_count());
    if (caught_code != 77 || after_retry != 0x1234 || third != 0x1234 ||
        b_static_attempt_count() != 2)
        ++failures;

    // 2. Worker thread retries after main thread failed ctor.
    b_arm_mt_failure();
    try {
        b_get_mt_static();
        ++failures;
    } catch (const GuardFail &) {
    }
    int r2 = run_thread_group(0, 1, 0);
    printf("STAGE3 cross-thread retry group=%d attempts=%d\n", r2, b_mt_attempt_count());
    if (r2 != 1 || b_mt_attempt_count() != 2)
        ++failures;

    // 3a. Failure then 6 concurrent worker threads racing: guard must have been
    // reset by abort and constructor must complete exactly once among winners.
    b_arm_fresh_failure();
    try {
        b_get_fresh_after_abort();
        ++failures;
    } catch (const GuardFail &g) {
        if (g.code != 99)
            ++failures;
    }
    int r3 = run_thread_group(1, 6, 0);
    printf("STAGE3 after-abort 6-thread race group=%d attempts=%d\n", r3, b_fresh_attempt_count());
    if (r3 != 1 || b_fresh_attempt_count() != 2)
        ++failures;

    // 3b. Clean cold-start 6-thread race on a brand-new local static: init once.
    int r4 = run_thread_group(2, 6, 0);
    printf("STAGE3 clean 6-thread race group=%d attempts=%d\n", r4, b_clean_attempt_count());
    if (r4 != 1 || b_clean_attempt_count() != 1)
        ++failures;

    // 4. Deep main -> libA -> libB -> libC throw chain with ErrPayload lifetime checks.
    c_ev_reset();
    g_payload_alive = 0;
    g_payload_dtor_calls = 0;
    g_payload_copy_calls = 0;
    try {
        a_deep_c_throw(66);
    } catch (const ErrPayload &p) {
        printf("STAGE3 deep A->B->C caught code=%d check=%d\n", p.code, p.check());
        if (p.code != 66 || !p.check()) ++failures;
        c_ev_log(640);
    } catch (...) {
        printf("STAGE3 deep catch(...) wrong type\n");
        ++failures;
    }
    const int want[12] = {1163, 630, 1062, 620, 1361, 610,
                          966, 2361, 2062, 2163, 640, 966};
    bool ev_ok = (c_ev_count() == 12);
    for (int i = 0; i < 12; ++i) {
        if (c_ev_get(i) != want[i]) {
            printf("DEEP_EVENT_MISMATCH idx=%d got=%d want=%d\n", i, c_ev_get(i), want[i]);
            ev_ok = false;
        }
    }
    printf("STAGE3 deep alive=%d copies=%d dtors=%d events=%d ev_ok=%d\n",
           g_payload_alive, g_payload_copy_calls, g_payload_dtor_calls,
           c_ev_count(), ev_ok ? 1 : 0);
    if (!ev_ok || g_payload_alive != 0 || g_payload_copy_calls != 1 ||
        g_payload_dtor_calls != 2)
        ++failures;

    if (failures == 0)
        printf("STAGE3_GUEST_OK\n");
    else
        printf("STAGE3_GUEST_FAIL failures=%d\n", failures);
    return failures ? 1 : 0;
}
