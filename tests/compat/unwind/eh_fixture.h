#pragma once
// Shared types for D12 cross-library exception bridge fixtures.
// Only guest-defined custom types and fundamental types are thrown; std:: types
// are deliberately not mixed across libstdc++/libc++ header boundaries.

extern "C" int printf(const char *, ...);
extern "C" int puts(const char *);

// Event trace exported by libUnwindC.dylib and called across libraries.
extern "C" void c_ev_reset();
extern "C" void c_ev_log(int code);
extern "C" int c_ev_count();
extern "C" int c_ev_get(int index);
extern "C" int g_payload_alive;
extern "C" int g_payload_dtor_calls;
extern "C" int g_payload_copy_calls;

// Throw helpers exported by libUnwindB.dylib (C linkage avoids guest name-mangling
// dependencies across dylibs for function symbols).
extern "C" void b_throw_int(int v);
extern "C" void b_throw_payload(int code, int fill);
extern "C" void b_throw_sub(int code);
extern "C" void b_throw_mi();
extern "C" int b_unwind_via_middle(int v);

// Middle layer in libUnwindA.dylib.
extern "C" void a_middle_throw_int(int v);
extern "C" void a_middle_catch_rethrow(int v);
extern "C" int a_outer_catch_sub_from_b();

// Custom non-trivially destructible payload (POD-like fields, tracked lifetime).
struct ErrPayload {
    int code;
    long magic;
    char msg[16];

    ErrPayload(int c, int fill);
    ErrPayload(const ErrPayload &o);
    ~ErrPayload();
    int check() const;
};

// Single inheritance polymorphic hierarchy (RTTI via guest-emitted typeinfo
// whose vtables are bound to host libstdc++ Itanium typeinfo vtables).
struct BaseErr {
    int base_code;
    BaseErr(int c) : base_code(c) {}
    virtual ~BaseErr();
    virtual int tag() const { return 11; }
};

struct SubErr : BaseErr {
    int extra;
    SubErr(int c) : BaseErr(c), extra(c + 1000) {}
    int tag() const override { return 22; }
};

// Non-ambiguous multiple inheritance: BPart sits at non-zero offset inside
// MultiErr so catching const BPart& must adjust the pointer by +offsetof(MultiErr, BPart).
struct APart {
    int a;
    APart() : a(0xaaaa) {}
};

struct BPart {
    long b;
    BPart() : b(0xbbbbL) {}
};

struct MultiErr : APart, BPart {
    int m;
    MultiErr() : m(0x7777) {}
};

// Stage 3: local static guard constructor failure & retry.
struct GuardFail {
    int code;
};

extern "C" void b_arm_static_failure();
extern "C" int b_get_static();
extern "C" int b_static_attempt_count();

extern "C" void b_arm_mt_failure();
extern "C" int b_get_mt_static();
extern "C" int b_mt_attempt_count();

// Deep A->B->C chain helper in libA that calls libB -> libC.
extern "C" void a_deep_c_throw(int code);
extern "C" void b_arm_fresh_failure();
extern "C" int b_get_fresh_after_abort();
extern "C" int b_fresh_attempt_count();
extern "C" int b_get_clean_concurrent();
extern "C" int b_clean_attempt_count();
