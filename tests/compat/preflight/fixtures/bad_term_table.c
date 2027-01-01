#include <stdio.h>

extern int fflush(void *);

/* Null terminator target: must fail tables_tls before any constructor runs. */
__attribute__((used)) static void (*const bad_term_tab[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {(void (*)(void))0};

__attribute__((constructor)) static void bad_term_marker_ctor(void)
{
    printf("CTOR_SIDE_EFFECT BAD_TERM\n");
    fflush(0);
}

int main(void)
{
    printf("MAIN_SIDE_EFFECT BAD_TERM\n");
    fflush(0);
    return 0;
}
