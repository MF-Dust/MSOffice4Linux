#include <stdio.h>

extern int mid_fn(void);

int main(void)
{
    fprintf(stderr, "MAIN_RAN\n");
    return mid_fn() == 7 ? 0 : 9;
}
