#include <stdio.h>
extern int fflush(void *);

extern void exit(int);

__attribute__((constructor)) static void exit_ctor(void) {
    printf("EXIT_CTOR\n");
    fflush(0);
    exit(5);
}

static void mid_term(void) { fprintf(stderr, "MID_TERM_RAN\n"); }
__attribute__((used)) static void (*const mt[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {mid_term};
