#include <stdio.h>

extern int only_one(void), one_base(void);

int main(int argc, char **argv)
{
    fprintf(stderr, "MAIN_RAN\n");
    if (argc > 100) // never taken: strong import must still be rejected
        return only_one() + one_base();
    return 0;
}
