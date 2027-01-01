#include "fixture_types.h"

extern "C" int printf(const char *, ...);
extern "C" int strcmp(const char *, const char *);

namespace {
int main_static_init_count = 0;
int main_static_dtor_count = 0;

struct MainStatic {
    int v;
    explicit MainStatic(int seed) : v(seed + 100) { ++main_static_init_count; }
    ~MainStatic() {
        ++main_static_dtor_count;
        cxx_a_log_static_dtor('M');
        printf("CXX_DTOR_M\n");
    }
};

bool check_bytes(unsigned char *p, unsigned long n, unsigned char base) {
    for (unsigned long i = 0; i < n; ++i) {
        unsigned char want = static_cast<unsigned char>(base + (i * 31u) % 251u);
        p[i] = want;
    }
    for (unsigned long i = 0; i < n; ++i) {
        unsigned char want = static_cast<unsigned char>(base + (i * 31u) % 251u);
        if (p[i] != want)
            return false;
    }
    return true;
}

int fail(const char *why) {
    printf("CXX_GUEST_FAIL %s\n", why);
    return 1;
}
} // namespace

extern "C" __attribute__((visibility("default"))) int cxx_guest_static_worker(int arg) {
    int a = cxx_a_local_static(7);
    int b = cxx_b_local_static(5);
    static MainStatic s(11);
    return a + b + s.v + arg;
}

extern "C" __attribute__((visibility("default"))) int cxx_guest_static_expected() {
    return (7 * 3 + 17) + (5 * 5) + (11 + 100);
}

extern "C" __attribute__((visibility("default"))) int cxx_guest_static_init_count() {
    return cxx_a_static_init_count() + cxx_b_static_init_count() + main_static_init_count;
}

extern "C" __attribute__((visibility("default"))) int cxx_guest_static_dtor_count() {
    return cxx_a_static_dtor_count() + cxx_b_static_dtor_count() + main_static_dtor_count;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--pure") == 0) {
        cxx_call_pure_virtual();
        return 2;
    }

    // 1. Cross-dylib new in A, virtual call via B and via A, delete in B.
    void *pa = cxx_a_make(7);
    if (!pa || cxx_base_value(pa) != 22 || cxx_b_call_a_value(pa) != 44)
        return fail("a_obj_virtual");
    cxx_b_delete_base(pa);
    if (cxx_a_live_objects() != 0 || cxx_b_live_objects() != 0)
        return fail("a_live_after_b_delete");

    // 2. Cross-dylib new in B, virtual call from A/main, delete in A.
    void *pb = cxx_b_make(9);
    if (!pb || cxx_base_value(pb) != 47)
        return fail("b_obj_virtual");
    cxx_a_delete_base(pb);
    if (cxx_a_live_objects() != 0 || cxx_b_live_objects() != 0)
        return fail("b_live_after_a_delete");

    // 3. Cross-dylib raw new/delete and new[]/delete[] pairing.
    void *raw1 = cxx_a_raw_new(512);
    if (!raw1 || !check_bytes(static_cast<unsigned char *>(raw1), 512, 3))
        return fail("raw1_write");
    ::operator delete(raw1); // allocated with __Znwm in A, freed with __ZdlPv in main

    void *arr1 = cxx_b_new_array(777);
    if (!arr1 || !check_bytes(static_cast<unsigned char *>(arr1), 777, 9))
        return fail("arr1_write");
    cxx_a_raw_delete_array(arr1); // new[] in B, delete[] in A

    // 4. 10,000 allocations of varied sizes 0..64 KiB, cross-library alloc/free pairs.
    for (int i = 0; i < 10000; ++i) {
        unsigned long n = static_cast<unsigned long>((i * 4099) % 65537);
        unsigned char *p = static_cast<unsigned char *>(cxx_a_raw_new(n));
        if (!p)
            return fail("loop_null");
        unsigned long check_n = n == 0 ? 1 : n; // wrapper maps 0 -> 1 internally
        if (n == 0) {
            p[0] = 0x5a;
            if (p[0] != 0x5a)
                return fail("zero_write");
        } else if (!check_bytes(p, check_n, static_cast<unsigned char>(i))) {
            return fail("loop_bytes");
        }
        if (i % 3 == 0)
            ::operator delete(p);
        else if (i % 3 == 1)
            cxx_a_raw_delete(p);
        else
            cxx_a_raw_delete_sized(p, n);
    }

    // 5. Aligned new/delete (64 and 256) and compiler-emitted align_val_t new/delete.
    auto *a64 = static_cast<Align64Box *>(cxx_a_align64_new());
    auto *a256 = static_cast<Align256Box *>(cxx_a_align256_new());
    if (!a64 || !a256 || reinterpret_cast<unsigned long>(a64) % 64 != 0 ||
        reinterpret_cast<unsigned long>(a256) % 256 != 0)
        return fail("align_box_ptr");
    for (int i = 0; i < 8; ++i)
        a64->words[i] = 0x100 + i;
    for (int i = 0; i < 32; ++i)
        a256->words[i] = 0x200 + i;
    if (a64->words[7] != 0x107 || a256->words[31] != 0x21f)
        return fail("align_box_write");
    cxx_a_align64_delete(a64);
    cxx_a_align256_delete(a256);

    void *al_main = ::operator new(333, static_cast<std::align_val_t>(64));
    if (!al_main || reinterpret_cast<unsigned long>(al_main) % 64 != 0)
        return fail("align_main_ptr");
    ::operator delete(al_main, static_cast<std::align_val_t>(64));

    void *al_main2 = ::operator new(333, static_cast<std::align_val_t>(256));
    if (!al_main2 || reinterpret_cast<unsigned long>(al_main2) % 256 != 0)
        return fail("align_main2_ptr");
    ::operator delete(al_main2, sizeof(unsigned long), static_cast<std::align_val_t>(256));

    // 6. Nothrow new OOM in guest returns NULL without aborting.
    void *nt_oom = cxx_a_nothrow_new(~0UL);
    if (nt_oom != nullptr)
        return fail("nothrow_oom_nonnull");

    // 7. Function-local static initialized once on sequential calls.
    if (cxx_guest_static_worker(0) != cxx_guest_static_expected())
        return fail("static_value");
    if (cxx_guest_static_worker(3) != cxx_guest_static_expected() + 3)
        return fail("static_value2");
    if (cxx_guest_static_init_count() != 3 || cxx_a_nested_static_value() != 17)
        return fail("static_init_count");

    printf("CXX_GUEST_MAIN_OK\n");
    return 0;
}
