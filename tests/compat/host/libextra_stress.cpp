// Host multi-thread stress test for libsystem_extra atomics, spinlock and LIFO queue.
#include "libsystem_extra.h"
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>
#include <cassert>

struct Item {
    void *next;
    int id;
};

int main() {
    using namespace guest_libextra;
    // 8 threads x 20000 increments on 32-bit and 64-bit atomics
    volatile int32_t c32 = 0;
    volatile int64_t c64 = 0;
    {
        std::vector<std::thread> ts;
        for (int t = 0; t < 8; ++t)
            ts.emplace_back([&] {
                for (int i = 0; i < 20000; ++i) {
                    atomic_add32(1, &c32);
                    atomic_add64b(1, &c64);
                }
            });
        for (auto &t : ts) t.join();
    }
    if (c32 != 160000 || c64 != 160000) { std::printf("counter mismatch\n"); return 1; }

    // Spinlock mutual exclusion stress
    volatile int32_t lock = 0;
    long non_atomic_counter = 0;
    {
        std::vector<std::thread> ts;
        for (int t = 0; t < 8; ++t)
            ts.emplace_back([&] {
                for (int i = 0; i < 20000; ++i) {
                    spin_lock(&lock);
                    ++non_atomic_counter;
                    spin_unlock(&lock);
                }
            });
        for (auto &t : ts) t.join();
    }
    if (non_atomic_counter != 160000) { std::printf("spinlock counter mismatch %ld\n", non_atomic_counter); return 2; }

    // Multi-producer multi-consumer LIFO stress with CAS retirement
    OsQueueHead head{nullptr, 0};
    const int N = 4, PER = 5000, TOTAL = N * PER;
    std::vector<Item> items(TOTAL);
    for (int i = 0; i < TOTAL; ++i) { items[i].next = nullptr; items[i].id = i; }
    std::atomic<int> produced{0}, consumed{0}, sum{0};
    {
        std::vector<std::thread> ts;
        for (int t = 0; t < 4; ++t) {
            ts.emplace_back([&, t] {
                for (int i = 0; i < PER; ++i) {
                    int idx = t * PER + i;
                    atomic_enqueue(&head, &items[idx], offsetof(Item, next));
                    produced.fetch_add(1, std::memory_order_release);
                }
            });
        }
        for (int t = 0; t < 4; ++t) {
            ts.emplace_back([&] {
                while (consumed.load(std::memory_order_acquire) < TOTAL) {
                    Item *it = static_cast<Item *>(atomic_dequeue(&head, offsetof(Item, next)));
                    if (it) {
                        consumed.fetch_add(1, std::memory_order_release);
                        sum.fetch_add(it->id, std::memory_order_relaxed);
                    } else {
                        sched_yield();
                    }
                }
            });
        }
        for (auto &t : ts) t.join();
    }
    if (produced != TOTAL || consumed != TOTAL || sum != (long long)TOTAL * (TOTAL - 1) / 2) {
        std::printf("queue mismatch p=%d c=%d sum=%d\n", produced.load(), consumed.load(), sum.load());
        return 3;
    }
    std::puts("LIBEXTRA_STRESS_OK");
    return 0;
}
