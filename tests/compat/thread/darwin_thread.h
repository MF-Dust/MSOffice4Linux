#pragma once
// Freestanding Darwin x86_64 declarations for D11 guest tests.
// Sizes and constants verified against MacOSX.sdk:
//   sys/_pthread/_pthread_types.h, pthread.h, pthread_impl.h,
//   sys/errno.h, and external/libc/include/_time.h (CLOCK_*).
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct timespec {
    long tv_sec;
    long tv_nsec;
};

typedef void *pthread_t; // struct _opaque_pthread_t * on Darwin
typedef unsigned long pthread_key_t; // 8-byte integer on Darwin

typedef struct { long __sig; char __opaque[56]; } pthread_mutex_t;     // 64B total
typedef struct { long __sig; char __opaque[40]; } pthread_cond_t;      // 48B total
typedef struct { long __sig; char __opaque[8]; } pthread_once_t;       // 16B total
typedef struct { long __sig; char __opaque[192]; } pthread_rwlock_t;   // 200B total
typedef struct { long __sig; char __opaque[56]; } pthread_attr_t;      // 64B total
typedef struct { long __sig; char __opaque[8]; } pthread_mutexattr_t;  // 16B total
typedef struct { long __sig; char __opaque[8]; } pthread_condattr_t;   // 16B total

#define PTHREAD_CREATE_JOINABLE 1
#define PTHREAD_CREATE_DETACHED 2

#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_ERRORCHECK 1
#define PTHREAD_MUTEX_RECURSIVE 2
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL

#define PTHREAD_PROCESS_SHARED 1
#define PTHREAD_PROCESS_PRIVATE 2

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 6

// Darwin errno values (sys/errno.h).
#define D_EPERM 1
#define D_ESRCH 3
#define D_EINTR 4
#define D_EDEADLK 11
#define D_ENOMEM 12
#define D_EBUSY 16
#define D_EINVAL 22
#define D_EAGAIN 35
#define D_ENOTSUP 45
#define D_ETIMEDOUT 60

#define PTHREAD_MUTEX_INITIALIZER {0x32AAABA7L, {0}}
#define PTHREAD_ERRORCHECK_MUTEX_INITIALIZER {0x32AAABA1L, {0}}
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER {0x32AAABA2L, {0}}
#define PTHREAD_COND_INITIALIZER {0x3CB0B1BBL, {0}}
#define PTHREAD_ONCE_INIT {0x30B1BCBAL, {0}}
#define PTHREAD_RWLOCK_INITIALIZER {0x2DA8B3B4L, {0}}

int pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int pthread_join(pthread_t, void **);
int pthread_detach(pthread_t);
void pthread_exit(void *) __attribute__((noreturn));
pthread_t pthread_self(void);
int pthread_equal(pthread_t, pthread_t);
int pthread_main_np(void);
int pthread_is_threaded_np(void);

int pthread_attr_init(pthread_attr_t *);
int pthread_attr_destroy(pthread_attr_t *);
int pthread_attr_setdetachstate(pthread_attr_t *, int);
int pthread_attr_getdetachstate(const pthread_attr_t *, int *);
int pthread_attr_setstacksize(pthread_attr_t *, size_t);
int pthread_attr_getstacksize(const pthread_attr_t *, size_t *);

int pthread_mutexattr_init(pthread_mutexattr_t *);
int pthread_mutexattr_destroy(pthread_mutexattr_t *);
int pthread_mutexattr_settype(pthread_mutexattr_t *, int);
int pthread_mutexattr_gettype(const pthread_mutexattr_t *, int *);

int pthread_condattr_init(pthread_condattr_t *);
int pthread_condattr_destroy(pthread_condattr_t *);
int pthread_condattr_setclock(pthread_condattr_t *, int);
int pthread_condattr_getclock(const pthread_condattr_t *, int *);

int pthread_mutex_init(pthread_mutex_t *, const pthread_mutexattr_t *);
int pthread_mutex_destroy(pthread_mutex_t *);
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_trylock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);

int pthread_cond_init(pthread_cond_t *, const pthread_condattr_t *);
int pthread_cond_destroy(pthread_cond_t *);
int pthread_cond_wait(pthread_cond_t *, pthread_mutex_t *);
int pthread_cond_timedwait(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
int pthread_cond_signal(pthread_cond_t *);
int pthread_cond_broadcast(pthread_cond_t *);

int pthread_once(pthread_once_t *, void (*)(void));

int pthread_rwlock_init(pthread_rwlock_t *, const void *);
int pthread_rwlock_destroy(pthread_rwlock_t *);
int pthread_rwlock_rdlock(pthread_rwlock_t *);
int pthread_rwlock_wrlock(pthread_rwlock_t *);
int pthread_rwlock_tryrdlock(pthread_rwlock_t *);
int pthread_rwlock_trywrlock(pthread_rwlock_t *);
int pthread_rwlock_unlock(pthread_rwlock_t *);

int pthread_key_create(pthread_key_t *, void (*)(void *));
int pthread_key_delete(pthread_key_t);
void *pthread_getspecific(pthread_key_t);
int pthread_setspecific(pthread_key_t, const void *);

int __cxa_thread_atexit(void (*)(void *), void *, void *);
void _tlv_atexit(void (*)(void *), void *);

// Symbols already provided by base bindings.cpp/libSystem.tbd, not declared in
// the minimal tests/compat/include headers:
int fflush(void *stream);
void exit(int status) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
