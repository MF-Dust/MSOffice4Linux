#include <stdio.h>

extern int delta, plus(int);

int main(void)
{
    if (plus(35) != 42)
        return 2;
    delta = 9; // normal bind of exported data
    if (delta != 9 || plus(35) != 44)
        return 3;
    printf("D1_OK 44\n");
    return 0;
}
