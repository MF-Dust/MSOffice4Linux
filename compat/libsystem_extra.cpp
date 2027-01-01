#include "libsystem_extra.h"
namespace guest_macho { const void *loaded_dyld_image_header(unsigned int index); }
#include <cmath>
#include <cstring>
#include <sched.h>
#include <unistd.h>

namespace guest_libextra {
namespace {
int g_argc = 1;
char **g_argv = nullptr;
char *g_progname = const_cast<char *>("macho");
const void *g_mach_header = nullptr;
int g_nx_argc = 1;
char **g_nx_argv = nullptr;

static_assert(sizeof(OsQueueHead) == 16, "Darwin LP64 OSQueueHead is 16 bytes");
static_assert(sizeof(Double2) == 16 && offsetof(Double2, c) == 8, "SDK __double2 layout");
static_assert(sizeof(Float2) == 8 && offsetof(Float2, c) == 4, "SDK __float2 layout");
} // namespace

void set_main_program_info(int argc, char **argv, const void *mach_header) {
    if (argc >= 0) {
        g_argc = argc;
        g_nx_argc = argc;
    }
    g_argv = argv;
    g_nx_argv = argv;
    g_mach_header = mach_header;
    if (argv && argc > 0 && argv[0]) {
        const char *slash = std::strrchr(argv[0], '/');
        g_progname = const_cast<char *>(slash ? slash + 1 : argv[0]);
    }
}

int32_t atomic_add32(int32_t a, volatile int32_t *p) { return __atomic_add_fetch(p, a, __ATOMIC_ACQ_REL); }
int32_t atomic_add32_barrier(int32_t a, volatile int32_t *p) { return __atomic_add_fetch(p, a, __ATOMIC_SEQ_CST); }
int32_t atomic_inc32(volatile int32_t *p) { return __atomic_add_fetch(p, 1, __ATOMIC_ACQ_REL); }
int32_t atomic_inc32b(volatile int32_t *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
int32_t atomic_dec32(volatile int32_t *p) { return __atomic_add_fetch(p, -1, __ATOMIC_ACQ_REL); }
int32_t atomic_dec32b(volatile int32_t *p) { return __atomic_add_fetch(p, -1, __ATOMIC_SEQ_CST); }

int64_t atomic_add64(int64_t a, volatile int64_t *p) { return __atomic_add_fetch(p, a, __ATOMIC_ACQ_REL); }
int64_t atomic_add64b(int64_t a, volatile int64_t *p) { return __atomic_add_fetch(p, a, __ATOMIC_SEQ_CST); }
int64_t atomic_inc64(volatile int64_t *p) { return __atomic_add_fetch(p, 1, __ATOMIC_ACQ_REL); }
int64_t atomic_inc64b(volatile int64_t *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
int64_t atomic_dec64(volatile int64_t *p) { return __atomic_add_fetch(p, -1, __ATOMIC_ACQ_REL); }
int64_t atomic_dec64b(volatile int64_t *p) { return __atomic_add_fetch(p, -1, __ATOMIC_SEQ_CST); }

int cas32(int32_t o, int32_t n, volatile int32_t *p) {
    int32_t e = o;
    return __atomic_compare_exchange_n(p, &e, n, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}
bool cas32b(int32_t o, int32_t n, volatile int32_t *p) {
    int32_t e = o;
    return __atomic_compare_exchange_n(p, &e, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
int cas64(int64_t o, int64_t n, volatile int64_t *p) {
    int64_t e = o;
    return __atomic_compare_exchange_n(p, &e, n, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}
bool cas64b(int64_t o, int64_t n, volatile int64_t *p) {
    int64_t e = o;
    return __atomic_compare_exchange_n(p, &e, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
int casptr(void *o, void *n, void *volatile *p) {
    void *e = o;
    return __atomic_compare_exchange_n(p, &e, n, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}
bool casptrb(void *o, void *n, void *volatile *p) {
    void *e = o;
    return __atomic_compare_exchange_n(p, &e, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

void spin_lock(volatile int32_t *lock) {
    while (true) {
        if (!__atomic_load_n(lock, __ATOMIC_RELAXED)) {
            int32_t expected = 0;
            if (__atomic_compare_exchange_n(lock, &expected, 1, true, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
        }
        __builtin_ia32_pause();
    }
}
int spin_try(volatile int32_t *lock) {
    int32_t expected = 0;
    return __atomic_compare_exchange_n(lock, &expected, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
void spin_unlock(volatile int32_t *lock) {
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}
void memory_barrier(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

void atomic_enqueue(OsQueueHead *head, void *elem, size_t offset) {
    void **link = reinterpret_cast<void **>(static_cast<char *>(elem) + offset);
    void *volatile *headp = reinterpret_cast<void *volatile *>(&head->opaque1);
    void *cur = __atomic_load_n(headp, __ATOMIC_ACQUIRE);
    do {
        __atomic_store_n(link, cur, __ATOMIC_RELAXED);
    } while (!__atomic_compare_exchange_n(headp, &cur, elem, true, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
}

void *atomic_dequeue(OsQueueHead *head, size_t offset) {
    void *volatile *headp = reinterpret_cast<void *volatile *>(&head->opaque1);
    void *cur = __atomic_load_n(headp, __ATOMIC_ACQUIRE);
    while (cur) {
        void *next = __atomic_load_n(reinterpret_cast<void *volatile *>(
                                         static_cast<char *>(cur) + offset),
                                     __ATOMIC_ACQUIRE);
        if (__atomic_compare_exchange_n(headp, &cur, next, true, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return cur;
    }
    return nullptr;
}

Double2 sincos_ret(double v) {
    Double2 r{std::sin(v), std::cos(v)};
    return r;
}
Float2 sincosf_ret(float v) {
    Float2 r{std::sin(v), std::cos(v)};
    return r;
}

char ***ns_get_environ(void) { return &environ; }
int *ns_get_argc(void) { return &g_argc; }
char ***ns_get_argv(void) { return &g_argv; }
char *ns_get_progname(void) { return g_progname; }
void *ns_mach_header(void) { return const_cast<void *>(g_mach_header ? g_mach_header : guest_macho::loaded_dyld_image_header(0)); }
uintptr_t nx_argc_symbol_address(void) { return reinterpret_cast<uintptr_t>(&g_nx_argc); }
uintptr_t nx_argv_symbol_address(void) { return reinterpret_cast<uintptr_t>(&g_nx_argv); }
} // namespace guest_libextra
