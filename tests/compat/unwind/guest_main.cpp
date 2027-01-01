#include "eh_fixture.h"
#include <initializer_list>

namespace {
struct MainLocal {
    int id;
    explicit MainLocal(int i) : id(i) { c_ev_log(1200 + id); }
    ~MainLocal() { c_ev_log(2200 + id); }
};

bool expect_events(std::initializer_list<int> want) {
    if (c_ev_count() != static_cast<int>(want.size())) {
        printf("EVENT_COUNT_MISMATCH got=%d want=%zu\n", c_ev_count(), want.size());
        return false;
    }
    int i = 0;
    for (int w : want) {
        int got = c_ev_get(i);
        if (got != w) {
            printf("EVENT_MISMATCH at %d got=%d want=%d\n", i, got, w);
            return false;
        }
        ++i;
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    int mode = argc > 1 ? argv[1][0] : 0;
    (void)mode;

    int failures = 0;

    // Case 1: int thrown from libB, through libA frame, caught as int& in main.
    {
        c_ev_reset();
        MainLocal ml(51); // active only around call, destroyed after try block
        try {
            MainLocal inner(52);
            a_middle_throw_int(321);
        } catch (int &e) {
            printf("CASE1 caught int=%d\n", e);
            if (e != 321) ++failures;
        }
        // Expected dtors on unwind: 52 inner, then B frames: 2031? (libB FrameObj logs 1000+id ctor, 2000+id dtor)
        // Sequence: ml ctor 1251, inner ctor 1252, libA ev 401, libA ev 410,
        //           libB ev 201, libB ev 310, libB obj31 ctor 1031, throw ->
        //           unwind dtors: 2031 (libB obj31), 2141 (libA obj41), 2052 (main inner52)
        if (!expect_events({1251, 1252, 401, 1141, 410, 201, 1031, 310,
                            2031, 2141, 2252})) ++failures;
        // ml destroyed on leaving outer scope (after catch): check at function end instead.
    }

    // Case 2: custom ErrPayload thrown from libB, non-trivial copy ctor & dtor,
    // caught by const ErrPayload& in main.
    {
        c_ev_reset();
        try {
            b_throw_payload(5, 5); // code 5, magic fill 5
        } catch (const ErrPayload &p) {
            printf("CASE2 caught payload code=%d check=%d\n", p.code, p.check());
            if (p.code != 5 || !p.check()) ++failures;
            c_ev_log(500);
        } catch (...) {
            printf("CASE2 WRONG catch(...)\n");
            ++failures;
        }
        // Live payload instances must all be destroyed exactly once now.
        printf("CASE2 alive=%d copies=%d dtors=%d\n",
               g_payload_alive, g_payload_copy_calls, g_payload_dtor_calls);
        if (g_payload_alive != 0 || g_payload_copy_calls != 1 ||
            g_payload_dtor_calls != 2) ++failures;
    }

    // Case 3: SubErr thrown from libB caught as BaseErr& in libA, then in main.
    {
        try {
            SubErr s(91); // local
            try {
                throw SubErr(77);
            } catch (const BaseErr &b) {
                printf("CASE3 inner caught BaseErr base_code=%d tag=%d\n",
                       b.base_code, b.tag());
                if (b.base_code != 77 || b.tag() != 22) ++failures;
            }
        } catch (...) {
            printf("CASE3 unexpected escape\n");
            ++failures;
        }
        if (!a_outer_catch_sub_from_b()) ++failures;
    }

    // Case 4: non-ambiguous multiple inheritance non-zero base offset catch.
    {
        try {
            b_throw_mi();
        } catch (const BPart &bp) {
            printf("CASE4 caught BPart b=%#lx\n", static_cast<unsigned long>(bp.b));
            if (bp.b != 0xbbbbL) ++failures;
        } catch (const APart &) {
            printf("CASE4 wrong APart matched\n");
            ++failures;
        } catch (...) {
            printf("CASE4 catch(...) matched instead of BPart&\n");
            ++failures;
        }
    }

    // Case 5: main -> libB -> libA -> libB throw int, libA catches int& and
    // rethrows with `throw;`, caught once in outer main.
    {
        c_ev_reset();
        try {
            c_ev_log(206);
            a_middle_catch_rethrow(654);
        } catch (int &e) {
            printf("CASE5 caught rethrow int=%d\n", e);
            if (e != 654) ++failures;
            c_ev_log(650);
        }
        // 205 (libB b_call_a... log 206 first) sequence check:
        // libB b_call_a_middle_and_rethrow logs 206, calls libA a_middle_catch_rethrow (402),
        // libA a_middle_throw_int logs 401, a_thrower_bridge 410 + obj41 ctor 1041,
        // libB b_throw_int 201, b_inner_throw 310 + obj31 ctor 1031 -> throw ->
        // unwind to libA catch: dtor 2031 (obj31), dtor 2141 (obj41), then catch logs 420 (e==v),
        // obj42 ctor 1042, log 403, rethrow -> dtor 2142 (obj42 during rethrow unwind), main catch logs 650.
        if (!expect_events({206, 402, 401, 1141, 410, 201, 1031, 310,
                            2031, 2141, 420, 1142, 403, 2142, 650})) ++failures;
    }

    if (failures == 0)
        printf("STAGE2_GUEST_OK\n");
    else
        printf("STAGE2_GUEST_FAIL failures=%d\n", failures);
    return failures ? 1 : 0;
}
