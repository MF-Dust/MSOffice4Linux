#include "tls.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {

constexpr uint32_t kSectionLocalRegular = 0x11;
constexpr uint32_t kSectionLocalZerofill = 0x12;
constexpr uint32_t kSectionLocalVariables = 0x13;
constexpr uint32_t kSectionLocalVariablePointers = 0x14;
constexpr uint32_t kSectionLocalInitFuncPtrs = 0x15;
constexpr size_t kDescriptorStride = 24;

struct ImageRuntime {
    const uint8_t *template_src = nullptr;
    uint64_t template_size = 0;
    size_t align_bytes = 16;
};

struct RangeInfo {
    uintptr_t start = 0;
    uintptr_t end = 0; // exclusive byte end (start + N * 24)
    uint32_t image_slot = 0;
};

struct Snapshot {
    std::vector<ImageRuntime> images; // index == global image slot (key in descriptor)
    std::vector<RangeInfo> ranges;    // sorted by start, non-overlapping
};

struct ThreadState {
    std::vector<void *> blocks; // indexed by image slot; nullptr until first touch
};

std::mutex g_mutex;
std::atomic<const Snapshot *> g_snapshot{nullptr};
std::vector<Snapshot *> g_owned_snapshots; // protected by g_mutex; freed at process exit

std::atomic<uint64_t> g_total_allocs{0};
std::atomic<uint64_t> g_total_frees{0};
std::atomic<int> g_fail_alloc{0};

pthread_key_t g_pthread_key = 0;
pthread_once_t g_key_once = PTHREAD_ONCE_INIT;
bool g_key_created = false; // guarded by g_mutex where mutated after once

__thread ThreadState *t_state = nullptr;

[[noreturn]] void fatal_exit(const char *msg) {
    size_t len = std::strlen(msg);
    ssize_t ignored = write(STDERR_FILENO, msg, len);
    (void)ignored;
    _exit(126);
}

void free_thread_blocks(ThreadState *st, bool count_frees) {
    if (!st)
        return;
    uint64_t freed = 0;
    for (void *p : st->blocks) {
        if (p) {
            free(p);
            ++freed;
        }
    }
    if (count_frees && freed)
        g_total_frees.fetch_add(freed, std::memory_order_relaxed);
    delete st;
}

void thread_destructor(void *arg) {
    ThreadState *st = static_cast<ThreadState *>(arg);
    free_thread_blocks(st, true);
    t_state = nullptr;
    pthread_setspecific(g_pthread_key, nullptr);
}

void init_pthread_key() {
    if (pthread_key_create(&g_pthread_key, thread_destructor) != 0) {
        fatal_exit("guest-tls: pthread_key_create failed\n");
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_key_created = true;
}

struct SnapshotOwner {
    ~SnapshotOwner() {
        for (Snapshot *s : g_owned_snapshots)
            delete s;
        g_owned_snapshots.clear();
    }
};
SnapshotOwner g_snapshot_owner;

const RangeInfo *find_range(const Snapshot *snap, uintptr_t d) {
    if (!snap || d == 0)
        return nullptr;
    size_t lo = 0, hi = snap->ranges.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (snap->ranges[mid].start <= d)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == 0)
        return nullptr;
    const RangeInfo &r = snap->ranges[lo - 1];
    if (d >= r.start && d < r.end)
        return &r;
    return nullptr;
}

bool ranges_overlap(uintptr_t a_start, uintptr_t a_end, uintptr_t b_start, uintptr_t b_end) {
    return a_start < b_end && b_start < a_end;
}

void write_descriptor(void *desc, uint64_t image_slot) {
    uintptr_t thunk = reinterpret_cast<uintptr_t>(&guest_tls::guest_tlv_thunk);
    std::memcpy(desc, &thunk, sizeof(thunk));
    uint64_t key = image_slot;
    std::memcpy(static_cast<uint8_t *>(desc) + 8, &key, sizeof(key));
}

ThreadState *resolve_slow_path(const Snapshot *snap, uint32_t slot) {
    if (!snap || slot >= snap->images.size())
        fatal_exit("guest-tls: invalid TLS image slot\n");

    pthread_once(&g_key_once, init_pthread_key);
    ThreadState *st = t_state;
    if (!st) {
        st = new (std::nothrow) ThreadState();
        if (!st)
            fatal_exit("guest-tls: thread state allocation failed\n");
        try {
            st->blocks.assign(snap->images.size(), nullptr);
        } catch (...) {
            delete st;
            fatal_exit("guest-tls: thread state allocation failed\n");
        }
        t_state = st;
        if (pthread_setspecific(g_pthread_key, st) != 0) {
            t_state = nullptr;
            free_thread_blocks(st, false);
            fatal_exit("guest-tls: pthread_setspecific failed\n");
        }
    } else if (st->blocks.size() < snap->images.size()) {
        try {
            st->blocks.resize(snap->images.size(), nullptr);
        } catch (...) {
            fatal_exit("guest-tls: thread state allocation failed\n");
        }
    }
    return st;
}

} // namespace

