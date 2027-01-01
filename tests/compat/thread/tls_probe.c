// Tiny probe used by run.sh to detect whether the runner integrates D9.2 TLS
// (Mach-O TLV descriptors).  Not counted as a D11 test by itself.
#include <stdio.h>
#include "darwin_thread.h"
static __thread int probe_tls = 77;
int main(void) {
    probe_tls += 11;
    if (probe_tls != 88) return 2;
    printf("TLS_PROBE_OK\n");
    fflush(0);
    return 0;
}
