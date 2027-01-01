#include <stdio.h>

extern int fflush(void *);
extern int pf_anchor_symbol(void);
extern int pf_missing_symbol(void);

int main(int argc, char **argv)
{
    (void)argv;
    printf("MAIN_SIDE_EFFECT missing %d\n", pf_anchor_symbol());
    fflush(0);
    if (argc > 100)
        return pf_missing_symbol();
    return 0;
}
