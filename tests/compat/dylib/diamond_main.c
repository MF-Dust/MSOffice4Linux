#include <stdio.h>

extern int *diamond_a_addr(void), *diamond_b_addr(void);
extern int diamond_a_write(int), diamond_b_read(void);

int main(void)
{
    if (diamond_b_read() != 11)
        return 2;
#ifdef DISTINCT
    if (diamond_a_addr() == diamond_b_addr() || diamond_a_write(29) != 29 || diamond_b_read() != 11)
        return 3;
    printf("DISTINCT_OK 29 11\n");
#else
    if (diamond_a_addr() != diamond_b_addr())
        return 3;
    if (diamond_a_write(29) != 29)
        return 4;
    if (diamond_b_read() != 29 || *diamond_b_addr() != 29)
        return 5;
    printf("DIAMOND_OK 11 29\n");
#endif
    return 0;
}
