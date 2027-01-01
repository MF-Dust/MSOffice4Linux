#include <stdio.h>

extern int atexit(void (*func)(void));
extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);

static int g_data = 42;
static int calls = 0;

static void multi(void *arg) {
    long v = (long)arg;
    printf("M%ld\n", v);
    ++calls;
}

static void std_multi(void) {
    printf("SM\n");
    ++calls;
}

int main(void) {
    int r1 = __cxa_atexit(multi, (void *)1, 0);
    int r2 = __cxa_atexit(multi, (void *)2, 0);
    int r3 = __cxa_atexit(multi, (void *)3, 0);
    int r4 = __cxa_atexit(multi, (void *)1, 0); // same func, independent entries
    int s1 = atexit(std_multi);
    int s2 = atexit(std_multi);
    int s3 = atexit(std_multi);

    int n1 = __cxa_atexit(0, 0, 0);
    int n2 = atexit(0);
    // Validator must also reject a function pointer into a data segment.
    int n3 = __cxa_atexit((void (*)(void *))(unsigned long)&g_data, 0, 0);

    if (r1 != 0 || r2 != 0 || r3 != 0 || r4 != 0 || s1 != 0 || s2 != 0 || s3 != 0)
        printf("FAIL_REG_RET\n");
    if (n1 == 0 || n2 == 0 || n3 == 0)
        printf("FAIL_NULL_ACCEPTED\n");
    printf("MAIN calls_before=%d\n", calls);
    return 0;
}
