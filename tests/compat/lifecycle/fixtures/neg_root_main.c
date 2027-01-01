#include <stdio.h>
extern int fflush(void *);

__attribute__((constructor)) static void root_ctor(void) {
    printf("ROOT_CTOR_RAN\n");
    fflush(0);
}

static void root_term(void) { printf("ROOT_TERM_RAN\n"); }
__attribute__((used)) static void (*const rt[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {root_term};

int main(void) {
    printf("MAIN_RAN\n");
    return 0;
}