// C resolver entry called by the guest_tlv_thunk assembly trampoline.
extern "C" void *macho_guest_tlv_resolve(void *descriptor) {
    return guest_tls::resolve_address(descriptor);
}

namespace guest_tls {

bool prepare_images(const std::vector<ImageTlsSpec> &images, std::string &error_message) {
    struct PendingImage {
        ImageRuntime runtime;
        std::vector<RangeInfo> ranges; // image_slot patched at commit
        std::vector<uint8_t *> descriptors;
    };
    std::vector<PendingImage> pending;
    std::vector<std::pair<uintptr_t, uintptr_t>> batch_ranges;

    // Phase 1: validate everything and collect planned changes without writing memory.
    for (size_t idx = 0; idx < images.size(); ++idx) {
        const ImageTlsSpec &spec = images[idx];
        size_t max_align = 16;

        for (const auto &sec : spec.sections) {
            uint32_t type = sec.type;
            if (type == kSectionLocalInitFuncPtrs) {
                error_message = "thread-local initializer callbacks are unsupported";
                return false;
            }
            if (type < kSectionLocalRegular || type > kSectionLocalVariablePointers)
                continue; // not a TLS section type we own

            if (sec.align > 16) {
                error_message = "invalid TLS section alignment exponent";
                return false;
            }
            if (sec.size > UINT64_MAX - sec.addr) {
                error_message = "TLS section address + size overflow";
                return false;
            }
            if (sec.addr < sec.seg_vmaddr) {
                error_message = "TLS section address below segment vmaddr";
                return false;
            }
            uint64_t delta = sec.addr - sec.seg_vmaddr;
            if (delta > sec.seg_vmsize || sec.size > sec.seg_vmsize - delta) {
                error_message = "TLS section outside segment vm range";
                return false;
            }
            uint64_t align_bytes = 1ULL << sec.align;
            if ((type == kSectionLocalRegular || type == kSectionLocalZerofill) &&
                sec.addr % align_bytes != 0) {
                error_message = "misaligned TLS section address for align exponent";
                return false;
            }
            if (sec.addr < spec.preferred_base) {
                error_message = "TLS section address below image preferred base";
                return false;
            }

            switch (type) {
            case kSectionLocalRegular:
                if (sec.size == 0 || delta > sec.seg_filesize || sec.size > sec.seg_filesize - delta ||
                    !(sec.initprot & PROT_READ) || (sec.initprot & PROT_EXEC)) {
                    error_message = "invalid TLS regular data section";
                    return false;
                }
                break;
            case kSectionLocalZerofill:
                if (sec.size == 0 || (sec.initprot & PROT_EXEC)) {
                    error_message = "invalid TLS zerofill section";
                    return false;
                }
                break;
            case kSectionLocalVariables:
                if (sec.size == 0 || sec.size % kDescriptorStride != 0 || sec.addr % 8 != 0 ||
                    delta > sec.seg_filesize || sec.size > sec.seg_filesize - delta ||
                    !(sec.initprot & PROT_WRITE)) {
                    error_message = "invalid TLS variables descriptor section";
                    return false;
                }
                break;
            case kSectionLocalVariablePointers:
                if (sec.size % 8 != 0 || delta > sec.seg_filesize ||
                    sec.size > sec.seg_filesize - delta || !(sec.initprot & PROT_READ)) {
                    error_message = "invalid TLS variable pointers section";
                    return false;
                }
                break;
            default:
                break;
            }

        }

        bool has_template = false;
        uint64_t t_lo = 0, t_hi = 0;
        for (const auto &sec : spec.sections) {
            if (sec.type != kSectionLocalRegular && sec.type != kSectionLocalZerofill)
                continue;
            if (!has_template || sec.addr < t_lo)
                t_lo = sec.addr;
            if (!has_template || sec.addr + sec.size > t_hi)
                t_hi = sec.addr + sec.size;
            has_template = true;
            size_t ab = static_cast<size_t>(1ULL << sec.align);
            if (ab > max_align)
                max_align = ab;
        }
        uint64_t template_size = has_template ? (t_hi - t_lo) : 0;

        PendingImage pim;
        pim.runtime.template_size = template_size;
        pim.runtime.align_bytes = max_align;

        // Collect descriptors and check disk offsets against this image's template.
        for (const auto &sec : spec.sections) {
            if (sec.type != kSectionLocalVariables)
                continue;
            uint64_t count = sec.size / kDescriptorStride;
            uint64_t offset_in_image = sec.addr - spec.preferred_base;
            if (!spec.image_base_mem || offset_in_image > UINT64_MAX - reinterpret_cast<uintptr_t>(spec.image_base_mem)) {
                error_message = "invalid TLS image base memory";
                return false;
            }
            uint8_t *sec_runtime = spec.image_base_mem + offset_in_image;
            uintptr_t range_start = reinterpret_cast<uintptr_t>(sec_runtime);
            if (sec.size > UINT64_MAX - range_start) {
                error_message = "TLS descriptor range overflow";
                return false;
            }
            RangeInfo ri;
            ri.start = range_start;
            ri.end = range_start + sec.size;
            pim.ranges.push_back(ri);

            for (uint64_t i = 0; i < count; ++i) {
                uint8_t *desc = sec_runtime + i * kDescriptorStride;
                uint64_t disk_offset = 0;
                std::memcpy(&disk_offset, desc + 16, sizeof(disk_offset));
                if (template_size == 0 || disk_offset >= template_size) {
                    error_message = "TLS descriptor offset outside template";
                    return false;
                }
                pim.descriptors.push_back(desc);
            }
        }

        if (template_size > 0) {
            if (!spec.image_base_mem) {
                error_message = "invalid TLS image base memory";
                return false;
            }
            pim.runtime.template_src = spec.image_base_mem + (t_lo - spec.preferred_base);
        }

        pending.push_back(std::move(pim));
    }

    // Check batch-internal and existing-registry descriptor duplicates.
    const Snapshot *cur = g_snapshot.load(std::memory_order_acquire);
    for (const auto &pim : pending) {
        for (const auto &r : pim.ranges) {
            for (const auto &br : batch_ranges) {
                if (ranges_overlap(r.start, r.end, br.first, br.second)) {
                    error_message = "duplicate TLS descriptor";
                    return false;
                }
            }
            if (cur) {
                for (const auto &er : cur->ranges) {
                    if (ranges_overlap(r.start, r.end, er.start, er.end)) {
                        error_message = "duplicate TLS descriptor";
                        return false;
                    }
                }
            }
            batch_ranges.emplace_back(r.start, r.end);
        }
    }

    // Phase 2: commit under mutex. Only now write descriptors and publish snapshot.
    std::lock_guard<std::mutex> lock(g_mutex);
    const Snapshot *committed = g_snapshot.load(std::memory_order_acquire);
    for (const auto &pim : pending) {
        for (const auto &r : pim.ranges) {
            if (committed) {
                for (const auto &er : committed->ranges) {
                    if (ranges_overlap(r.start, r.end, er.start, er.end)) {
                        error_message = "duplicate TLS descriptor";
                        return false;
                    }
                }
            }
        }
    }

    Snapshot *next = new (std::nothrow) Snapshot();
    if (!next) {
        error_message = "TLS registry allocation failed";
        return false;
    }
    if (committed) {
        next->images = committed->images;
        next->ranges = committed->ranges;
    }
    for (const auto &pim : pending) {
        uint32_t slot = static_cast<uint32_t>(next->images.size());
        next->images.push_back(pim.runtime);
        for (auto r : pim.ranges) {
            r.image_slot = slot;
            next->ranges.push_back(r);
        }
    }
    std::sort(next->ranges.begin(), next->ranges.end(),
              [](const RangeInfo &a, const RangeInfo &b) { return a.start < b.start; });

    try {
        g_owned_snapshots.push_back(next);
    } catch (...) {
        delete next;
        error_message = "TLS registry allocation failed";
        return false;
    }

    // All validation passed; install thunk + key into descriptors (offset preserved).
    for (size_t pi = 0; pi < pending.size(); ++pi) {
        uint32_t slot = static_cast<uint32_t>(committed ? committed->images.size() : 0) +
                        static_cast<uint32_t>(pi);
        for (uint8_t *desc : pending[pi].descriptors)
            write_descriptor(desc, slot);
    }

    g_snapshot.store(next, std::memory_order_release);
    error_message.clear();
    return true;
}

void reset() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (t_state) {
        free_thread_blocks(t_state, false);
        t_state = nullptr;
        if (g_key_created)
            pthread_setspecific(g_pthread_key, nullptr);
    }
    // Old snapshots remain owned by g_snapshot_owner and are freed at process exit,
    // so a reader that already loaded an old pointer never sees freed memory.
    g_snapshot.store(nullptr, std::memory_order_release);
    g_total_allocs.store(0, std::memory_order_relaxed);
    g_total_frees.store(0, std::memory_order_relaxed);
}

