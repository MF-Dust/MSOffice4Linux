#include <stdio.h>

extern int fflush(void *);
static int tv_state = 1;

static void tv_term(void)
{
    tv_state = 3;
    printf("DTOR_SIDE_EFFECT TV\n");
    fflush(0);
}

__attribute__((used)) static void (*const tv_term_tab[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {tv_term};

__attribute__((constructor)) static void tv_ctor(void)
{
    tv_state = 2;
    printf("CTOR_SIDE_EFFECT TV\n");
    fflush(0);
}

int main(void)
{
    printf("MAIN_SIDE_EFFECT TV %d\n", tv_state);
    fflush(0);
    return tv_state == 2 ? 0 : 1;
}
