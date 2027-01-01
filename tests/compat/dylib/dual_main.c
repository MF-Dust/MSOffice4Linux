#include <stdio.h>

extern int shared_state; // also exported by the other dylib; ordinal decides
extern int alpha_bump(void), alpha_peek(void), beta_bump(void), beta_peek(void);

int main(void)
{
    if (alpha_bump() != 12 || beta_bump() != 102)
        return 2;
#ifdef REV
    if (shared_state != 102)
        return 3;
#else
    if (shared_state != 12)
        return 4;
#endif
    if (beta_peek() != 102 || alpha_peek() != 12)
        return 5;
#ifdef REV
    printf("D1_MULTI_REV_OK\n");
#else
    printf("D1_MULTI_OK\n");
#endif
    return 0;
}
