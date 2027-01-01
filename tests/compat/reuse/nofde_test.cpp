/* Driver for CFI vs non-CFI trampoline exception unwinding experiment.
 * Compiled twice with -DUSE_NOFDE=0 or 1; each runs in its own isolated subprocess. */
#include <cstdio>

extern "C" void nofde_trampoline();
extern "C" void cfi_trampoline();

extern "C" __attribute__((noreturn)) void nofde_cpp_thrower() {
    throw 12345;
}

int main() {
#ifdef USE_NOFDE
#if USE_NOFDE
    printf("mode=nofde_trampoline\n");
    fflush(stdout);
    try {
        nofde_trampoline();
    } catch (...) {
        printf("caught_outer=1\n");
        fflush(stdout);
        return 0;
    }
#else
    printf("mode=cfi_trampoline\n");
    fflush(stdout);
    try {
        cfi_trampoline();
    } catch (...) {
        printf("caught_outer=1\n");
        fflush(stdout);
        return 0;
    }
#endif
#endif
    printf("reached_after_trampoline_unexpectedly=1\n");
    fflush(stdout);
    return 2;
}
