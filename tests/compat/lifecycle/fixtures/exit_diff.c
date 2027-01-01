#include <stdio.h>

extern int atexit(void (*func)(void));
extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);
extern void exit(int);
extern void _exit(int);

static void cxa_dtor(void *arg) {
    (void)arg;
    fprintf(stderr, "DTOR_CXA\n");
}

static void std_dtor(void) { fprintf(stderr, "DTOR_AT\n"); }

static void term_fn(void) { fprintf(stderr, "TERM_MAIN\n"); }
__attribute__((used)) static void (*const tt[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {term_fn};

__attribute__((constructor)) static void ctor(void) {
    __cxa_atexit(cxa_dtor, 0, 0);
    atexit(std_dtor);
}

int main(int argc, char **argv) {
    // No trailing newline, left unflushed in stdio: only a real flush reveals it.
    printf("BUFFERED_STDOUT_TEXT");
    if (argc > 1 && argv[1][0] == 'u')
        _exit(43);
    exit(42);
    return 0;
}
