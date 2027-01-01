#include <stdio.h>

extern int fflush(void *);

int noexec_side_effect = 0;

static void ne_term(void)
{
    noexec_side_effect = 99999;
}

__attribute__((used)) static void (*const ne_term_tab[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {ne_term};

__attribute__((constructor)) static void ne_ctor(void)
{
    noexec_side_effect = 12345;
    printf("NOEXEC_CTOR_SIDE_EFFECT\n");
    fflush(0);
}

int main(void)
{
    return noexec_side_effect;
}
