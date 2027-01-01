#include <stdio.h>

extern int atexit(void (*func)(void));
extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);

#ifndef TAG
#define TAG 'X'
#endif

#ifndef NO_TERM
static void t_first(void) { printf("T%c1\n", TAG); }
static void t_second(void) { printf("T%c2\n", TAG); }

__attribute__((used)) static void (*const term_tab[2])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {t_first, t_second};
#endif

static void cxa_cb(void *arg) {
    (void)arg;
    printf("C%c\n", TAG);
}

static void std_cb(void) { printf("S%c\n", TAG); }

__attribute__((constructor)) static void ctor(void) {
    printf("I%c\n", TAG);
#ifdef REG_CXA
    __cxa_atexit(cxa_cb, 0, 0);
#endif
#ifdef REG_ATEXIT
    atexit(std_cb);
#endif
}

#ifdef WITH_ATTR_DTOR
__attribute__((destructor)) static void attr_dtor(void) { printf("D%c\n", TAG); }
#endif