void *resolve_address(void *descriptor) {
    uintptr_t d = reinterpret_cast<uintptr_t>(descriptor);
    const Snapshot *snap = g_snapshot.load(std::memory_order_acquire);
    const RangeInfo *r = find_range(snap, d);
    if (!r || (d - r->start) % kDescriptorStride != 0 || r->image_slot >= snap->images.size()) {
        fatal_exit("guest-tls: unknown or misaligned TLS descriptor\n");
    }

    uint64_t offset = 0;
    std::memcpy(&offset, reinterpret_cast<const uint8_t *>(d) + 16, sizeof(offset));
    const ImageRuntime &img = snap->images[r->image_slot];
    if (offset >= img.template_size) {
        fatal_exit("guest-tls: TLS descriptor offset outside template\n");
    }

    ThreadState *st = t_state;
    void *block = (st && r->image_slot < st->blocks.size()) ? st->blocks[r->image_slot] : nullptr;
    if (!block) {
        st = resolve_slow_path(snap, r->image_slot);
        if (r->image_slot >= st->blocks.size())
            fatal_exit("guest-tls: TLS image slot out of range\n");
        void *mem = nullptr;
        if (g_fail_alloc.load(std::memory_order_relaxed)) {
            fatal_exit("guest-tls: TLS block allocation failed\n");
        }
        int rc = posix_memalign(&mem, img.align_bytes, img.template_size ? img.template_size : 1);
        if (rc != 0 || !mem) {
            fatal_exit("guest-tls: TLS block allocation failed\n");
        }
        std::memcpy(mem, img.template_src, img.template_size);
        st->blocks[r->image_slot] = mem;
        g_total_allocs.fetch_add(1, std::memory_order_relaxed);
        block = mem;
    }
    return static_cast<uint8_t *>(block) + offset;
}

