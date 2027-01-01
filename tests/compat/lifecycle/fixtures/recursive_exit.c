#include <stdio.h>

extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);
extern void exit(int);

static void a_cb(void *arg) {
    (void)arg;
    fprintf(stderr, "A_RAN\n");
}

static void b_cb(void *arg) {
    (void)arg;
    fprintf(stderr, "B_START\n");
    exit(77); // recursive exit from inside a finalizer
    fprintf(stderr, "B_AFTER_EXIT\n");
}

static void term_fn(void) { fprintf(stderr, "TERM_RAN\n"); }
__attribute__((used)) static void (*const tt[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {term_fn};

int main(void) {
    __cxa_atexit(a_cb, 0, 0);
    __cxa_atexit(b_cb, 0, 0);
    return 0;
}
