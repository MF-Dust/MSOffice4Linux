// Negative import boundary: pthread_cancel is deliberately unsupported and must
// remain a missing strong import -> macho-run must fail load with rc=126 BEFORE
// executing main (never fake success or return 0).
#include <stdio.h>
extern int pthread_cancel(void *);
int main(void) {
    int rc = pthread_cancel((void *)0);
    printf("UNEXPECTED_CANCEL_BOUND %d\n", rc);
    return 0;
}
