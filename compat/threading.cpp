// D11 guest pthread, synchronization, TSD, Blocks dispatch queues and
// semaphores for x86_64 Linux host running x86_64 Darwin guests.
//
// Key ABI facts verified against MacOSX.sdk headers:
//   - Darwin pthread_t is `struct _opaque_pthread_t *` (8 bytes).  We return
//     our own GuestThread* address as guest pthread_t (never a host pthread_t).
//   - Darwin pthread_mutex_t = { long __sig; char opaque[56]; } (64 bytes),
//     pthread_cond_t = { long __sig; char opaque[40]; } (48 bytes),
//     pthread_once_t = { long __sig; char opaque[8]; } (16 bytes),
//     pthread_rwlock_t = { long __sig; char opaque[192]; } (200 bytes).
//     Their layouts are NEVER used for host locks; every object is mapped from
//     its guest address to a host side-table slot.
//   - Darwin pthread_key_t is `unsigned long` (8 bytes); host glibc key is a
//     4-byte unsigned int widened into uint64_t after registry validation.
//   - Darwin pthread_* returns an errno value (not -1 + errno) and Darwin errno
//     numbers differ from Linux (EDEADLK 11 vs 35, EAGAIN 35 vs 11, ETIMEDOUT 60
//     vs 110, ENOTSUP 45 vs 95, EOVERFLOW 84 vs 75, ECANCELED 89 vs 125).
//   - Darwin PTHREAD_CREATE_JOINABLE=1, DETACHED=2; host Linux JOINABLE=0,
//     DETACHED=1.  Darwin MUTEX_NORMAL=0, ERRORCHECK=1, RECURSIVE=2; host Linux
//     NORMAL=0, ERRORCHECK=2, RECURSIVE=1.  Constants are mapped explicitly.
//   - Darwin CLOCK_REALTIME=0, CLOCK_MONOTONIC=6 (external/libc/include/_time.h).
//     Host condvars for CLOCK_MONOTONIC condattrs are created with host
//     pthread_condattr_setclock(CLOCK_MONOTONIC) so abstime needs no conversion.
//
// Lock discipline: no registry lock is held across host pthread_mutex_lock,
// cond_wait/cond_timedwait on guest objects, or ANY guest code callback
// (init_routine, start_routine, TSD dtors, block invoke).  No GuestThread lock is
// held while dropping a reference that can free the GuestThread.

#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "threading.h"
#include "blocks_runtime/Block.h"
#include "blocks_runtime/Block_private.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <setjmp.h>
#include <pthread.h>
#include <set>
#include <string>
#include <time.h>
#include <unordered_map>
#include <vector>
#include <unistd.h>

namespace guest_threading {
namespace {

// Exact values from MacOSX.sdk usr/include/sys/errno.h.
constexpr int kDError = 0;
constexpr int kEPerm = 1;
constexpr int kESrch = 3;
constexpr int kEIntr = 4;
constexpr int kEDeadlk = 11;
constexpr int kENomem = 12;
constexpr int kEBusy = 16;
constexpr int kEExist = 17;
constexpr int kEInval = 22;
constexpr int kEAgain = 35;
constexpr int kENotSup = 45;
constexpr int kETimedout = 60;
constexpr int kEOverflow = 84;
constexpr int kECanceled = 89;

// Darwin pthread.h / pthread_impl.h constants.
constexpr int kDarwinCreateJoinable = 1;
constexpr int kDarwinCreateDetached = 2;
constexpr int kDarwinMutexNormal = 0;
constexpr int kDarwinMutexErrorcheck = 1;
constexpr int kDarwinMutexRecursive = 2;
constexpr int kDarwinClockRealtime = 0;
constexpr int kDarwinClockMonotonic = 6;
constexpr size_t kDarwinPthreadStackMin = 16384;

constexpr int64_t kMutexSigInit = 0x32AAABA7L;
constexpr int64_t kErrorcheckMutexSigInit = 0x32AAABA1L;
constexpr int64_t kRecursiveMutexSigInit = 0x32AAABA2L;
constexpr int64_t kFirstfitMutexSigInit = 0x32AAABA3L;
constexpr int64_t kCondSigInit = 0x3CB0B1BBL;
constexpr int64_t kOnceSigInit = 0x30B1BCBAL;
constexpr int64_t kRwlockSigInit = 0x2DA8B3B4L;

int host_errno_to_darwin(int e) {
    switch (e) {
        case 0: return kDError;
        case EPERM: return kEPerm;
        case ESRCH: return kESrch;
        case EINTR: return kEIntr;
        case EDEADLK: return kEDeadlk;
        case ENOMEM: return kENomem;
        case EBUSY: return kEBusy;
        case EEXIST: return kEExist;
        case EINVAL: return kEInval;
        case EAGAIN: return kEAgain;
        case ETIMEDOUT: return kETimedout;
        case EOVERFLOW: return kEOverflow;
        case ECANCELED: return kECanceled;
        case EIO: return 5;
        case EACCES: return 13;
        case EFAULT: return 14;
        case ENFILE: return 23;
        case EMFILE: return 24;
        case ERANGE: return 34;
        default: break;
    }
    // Linux ENOTSUP == EOPNOTSUPP (95); handled outside switch to avoid duplicate case.
    if (e == EOPNOTSUPP)
        return kENotSup;
    return kENotSup;
}

int map_host_rc(int rc) {
    return host_errno_to_darwin(rc);
}

void write_sig(void *p, int64_t sig) {
    std::memcpy(p, &sig, sizeof(sig));
}

int64_t read_sig(const void *p) {
    int64_t sig = 0;
    std::memcpy(&sig, p, sizeof(sig));
    return sig;
}

struct GuestThread {
    pthread_mutex_t mtx;
    pthread_cond_t cv;
    bool done = false;
    bool joined = false;
    bool detached = false;
    bool exited_explicitly = false;
    void *result = nullptr;
    void *exit_value = nullptr;
    std::atomic<int> refs;
    pthread_t host_tid{};
    int is_main = 0;
    bool is_managed = false; // counted in wrap_guest_thread_live_count
    bool is_slab = false;    // storage owned by non-reusing slab pool
    bool has_exit_jmp = false;
    jmp_buf exit_jmp;
    void *(*fn)(void *) = nullptr;
    void *arg = nullptr;

