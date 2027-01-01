#include "cxx_abi.h"

#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

namespace guest_cxx {
namespace {

// Itanium / libc++abi guard layout (little-endian):
//   byte +0: guard/complete byte (checked inline by Clang and by fast paths)
//   byte +1: init byte (PENDING while an initializer is in progress)
// Reference: upstream/darling/src/external/libcxxabi/src/cxa_guard_impl.h
// lines 26-29 (layout), 177-180 (COMPLETE_BIT=1, PENDING_BIT=2).
constexpr unsigned char kGuardComplete = 0x01;
constexpr unsigned char kInitComplete = 0x01;
constexpr unsigned char kInitPending = 0x02;

std::mutex guard_mutex;
std::condition_variable guard_cv;
// Guard address -> token of the thread currently running its initializer.
// Presence in this map means pending. Never accessed without guard_mutex.
std::unordered_map<uintptr_t, uint64_t> guard_owners;
std::atomic<uint64_t> next_thread_token{0};

uint64_t current_thread_token() {
    // POD __thread storage: zero-initialized without dynamic TLS guards.
    static __thread uint64_t token = 0;
    if (token == 0)
        token = next_thread_token.fetch_add(1, std::memory_order_relaxed) + 1;
    return token;
}

[[noreturn]] void null_guard_failure(const char *what) {
    std::fprintf(stderr, "macho-run: %s called with null guard\n", what);
    std::fflush(stderr);
    std::abort();
}

[[noreturn]] void new_oom_failure() {
    std::fputs("macho-run: operator new allocation failed (exception path unsupported)\n", stderr);
    std::fflush(stderr);
    std::abort();
}

[[noreturn]] void new_alignment_failure() {
    std::fputs("macho-run: operator new invalid alignment (EINVAL)\n", stderr);
    std::fflush(stderr);
    std::abort();
}

void *alloc_heap(std::size_t size, bool nothrow_mode) {
    const std::size_t n = size == 0 ? 1 : size;
    void *p = std::malloc(n);
    if (p != nullptr)
        return p;
    errno = ENOMEM;
    if (nothrow_mode)
        return nullptr;
    new_oom_failure();
}

void *alloc_aligned_heap(std::size_t size, std::size_t alignment, bool nothrow_mode) {
    if (alignment < sizeof(void *))
        alignment = sizeof(void *);
    if ((alignment & (alignment - 1)) != 0) {
        errno = EINVAL;
        if (nothrow_mode)
            return nullptr;
        new_alignment_failure();
    }
    void *p = nullptr;
    const std::size_t n = size == 0 ? 1 : size;
    const int rc = ::posix_memalign(&p, alignment, n);
    if (rc != 0 || p == nullptr) {
        errno = rc != 0 ? rc : ENOMEM;
        if (nothrow_mode)
            return nullptr;
        new_oom_failure();
    }
    return p;
}

} // namespace

int wrap_cxa_guard_acquire(uint64_t *guard) {
    if (guard == nullptr)
        null_guard_failure("__cxa_guard_acquire");

    auto *bytes = reinterpret_cast<unsigned char *>(guard);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(guard);
    const bool aligned8 = (addr % alignof(uint64_t)) == 0;

    // Fast path: compiler inline check and our fast check both read byte +0.
    // __atomic on unsigned char has alignment 1, so byte ops are UB-free even
    // when addr % 8 != 0; unaligned guards simply skip the lock-free fast read.
    if (aligned8 && (__atomic_load_n(bytes, __ATOMIC_ACQUIRE) & kGuardComplete) != 0)
        return 0;

    std::unique_lock<std::mutex> lock(guard_mutex);
    const uint64_t self = current_thread_token();
    for (;;) {
        if ((__atomic_load_n(bytes, __ATOMIC_ACQUIRE) & kGuardComplete) != 0)
            return 0;
        auto it = guard_owners.find(addr);
        if (it == guard_owners.end())
            break;
        if (it->second == self) {
            std::fputs("macho-run: __cxa_guard_acquire detected recursive initialization\n", stderr);
            std::fflush(stderr);
            std::abort();
        }
        // Releases guard_mutex while sleeping; initializer runs with NO lock held.
        guard_cv.wait(lock);
    }

    guard_owners.emplace(addr, self);
    __atomic_store_n(bytes + 1, kInitPending, __ATOMIC_RELAXED);
    // lock released on return; caller runs guest initializer WITHOUT this mutex.
    return 1;
}

void wrap_cxa_guard_release(uint64_t *guard) {
    if (guard == nullptr)
        null_guard_failure("__cxa_guard_release");

    auto *bytes = reinterpret_cast<unsigned char *>(guard);
    {
        std::lock_guard<std::mutex> lock(guard_mutex);
        guard_owners.erase(reinterpret_cast<uintptr_t>(guard));
        __atomic_store_n(bytes + 1, kInitComplete, __ATOMIC_RELAXED);
        // Release ordering publishes all object writes to acquire readers of byte +0.
        __atomic_store_n(bytes, kGuardComplete, __ATOMIC_RELEASE);
    }
    guard_cv.notify_all();
}

void wrap_cxa_guard_abort(uint64_t *guard) {
    if (guard == nullptr)
        null_guard_failure("__cxa_guard_abort");

    auto *bytes = reinterpret_cast<unsigned char *>(guard);
    {
        std::lock_guard<std::mutex> lock(guard_mutex);
        guard_owners.erase(reinterpret_cast<uintptr_t>(guard));
        __atomic_store_n(bytes + 1, 0, __ATOMIC_RELAXED);
        __atomic_store_n(bytes, 0, __ATOMIC_RELAXED);
    }
    guard_cv.notify_all();
}

void *wrap_operator_new(std::size_t size) {
    return alloc_heap(size, false);
}

void *wrap_operator_new_nothrow(std::size_t size, void *) {
    return alloc_heap(size, true);
}

void *wrap_operator_new_aligned(std::size_t size, std::size_t alignment) {
    return alloc_aligned_heap(size, alignment, false);
}

void *wrap_operator_new_aligned_nothrow(std::size_t size, std::size_t alignment, void *) {
    return alloc_aligned_heap(size, alignment, true);
}

void wrap_operator_delete(void *ptr) {
    std::free(ptr);
}

void wrap_operator_delete_sized(void *ptr, std::size_t) {
    std::free(ptr);
}

void wrap_operator_delete_nothrow(void *ptr, void *) {
    std::free(ptr);
}

void wrap_operator_delete_aligned(void *ptr, std::size_t) {
    std::free(ptr);
}

void wrap_operator_delete_aligned_sized(void *ptr, std::size_t, std::size_t) {
    std::free(ptr);
}

void wrap_operator_delete_aligned_nothrow(void *ptr, std::size_t, void *) {
    std::free(ptr);
}

void wrap_cxa_pure_virtual() {
    std::fputs("macho-run: pure virtual method called\n", stderr);
    std::fflush(stderr);
    std::abort();
}

void wrap_cxa_deleted_virtual() {
    std::fputs("macho-run: deleted virtual method called\n", stderr);
    std::fflush(stderr);
    std::abort();
}

} // namespace guest_cxx
