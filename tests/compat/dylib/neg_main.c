#include <stdio.h>

extern int delta, plus(int);

int main(int argc, char **argv)
{
    fprintf(stderr, "MAIN_RAN\n");
    if (argc > 1)
        return plus(delta);
    return plus(0) == 7 ? 0 : 9;
}
