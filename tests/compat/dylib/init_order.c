#include <stdio.h>

#ifdef SHARED
int state;

__attribute__((constructor)) static void first(void)
{
    state = 1;
    printf("C1\n");
}

__attribute__((constructor)) static void second(void)
{
    state = state * 10 + 2;
    printf("C2\n");
}
#elif defined(BRANCH)
extern int state;

__attribute__((constructor)) static void branch(void)
{
    printf("%s %d\n", BRANCH, ++state);
}
#else
__attribute__((constructor)) static void root(void)
{
    printf("ROOT\n");
}

int main(void)
{
    printf("MAIN\n");
    return 0;
}
#endif
