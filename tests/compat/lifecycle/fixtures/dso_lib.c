#include <stdio.h>

#ifndef TAG
#define TAG 'A'
#endif
#ifndef PREFIX
#define PREFIX dso_a
#endif

#define CAT_I(a, b) a##b
#define CAT(a, b) CAT_I(a, b)

// Two distinct global addresses in this image for exact-dso matching tests.
int CAT(PREFIX, _global1) = 11;
int CAT(PREFIX, _global2) = 22;

static void term_cb(void) { printf("TL%c\n", TAG); }
__attribute__((used)) static void (*const lib_terms[1])(void)
    __attribute__((section("__DATA,__mod_term_func"))) = {term_cb};
