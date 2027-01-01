#include <stdio.h>

extern int atexit(void (*func)(void));
extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);
extern void __cxa_finalize(void *dso);

#ifndef MAIN_RET
#define MAIN_RET 0
#endif

#ifndef NO_ROOT_TERM
static void rt_first(void) { printf("TR1\n"); }
static void rt_second(void) { printf("TR2\n"); }

__attribute__((used)) static void (*const root_terms[2])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {rt_first, rt_second};
#endif

static void m_cxa(void *arg) {
    (void)arg;
    printf("CM\n");
}
static void m_std(void) { printf("SM\n"); }

__attribute__((constructor)) static void root_ctor(void) {
#ifdef ROOT_REG
    __cxa_atexit(m_cxa, 0, 0);
    atexit(m_std);
#endif
}

int main(void) {
    printf("MAIN\n");
#ifdef MAIN_EXPLICIT_FINALIZE
    __cxa_finalize(0);
    printf("MAIN_AFTER_FIN\n");
#endif
#ifdef MAIN_REG
    __cxa_atexit(m_cxa, 0, 0);
    atexit(m_std);
#endif
    return MAIN_RET;
}
