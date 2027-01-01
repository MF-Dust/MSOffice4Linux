#pragma once
// D11 guest threading, synchronization, TSD, Blocks dispatch queues and
// semaphores.  Only wrapper entry points are declared here; host <pthread.h>
// is intentionally NOT included so Darwin opaque layouts never collide with
// Linux pthread types in translation units that include this header.
#include <cstddef>
#include <cstdint>

namespace guest_threading {

// Thread lifecycle (Darwin pthread_t is an 8-byte opaque pointer; we return
// GuestThread* addresses as guest pthread_t values).
int wrap_pthread_create(void **out_tid, const void *attr,
                        void *(*start_routine)(void *), void *arg);
int wrap_pthread_join(void *tid, void **value);
int wrap_pthread_detach(void *tid);
[[noreturn]] void wrap_pthread_exit(void *value);
void *wrap_pthread_self();
int wrap_pthread_equal(void *a, void *b);
int wrap_pthread_main_np();
int wrap_pthread_is_threaded_np();

// Thread attributes (detachstate, stacksize).
int wrap_pthread_attr_init(void *attr);
int wrap_pthread_attr_destroy(void *attr);
int wrap_pthread_attr_setdetachstate(void *attr, int state);
int wrap_pthread_attr_getdetachstate(const void *attr, int *state);
int wrap_pthread_attr_setstacksize(void *attr, size_t stacksize);
int wrap_pthread_attr_getstacksize(const void *attr, size_t *stacksize);

// Mutex attributes (type: PTHREAD_MUTEX_NORMAL/ERRORCHECK/RECURSIVE).
int wrap_pthread_mutexattr_init(void *attr);
int wrap_pthread_mutexattr_destroy(void *attr);
int wrap_pthread_mutexattr_settype(void *attr, int type);
int wrap_pthread_mutexattr_gettype(const void *attr, int *type);

// Condition variable attributes (clock: Darwin CLOCK_REALTIME=0, CLOCK_MONOTONIC=6).
int wrap_pthread_condattr_init(void *attr);
int wrap_pthread_condattr_destroy(void *attr);
int wrap_pthread_condattr_setclock(void *attr, int clock_id);
int wrap_pthread_condattr_getclock(const void *attr, int *clock_id);

// Mutexes (side-table backed; never cast guest memory to host pthread_mutex_t).
int wrap_pthread_mutex_init(void *m, const void *attr);
int wrap_pthread_mutex_destroy(void *m);
int wrap_pthread_mutex_lock(void *m);
int wrap_pthread_mutex_trylock(void *m);
int wrap_pthread_mutex_unlock(void *m);

// Condition variables (host cond clock matches condattr clock; Darwin error codes).
int wrap_pthread_cond_init(void *c, const void *attr);
int wrap_pthread_cond_destroy(void *c);
int wrap_pthread_cond_wait(void *c, void *m);
int wrap_pthread_cond_timedwait(void *c, void *m, const void *abstime);
int wrap_pthread_cond_signal(void *c);
int wrap_pthread_cond_broadcast(void *c);

// One-time initialization (side-table state machine, no lock during init_routine).
int wrap_pthread_once(void *once_control, void (*init_routine)(void));

// Read-write locks (side-table backed; static PTHREAD_RWLOCK_INITIALIZER supported).
int wrap_pthread_rwlock_init(void *rw, const void *attr);
int wrap_pthread_rwlock_destroy(void *rw);
int wrap_pthread_rwlock_rdlock(void *rw);
int wrap_pthread_rwlock_wrlock(void *rw);
int wrap_pthread_rwlock_tryrdlock(void *rw);
int wrap_pthread_rwlock_trywrlock(void *rw);
int wrap_pthread_rwlock_unlock(void *rw);

// Thread-specific data (Darwin pthread_key_t is uint64_t; host keys wrapped and
// validated so unknown/stale keys never touch host pthread_getspecific).
int wrap_pthread_key_create(uint64_t *key, void (*destructor)(void *));
int wrap_pthread_key_delete(uint64_t key);
void *wrap_pthread_getspecific(uint64_t key);
int wrap_pthread_setspecific(uint64_t key, const void *value);

// Per-thread C++ destructors: _tlv_atexit takes (fn, obj), __cxa_thread_atexit
// takes (fn, obj, dso); both run LIFO once per thread at thread exit.
int wrap_cxa_thread_atexit(void (*fn)(void *), void *obj, void *dso);
void wrap_tlv_atexit(void (*fn)(void *), void *obj);

// Minimal dispatch queues and semaphores.  Blocks are passed as opaque pointers
// in the declaration so including this header never requires -fblocks.
void *wrap_dispatch_queue_create(const char *label, void *attr);
void *wrap_dispatch_get_global_queue(long priority, unsigned long flags);
void *wrap_dispatch_get_main_queue();
void wrap_dispatch_async(void *queue, void *block);
void wrap_dispatch_sync(void *queue, void *block);
void wrap_dispatch_async_f(void *queue, void *context, void (*work)(void *));
void wrap_dispatch_sync_f(void *queue, void *context, void (*work)(void *));
void wrap_dispatch_suspend(void *queue);
void wrap_dispatch_resume(void *queue);
void wrap_dispatch_retain(void *object);
void wrap_dispatch_release(void *object);
[[noreturn]] void wrap_dispatch_main();

void *wrap_dispatch_semaphore_create(intptr_t value);
intptr_t wrap_dispatch_semaphore_wait(void *sem, uint64_t timeout);
intptr_t wrap_dispatch_semaphore_signal(void *sem);
void wrap_dispatch_semaphore_release(void *sem);

// Diagnostic for host tests: number of live heap GuestThread objects created by
// wrap_pthread_create (0 once all joinable threads are joined and all detached
// threads have fully exited).  Not bound to any guest Mach-O symbol.
int wrap_guest_thread_live_count();

} // namespace guest_threading
