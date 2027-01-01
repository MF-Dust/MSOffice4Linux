#include <stdio.h>
extern int fflush(void *);

__attribute__((used)) static void (*const bad_ext_tab[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {(void (*)(void))printf};

__attribute__((constructor)) static void neg_ctor(void) {
    printf("EXT_CTOR_RAN\n");
    fflush(0);
}

#ifndef BUILD_DYLIB
int main(void) {
    printf("EXT_MAIN_RAN\n");
    return 0;
}
#endif
