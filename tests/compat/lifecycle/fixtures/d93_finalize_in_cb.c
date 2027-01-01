#include <stdio.h>

extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);
extern void __cxa_finalize(void *dso);

static void a_cb(void *arg) {
    (void)arg;
    printf("A\n");
}

static void b_cb(void *arg) {
    (void)arg;
    printf("B_IN\n");
    __cxa_finalize(0); // reentrant full finalize: must run A and static terms, not B
    printf("B_OUT\n");
}

static void term_cb(void) { printf("T_STATIC\n"); }
__attribute__((used)) static void (*const tt[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {term_cb};

int main(void) {
    __cxa_atexit(a_cb, 0, 0);
    __cxa_atexit(b_cb, 0, 0);
    printf("MAIN\n");
    __cxa_finalize(0); // explicit full finalize inside main
    printf("AFTER_FIN\n");
    __cxa_finalize(0); // repeated explicit finalize
    return 0;
}
