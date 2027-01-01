#pragma once
// Minimal Darwin dispatch declarations for D11 guest tests.
// Types/constants checked against SDK dispatch/queue.h, time.h, semaphore.h.
// Guests including this header compile with clang -fblocks.
#include <stdint.h>

typedef void (^dispatch_block_t)(void);
typedef uint64_t dispatch_time_t;

#define DISPATCH_TIME_NOW 0ull
#define DISPATCH_TIME_FOREVER (~0ull)
#define DISPATCH_QUEUE_SERIAL ((void *)0)

#ifdef __cplusplus
extern "C" {
#endif

void *dispatch_queue_create(const char *label, void *attr);
void *dispatch_get_global_queue(long priority, unsigned long flags);
void *dispatch_get_main_queue(void);

void dispatch_async(void *queue, dispatch_block_t block);
void dispatch_sync(void *queue, dispatch_block_t block);
void dispatch_async_f(void *queue, void *context, void (*work)(void *));
void dispatch_sync_f(void *queue, void *context, void (*work)(void *));

void dispatch_suspend(void *queue);
void dispatch_resume(void *queue);
void dispatch_retain(void *object);
void dispatch_release(void *object);
void dispatch_main(void) __attribute__((noreturn));

void *dispatch_semaphore_create(intptr_t value);
intptr_t dispatch_semaphore_wait(void *sem, dispatch_time_t timeout);
intptr_t dispatch_semaphore_signal(void *sem);
void dispatch_semaphore_release(void *sem);

#ifdef __cplusplus
}
#endif
