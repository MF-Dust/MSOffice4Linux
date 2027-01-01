#include "fixture_types.h"

extern "C" int printf(const char *, ...);

namespace {
int b_live_objects = 0;
int b_static_init_count = 0;
int b_static_dtor_count = 0;

struct DerivedB : CxxBase {
    int v;
    explicit DerivedB(int x) : v(x) { ++b_live_objects; }
    int value() const override { return v * 5 + 2; }
    ~DerivedB() override { --b_live_objects; }
};

struct StaticB {
    int v;
    explicit StaticB(int seed) : v(seed * 5) { ++b_static_init_count; }
    ~StaticB() {
        ++b_static_dtor_count;
        cxx_a_log_static_dtor('B');
        printf("CXX_DTOR_B\n");
    }
};
} // namespace

extern "C" void *cxx_b_make(int v) { return new DerivedB(v); }
extern "C" int cxx_b_live_objects() { return b_live_objects; }
extern "C" void cxx_b_delete_base(void *p) { delete static_cast<CxxBase *>(p); }
extern "C" void *cxx_b_new_array(unsigned long n) { return new char[n]; }

int cxx_base_value(void *p);
extern "C" int cxx_b_call_a_value(void *p) {
    // Calls libCxxA's exported helper and direct virtual dispatch from libCxxB.
    return cxx_base_value(p) + static_cast<CxxBase *>(p)->value();
}

extern "C" int cxx_b_local_static(int seed) {
    static StaticB s(seed);
    return s.v;
}
extern "C" int cxx_b_static_init_count() { return b_static_init_count; }
extern "C" int cxx_b_static_dtor_count() { return b_static_dtor_count; }
