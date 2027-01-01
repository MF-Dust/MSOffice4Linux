// Negative fixture: mprotect is intentionally NOT bound by D10 to preserve
// the loader's W^X / mapping-permission boundary.
#include <stddef.h>
#include <stdio.h>
int mprotect(void *addr, size_t len, int prot);
int main(void) {
    puts("MAIN_SHOULD_NOT_RUN");
    return mprotect((void *)0, 4096, 4) == 0 ? 0 : 7;
}
