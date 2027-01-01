#include "eh_fixture.h"

// BaseErr typeinfo and vtable emitted in libB (key function = first non-inline
// virtual: ~BaseErr defined here). DerivedErr typeinfo emitted here as well and
// referenced across libraries via exports.
BaseErr::~BaseErr() {}

namespace {
struct LocalCleanupB {
    int id;
    explicit LocalCleanupB(int i) : id(i) { c_ev_log(1000 + id); }
    ~LocalCleanupB() { c_ev_log(2000 + id); }
};

__attribute__((noinline)) void b_inner_throw(int v) {
    LocalCleanupB obj(31); // destroyed during unwind of throw
    c_ev_log(310);
    (void)v;
    throw v; // throws int value
}

__attribute__((noinline)) void b_inner_throw_payload(int code) {
    LocalCleanupB obj(32);
    c_ev_log(320);
    ErrPayload local(code, code & 0xff);
    throw local; // invokes copy ctor into exception storage; local dtor runs once
}

__attribute__((noinline)) void b_inner_throw_sub(int code) {
    LocalCleanupB obj(33);
    c_ev_log(330);
    SubErr s(code);
    throw s; // throws SubErr, copy into exception storage; catch as BaseErr&
}

__attribute__((noinline)) void b_inner_throw_mi() {
    LocalCleanupB obj(34);
    c_ev_log(340);
    MultiErr m;
    throw m;
}

// Leaf with large stack frame to exercise STACK_IND (or RBP frame) unwind.
__attribute__((noinline)) void b_large_stack_throw(int v) {
    volatile long buf[3000];
    buf[0] = v;
    buf[2999] = v + 1;
    LocalCleanupB obj(35);
    c_ev_log(350);
    throw v;
    (void)buf[0]; (void)buf[2999];
}
} // namespace

extern "C" void b_throw_int(int v) {
    c_ev_log(201);
    b_inner_throw(v);
}

extern "C" void b_throw_payload(int code, int fill) {
    (void)fill;
    c_ev_log(202);
    b_inner_throw_payload(code);
}

extern "C" void b_throw_sub(int code) {
    c_ev_log(203);
    b_inner_throw_sub(code);
}

extern "C" void b_throw_mi() {
    c_ev_log(204);
    b_inner_throw_mi();
}

extern "C" int b_unwind_via_middle(int v) {
    // Called by main; runs in libB with frameless-ish leaf stack cleanup.
    LocalCleanupB obj(36);
    c_ev_log(205);
    b_large_stack_throw(v);
    return -1;
}


namespace {
int b_static_attempts_local = 0;
int b_fail_flag_local = 0;
int b_mt_attempts_local = 0;
int b_mt_fail_flag_local = 0;
int b_clean_attempts_local = 0;
int b_fresh_attempts_local = 0;
int b_fresh_fail_flag_local = 0;

struct StatItemB {
    int value;
    StatItemB() {
        ++b_static_attempts_local;
        if (b_fail_flag_local) {
            b_fail_flag_local = 0;
            throw GuardFail{77};
        }
        value = 0x1234;
    }
};

struct StatMtItem {
    int value;
    StatMtItem() {
        ++b_mt_attempts_local;
        if (b_mt_fail_flag_local) {
            b_mt_fail_flag_local = 0;
            throw GuardFail{88};
        }
        value = 0x5678;
    }
};

struct StatCleanItem {
    int value;
    StatCleanItem() {
        ++b_clean_attempts_local;
        value = 0x9abc;
    }
};

struct StatFreshItem {
    int value;
    StatFreshItem() {
        ++b_fresh_attempts_local;
        if (b_fresh_fail_flag_local) {
            b_fresh_fail_flag_local = 0;
            throw GuardFail{99};
        }
        value = 0xdef0;
    }
};
} // namespace

extern "C" void b_arm_static_failure() { b_fail_flag_local = 1; }
extern "C" int b_get_static() {
    static StatItemB s;
    return s.value;
}
extern "C" int b_static_attempt_count() { return b_static_attempts_local; }

extern "C" void b_arm_mt_failure() { b_mt_fail_flag_local = 1; }
extern "C" int b_get_mt_static() {
    static StatMtItem s;
    return s.value;
}
extern "C" int b_mt_attempt_count() { return b_mt_attempts_local; }

extern "C" void b_arm_fresh_failure() { b_fresh_fail_flag_local = 1; }
extern "C" int b_get_fresh_after_abort() {
    static StatFreshItem s;
    return s.value;
}
extern "C" int b_fresh_attempt_count() { return b_fresh_attempts_local; }

extern "C" int b_get_clean_concurrent() {
    static StatCleanItem s;
    return s.value;
}
extern "C" int b_clean_attempt_count() { return b_clean_attempts_local; }

extern "C" void c_throw_deep_payload(int code);
extern "C" void b_deep_call_c(int code) {
    LocalCleanupB obj(62);
    c_ev_log(620);
    c_throw_deep_payload(code);
}