    GuestThread() : refs(2) {
        ::pthread_mutex_init(&mtx, nullptr);
        ::pthread_cond_init(&cv, nullptr);
    }
    ~GuestThread() {
        ::pthread_mutex_destroy(&mtx);
        ::pthread_cond_destroy(&cv);
    }
};

struct MutexSlot {
    pthread_mutex_t mu;
    int darwin_type;
    bool mu_valid = true;
    explicit MutexSlot(int t) : darwin_type(t) {
        pthread_mutexattr_t ha;
        ::pthread_mutexattr_init(&ha);
        int host_t = PTHREAD_MUTEX_NORMAL;
        if (t == kDarwinMutexErrorcheck)
            host_t = PTHREAD_MUTEX_ERRORCHECK;
        else if (t == kDarwinMutexRecursive)
            host_t = PTHREAD_MUTEX_RECURSIVE;
        ::pthread_mutexattr_settype(&ha, host_t);
        ::pthread_mutex_init(&mu, &ha);
        ::pthread_mutexattr_destroy(&ha);
    }
    ~MutexSlot() { if (mu_valid) ::pthread_mutex_destroy(&mu); }
};

struct CondSlot {
    pthread_cond_t cv;
    int darwin_clock; // 0 = REALTIME, 6 = MONOTONIC
    bool cv_valid = true;
    explicit CondSlot(int clk) : darwin_clock(clk) {
        pthread_condattr_t ca;
        ::pthread_condattr_init(&ca);
        if (clk == kDarwinClockMonotonic)
            ::pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
        else
            ::pthread_condattr_setclock(&ca, CLOCK_REALTIME);
        ::pthread_cond_init(&cv, &ca);
        ::pthread_condattr_destroy(&ca);
    }
    ~CondSlot() { if (cv_valid) ::pthread_cond_destroy(&cv); }
};

struct OnceSlot {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int state = 0; // 0 not started, 1 running, 2 finished
    void *owner = nullptr;
    OnceSlot() {
        ::pthread_mutex_init(&mu, nullptr);
        ::pthread_cond_init(&cv, nullptr);
    }
    ~OnceSlot() {
        ::pthread_mutex_destroy(&mu);
        ::pthread_cond_destroy(&cv);
    }
};

struct RwSlot {
    pthread_rwlock_t rw;
    bool rw_valid = true;
    RwSlot() { ::pthread_rwlock_init(&rw, nullptr); }
    ~RwSlot() { if (rw_valid) ::pthread_rwlock_destroy(&rw); }
};

struct AttrSlot {
    int detachstate = kDarwinCreateJoinable;
    size_t stacksize = 0;
};

struct MutexAttrSlot {
    int type = kDarwinMutexNormal;
};

struct CondAttrSlot {
    int clock_id = kDarwinClockRealtime;
};

// Short critical-section-only global registry.  Never hold mu across host lock
// acquisition on guest slots or across guest callbacks.
struct Registry {
    std::mutex mu;
    std::unordered_map<uintptr_t, MutexSlot *> mutexes;
    std::unordered_map<uintptr_t, CondSlot *> conds;
    std::unordered_map<uintptr_t, OnceSlot *> onces;
    std::unordered_map<uintptr_t, RwSlot *> rwlocks;
    std::unordered_map<uintptr_t, AttrSlot> attrs;
    std::unordered_map<uintptr_t, MutexAttrSlot> mattrs;
    std::unordered_map<uintptr_t, CondAttrSlot> cattrs;

    std::mutex tsd_mu;
    std::set<pthread_key_t> tsd_keys;

    // Slab pool for GuestThread objects: addresses are NEVER reused for another
    // thread, so stale pthread_t handles can be checked under gt->mtx for
    // detached/joined state and safely return EINVAL (no UAF, no ABA tombstone
    // collision).  Raw byte slabs are released at process exit in ~Registry.
    struct Slab { alignas(GuestThread) unsigned char buf[sizeof(GuestThread) * 128]; };
    std::vector<Slab *> slabs;
    size_t slab_used = 0;

    void *alloc_gt_slot() { // caller holds mu
        if (slabs.empty() || slab_used == 128) {
            slabs.push_back(new Slab());
            slab_used = 0;
        }
        Slab *s = slabs.back();
        void *p = s->buf + slab_used * sizeof(GuestThread);
        slab_used++;
        return p;
    }

