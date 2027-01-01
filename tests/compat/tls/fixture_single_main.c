#include <stdint.h>

extern int puts(const char *s);

static int shared_int = 9876;
__thread int single_nonzero = 42;
__thread int single_zero;
__thread uint64_t single_aligned64 __attribute__((aligned(64))) = 0x1020304050607080ULL;
__thread int *single_ptr = &shared_int;

int main(void) {
    if (single_nonzero != 42 || single_zero != 0)
        return 1;
    if (single_aligned64 != 0x1020304050607080ULL)
        return 2;
    if (((uintptr_t)&single_aligned64 % 64) != 0)
        return 3;
    if (single_ptr != &shared_int || *single_ptr != 9876)
        return 4;

    int *p1 = &single_nonzero;
    int *p2 = &single_nonzero;
    if (p1 != p2 || (uintptr_t)&single_aligned64 % 64 != 0)
        return 5;
    *p1 = 99;
    single_zero = 55;
    if (single_nonzero != 99 || single_zero != 55)
        return 6;
    *single_ptr = 1234;
    if (shared_int != 1234)
        return 7;
    puts("TLS_SINGLE_OK");
    return 0;
}
