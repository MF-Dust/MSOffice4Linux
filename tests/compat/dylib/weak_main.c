#include <stdio.h>

extern int delta __attribute__((weak_import));
extern int alpha_peek(void);

int main(void)
{
    // A missing first library must not shift the other two ordinals.
    printf("MAIN_RAN weak %d %d\n", &delta ? delta : -1, alpha_peek());
    return 0;
}