    ~Registry() {
        // Process-exit cleanup of any never-destroyed side-table slots so LSan
        // never sees leaks from static PTHREAD_*_INITIALIZER objects.
        for (auto &kv : mutexes) delete kv.second;
        for (auto &kv : conds) delete kv.second;
        for (auto &kv : onces) delete kv.second;
        for (auto &kv : rwlocks) delete kv.second;
        for (pthread_key_t k : tsd_keys) ::pthread_key_delete(k);
        for (Slab *s : slabs) delete s; // raw byte storage; GuestThread dtors not needed
    }
};

Registry g_reg;

pthread_key_t g_done_key = 0;       // guest pthread lifecycle completion
pthread_key_t g_tlv_key = 0;        // __cxa_thread_atexit / _tlv_atexit list
pthread_key_t g_wrap_self_key = 0;  // lazy GuestThread wrapper for foreign host threads
pthread_t g_main_host_tid{};
std::atomic<bool> g_threaded_any{false};
std::atomic<int> g_live_managed_gt{0};

thread_local GuestThread *t_gt = nullptr;


void gt_release(GuestThread *gt) {
    if (gt->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        // Only the thread that drops the last reference runs this branch.
        if (gt->is_managed)
            g_live_managed_gt.fetch_sub(1, std::memory_order_relaxed);
        if (!gt->is_slab)
            delete gt; // foreign-host-thread wrapper only; slab objects stay valid
    }
}

extern "C" void *guest_thread_entry(void *arg);

// Mark completion from a TSD destructor and drop the thread's runtime ref.
// Setting the key value to NULL first prevents glibc from invoking this
// destructor again on a later TSD pass.  wrap_pthread_join additionally performs
// host ::pthread_join(gt->host_tid), guaranteeing that even later TSD passes
// (and host stack/TCB reclamation) have finished before guest join returns.
void thread_done_tsd_cb(void *arg) {
    ::pthread_setspecific(g_done_key, nullptr);
    GuestThread *gt = static_cast<GuestThread *>(arg);
    ::pthread_mutex_lock(&gt->mtx);
    gt->done = true;
    ::pthread_cond_broadcast(&gt->cv);
    ::pthread_mutex_unlock(&gt->mtx);
    gt_release(gt); // gt may be freed here; never touch gt afterwards
}

void wrap_self_tsd_dtor(void *arg) {
    ::pthread_setspecific(g_wrap_self_key, nullptr);
    GuestThread *gt = static_cast<GuestThread *>(arg);
    gt->done = true;
    gt_release(gt);
}

GuestThread *main_gt() {
    // Constructed once on main thread before guest code runs.
    static GuestThread *main_obj = [] {
        GuestThread *g = new GuestThread();
        g->is_main = 1;
        g->refs.store(1000000, std::memory_order_relaxed); // static lifetime
        return g;
    }();
    return main_obj;
}

GuestThread *ensure_current_gt() {
    if (t_gt)
        return t_gt;
    if (::pthread_equal(::pthread_self(), g_main_host_tid)) {
        t_gt = main_gt();
        return t_gt;
    }
    // Foreign host thread (e.g. dispatch pool worker) calling pthread_self():
    // attach a lightweight non-joinable GuestThread wrapper, freed at exit.
    GuestThread *gt = new GuestThread();
    gt->refs.store(1, std::memory_order_relaxed); // runtime ref only
    gt->detached = true;
    gt->host_tid = ::pthread_self();
    ::pthread_setspecific(g_wrap_self_key, gt);
    t_gt = gt;
    return gt;
}

struct TlvNode {
    void (*fn)(void *);
    void *obj;
    void *next;
};

struct TlvList {
    TlvNode *head = nullptr; // LIFO order: newest at head
};

// Runs per-thread registered destructors in true LIFO order (pop head BEFORE
// invoking so destructors registered inside callbacks run next, matching dyld
// _tlv_atexit / __call_tls_dtors).  Bounded by a generous safety cap so a
// pathological self-re-registering destructor cannot loop forever.  No locks
// are held across any destructor callback.
void tlv_atexit_dtor(void *arg) {
    TlvList *list = static_cast<TlvList *>(arg);
    if (!list)
        return;
    // glibc clears a key's TSD value to NULL immediately before invoking its
    // destructor callback; restore it to our list so destructors registered
    // DURING teardown append into this same list (and run next in LIFO order).
    if (::pthread_getspecific(g_tlv_key) != list)
        ::pthread_setspecific(g_tlv_key, list);

    int executed = 0;
    constexpr int kMaxDtorCalls = 4096;
    while (list->head && executed < kMaxDtorCalls) {
        TlvNode *n = list->head;
        list->head = static_cast<TlvNode *>(n->next);
        void (*fn)(void *) = n->fn;
        void *obj = n->obj;
        delete n;
        executed++;
        fn(obj); // guest destructor runs with no locks held
    }
    // Free (without running) any tail past the safety cap.
    while (list->head) {
        TlvNode *n = list->head;
        list->head = static_cast<TlvNode *>(n->next);
        delete n;
    }
    // Clear TSD slot ONLY if it still belongs to this list so glibc's TSD loop
    // sees NULL and does not re-invoke this destructor on a later pass.
    if (::pthread_getspecific(g_tlv_key) == list)
        ::pthread_setspecific(g_tlv_key, nullptr);
    delete list;
}

int register_tlv_dtor(void (*fn)(void *), void *obj) {
    if (!fn)
        return kEInval;
    auto *list = static_cast<TlvList *>(::pthread_getspecific(g_tlv_key));
    if (!list) {
        list = new (std::nothrow) TlvList();
        if (!list)
            return kENomem;
        if (::pthread_setspecific(g_tlv_key, list) != 0) {
            delete list;
            return kENomem;
        }
    }
    auto *n = new (std::nothrow) TlvNode{fn, obj, nullptr};
    if (!n)
        return kENomem;
    n->next = list->head;
    list->head = n;
    return 0;
}

// Side-table lookups.  Registry lock is held ONLY to find/create/remove map
// entries; returned slot pointers stay alive because callers must not call
// destroy concurrently with use (POSIX UB) — destroy removes from map before
// deleting slot.
MutexSlot *lookup_mutex(void *m, bool lazy_init) {
    if (!m)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.mutexes.find(reinterpret_cast<uintptr_t>(m));
    if (it != g_reg.mutexes.end())
        return it->second;
    if (!lazy_init)
        return nullptr;
    int64_t sig = read_sig(m);
    int type = -1;
    if (sig == kMutexSigInit || sig == kFirstfitMutexSigInit)
        type = kDarwinMutexNormal;
    else if (sig == kErrorcheckMutexSigInit)
        type = kDarwinMutexErrorcheck;
    else if (sig == kRecursiveMutexSigInit)
        type = kDarwinMutexRecursive;
    if (type < 0)
        return nullptr;
    auto *slot = new (std::nothrow) MutexSlot(type);
    if (!slot)
        return nullptr;
    g_reg.mutexes.emplace(reinterpret_cast<uintptr_t>(m), slot);
    return slot;
}

CondSlot *lookup_cond(void *c, bool lazy_init) {
    if (!c)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.conds.find(reinterpret_cast<uintptr_t>(c));
    if (it != g_reg.conds.end())
        return it->second;
    if (!lazy_init || read_sig(c) != kCondSigInit)
        return nullptr;
    auto *slot = new (std::nothrow) CondSlot(kDarwinClockRealtime);
    if (!slot)
        return nullptr;
    g_reg.conds.emplace(reinterpret_cast<uintptr_t>(c), slot);
    return slot;
}

RwSlot *lookup_rwlock(void *r, bool lazy_init) {
    if (!r)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.rwlocks.find(reinterpret_cast<uintptr_t>(r));
    if (it != g_reg.rwlocks.end())
        return it->second;
    if (!lazy_init || read_sig(r) != kRwlockSigInit)
        return nullptr;
    auto *slot = new (std::nothrow) RwSlot();
    if (!slot)
        return nullptr;
    g_reg.rwlocks.emplace(reinterpret_cast<uintptr_t>(r), slot);
    return slot;
}

bool valid_tsd_key(uint64_t key, pthread_key_t *host_out) {
    if ((key >> 32) != 0)
        return false;
    pthread_key_t hk = static_cast<pthread_key_t>(key);
    std::lock_guard<std::mutex> lk(g_reg.tsd_mu);
    if (g_reg.tsd_keys.find(hk) == g_reg.tsd_keys.end())
        return false;
    if (host_out)
        *host_out = hk;
    return true;
}

// Global constructor runs on process main thread before main()/guest entry.
struct ThreadingBootstrap {
    ThreadingBootstrap() {
        g_main_host_tid = ::pthread_self();
        (void)main_gt();
        if (::pthread_key_create(&g_done_key, thread_done_tsd_cb) != 0 ||
            ::pthread_key_create(&g_tlv_key, tlv_atexit_dtor) != 0 ||
            ::pthread_key_create(&g_wrap_self_key, wrap_self_tsd_dtor) != 0) {
            std::abort();
        }
    }
} g_bootstrap;

} // namespace

// Host thread entry for guest pthreads.
//
// Why wrap_pthread_exit uses _longjmp back here instead of host ::pthread_exit:
// glibc pthread_exit triggers libgcc _Unwind_ForcedUnwind, which only finds FDEs
// registered in ELF PT_GNU_EH_FRAME / __register_frame tables.  Guest Mach-O
// frames live in anonymous mappings made by our loader and are NEVER registered
// with the host unwinder (Mach-O __eh_frame / __compact_unwind are not in the
// host unwind registry), so host forced unwinding would abort on the first
// guest frame.  _longjmp jumps UP the same host thread's stack to this host
// frame, from which a plain C return drives glibc's normal TSD destructor
// passes (user TSD + _tlv_atexit + completion key) with zero unwinder
// dependency.  Trade-off: guest C++ automatic local destructors between the
// pthread_exit call and start_routine are skipped (POSIX only guarantees
// cancellation cleanup handlers and TSD destructors; guest C++ stack-unwind
// semantics remain D12 scope).  Escaping guest C++ exceptions across host
// frames are likewise unsupported pre-D12 (never caught with catch(...)).
extern "C" void *guest_thread_entry(void *arg) {
    GuestThread *gt = static_cast<GuestThread *>(arg);
    t_gt = gt;
    ::pthread_setspecific(g_done_key, gt); // non-NULL activates thread_done_tsd_cb

    // _setjmp/_longjmp (rather than sigsetjmp/__sigsetjmp) avoids compiler
    // __builtin_setjmp lowering and registers cleanly with TSan's jmp_buf
    // interceptor (verified empirically with clang 23 TSan).
    int jumped = _setjmp(gt->exit_jmp);
    if (jumped == 0) {
        gt->has_exit_jmp = true;
        void *ret = gt->fn(gt->arg);
        ::pthread_mutex_lock(&gt->mtx);
        gt->result = ret;
        ::pthread_mutex_unlock(&gt->mtx);
    }
    return nullptr; // normal host thread return runs TSD destructors in order
}

int wrap_pthread_create(void **out_tid, const void *attr,
                        void *(*start_routine)(void *), void *arg) {
    if (!out_tid || !start_routine)
        return kEInval;
    AttrSlot as;
    if (attr) {
        std::lock_guard<std::mutex> lk(g_reg.mu);
        auto it = g_reg.attrs.find(reinterpret_cast<uintptr_t>(attr));
        if (it == g_reg.attrs.end())
            return kEInval;
        as = it->second;
    }
    GuestThread *gt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_reg.mu);
        void *mem = g_reg.alloc_gt_slot();
        gt = new (mem) GuestThread();
    }
    gt->is_slab = true;
    gt->fn = start_routine;
    gt->arg = arg;
    gt->detached = (as.detachstate == kDarwinCreateDetached);

    pthread_attr_t ha;
    ::pthread_attr_init(&ha);
    if (as.stacksize)
        ::pthread_attr_setstacksize(&ha, as.stacksize);
    pthread_t htid{};
    int rc = ::pthread_create(&htid, &ha, guest_thread_entry, gt);
    ::pthread_attr_destroy(&ha);
    if (rc != 0) {
        gt->~GuestThread(); // storage stays in slab; never reused
        return map_host_rc(rc);
    }
    gt->host_tid = htid;
    gt->is_managed = true;
    g_live_managed_gt.fetch_add(1, std::memory_order_relaxed);
    g_threaded_any.store(true, std::memory_order_relaxed);
    if (gt->detached) {
        ::pthread_detach(htid);
        gt_release(gt); // drop creator handle ref; runtime ref remains
    }
    *out_tid = static_cast<void *>(gt);
    return 0;
}

