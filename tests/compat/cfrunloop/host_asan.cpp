// Host ASan/UBSan/LSan stress driver for cf_runloop_min.cpp with real CF sources.
// Uses mutex/CV barriers and bounded monotonic deadlines, never fixed sleeps.
#include "cf_runloop_min.h"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace {

std::atomic<long> retain_calls{0};
std::atomic<long> release_calls{0};
std::atomic<long> timer_cb_calls{0};
std::atomic<long> source_cb_calls{0};
std::atomic<long> notif_cb_calls{0};
std::atomic<int> cb_errors{0};

double mono_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

// Context retain allocates a fresh heap copy of int info; release frees it.
// LSan directly verifies every retained context reference is freed exactly once.
const void *counting_retain(const void *info) {
    retain_calls.fetch_add(1, std::memory_order_relaxed);
    int *p = static_cast<int *>(malloc(sizeof(int)));
    *p = info ? *(const int *)info : 7;
    return p;
}

void counting_release(const void *info) {
    release_calls.fetch_add(1, std::memory_order_relaxed);
    if (!info || *(const int *)info <= 0) {
        cb_errors.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    free(const_cast<void *>(info));
}

void stress_timer_cb(CFRunLoopTimerRef timer, void *info) {
    (void)timer;
    if (!info || *(int *)info <= 0)
        cb_errors.fetch_add(1, std::memory_order_relaxed);
    timer_cb_calls.fetch_add(1, std::memory_order_relaxed);
}

void stress_source_perform(void *info) {
    if (!info || *(int *)info <= 0)
        cb_errors.fetch_add(1, std::memory_order_relaxed);
    source_cb_calls.fetch_add(1, std::memory_order_relaxed);
}

void stress_notif_cb(CFNotificationCenterRef center, void *observer, CFNotificationName name,
                     const void *object, CFDictionaryRef userInfo) {
    (void)observer; (void)object; (void)userInfo;
    if (center != CFNotificationCenterGetLocalCenter() || name == NULL)
        cb_errors.fetch_add(1, std::memory_order_relaxed);
    notif_cb_calls.fetch_add(1, std::memory_order_relaxed);
}

void never_timer_cb(CFRunLoopTimerRef timer, void *info) {
    (void)timer; (void)info;
    cb_errors.fetch_add(1, std::memory_order_relaxed); // loop never run -> must not fire
}

int nc_tokens[64];
CFStringRef stress_mode = NULL;
CFStringRef notif_name = NULL;

struct SharedLoops {
    std::mutex mu;
    std::condition_variable cv;
    std::vector<CFRunLoopRef> loops;
    bool ready = false;
};

void producer_main(SharedLoops *sl, int idx, std::atomic<int> *active_producers, double deadline) {
    {
        std::unique_lock<std::mutex> lk(sl->mu);
        sl->cv.wait(lk, [&]() { return sl->ready; });
    }
    int base_info = 10 + idx;
    for (int it = 0; it < 200 && mono_now() < deadline; ++it) {
        CFRunLoopRef target;
        {
            std::lock_guard<std::mutex> lk(sl->mu);
            target = sl->loops[(it + idx) % sl->loops.size()];
        }

        CFRunLoopTimerContext tctx;
        memset(&tctx, 0, sizeof(tctx));
        tctx.info = &base_info;
        tctx.retain = counting_retain;
        tctx.release = counting_release;
        CFRunLoopTimerRef t = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.0005,
                                                  (it % 3 == 0) ? 0.001 : 0.0, 0, it % 5,
                                                  stress_timer_cb, &tctx);
        if (t) {
            CFRunLoopAddTimer(target, t, stress_mode);
            if (it % 4 == 0) {
                CFRunLoopTimerInvalidate(t);
            } else if (it % 4 == 1) {
                CFRunLoopRemoveTimer(target, t, stress_mode);
                CFRunLoopTimerInvalidate(t);
            }
            CFRelease(t);
        }

        CFRunLoopSourceContext sctx;
        memset(&sctx, 0, sizeof(sctx));
        sctx.info = &base_info;
        sctx.retain = counting_retain;
        sctx.release = counting_release;
        sctx.perform = stress_source_perform;
        CFRunLoopSourceRef s = CFRunLoopSourceCreate(NULL, it % 4, &sctx);
        if (s) {
            CFRunLoopAddSource(target, s, stress_mode);
            CFRunLoopSourceSignal(s);
            if (it % 3 == 0)
                CFRunLoopSourceInvalidate(s);
            else if (it % 3 == 1)
                CFRunLoopRemoveSource(target, s, stress_mode);
            CFRelease(s);
        }

        CFRunLoopPerformBlock(target, stress_mode, (void *)^(void){});

        if (it % 5 == 0) {
            int ti = (it + idx) & 63;
            CFNotificationCenterRef ncx = CFNotificationCenterGetLocalCenter();
            CFNotificationCenterAddObserver(ncx, &nc_tokens[ti], stress_notif_cb, notif_name, NULL,
                                            CFNotificationSuspensionBehaviorDeliverImmediately);
            CFNotificationCenterPostNotification(ncx, notif_name, NULL, NULL, 0);
            if (it % 10 == 0)
                CFNotificationCenterRemoveEveryObserver(ncx, &nc_tokens[ti]);
        }
    }
    active_producers->fetch_sub(1, std::memory_order_acq_rel);
}

