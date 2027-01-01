#include <stdio.h>

extern int fflush(void *);
extern int a_value(void);
extern int b_value(void);

int main(void)
{
    int sum = a_value() + b_value();
    printf("MAIN_SIDE_EFFECT chain %d\n", sum);
    fflush(0);
    return sum == 41 ? 0 : 1;
}