int wrap_pthread_join(void *tid, void **value) {
    if (!tid)
        return kESrch;
    GuestThread *gt = static_cast<GuestThread *>(tid);
    if (gt == ensure_current_gt())
        return kEDeadlk;

    ::pthread_mutex_lock(&gt->mtx);
    if (gt->detached || gt->joined) {
        ::pthread_mutex_unlock(&gt->mtx);
        return kEInval;
    }
    while (!gt->done && !gt->detached)
        ::pthread_cond_wait(&gt->cv, &gt->mtx);
    if (gt->detached) {
        // Concurrent detach won and owns releasing the handle ref.
        ::pthread_mutex_unlock(&gt->mtx);
        return kEInval;
    }
    gt->joined = true;
    void *res = gt->result;
    pthread_t htid = gt->host_tid;
    ::pthread_mutex_unlock(&gt->mtx);

    // Reap host pthread stack/TCB and guarantee all TSD destructor passes have
    // completed (done is set in a TSD dtor slightly before host exit).
    ::pthread_join(htid, nullptr);
    if (value)
        *value = res;
    gt_release(gt); // drop handle ref (frees GuestThread when last ref)
    return 0;
}

int wrap_pthread_detach(void *tid) {
    if (!tid)
        return kEInval;
    GuestThread *gt = static_cast<GuestThread *>(tid);
    ::pthread_mutex_lock(&gt->mtx);
    if (gt->detached || gt->joined) {
        ::pthread_mutex_unlock(&gt->mtx);
        return kEInval;
    }
    gt->detached = true;
    pthread_t htid = gt->host_tid;
    ::pthread_cond_broadcast(&gt->cv);
    ::pthread_mutex_unlock(&gt->mtx);

    ::pthread_detach(htid);
    gt_release(gt); // drop handle ref; runtime ref still owned by running thread
    return 0;
}

void wrap_pthread_exit(void *value) {
    GuestThread *gt = ensure_current_gt();
    ::pthread_mutex_lock(&gt->mtx);
    gt->exited_explicitly = true;
    gt->exit_value = value;
    gt->result = value;
    bool can_jmp = gt->has_exit_jmp;
    ::pthread_mutex_unlock(&gt->mtx);
    if (can_jmp)
        _longjmp(gt->exit_jmp, 1); // back to guest_thread_entry host frame
    ::pthread_exit(value); // foreign host thread (not guest start_routine)
}

void *wrap_pthread_self() { return ensure_current_gt(); }

int wrap_pthread_equal(void *a, void *b) { return a == b ? 1 : 0; }

int wrap_pthread_main_np() {
    GuestThread *gt = ensure_current_gt();
    return gt->is_main ? 1 : 0;
}

int wrap_pthread_is_threaded_np() {
    return g_threaded_any.load(std::memory_order_relaxed) ? 1 : 0;
}

// --- Attributes ---

int wrap_pthread_attr_init(void *attr) {
    if (!attr)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    g_reg.attrs[reinterpret_cast<uintptr_t>(attr)] = AttrSlot{};
    return 0;
}

int wrap_pthread_attr_destroy(void *attr) {
    if (!attr)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    if (g_reg.attrs.erase(reinterpret_cast<uintptr_t>(attr)) == 0)
        return kEInval;
    return 0;
}

int wrap_pthread_attr_setdetachstate(void *attr, int state) {
    if (state != kDarwinCreateJoinable && state != kDarwinCreateDetached)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.attrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.attrs.end())
        return kEInval;
    it->second.detachstate = state;
    return 0;
}

int wrap_pthread_attr_getdetachstate(const void *attr, int *state) {
    if (!attr || !state)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.attrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.attrs.end())
        return kEInval;
    *state = it->second.detachstate;
    return 0;
}

int wrap_pthread_attr_setstacksize(void *attr, size_t stacksize) {
    if (stacksize < kDarwinPthreadStackMin)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.attrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.attrs.end())
        return kEInval;
    it->second.stacksize = stacksize;
    return 0;
}

int wrap_pthread_attr_getstacksize(const void *attr, size_t *stacksize) {
    if (!attr || !stacksize)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.attrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.attrs.end())
        return kEInval;
    *stacksize = it->second.stacksize;
    return 0;
}

int wrap_pthread_mutexattr_init(void *attr) {
    if (!attr)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    g_reg.mattrs[reinterpret_cast<uintptr_t>(attr)] = MutexAttrSlot{};
    return 0;
}

int wrap_pthread_mutexattr_destroy(void *attr) {
    if (!attr)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    if (g_reg.mattrs.erase(reinterpret_cast<uintptr_t>(attr)) == 0)
        return kEInval;
    return 0;
}

int wrap_pthread_mutexattr_settype(void *attr, int type) {
    if (type != kDarwinMutexNormal && type != kDarwinMutexErrorcheck &&
        type != kDarwinMutexRecursive)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.mattrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.mattrs.end())
        return kEInval;
    it->second.type = type;
    return 0;
}

int wrap_pthread_mutexattr_gettype(const void *attr, int *type) {
    if (!attr || !type)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.mattrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.mattrs.end())
        return kEInval;
    *type = it->second.type;
    return 0;
}

int wrap_pthread_condattr_init(void *attr) {
    if (!attr)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    g_reg.cattrs[reinterpret_cast<uintptr_t>(attr)] = CondAttrSlot{};
    return 0;
}

int wrap_pthread_condattr_destroy(void *attr) {
    if (!attr)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    if (g_reg.cattrs.erase(reinterpret_cast<uintptr_t>(attr)) == 0)
        return kEInval;
    return 0;
}

