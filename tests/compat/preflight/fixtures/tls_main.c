#include <stdio.h>

extern int fflush(void *);
extern int tls_dep_value(void);

static __thread int pf_tls_local = 42;

__attribute__((constructor)) static void tls_ctor(void)
{
    pf_tls_local = 43;
    printf("CTOR_SIDE_EFFECT TLS\n");
    fflush(0);
}

int main(void)
{
    int sum = pf_tls_local + tls_dep_value();
    printf("MAIN_SIDE_EFFECT TLS %d\n", sum);
    fflush(0);
    return sum == 48 ? 0 : 1;
}
