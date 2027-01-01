#include <stdio.h>

extern int fflush(void *);

static int bad_init_target_data = 1234;

/* Points into writable data, outside __text: must fail tables_tls validation. */
__attribute__((used)) static void (*const bad_init_tab[1])(void)
    __attribute__((section("__DATA,__mod_init_func"))) =
    {(void (*)(void))(unsigned long)&bad_init_target_data};

__attribute__((constructor)) static void bad_init_marker_ctor(void)
{
    printf("CTOR_SIDE_EFFECT BAD_INIT\n");
    fflush(0);
}

int main(void)
{
    printf("MAIN_SIDE_EFFECT BAD_INIT\n");
    fflush(0);
    return 0;
}
