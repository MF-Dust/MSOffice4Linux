#include <stdint.h>
extern __thread int tls_a_value;

int pure_import_bump(int d) {
    tls_a_value += d;
    return tls_a_value;
}

uint64_t pure_import_addr(void) {
    return (uint64_t)(unsigned long)&tls_a_value;
}
