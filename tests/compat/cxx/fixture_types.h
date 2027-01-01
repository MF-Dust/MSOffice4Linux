#pragma once
// Shared declarations for D12 cross-library Mach-O C++ fixtures.
// Uses only <new> to avoid host C header conflicts on x86_64-apple target.
#include <new>

struct CxxBase {
    virtual ~CxxBase();
    virtual int value() const = 0;
};

struct alignas(64) Align64Box {
    unsigned long long words[8];
};

struct alignas(256) Align256Box {
    unsigned long long words[32];
};

extern "C" {
// libCxxA exports
void *cxx_a_make(int v);
int cxx_base_value(void *p);
void cxx_a_delete_base(void *p);
void *cxx_a_raw_new(unsigned long n);
void cxx_a_raw_delete(void *p);
void cxx_a_raw_delete_sized(void *p, unsigned long n);
void cxx_a_raw_delete_array(void *p);
void *cxx_a_aligned_new(unsigned long n, unsigned long align);
void cxx_a_aligned_delete(void *p, unsigned long align);
void *cxx_a_align64_new();
void *cxx_a_align256_new();
void cxx_a_align64_delete(void *p);
void cxx_a_align256_delete(void *p);
int cxx_a_live_objects();
int cxx_a_local_static(int seed);
int cxx_a_static_init_count();
int cxx_a_static_dtor_count();
int cxx_a_nested_static_value();
void *cxx_a_nothrow_new(unsigned long n);
void cxx_call_pure_virtual();
void cxx_a_log_static_dtor(char c);
const char *cxx_a_static_dtor_log(void);
void cxx_a_reset_static_dtor_log(void);

// libCxxB exports
void *cxx_b_make(int v);
int cxx_b_live_objects();
void cxx_b_delete_base(void *p);
void *cxx_b_new_array(unsigned long n);
int cxx_b_call_a_value(void *p);
int cxx_b_local_static(int seed);
int cxx_b_static_init_count();
int cxx_b_static_dtor_count();

// guest_main exports for host multi-thread driver and CLI
int cxx_guest_static_worker(int arg);
int cxx_guest_static_expected();
int cxx_guest_static_init_count();
int cxx_guest_static_dtor_count();
}
