#include <stdio.h>

extern int fflush(void *);

int b_value(void) { return 20; }

__attribute__((constructor)) static void b_ctor(void)
{
    printf("CTOR_SIDE_EFFECT B\n");
    fflush(0);
}