int wrap_pthread_condattr_setclock(void *attr, int clock_id) {
    if (clock_id != kDarwinClockRealtime && clock_id != kDarwinClockMonotonic)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.cattrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.cattrs.end())
        return kEInval;
    it->second.clock_id = clock_id;
    return 0;
}

int wrap_pthread_condattr_getclock(const void *attr, int *clock_id) {
    if (!attr || !clock_id)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.cattrs.find(reinterpret_cast<uintptr_t>(attr));
    if (it == g_reg.cattrs.end())
        return kEInval;
    *clock_id = it->second.clock_id;
    return 0;
}

// --- Mutex ---

int wrap_pthread_mutex_init(void *m, const void *attr) {
    if (!m)
        return kEInval;
    int type = kDarwinMutexNormal;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    if (g_reg.mutexes.find(reinterpret_cast<uintptr_t>(m)) != g_reg.mutexes.end())
        return kEBusy;
    if (attr) {
        auto it = g_reg.mattrs.find(reinterpret_cast<uintptr_t>(attr));
        if (it == g_reg.mattrs.end())
            return kEInval;
        type = it->second.type;
    }
    auto *slot = new (std::nothrow) MutexSlot(type);
    if (!slot)
        return kENomem;
    g_reg.mutexes.emplace(reinterpret_cast<uintptr_t>(m), slot);
    int64_t sig = kMutexSigInit;
    if (type == kDarwinMutexErrorcheck)
        sig = kErrorcheckMutexSigInit;
    else if (type == kDarwinMutexRecursive)
        sig = kRecursiveMutexSigInit;
    write_sig(m, sig);
    return 0;
}

int wrap_pthread_mutex_destroy(void *m) {
    if (!m)
        return kEInval;
    MutexSlot *to_delete = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_reg.mu);
        auto it = g_reg.mutexes.find(reinterpret_cast<uintptr_t>(m));
        if (it == g_reg.mutexes.end()) {
            // Never-used PTHREAD_MUTEX_INITIALIZER may be destroyed cleanly;
            // garbage uninitialized memory is EINVAL.
            int64_t sig = read_sig(m);
            if (sig != kMutexSigInit && sig != kErrorcheckMutexSigInit &&
                sig != kRecursiveMutexSigInit)
                return kEInval;
            write_sig(m, 0);
            return 0;
        }
        MutexSlot *slot = it->second;
        // Host pthread_mutex_destroy never blocks on a busy NORMAL mutex;
        // it returns EBUSY.  Remove from map before releasing registry lock.
        int rc = ::pthread_mutex_destroy(&slot->mu);
        if (rc != 0)
            return map_host_rc(rc);
        slot->mu_valid = false;
        g_reg.mutexes.erase(it);
        to_delete = slot;
        write_sig(m, 0);
    }
    delete to_delete;
    return 0;
}

int wrap_pthread_mutex_lock(void *m) {
    MutexSlot *slot = lookup_mutex(m, true);
    if (!slot)
        return kEInval;
    return map_host_rc(::pthread_mutex_lock(&slot->mu));
}

int wrap_pthread_mutex_trylock(void *m) {
    MutexSlot *slot = lookup_mutex(m, true);
    if (!slot)
        return kEInval;
    return map_host_rc(::pthread_mutex_trylock(&slot->mu));
}

int wrap_pthread_mutex_unlock(void *m) {
    MutexSlot *slot = lookup_mutex(m, false);
    if (!slot)
        return kEInval;
    return map_host_rc(::pthread_mutex_unlock(&slot->mu));
}

// --- Cond ---

int wrap_pthread_cond_init(void *c, const void *attr) {
    if (!c)
        return kEInval;
    int clk = kDarwinClockRealtime;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    if (g_reg.conds.find(reinterpret_cast<uintptr_t>(c)) != g_reg.conds.end())
        return kEBusy;
    if (attr) {
        auto it = g_reg.cattrs.find(reinterpret_cast<uintptr_t>(attr));
        if (it == g_reg.cattrs.end())
            return kEInval;
        clk = it->second.clock_id;
    }
    auto *slot = new (std::nothrow) CondSlot(clk);
    if (!slot)
        return kENomem;
    g_reg.conds.emplace(reinterpret_cast<uintptr_t>(c), slot);
    write_sig(c, kCondSigInit);
    return 0;
}

int wrap_pthread_cond_destroy(void *c) {
    if (!c)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.conds.find(reinterpret_cast<uintptr_t>(c));
    if (it == g_reg.conds.end()) {
        if (read_sig(c) != kCondSigInit)
            return kEInval;
        write_sig(c, 0);
        return 0;
    }
    CondSlot *slot = it->second;
    int rc = ::pthread_cond_destroy(&slot->cv);
    if (rc != 0)
        return map_host_rc(rc);
    slot->cv_valid = false;
    g_reg.conds.erase(it);
    write_sig(c, 0);
    delete slot; // ~CondSlot skips cv because cv_valid == false
    return 0;
}

int wrap_pthread_cond_wait(void *c, void *m) {
    CondSlot *cs = lookup_cond(c, true);
    MutexSlot *ms = lookup_mutex(m, true);
    if (!cs || !ms)
        return kEInval;
    // Neither g_reg.mu nor any global lock is held here: cond_wait atomically
    // releases host ms->mu and sleeps on host cs->cv.
    return map_host_rc(::pthread_cond_wait(&cs->cv, &ms->mu));
}

int wrap_pthread_cond_timedwait(void *c, void *m, const void *abstime) {
    if (!abstime)
        return kEInval;
    struct Ts {
        long tv_sec;
        long tv_nsec;
    } ts{};
    std::memcpy(&ts, abstime, sizeof(ts));
    if (ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L)
        return kEInval;
    CondSlot *cs = lookup_cond(c, true);
    MutexSlot *ms = lookup_mutex(m, true);
    if (!cs || !ms)
        return kEInval;
    struct timespec hts;
    hts.tv_sec = ts.tv_sec;
    hts.tv_nsec = ts.tv_nsec;
    // Host cs->cv was created with the matching clock (REALTIME or MONOTONIC).
    return map_host_rc(::pthread_cond_timedwait(&cs->cv, &ms->mu, &hts));
}

int wrap_pthread_cond_signal(void *c) {
    CondSlot *cs = lookup_cond(c, true);
    if (!cs)
        return kEInval;
    return map_host_rc(::pthread_cond_signal(&cs->cv));
}

int wrap_pthread_cond_broadcast(void *c) {
    CondSlot *cs = lookup_cond(c, true);
    if (!cs)
        return kEInval;
    return map_host_rc(::pthread_cond_broadcast(&cs->cv));
}

// --- Once ---

