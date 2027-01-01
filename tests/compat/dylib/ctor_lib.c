#include <stdio.h>

int delta = 7;
static int *volatile ptr = &delta;

__attribute__((constructor)) static void init_lib(void)
{
    fprintf(stderr, "CTOR_RAN\n");
}

int plus(int x)
{
    return x + *ptr;
}
