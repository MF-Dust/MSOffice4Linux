#include <stdio.h>

extern int fflush(void *);
extern int b_value(void);

int a_value(void) { return b_value() + 1; }

__attribute__((constructor)) static void a_ctor(void)
{
    printf("CTOR_SIDE_EFFECT A\n");
    fflush(0);
}
