#include <stdio.h>

extern int atexit(void (*func)(void));
extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);

static void z_cxa(void *arg) {
    (void)arg;
    printf("Z_CXA\n");
}
static void z_std(void) { printf("Z_STD\n"); }

static void x_cb(void *arg) {
    (void)arg;
    printf("X\n");
}

static void y_cb(void *arg) {
    (void)arg;
    printf("Y1\n");
    int r1 = __cxa_atexit(z_cxa, 0, 0);
    int r2 = atexit(z_std);
    printf("Y2 reg=%d,%d\n", r1, r2);
}

static void term_cb(void) { printf("T_STATIC\n"); }
__attribute__((used)) static void (*const tt[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {term_cb};

int main(void) {
    __cxa_atexit(x_cb, 0, 0);
    __cxa_atexit(y_cb, 0, 0);
    printf("MAIN\n");
    return 0;
}
