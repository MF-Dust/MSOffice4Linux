#include <stdint.h>

int shared_global_a = 777;

__thread int tls_a_value = 101;
__thread int tls_a_zero;
__thread uint64_t tls_a_aligned64 __attribute__((aligned(64))) = 0x1122334455667788ULL;
__thread int *tls_a_ptr = &shared_global_a;

uint64_t tls_a_value_addr(void) { return (uint64_t)&tls_a_value; }
uint64_t tls_a_zero_addr(void) { return (uint64_t)&tls_a_zero; }
uint64_t tls_a_aligned_addr(void) { return (uint64_t)&tls_a_aligned64; }
uint64_t tls_a_ptr_addr(void) { return (uint64_t)&tls_a_ptr; }
uint64_t tls_a_ptr_target_addr(void) { return (uint64_t)tls_a_ptr; }
int tls_a_bump(int d) {
    tls_a_value += d;
    return tls_a_value;
}
