#include <stdint.h>

extern int puts(const char *s);

extern __thread int tls_a_value;
extern __thread int tls_a_zero;
extern __thread uint64_t tls_a_aligned64;
extern __thread int *tls_a_ptr;
extern int shared_global_a;

uint64_t tls_a_value_addr(void);
uint64_t tls_b_addr_of_a(void);
uint64_t tls_b_value_addr(void);
int tls_b_read_a(void);
void tls_b_write_a(int v);
int tls_b_peer_touch(int v);

__thread int local_init = 1234;
__thread int local_zero;
__thread uint64_t local_aligned64 __attribute__((aligned(64))) = 0xAABBCCDD11223344ULL;

// Pure C ABI exports used by host_driver.cpp. Return 0 on success, negative on error.
int tls_probe_initial(uint64_t m) {
    uint32_t k = (uint32_t)m;
    if (local_init != 1234) return -1;
    if (local_zero != 0) return -2;
    if (tls_a_value != 101 || tls_b_read_a() != 101) return -3;
    if (tls_a_aligned64 != 0x1122334455667788ULL) return -4;
    if (((uintptr_t)&local_aligned64 % 64) != 0 || ((uintptr_t)&tls_a_aligned64 % 64) != 0) return -5;
    if (tls_a_ptr != &shared_global_a || *tls_a_ptr != 777) return -6;

    // Cross-library descriptor identity for &tls_a_value.
    if ((uint64_t)&tls_a_value != tls_a_value_addr()) return -7;
    if ((uint64_t)&tls_a_value != tls_b_addr_of_a()) return -8;

    // Write thread-specific values through main and through dylib B's code path.
    local_init = 1000 + (int)k;
    local_zero = 2000 + (int)k;
    tls_a_value = 3000 + (int)k;
    tls_a_ptr = &local_zero; // override per-thread pointer, must not leak to other threads
    *tls_a_ptr = 2000 + (int)k;
    tls_a_aligned64 = 0x5555000000000000ULL | k;
    local_aligned64 = 0x7777000000000000ULL | k;

    tls_b_write_a(3100 + (int)k); // B writes A's __thread variable
    if (tls_a_value != 3100 + (int)k) return -9;
    tls_a_value = 3000 + (int)k;
    if (tls_b_peer_touch(4000 + (int)k) != 0) return -10; // B sets B=v+5 and A=v+11
    return 0;
}

int tls_probe_verify_and_collect(uint64_t m, uint64_t *out_addrs, uint64_t *out_vals) {
    uint32_t k = (uint32_t)m;
    if (local_init != 1000 + (int)k) return -11;
    if (local_zero != 2000 + (int)k) return -12;
    if (tls_a_value != 4000 + (int)k + 11) return -13;
    if (tls_b_read_a() != tls_a_value) return -14;
    if (local_aligned64 != (0x7777000000000000ULL | k)) return -15;
    if (tls_a_aligned64 != (0x5555000000000000ULL | k)) return -21; // cross-lib aligned(64) preserved
    if (((uintptr_t)&local_aligned64 % 64) != 0 || ((uintptr_t)&tls_a_aligned64 % 64) != 0) return -16;
    if (tls_a_ptr != &local_zero || *tls_a_ptr != 2000 + (int)k) return -17;

    uintptr_t la1 = (uintptr_t)&local_init, la2 = (uintptr_t)&local_init;
    if (la1 != la2) return -18;
    if ((uint64_t)&tls_a_value != tls_a_value_addr()) return -19;
    if ((uint64_t)&tls_a_value != tls_b_addr_of_a()) return -20;

    out_addrs[0] = la1;
    out_addrs[1] = (uint64_t)&local_zero;
    out_addrs[2] = (uint64_t)&tls_a_value;
    out_addrs[3] = tls_b_value_addr();
    out_addrs[4] = (uint64_t)&tls_a_aligned64;
    out_addrs[5] = (uint64_t)&local_aligned64;
    out_vals[0] = (uint64_t)(uintptr_t)&local_init - (uint64_t)(uintptr_t)&local_zero; // intra-block offset delta
    out_vals[1] = (uint64_t)(uintptr_t)&tls_a_value - (uint64_t)(uintptr_t)&tls_a_aligned64; // cross-lib delta (may be separate images)
    out_vals[2] = (uint64_t)tls_a_value_addr();
    out_vals[3] = (uint64_t)tls_b_value_addr();
    return 0;
}

int tls_check_main_thread(void) {
    if (local_init != 1234 || local_zero != 0 || tls_a_value != 101 || tls_b_read_a() != 101)
        return 10;
    if (((uintptr_t)&local_aligned64 % 64) != 0 || ((uintptr_t)&tls_a_aligned64 % 64) != 0)
        return 11;
    if (tls_a_ptr != &shared_global_a || *tls_a_ptr != 777)
        return 12;
    local_init = 4242;
    tls_a_value = 4243;
    if (tls_b_addr_of_a() != (uint64_t)&tls_a_value || tls_b_read_a() != 4243)
        return 13;
    if (&local_init != &local_init || (uint64_t)tls_a_value_addr() != (uint64_t)&tls_a_value)
        return 14;
    return 0;
}

int main(int argc, char **argv, char **envp, char **apple) {
    (void)argc; (void)argv; (void)envp; (void)apple;
    int r = tls_check_main_thread();
    if (r != 0) {
        puts("TLS_MAIN_E2E_FAIL");
        return r;
    }
    puts("TLS_MAIN_E2E_OK");
    return 0;
}
