#include "base_a.h"

int main(void) {
    printf("before getRequiredClass\n");
    void *c = objc_getRequiredClass("NoSuchRequiredClassForD14");
    printf("SHOULD_NOT_REACH %p\n", c);
    return 99;
}
