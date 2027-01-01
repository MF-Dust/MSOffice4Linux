#include <stdio.h>

extern int fflush(void *);
extern int cyc_b_value(void);

int main(void)
{
    int v = cyc_b_value();
    printf("MAIN_SIDE_EFFECT cycle %d\n", v);
    fflush(0);
    return v == 7 ? 0 : 1;
}
