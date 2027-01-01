#include <stdint.h>

extern __thread int tls_a_value;

__thread int tls_b_value = 202;
__thread int tls_b_zero;

uint64_t tls_b_value_addr(void) { return (uint64_t)&tls_b_value; }
uint64_t tls_b_addr_of_a(void) { return (uint64_t)&tls_a_value; }
int tls_b_read_a(void) { return tls_a_value; }
void tls_b_write_a(int v) { tls_a_value = v; }

int tls_b_peer_touch(int v) {
    tls_b_value = v + 5;
    tls_a_value = v + 11;
    if (tls_b_value != v + 5 || tls_a_value != v + 11)
        return -1;
    return 0;
}