int wrap_pthread_once(void *once_control, void (*init_routine)(void)) {
    if (!once_control || !init_routine)
        return kEInval;
    OnceSlot *os = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_reg.mu);
        auto it = g_reg.onces.find(reinterpret_cast<uintptr_t>(once_control));
        if (it != g_reg.onces.end()) {
            os = it->second;
        } else {
            if (read_sig(once_control) != kOnceSigInit)
                return kEInval;
            os = new (std::nothrow) OnceSlot();
            if (!os)
                return kENomem;
            g_reg.onces.emplace(reinterpret_cast<uintptr_t>(once_control), os);
        }
    }
    void *self_id = ensure_current_gt();
    ::pthread_mutex_lock(&os->mu);
    while (os->state == 1) {
        if (os->owner == self_id) {
            ::pthread_mutex_unlock(&os->mu);
            return kEDeadlk; // recursive once on same thread: report, don't hang
        }
        ::pthread_cond_wait(&os->cv, &os->mu);
    }
    if (os->state == 2) {
        ::pthread_mutex_unlock(&os->mu);
        return 0;
    }
    os->state = 1;
    os->owner = self_id;
    ::pthread_mutex_unlock(&os->mu);

    init_routine(); // NEVER called with os->mu or registry lock held

    ::pthread_mutex_lock(&os->mu);
    os->state = 2;
    os->owner = nullptr;
    ::pthread_cond_broadcast(&os->cv);
    ::pthread_mutex_unlock(&os->mu);
    return 0;
}

// --- Rwlock ---

int wrap_pthread_rwlock_init(void *r, const void *attr) {
    if (!r)
        return kEInval;
    (void)attr; // PTHREAD_PROCESS_PRIVATE default
    std::lock_guard<std::mutex> lk(g_reg.mu);
    if (g_reg.rwlocks.find(reinterpret_cast<uintptr_t>(r)) != g_reg.rwlocks.end())
        return kEBusy;
    auto *slot = new (std::nothrow) RwSlot();
    if (!slot)
        return kENomem;
    g_reg.rwlocks.emplace(reinterpret_cast<uintptr_t>(r), slot);
    write_sig(r, kRwlockSigInit);
    return 0;
}

int wrap_pthread_rwlock_destroy(void *r) {
    if (!r)
        return kEInval;
    std::lock_guard<std::mutex> lk(g_reg.mu);
    auto it = g_reg.rwlocks.find(reinterpret_cast<uintptr_t>(r));
    if (it == g_reg.rwlocks.end()) {
        if (read_sig(r) != kRwlockSigInit)
            return kEInval;
        write_sig(r, 0);
        return 0;
    }
    RwSlot *slot = it->second;
    int rc = ::pthread_rwlock_destroy(&slot->rw);
    if (rc != 0)
        return map_host_rc(rc);
    slot->rw_valid = false;
    g_reg.rwlocks.erase(it);
    write_sig(r, 0);
    delete slot; // ~RwSlot skips rw because rw_valid == false
    return 0;
}

int wrap_pthread_rwlock_rdlock(void *r) {
    RwSlot *s = lookup_rwlock(r, true);
    return s ? map_host_rc(::pthread_rwlock_rdlock(&s->rw)) : kEInval;
}
int wrap_pthread_rwlock_wrlock(void *r) {
    RwSlot *s = lookup_rwlock(r, true);
    return s ? map_host_rc(::pthread_rwlock_wrlock(&s->rw)) : kEInval;
}
int wrap_pthread_rwlock_tryrdlock(void *r) {
    RwSlot *s = lookup_rwlock(r, true);
    return s ? map_host_rc(::pthread_rwlock_tryrdlock(&s->rw)) : kEInval;
}
int wrap_pthread_rwlock_trywrlock(void *r) {
    RwSlot *s = lookup_rwlock(r, true);
    return s ? map_host_rc(::pthread_rwlock_trywrlock(&s->rw)) : kEInval;
}
int wrap_pthread_rwlock_unlock(void *r) {
    RwSlot *s = lookup_rwlock(r, false);
    return s ? map_host_rc(::pthread_rwlock_unlock(&s->rw)) : kEInval;
}

// --- TSD ---

int wrap_pthread_key_create(uint64_t *key, void (*destructor)(void *)) {
    if (!key)
        return kEInval;
    pthread_key_t hk = 0;
    int rc = ::pthread_key_create(&hk, destructor);
    if (rc != 0)
        return map_host_rc(rc);
    {
        std::lock_guard<std::mutex> lk(g_reg.tsd_mu);
        g_reg.tsd_keys.insert(hk);
    }
    *key = static_cast<uint64_t>(hk);
    return 0;
}

int wrap_pthread_key_delete(uint64_t key) {
    pthread_key_t hk = 0;
    if (!valid_tsd_key(key, &hk))
        return kEInval;
    {
        std::lock_guard<std::mutex> lk(g_reg.tsd_mu);
        if (g_reg.tsd_keys.erase(hk) == 0)
            return kEInval;
    }
    return map_host_rc(::pthread_key_delete(hk));
}

void *wrap_pthread_getspecific(uint64_t key) {
    pthread_key_t hk = 0;
    if (!valid_tsd_key(key, &hk))
        return nullptr;
    return ::pthread_getspecific(hk);
}

int wrap_pthread_setspecific(uint64_t key, const void *value) {
    pthread_key_t hk = 0;
    if (!valid_tsd_key(key, &hk))
        return kEInval;
    return map_host_rc(::pthread_setspecific(hk, value));
}

int wrap_cxa_thread_atexit(void (*fn)(void *), void *obj, void *dso) {
    (void)dso; // per-thread LIFO order is independent of dso grouping
    return register_tlv_dtor(fn, obj);
}

void wrap_tlv_atexit(void (*fn)(void *), void *obj) {
    (void)register_tlv_dtor(fn, obj);
}

// --- Dispatch queues and semaphores ---

namespace {

// Store blocks as opaque pointers so this file compiles with BOTH g++ (which
// has no -fblocks extension) and clang++.  Block invocation uses the standard
// Block_layout ABI (invoke pointer at offset 16, receives block pointer in rdi).
using GuestBlock = void *;

void invoke_guest_block(GuestBlock b) {
    auto *layout = static_cast<struct Block_layout *>(b);
    layout->invoke(b);
}

constexpr uint32_t kQueueMagic = 0x47515545; // 'GQUE'
constexpr uint32_t kSemMagic = 0x4753454D;   // 'GSEM'

struct QItem {
    bool is_block = true;
    GuestBlock block = nullptr;
    void (*fn)(void *) = nullptr;
    void *ctx = nullptr;
};

struct GuestQueue {
    uint32_t magic = kQueueMagic;
    std::string label;
    bool serial = true;
    bool is_singleton = false;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    std::deque<QItem> items;
    int suspended = 0;
    bool shutting_down = false;
    int user_refs = 1;
    bool worker_started = false;
    bool worker_joined = false;
    bool delete_on_worker_exit = false;
    pthread_t worker_tid{};

    GuestQueue(const char *lbl, bool is_ser, bool singleton)
        : label(lbl ? lbl : ""), serial(is_ser), is_singleton(singleton) {
        ::pthread_mutex_init(&mu, nullptr);
        ::pthread_cond_init(&cv, nullptr);
    }
    ~GuestQueue() {
        for (auto &it : items)
            if (it.is_block && it.block)
                _Block_release(it.block);
        ::pthread_mutex_destroy(&mu);
        ::pthread_cond_destroy(&cv);
    }
};

struct GuestSemaphore {
    uint32_t magic = kSemMagic;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int64_t value = 0;
    int waiters = 0;
    std::atomic<int> refs{1};

