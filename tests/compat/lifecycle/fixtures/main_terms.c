#include <stdio.h>

#ifndef MAIN_RET
#define MAIN_RET 0
#endif

static void t1(void) { printf("T1\n"); }
static void t2(void) { printf("T2\n"); }
static void t3(void) { printf("T3\n"); }

__attribute__((used)) static void (*const term_tab[3])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {t1, t2, t3};

int main(void) {
    printf("MAIN\n");
    return MAIN_RET;
}
