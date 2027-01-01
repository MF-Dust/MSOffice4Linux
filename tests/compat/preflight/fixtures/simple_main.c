#include <stdio.h>

extern int fflush(void *);

int main(void)
{
    printf("MAIN_SIDE_EFFECT simple\n");
    fflush(0);
    return 0;
}
