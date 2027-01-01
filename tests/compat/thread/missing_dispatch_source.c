// Negative import boundary: dispatch_source_* event sources are deliberately
// not implemented and must stay unbound -> rc=126 before main runs.
#include <stdio.h>
#include <stdint.h>
extern void *dispatch_source_create(uintptr_t type);
int main(void) {
    void *s = dispatch_source_create(0);
    printf("UNEXPECTED_DS_BOUND %p\n", s);
    return 0;
}
