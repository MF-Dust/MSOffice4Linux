#include <stdio.h>
extern int fflush(void *);

static void n1(void) { printf("NT1\n"); }
static void n2(void) { printf("NT2\n"); }

__attribute__((used)) static void (*const bad_tab[2])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {n1, n2};

__attribute__((constructor)) static void neg_ctor(void) {
    printf("NEG_CTOR_RAN\n");
    fflush(0);
}

#ifndef BUILD_DYLIB
int main(void) {
    printf("MAIN_RAN\n");
    return 0;
}
#endif
