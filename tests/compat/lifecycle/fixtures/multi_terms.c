#include <stdio.h>

static void a1(void) { printf("MA1\n"); }
static void a2(void) { printf("MA2\n"); }
static void b1(void) { printf("MB1\n"); }
static void b2(void) { printf("MB2\n"); }

__attribute__((used)) static void (*const tab_a[2])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {a1, a2};

// Distinct section name; run.sh patches its section type to S_MOD_TERM_FUNC_POINTERS (0xA).
__attribute__((used)) static void (*const tab_b[2])(void)
    __attribute__((section("__DATA,__term_extra"))) = {b1, b2};

int main(void) {
    printf("MULTI_MAIN\n");
    return 0;
}