// Dedicated notification stress: Add/Remove/RemoveEvery/Post across 4 threads.
void notif_thread_main(int tid_idx, CFNotificationCenterRef ncx) {
    for (int it = 0; it < 400; ++it) {
        int token_idx = (tid_idx * 16 + (it % 16)) & 63;
        void *tok = &nc_tokens[token_idx];
        if (it % 4 == 0) {
            CFNotificationCenterAddObserver(ncx, tok, stress_notif_cb,
                                            (it % 8 == 0) ? notif_name : NULL, NULL,
                                            CFNotificationSuspensionBehaviorDeliverImmediately);
        } else if (it % 4 == 1) {
            CFNotificationCenterPostNotification(ncx, notif_name, (const void *)tok, NULL, 1);
        } else if (it % 4 == 2) {
            CFNotificationCenterRemoveObserver(ncx, tok, notif_name, NULL);
        } else {
            CFNotificationCenterRemoveEveryObserver(ncx, tok);
        }
    }
}

} // namespace

int main(void) {
    stress_mode = CFStringCreateWithCString(NULL, "host.cfrl.stress", kCFStringEncodingUTF8);
    notif_name = CFStringCreateWithCString(NULL, "host.nc.stress", kCFStringEncodingUTF8);
    if (!stress_mode || !notif_name)
        return 2;

    CFNotificationCenterRef ncx = CFNotificationCenterGetLocalCenter();
    if (!ncx || ncx != CFNotificationCenterGetLocalCenter())
        return 3;

    // 1. Concurrent cross-thread Timer/Source/Block stress on 4 live worker loops.
    {
        SharedLoops sl;
        std::atomic<int> active_producers{4};
        double deadline = mono_now() + 8.0;
        std::vector<std::thread> workers, producers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back([&sl, &active_producers, deadline]() {
                CFRunLoopRef rl = CFRunLoopGetCurrent();
                {
                    std::lock_guard<std::mutex> lk(sl.mu);
                    sl.loops.push_back(rl);
                }
                sl.cv.notify_all();
                while (active_producers.load(std::memory_order_acquire) > 0 && mono_now() < deadline) {
                    CFRunLoopRunInMode(stress_mode, 0.003, false);
                }
                // Drain immediately ready items once, then thread exit cleans loop via TLS.
                CFRunLoopRunInMode(stress_mode, 0.0, false);
            });
        }
        // Barrier: wait until all 4 worker loops are registered.
        {
            std::unique_lock<std::mutex> lk(sl.mu);
            sl.cv.wait(lk, [&]() { return sl.loops.size() == 4; });
            sl.ready = true;
        }
        sl.cv.notify_all();
        for (int i = 0; i < 4; ++i)
            producers.emplace_back(&producer_main, &sl, i, &active_producers, deadline);
        for (auto &p : producers)
            p.join();
        for (auto &w : workers)
            w.join(); // worker TLS destructors run before join returns -> loops finalized
    }

    // 2. Concurrent local NotificationCenter stress, then full removal -> 0 callbacks.
    {
        std::vector<std::thread> nt;
        for (int i = 0; i < 4; ++i)
            nt.emplace_back(&notif_thread_main, i, ncx);
        for (auto &t : nt)
            t.join();
    }
    for (int i = 0; i < 64; ++i)
        CFNotificationCenterRemoveEveryObserver(ncx, &nc_tokens[i]);
    long nc_before = notif_cb_calls.load();
    CFNotificationCenterPostNotification(ncx, notif_name, NULL, NULL, 1);
    long nc_after = notif_cb_calls.load();
    if (nc_before != nc_after) {
        fprintf(stderr, "notification callbacks after RemoveEveryObserver: %ld\n", nc_after - nc_before);
        return 10;
    }

    // 3. Leftover timers/sources/observers/blocks on an un-run thread loop freed by TLS release.
    {
        std::thread t([]() {
            CFRunLoopRef rl = CFRunLoopGetCurrent();
            int info_val = 55;
            CFRunLoopTimerContext tctx;
            memset(&tctx, 0, sizeof(tctx));
            tctx.info = &info_val;
            tctx.retain = counting_retain;
            tctx.release = counting_release;
            CFRunLoopTimerRef tm = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 10.0, 1.0, 0, 0,
                                                       never_timer_cb, &tctx);
            if (tm) {
                CFRunLoopAddTimer(rl, tm, kCFRunLoopDefaultMode);
                CFRelease(tm); // only loop owns it now -> freed in finalize_rl chain
            }
            CFRunLoopTimerRef bt = CFRunLoopTimerCreateWithHandler(NULL, CFAbsoluteTimeGetCurrent() + 10.0, 0, 0, 0,
                                                                  ^(CFRunLoopTimerRef x){ (void)x; });
            if (bt) {
                CFRunLoopAddTimer(rl, bt, kCFRunLoopDefaultMode);
                CFRelease(bt);
            }
            CFRunLoopSourceContext sctx;
            memset(&sctx, 0, sizeof(sctx));
            sctx.info = &info_val;
            sctx.retain = counting_retain;
            sctx.release = counting_release;
            CFRunLoopSourceRef s = CFRunLoopSourceCreate(NULL, 0, &sctx);
            if (s) {
                CFRunLoopAddSource(rl, s, kCFRunLoopDefaultMode);
                CFRelease(s);
            }
            CFRunLoopObserverRef ob = CFRunLoopObserverCreateWithHandler(NULL, kCFRunLoopEntry, 1, 0,
                ^(CFRunLoopObserverRef o, CFRunLoopActivity a){ (void)o; (void)a; });
            if (ob) {
                CFRunLoopAddObserver(rl, ob, kCFRunLoopDefaultMode);
                CFRelease(ob);
            }
            for (int i = 0; i < 10; ++i)
                CFRunLoopPerformBlock(rl, kCFRunLoopDefaultMode, (void *)^(void){});
            // Do NOT run loop; return so thread-exit TSD destructor releases rl.
        });
        t.join();
    }

    // Also exercise main-thread timer/source cleanup explicitly.
    {
        int info_val = 99;
        CFRunLoopTimerContext tctx;
        memset(&tctx, 0, sizeof(tctx));
        tctx.info = &info_val;
        tctx.retain = counting_retain;
        tctx.release = counting_release;
        CFRunLoopTimerRef tm = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 5.0, 0, 0, 0,
                                                   never_timer_cb, &tctx);
        CFRunLoopAddTimer(CFRunLoopGetMain(), tm, kCFRunLoopDefaultMode);
        CFRunLoopTimerSetNextFireDate(tm, CFAbsoluteTimeGetCurrent() + 2.0);
        CFRunLoopTimerInvalidate(tm);
        CFRelease(tm);
    }

    long r = retain_calls.load();
    long rel = release_calls.load();
    int errs = cb_errors.load();
    printf("HOST_STATS retain=%ld release=%ld timer_cb=%ld source_cb=%ld notif_cb=%ld errors=%d\n",
           r, rel, timer_cb_calls.load(), source_cb_calls.load(), notif_cb_calls.load(), errs);
    if (r != rel || r < 100 || errs != 0) {
        fprintf(stderr, "retain/release imbalance or callback errors\n");
        return 11;
    }

    CFRelease(stress_mode);
    CFRelease(notif_name);
    printf("HOST_CFRUNLOOP_SAN_OK\n");
    return 0;
}
