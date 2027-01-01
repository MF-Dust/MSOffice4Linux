#pragma once
// Extra verified libSystem symbols: OSAtomic/OSSpinLock (libkern OSAtomic headers),
// __sincos_stret (SDK math.h layout + disassembly), crt_externs (_NSGet*) and
// _dyld_* image inspection. Owned by the main integrator.
#include <cstddef>
#include <cstdint>

namespace guest_libextra {
void set_main_program_info(int argc, char **argv, const void *mach_header);

int32_t atomic_add32(int32_t amount, volatile int32_t *p);
int32_t atomic_add32_barrier(int32_t amount, volatile int32_t *p);
int32_t atomic_inc32(volatile int32_t *p);
int32_t atomic_inc32b(volatile int32_t *p);
int32_t atomic_dec32(volatile int32_t *p);
int32_t atomic_dec32b(volatile int32_t *p);

int64_t atomic_add64(int64_t amount, volatile int64_t *p);
int64_t atomic_add64b(int64_t amount, volatile int64_t *p);
int64_t atomic_inc64(volatile int64_t *p);
int64_t atomic_inc64b(volatile int64_t *p);
int64_t atomic_dec64(volatile int64_t *p);
int64_t atomic_dec64b(volatile int64_t *p);

int cas32(int32_t oldv, int32_t newv, volatile int32_t *p);
bool cas32b(int32_t oldv, int32_t newv, volatile int32_t *p);
int cas64(int64_t oldv, int64_t newv, volatile int64_t *p);
bool cas64b(int64_t oldv, int64_t newv, volatile int64_t *p);
int casptr(void *oldv, void *newv, void *volatile *p);
bool casptrb(void *oldv, void *newv, void *volatile *p);

void spin_lock(volatile int32_t *lock);
int spin_try(volatile int32_t *lock);
void spin_unlock(volatile int32_t *lock);
void memory_barrier(void);

struct OsQueueHead { void *opaque1; long opaque2; };
void atomic_enqueue(OsQueueHead *head, void *elem, size_t offset);
void *atomic_dequeue(OsQueueHead *head, size_t offset);

struct Double2 { double s, c; };
struct Float2 { float s, c; };
Double2 sincos_ret(double v);
Float2 sincosf_ret(float v);

char ***ns_get_environ(void);      // exact char***_NSGetEnviron(void)
int *ns_get_argc(void);
char ***ns_get_argv(void);
char *ns_get_progname(void);
void *ns_mach_header(void);
uintptr_t nx_argc_symbol_address(void); // address of int NXArgc variable
uintptr_t nx_argv_symbol_address(void); // address of char **NXArgv variable

} // namespace guest_libextra
