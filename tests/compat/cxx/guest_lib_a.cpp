#include "fixture_types.h"

extern "C" int printf(const char *, ...);

// Key function for CxxBase: vtable for CxxBase emitted in libCxxA.
CxxBase::~CxxBase() = default;

// Abstract interface with pure virtual key vtable slot referencing ___cxa_pure_virtual.
struct PureIface {
    virtual ~PureIface();
    virtual int run() const = 0;
};
PureIface::~PureIface() = default;

extern "C" void __cxa_pure_virtual();

namespace {
int a_live_objects = 0;
int a_static_init_count = 0;
int a_static_dtor_count = 0;
char static_dtor_log[64] = {};
int static_dtor_log_len = 0;

struct DerivedA : CxxBase {
    int v;
    explicit DerivedA(int x) : v(x) { ++a_live_objects; }
    int value() const override { return v * 3 + 1; }
    ~DerivedA() override { --a_live_objects; }
};

int compute_inner_seed() { return 17; }

int nested_inner_value() {
    static int inner = compute_inner_seed();
    return inner;
}

struct StaticA {
    int v;
    explicit StaticA(int seed) : v(seed * 3 + nested_inner_value()) {
        ++a_static_init_count;
    }
    ~StaticA() {
        ++a_static_dtor_count;
        cxx_a_log_static_dtor('A');
        printf("CXX_DTOR_A\n");
    }
};
} // namespace

extern "C" void *cxx_a_make(int v) { return new DerivedA(v); }
extern "C" int cxx_base_value(void *p) { return static_cast<CxxBase *>(p)->value(); }
extern "C" void cxx_a_delete_base(void *p) { delete static_cast<CxxBase *>(p); }

extern "C" void *cxx_a_raw_new(unsigned long n) { return ::operator new(n); }
extern "C" void cxx_a_raw_delete(void *p) { ::operator delete(p); }
extern "C" void cxx_a_raw_delete_sized(void *p, unsigned long n) { ::operator delete(p, n); }
extern "C" void cxx_a_raw_delete_array(void *p) { delete[] static_cast<char *>(p); }

extern "C" void *cxx_a_aligned_new(unsigned long n, unsigned long align) {
    return ::operator new(n, static_cast<std::align_val_t>(align));
}
extern "C" void cxx_a_aligned_delete(void *p, unsigned long align) {
    ::operator delete(p, static_cast<std::align_val_t>(align));
}

extern "C" void *cxx_a_align64_new() { return new Align64Box(); }
extern "C" void *cxx_a_align256_new() { return new Align256Box(); }
extern "C" void cxx_a_align64_delete(void *p) { delete static_cast<Align64Box *>(p); }
extern "C" void cxx_a_align256_delete(void *p) { delete static_cast<Align256Box *>(p); }

extern "C" int cxx_a_live_objects() { return a_live_objects; }

extern "C" int cxx_a_local_static(int seed) {
    static StaticA s(seed);
    return s.v;
}
extern "C" int cxx_a_static_init_count() { return a_static_init_count; }
extern "C" int cxx_a_static_dtor_count() { return a_static_dtor_count; }
extern "C" int cxx_a_nested_static_value() { return nested_inner_value(); }

// Nothrow operator new in guest via a local tag reference (avoids importing std::nothrow object).
extern "C" void *cxx_a_nothrow_new(unsigned long n) {
    static unsigned char tag_storage = 0;
    const auto &tag = *reinterpret_cast<const std::nothrow_t *>(&tag_storage);
    return ::operator new(n, tag);
}

// Pure virtual call path: imports ___cxa_pure_virtual from libSystem and jumps to our wrapper.
extern "C" void cxx_call_pure_virtual() {
    __cxa_pure_virtual();
}

extern "C" void cxx_a_log_static_dtor(char c) {
    if (static_dtor_log_len + 1 < static_cast<int>(sizeof(static_dtor_log))) {
        static_dtor_log[static_dtor_log_len++] = c;
        static_dtor_log[static_dtor_log_len] = '\0';
    }
}
extern "C" const char *cxx_a_static_dtor_log(void) { return static_dtor_log; }
extern "C" void cxx_a_reset_static_dtor_log(void) {
    static_dtor_log_len = 0;
    static_dtor_log[0] = '\0';
}