    GuestSemaphore() {
        ::pthread_mutex_init(&mu, nullptr);
        ::pthread_cond_init(&cv, nullptr);
    }
    ~GuestSemaphore() {
        ::pthread_mutex_destroy(&mu);
        ::pthread_cond_destroy(&cv);
    }
};

thread_local GuestQueue *t_current_queue = nullptr;

void run_qitem(QItem &it) {
    if (it.is_block) {
        GuestBlock b = it.block;
        if (b)
            invoke_guest_block(b);
        if (b)
            _Block_release(b);
    } else if (it.fn) {
        it.fn(it.ctx);
    }
}

void *serial_worker_main(void *arg) {
    GuestQueue *q = static_cast<GuestQueue *>(arg);
    ::pthread_mutex_lock(&q->mu);
    for (;;) {
        while ((q->items.empty() || q->suspended > 0) && !q->shutting_down)
            ::pthread_cond_wait(&q->cv, &q->mu);
        if (q->shutting_down)
            break;
        QItem it = q->items.front();
        q->items.pop_front();
        ::pthread_mutex_unlock(&q->mu);

        t_current_queue = q;
        run_qitem(it); // executed WITHOUT holding queue lock or registry lock
        t_current_queue = nullptr;

        ::pthread_mutex_lock(&q->mu);
    }
    // Shutdown: release any still-queued blocks and stop cleanly.
    while (!q->items.empty()) {
        QItem it = q->items.front();
        q->items.pop_front();
        if (it.is_block && it.block)
            _Block_release(it.block);
    }
    bool self_free = q->delete_on_worker_exit;
    ::pthread_mutex_unlock(&q->mu);
    if (self_free) {
        delete q; // joined by nobody else (released from own worker)
    }
    return nullptr;
}

void *global_worker_main(void *arg) {
    GuestQueue *q = static_cast<GuestQueue *>(arg);
    ::pthread_mutex_lock(&q->mu);
    for (;;) {
        while ((q->items.empty() || q->suspended > 0) && !q->shutting_down)
            ::pthread_cond_wait(&q->cv, &q->mu);
        if (q->shutting_down)
            break;
        QItem it = q->items.front();
        q->items.pop_front();
        ::pthread_mutex_unlock(&q->mu);

        t_current_queue = q;
        run_qitem(it);
        t_current_queue = nullptr;

        ::pthread_mutex_lock(&q->mu);
    }
    ::pthread_mutex_unlock(&q->mu);
    return nullptr;
}

GuestQueue *global_queue_instance() {
    static GuestQueue *q = [] {
        auto *g = new GuestQueue("com.apple.libdispatch-manager", false, true);
        for (int i = 0; i < 4; ++i) {
            pthread_t tid{};
            if (::pthread_create(&tid, nullptr, global_worker_main, g) != 0)
                std::abort();
            ::pthread_detach(tid); // process-lifetime pool workers
        }
        return g;
    }();
    return q;
}

GuestQueue *main_queue_instance() {
    static GuestQueue *q = new GuestQueue("com.apple.main-thread", true, true);
    return q;
}

struct SyncBlockCtx {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool done = false;
    GuestBlock block;
};

void sync_block_entry(void *p) {
    SyncBlockCtx *ctx = static_cast<SyncBlockCtx *>(p);
    GuestBlock b = ctx->block;
    invoke_guest_block(b);
    ::pthread_mutex_lock(&ctx->mu);
    ctx->done = true;
    ::pthread_cond_signal(&ctx->cv);
    ::pthread_mutex_unlock(&ctx->mu);
}

struct SyncFnCtx {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool done = false;
    void (*work)(void *);
    void *arg;
};

void sync_fn_entry(void *p) {
    SyncFnCtx *ctx = static_cast<SyncFnCtx *>(p);
    ctx->work(ctx->arg);
    ::pthread_mutex_lock(&ctx->mu);
    ctx->done = true;
    ::pthread_cond_signal(&ctx->cv);
    ::pthread_mutex_unlock(&ctx->mu);
}

void enqueue_func_item(GuestQueue *q, void (*fn)(void *), void *ctx) {
    QItem it;
    it.is_block = false;
    it.fn = fn;
    it.ctx = ctx;
    ::pthread_mutex_lock(&q->mu);
    if (!q->shutting_down)
        q->items.push_back(it);
    ::pthread_cond_signal(&q->cv);
    ::pthread_mutex_unlock(&q->mu);
}

bool is_self_sync_deadlock(GuestQueue *q) {
    if (q == t_current_queue)
        return true;
    if (q->serial && q->worker_started && ::pthread_equal(q->worker_tid, ::pthread_self()))
        return true;
    return false;
}

[[noreturn]] void abort_self_sync() {
    std::fputs("macho-run: dispatch_sync to current serial queue would deadlock\n", stderr);
    std::fflush(stderr);
    std::abort();
}

} // namespace

void *wrap_dispatch_queue_create(const char *label, void *attr) {
    if (attr != nullptr)
        return nullptr; // use dispatch_get_global_queue for concurrent execution
    GuestQueue *q = new (std::nothrow) GuestQueue(label, true, false);
    if (!q)
        return nullptr;
    if (::pthread_create(&q->worker_tid, nullptr, serial_worker_main, q) != 0) {
        delete q;
        return nullptr;
    }
    q->worker_started = true;
    return q;
}

void *wrap_dispatch_get_global_queue(long priority, unsigned long flags) {
    (void)priority; // single shared 4-worker pool (priorities share pool)
    (void)flags;
    return global_queue_instance();
}

void *wrap_dispatch_get_main_queue() { return main_queue_instance(); }

void wrap_dispatch_async(void *queue, void *block) {
    if (!queue || !block)
        return;
    auto *q = static_cast<GuestQueue *>(queue);
    if (q->magic != kQueueMagic)
        return;
    auto b = _Block_copy(block);
    if (!b)
        return;
    QItem it;
    it.is_block = true;
    it.block = b;
    bool pushed = false;
    ::pthread_mutex_lock(&q->mu);
    if (!q->shutting_down) {
        q->items.push_back(it);
        pushed = true;
    }
    ::pthread_cond_signal(&q->cv);
    ::pthread_mutex_unlock(&q->mu);
    if (!pushed)
        _Block_release(b);
}

void wrap_dispatch_sync(void *queue, void *block) {
    if (!queue || !block)
        return;
    auto *q = static_cast<GuestQueue *>(queue);
    if (q->magic != kQueueMagic)
        return;
    if (is_self_sync_deadlock(q))
        abort_self_sync();

    SyncBlockCtx ctx;
    ::pthread_mutex_init(&ctx.mu, nullptr);
    ::pthread_cond_init(&ctx.cv, nullptr);
    ctx.done = false;
    ctx.block = block; // stack block valid while caller blocks until done

    enqueue_func_item(q, sync_block_entry, &ctx);

    ::pthread_mutex_lock(&ctx.mu);
    while (!ctx.done)
        ::pthread_cond_wait(&ctx.cv, &ctx.mu);
    ::pthread_mutex_unlock(&ctx.mu);
    ::pthread_cond_destroy(&ctx.cv);
    ::pthread_mutex_destroy(&ctx.mu);
}

void wrap_dispatch_async_f(void *queue, void *context, void (*work)(void *)) {
    if (!queue || !work)
        return;
    auto *q = static_cast<GuestQueue *>(queue);
    if (q->magic != kQueueMagic)
        return;
    enqueue_func_item(q, work, context);
}

