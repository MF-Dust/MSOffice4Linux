#include <stdio.h>
extern int fflush(void *);

int early_export(void) { return 7; }

__attribute__((constructor)) static void early_ctor(void) {
    printf("EARLY_CTOR_RAN\n");
    fflush(0);
}

static void early_term(void) { printf("EARLY_TERM_RAN\n"); }
__attribute__((used)) static void (*const et[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {early_term};