Stats stats() {
    Stats s;
    s.total_thread_allocations = g_total_allocs.load(std::memory_order_relaxed);
    s.total_thread_frees = g_total_frees.load(std::memory_order_relaxed);
    const Snapshot *snap = g_snapshot.load(std::memory_order_acquire);
    if (snap) {
        s.image_count = snap->images.size();
        for (const auto &r : snap->ranges)
            s.descriptor_count += (r.end - r.start) / kDescriptorStride;
    }
    if (t_state) {
        uint64_t live = 0;
        for (void *p : t_state->blocks)
            if (p)
                ++live;
        s.live_blocks_current_thread = live;
    }
    return s;
}

} // namespace guest_tls

extern "C" void macho_tls_test_fail_alloc(int enable) {
    g_fail_alloc.store(enable ? 1 : 0, std::memory_order_relaxed);
}

namespace guest_tls {
// Assembly trampoline: preserve every register except %rax (including %rdi and
// %xmm0..%xmm7) and keep %rsp 16-byte aligned before the C call.
__asm__(
    ".text\n"
    ".globl guest_tlv_thunk\n"
    ".type guest_tlv_thunk, @function\n"
    ".p2align 4\n"
    "guest_tlv_thunk:\n"
    "pushq %rdi\n"
    "pushq %rsi\n"
    "pushq %rdx\n"
    "pushq %rcx\n"
    "pushq %r8\n"
    "pushq %r9\n"
    "pushq %r10\n"
    "pushq %r11\n"
    "subq $136, %rsp\n"
    "movdqu %xmm0, 0(%rsp)\n"
    "movdqu %xmm1, 16(%rsp)\n"
    "movdqu %xmm2, 32(%rsp)\n"
    "movdqu %xmm3, 48(%rsp)\n"
    "movdqu %xmm4, 64(%rsp)\n"
    "movdqu %xmm5, 80(%rsp)\n"
    "movdqu %xmm6, 96(%rsp)\n"
    "movdqu %xmm7, 112(%rsp)\n"
    "call macho_guest_tlv_resolve\n"
    "movdqu 0(%rsp), %xmm0\n"
    "movdqu 16(%rsp), %xmm1\n"
    "movdqu 32(%rsp), %xmm2\n"
    "movdqu 48(%rsp), %xmm3\n"
    "movdqu 64(%rsp), %xmm4\n"
    "movdqu 80(%rsp), %xmm5\n"
    "movdqu 96(%rsp), %xmm6\n"
    "movdqu 112(%rsp), %xmm7\n"
    "addq $136, %rsp\n"
    "popq %r11\n"
    "popq %r10\n"
    "popq %r9\n"
    "popq %r8\n"
    "popq %rcx\n"
    "popq %rdx\n"
    "popq %rsi\n"
    "popq %rdi\n"
    "ret\n"
    ".size guest_tlv_thunk, .-guest_tlv_thunk\n"
    ".text\n"
);

} // namespace guest_tls