void wrap_dispatch_sync_f(void *queue, void *context, void (*work)(void *)) {
    if (!queue || !work)
        return;
    auto *q = static_cast<GuestQueue *>(queue);
    if (q->magic != kQueueMagic)
        return;
    if (is_self_sync_deadlock(q))
        abort_self_sync();

    SyncFnCtx ctx;
    ::pthread_mutex_init(&ctx.mu, nullptr);
    ::pthread_cond_init(&ctx.cv, nullptr);
    ctx.done = false;
    ctx.work = work;
    ctx.arg = context;
    enqueue_func_item(q, sync_fn_entry, &ctx);

    ::pthread_mutex_lock(&ctx.mu);
    while (!ctx.done)
        ::pthread_cond_wait(&ctx.cv, &ctx.mu);
    ::pthread_mutex_unlock(&ctx.mu);
    ::pthread_cond_destroy(&ctx.cv);
    ::pthread_mutex_destroy(&ctx.mu);
}

void wrap_dispatch_suspend(void *queue) {
    if (!queue)
        return;
    auto *q = static_cast<GuestQueue *>(queue);
    if (q->magic != kQueueMagic)
        return;
    ::pthread_mutex_lock(&q->mu);
    q->suspended++;
    ::pthread_mutex_unlock(&q->mu);
}

void wrap_dispatch_resume(void *queue) {
    if (!queue)
        return;
    auto *q = static_cast<GuestQueue *>(queue);
    if (q->magic != kQueueMagic)
        return;
    ::pthread_mutex_lock(&q->mu);
    if (q->suspended > 0)
        q->suspended--;
    if (q->suspended == 0)
        ::pthread_cond_broadcast(&q->cv);
    ::pthread_mutex_unlock(&q->mu);
}

void wrap_dispatch_retain(void *object) {
    if (!object)
        return;
    uint32_t magic = *static_cast<uint32_t *>(object);
    if (magic == kSemMagic) {
        auto *s = static_cast<GuestSemaphore *>(object);
        s->refs.fetch_add(1, std::memory_order_relaxed);
    } else if (magic == kQueueMagic) {
        auto *q = static_cast<GuestQueue *>(object);
        ::pthread_mutex_lock(&q->mu);
        if (!q->is_singleton && !q->shutting_down)
            q->user_refs++;
        ::pthread_mutex_unlock(&q->mu);
    }
}

void wrap_dispatch_release(void *object) {
    if (!object)
        return;
    uint32_t magic = *static_cast<uint32_t *>(object);
    if (magic == kSemMagic) {
        auto *s = static_cast<GuestSemaphore *>(object);
        if (s->refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete s;
        return;
    }
    if (magic != kQueueMagic)
        return;
    auto *q = static_cast<GuestQueue *>(object);
    if (q->is_singleton)
        return; // main/global queues are process-lifetime objects

    bool join_worker = false;
    bool free_on_worker = false;
    pthread_t wtid{};
    ::pthread_mutex_lock(&q->mu);
    if (q->user_refs == 0) {
        ::pthread_mutex_unlock(&q->mu);
        return;
    }
    q->user_refs--;
    if (q->user_refs == 0) {
        q->shutting_down = true;
        if (q->worker_started && !q->worker_joined) {
            q->worker_joined = true;
            wtid = q->worker_tid;
            if (::pthread_equal(::pthread_self(), wtid)) {
                q->delete_on_worker_exit = true;
                free_on_worker = true;
            } else {
                join_worker = true;
            }
        }
    }
    ::pthread_cond_broadcast(&q->cv);
    ::pthread_mutex_unlock(&q->mu);

    if (join_worker) {
        ::pthread_join(wtid, nullptr); // waits until worker exited & tasks stopped
        delete q;
    } else {
        (void)free_on_worker;
    }
}

void wrap_dispatch_main() {
    GuestQueue *q = main_queue_instance();
    ::pthread_mutex_lock(&q->mu);
    for (;;) {
        while ((q->items.empty() || q->suspended > 0) && !q->shutting_down)
            ::pthread_cond_wait(&q->cv, &q->mu);
        if (q->shutting_down) {
            ::pthread_mutex_unlock(&q->mu);
            std::abort(); // main queue is never expected to shut down
        }
        QItem it = q->items.front();
        q->items.pop_front();
        ::pthread_mutex_unlock(&q->mu);

        t_current_queue = q;
        run_qitem(it);
        t_current_queue = nullptr;

        ::pthread_mutex_lock(&q->mu);
    }
}

void *wrap_dispatch_semaphore_create(intptr_t value) {
    if (value < 0)
        return nullptr;
    auto *s = new (std::nothrow) GuestSemaphore();
    if (!s)
        return nullptr;
    s->value = static_cast<int64_t>(value);
    return static_cast<void *>(s);
}

intptr_t wrap_dispatch_semaphore_wait(void *sem, uint64_t timeout) {
    if (!sem)
        return 1;
    auto *s = static_cast<GuestSemaphore *>(sem);
    if (s->magic != kSemMagic)
        return 1;
    ::pthread_mutex_lock(&s->mu);
    if (s->value > 0) {
        s->value--;
        ::pthread_mutex_unlock(&s->mu);
        return 0;
    }
    if (timeout == 0) { // DISPATCH_TIME_NOW
        ::pthread_mutex_unlock(&s->mu);
        return 1;
    }
    s->waiters++;
    bool ok = false;
    if (timeout == UINT64_MAX) { // DISPATCH_TIME_FOREVER
        while (s->value <= 0)
            ::pthread_cond_wait(&s->cv, &s->mu);
        s->value--;
        ok = true;
    } else {
        // Per D11 spec: non-zero/non-FOREVER timeout is a RELATIVE nanosecond timeout.
        struct timespec now;
        ::clock_gettime(CLOCK_REALTIME, &now);
        uint64_t add_ns = timeout;
        uint64_t sec_add = add_ns / 1000000000ULL;
        long nsec_add = static_cast<long>(add_ns % 1000000000ULL);
        now.tv_sec += static_cast<time_t>(sec_add);
        now.tv_nsec += nsec_add;
        if (now.tv_nsec >= 1000000000L) {
            now.tv_sec += 1;
            now.tv_nsec -= 1000000000L;
        }
        int rc = 0;
        while (s->value <= 0) {
            rc = ::pthread_cond_timedwait(&s->cv, &s->mu, &now);
            if (rc == ETIMEDOUT && s->value <= 0)
                break;
        }
        if (s->value > 0) {
            s->value--;
            ok = true;
        }
    }
    s->waiters--;
    ::pthread_mutex_unlock(&s->mu);
    return ok ? 0 : 1;
}

intptr_t wrap_dispatch_semaphore_signal(void *sem) {
    if (!sem)
        return 0;
    auto *s = static_cast<GuestSemaphore *>(sem);
    if (s->magic != kSemMagic)
        return 0;
    ::pthread_mutex_lock(&s->mu);
    bool woke = (s->waiters > 0);
    s->value++;
    ::pthread_cond_signal(&s->cv);
    ::pthread_mutex_unlock(&s->mu);
    return woke ? 1 : 0;
}

void wrap_dispatch_semaphore_release(void *sem) {
    wrap_dispatch_release(sem);
}

int wrap_guest_thread_live_count() {
    return g_live_managed_gt.load(std::memory_order_relaxed);
}

} // namespace guest_threading
