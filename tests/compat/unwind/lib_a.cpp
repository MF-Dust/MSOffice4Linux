#include "eh_fixture.h"

namespace {
struct LocalCleanupA {
    int id;
    explicit LocalCleanupA(int i) : id(i) { c_ev_log(1100 + id); }
    ~LocalCleanupA() { c_ev_log(2100 + id); }
};

__attribute__((noinline)) void a_thrower_bridge(int v) {
    LocalCleanupA obj(41);
    c_ev_log(410);
    b_throw_int(v); // calls libB, which throws int back through libA
}
} // namespace

extern "C" void a_middle_throw_int(int v) {
    c_ev_log(401);
    a_thrower_bridge(v);
}

extern "C" void a_middle_catch_rethrow(int v) {
    c_ev_log(402);
    try {
        a_middle_throw_int(v);
    } catch (int &e) {
        // Local object above in a_thrower_bridge already destroyed before catch.
        c_ev_log(420 + (e == v ? 0 : 1));
        LocalCleanupA obj(42);
        c_ev_log(403);
        throw; // rethrow active exception to outer catch (in main)
    }
}

extern "C" int a_outer_catch_sub_from_b() {
    // Outer catch for a cross-library SubErr throw caught as BaseErr&.
    try {
        b_throw_sub(77);
    } catch (const BaseErr &b) {
        c_ev_log(430 + b.base_code); // 507 for base_code=77? use explicit code below
        return b.base_code == 77 ? 1 : 0;
    }
    return 0;
}

extern "C" void b_deep_call_c(int code);
extern "C" void a_deep_c_throw(int code) {
    LocalCleanupA obj(63);
    c_ev_log(630);
    b_deep_call_c(code); // calls libB -> libC which throws ErrPayload
}
