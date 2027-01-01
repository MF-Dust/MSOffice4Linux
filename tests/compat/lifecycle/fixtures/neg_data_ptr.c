#include <stdio.h>
extern int fflush(void *);

static int target_data = 1234;

__attribute__((used)) static void (*const bad_data_tab[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {(void (*)(void))(unsigned long)&target_data};

__attribute__((constructor)) static void neg_ctor(void) {
    printf("DATA_CTOR_RAN\n");
    fflush(0);
}

#ifndef BUILD_DYLIB
int main(void) {
    printf("DATA_MAIN_RAN\n");
    return 0;
}
#endif
