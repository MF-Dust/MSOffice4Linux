#include <stdio.h>

extern int fflush(void *);
extern int pf_optional_value(void) __attribute__((weak_import));

int main(void)
{
    int v = &pf_optional_value ? pf_optional_value() : -1;
    printf("MAIN_SIDE_EFFECT weak %d\n", v);
    fflush(0);
    return 0;
}
