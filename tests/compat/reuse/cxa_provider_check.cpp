/* Check which ELF DSO actually provides __cxa_throw, __gxx_personality_v0 and __cxa_guard_acquire
 * at runtime (ELF flat namespace symbol interposition vs Mach-O two-level namespace). */
#define _GNU_SOURCE 1
#include <cstdio>
#include <dlfcn.h>

extern "C" void __cxa_throw(void *obj, void *tinfo, void (*dest)(void *)) __attribute__((noreturn));
extern "C" int __gxx_personality_v0(int version, int actions, unsigned long long udata,
                                    void *exceptionObject, void *context);
extern "C" int __cxa_guard_acquire(unsigned long long *guard);

int main() {
    Dl_info info_throw, info_pers, info_guard;
    void *p_throw = reinterpret_cast<void *>(reinterpret_cast<unsigned long>(&__cxa_throw));
    void *p_pers = reinterpret_cast<void *>(reinterpret_cast<unsigned long>(&__gxx_personality_v0));
    void *p_guard = reinterpret_cast<void *>(reinterpret_cast<unsigned long>(&__cxa_guard_acquire));
    int r1 = dladdr(p_throw, &info_throw);
    int r2 = dladdr(p_pers, &info_pers);
    int r3 = dladdr(p_guard, &info_guard);
    printf("cxa_throw_provider=%s\n", (r1 && info_throw.dli_fname) ? info_throw.dli_fname : "(none)");
    printf("personality_provider=%s\n", (r2 && info_pers.dli_fname) ? info_pers.dli_fname : "(none)");
    printf("guard_provider=%s\n", (r3 && info_guard.dli_fname) ? info_guard.dli_fname : "(none)");
    fflush(stdout);
    return (r1 && r2 && r3) ? 0 : 1;
}
