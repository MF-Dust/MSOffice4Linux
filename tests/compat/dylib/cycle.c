#include <stdio.h>

extern int state, *via_a(void), *via_b(void);

#ifdef LIB_A
int state = 10;
int *via_a(void) { return &state; }
#ifndef STUB
__attribute__((constructor)) static void init(void)
{
    printf("A %d\n", ++*via_b());
}
#endif
#elif defined(LIB_B)
int *via_b(void) { return &state; }

__attribute__((constructor)) static void init(void)
{
    printf("B %d\n", ++*via_a());
}
#else
__attribute__((constructor)) static void init(void)
{
    printf("ROOT %d\n", ++state);
}

int main(void)
{
    printf("MAIN %d\n", state);
    return state != 15 || via_a() != &state || via_b() != &state;
}
#endif
