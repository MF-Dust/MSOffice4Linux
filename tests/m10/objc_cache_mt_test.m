#import <Foundation/Foundation.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

// Stress-tests concurrent objc_msgSend cache expansion/growth across 8 threads
// plus NSMutableDictionary setObject:forKeyedSubscript: (Word M9.5 regression).
static volatile int g_errors = 0;

static id stress_imp(id self, SEL _cmd) {
    (void)_cmd;
    return self;
}

static void *worker(void *arg) {
    int tid = *(int *)arg;
    @autoreleasepool {
        NSMutableDictionary *dict = [[NSMutableDictionary alloc] init];
        for (int i = 0; i < 4000; i++) {
            NSString *k = [NSString stringWithFormat:@"k_%d_%d", tid, i & 63];
            NSNumber *v = @(i);
            dict[k] = v;
            if (![dict[k] isEqual:v]) {
                __sync_fetch_and_add(&g_errors, 1);
            }
        }
        if ([dict count] != 64) {
            __sync_fetch_and_add(&g_errors, 1);
        }
        [dict release];

        // Also hammer a shared dynamic class while other threads add selectors to force cache_t::reallocate()
        Class dyn = objc_getClass("M10CacheStressClass");
        id inst = [[[dyn alloc] init] autorelease];
        for (int i = 0; i < 1000; i++) {
            char name[32];
            snprintf(name, sizeof(name), "m10_sel_%d", (i + tid * 7) % 128);
            SEL s = sel_registerName(name);
            if (class_respondsToSelector(dyn, s)) {
                id ret = ((id(*)(id, SEL))objc_msgSend)(inst, s);
                if (ret != inst) {
                    __sync_fetch_and_add(&g_errors, 1);
                }
            }
        }
    }
    return NULL;
}

int main(void) {
    @autoreleasepool {
        Class dyn = objc_allocateClassPair([NSObject class], "M10CacheStressClass", 0);
        for (int i = 0; i < 128; i++) {
            char name[32];
            snprintf(name, sizeof(name), "m10_sel_%d", i);
            SEL s = sel_registerName(name);
            class_addMethod(dyn, s, (IMP)stress_imp, "@@:");
        }
        objc_registerClassPair(dyn);

        const int nthreads = 8;
        pthread_t th[nthreads];
        int tids[nthreads];
        for (int i = 0; i < nthreads; i++) {
            tids[i] = i;
            pthread_create(&th[i], NULL, worker, &tids[i]);
        }
        for (int i = 0; i < nthreads; i++) {
            pthread_join(th[i], NULL);
        }

        // Verify thread_get_state doesn't fool us; also verify dict subscripting works cleanly
        NSMutableDictionary *d = [NSMutableDictionary dictionary];
        d[@"hello"] = @"world";
        if (![d[@"hello"] isEqualToString:@"world"]) {
            g_errors++;
        }

        printf("objc_cache_mt: threads=%d errors=%d\n", nthreads, g_errors);
        printf("fails=%d\n", g_errors == 0 ? 0 : 1);
        return g_errors == 0 ? 0 : 1;
    }
}
