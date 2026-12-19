#include <Foundation/Foundation.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <stdexcept>
#include <unistd.h>

static void segv_inner(volatile int *ptr) { *ptr = 42; }
static void segv_outer(void) { segv_inner((volatile int *)0); }

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *case_name = argc > 1 ? argv[1] : "segv";
    printf("CRASH_SELFTEST case=%s pid=%d\n", case_name, (int)getpid());
    if (strcmp(case_name, "segv") == 0) {
        segv_outer();
    } else if (strcmp(case_name, "bus") == 0) {
        raise(SIGBUS);
    } else if (strcmp(case_name, "abort") == 0) {
        abort();
    } else if (strcmp(case_name, "ill") == 0) {
        __builtin_trap();
    } else if (strcmp(case_name, "objc") == 0) {
        NSException *ex = [NSException exceptionWithName:@"M3SelftestObjc"
                                                   reason:@"uncaught selftest exception"
                                                 userInfo:nil];
        [ex raise];
    } else if (strcmp(case_name, "cpp") == 0) {
        throw std::runtime_error("M3SelftestCpp uncaught");
    } else {
        printf("unknown case\n");
        return 2;
    }
    printf("CRASH_SELFTEST survived (unexpected)\n");
    return 0;
}
