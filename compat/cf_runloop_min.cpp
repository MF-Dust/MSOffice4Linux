// Minimal CFRunLoop, Timer, Source (context 0), Observer and local
// CFNotificationCenter implementation backed by host pthread mutex/condvars
// (CLOCK_MONOTONIC) and the standalone cf_object.c registry.
//
// Lock discipline:
//  - g_mu protects every run-loop, timer, source, observer and notification
//    center field, plus the global live-loop list.
//  - Never call guest callbacks (callout, perform, schedule, cancel, release,
//    notification callback), CFRelease (except inside non-reentrant helper
//    epilogues outside locks) or _Block_release while holding g_mu.
//  - cf_object.c drops its own registry lock before running finalizers, so a
//    short CFRetain / cf_lookup-retain under g_mu cannot reenter this module.
#include "cf_runloop_min.h"
extern "C" {
#include "cf_internal.h"
}
#include "blocks_runtime/Block.h"
#include "blocks_runtime/Block_private.h"

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <time.h>
#include <vector>

enum {
    kKindRL = 9010,
    kKindTimer = 9011,
    kKindSource = 9012,
    kKindObserver = 9013,
    kKindNC = 9014
};

static_assert(static_cast<int>(CG_LAYER) < kKindRL, "custom cf kinds must not collide with built-in kinds");
static_assert(offsetof(CFRunLoopSourceContext, version) == 0, "source ctx version");
static_assert(offsetof(CFRunLoopSourceContext, info) == 8, "source ctx info");
static_assert(offsetof(CFRunLoopSourceContext, retain) == 16, "source ctx retain");
static_assert(offsetof(CFRunLoopSourceContext, release) == 24, "source ctx release");
static_assert(offsetof(CFRunLoopSourceContext, copyDescription) == 32, "source ctx copyDescription");
static_assert(offsetof(CFRunLoopSourceContext, equal) == 40, "source ctx equal");
static_assert(offsetof(CFRunLoopSourceContext, hash) == 48, "source ctx hash");
static_assert(offsetof(CFRunLoopSourceContext, schedule) == 56, "source ctx schedule");
static_assert(offsetof(CFRunLoopSourceContext, cancel) == 64, "source ctx cancel");
static_assert(offsetof(CFRunLoopSourceContext, perform) == 72, "source ctx perform");
static_assert(sizeof(CFRunLoopSourceContext) == 80, "source ctx size");
static_assert(offsetof(CFRunLoopTimerContext, version) == 0, "timer ctx version");
static_assert(offsetof(CFRunLoopTimerContext, info) == 8, "timer ctx info");
static_assert(offsetof(CFRunLoopTimerContext, retain) == 16, "timer ctx retain");
static_assert(offsetof(CFRunLoopTimerContext, release) == 24, "timer ctx release");
static_assert(offsetof(CFRunLoopTimerContext, copyDescription) == 32, "timer ctx copyDescription");
static_assert(sizeof(CFRunLoopTimerContext) == 40, "timer ctx size");
static_assert(sizeof(CFRunLoopObserverContext) == sizeof(CFRunLoopTimerContext), "observer ctx size");

CFStringRef kCFRunLoopDefaultMode = NULL;
CFStringRef kCFRunLoopCommonModes = NULL;

using CtxReleaseFn = void (*)(const void *);

struct CtxBox {
    void *info;
    CtxReleaseFn release_fn;
    int uses;               // callbacks currently holding info outside g_mu
    bool owned;             // context info reference not yet released
    bool release_pending;   // release requested; waiting for uses to reach 0
};

// ctxbox_*_locked helpers run with g_mu held. The returned release_fn (if any)
// must be called by the caller AFTER dropping g_mu.
CtxReleaseFn ctxbox_request_release_locked(CtxBox &b, const void **rel_arg) {
    b.release_pending = true;
    if (b.owned && b.uses == 0) {
        b.owned = false;
        b.release_pending = false;
        if (b.release_fn) {
            *rel_arg = b.info;
            return b.release_fn;
        }
    }
    return NULL;
}

bool ctxbox_acquire_locked(CtxBox &b, void **out_info) {
    if (!b.owned)
        return false;
    ++b.uses;
    *out_info = b.info;
    return true;
}

void ctxbox_init(CtxBox &b, const void *info,
                 const void *(*retain_cb)(const void *),
                 CtxReleaseFn release_cb, bool has_context) {
    // Called during object construction before cf_publish: no lock needed and
    // context->retain runs outside any internal lock.
    b.info = has_context && retain_cb && info ? const_cast<void *>(retain_cb(info)) : const_cast<void *>(info);
    b.release_fn = has_context ? release_cb : NULL;
    b.uses = 0;
    b.owned = has_context;
    b.release_pending = false;
}

CtxReleaseFn ctxbox_end_use_locked(CtxBox &b, const void **rel_arg) {
    if (b.uses > 0)
        --b.uses;
    if (b.uses == 0 && b.release_pending && b.owned) {
        b.owned = false;
        b.release_pending = false;
        if (b.release_fn) {
            *rel_arg = b.info;
            return b.release_fn;
        }
    }
    return NULL;
}

struct __CFRunLoopTimer {
    struct cf_object base;
    bool valid;
    bool firing;
    CFTimeInterval interval;
    CFIndex order;
    double next_mono; // CLOCK_MONOTONIC seconds
    CFRunLoopTimerCallBack callout;
    void *block; // owned _Block_copy reference (timer handler) or NULL
    CFRunLoopTimerContext ctx;
    CtxBox box;
};

struct __CFRunLoopSource {
    struct cf_object base;
    bool valid;
    bool signaled;
    CFIndex order;
    CFRunLoopSourceContext ctx;
    CtxBox box;
};

struct __CFRunLoopObserver {
    struct cf_object base;
    bool valid;
    CFOptionFlags activities;
    Boolean repeats;
    CFIndex order;
    CFRunLoopObserverCallBack callout;
    void *block; // owned _Block_copy reference or NULL
    CFRunLoopObserverContext ctx;
    CtxBox box;
};

struct RLTimerSlot {
    CFRunLoopTimerRef timer;
    CFStringRef mode; // retained copy
};

struct RLSourceSlot {
    CFRunLoopSourceRef source;
    CFStringRef mode; // retained copy
};

struct RLObserverSlot {
    CFRunLoopObserverRef obs;
    CFStringRef mode; // retained copy
};

struct RLBlockItem {
    void *block;      // owned _Block_copy reference
    CFStringRef mode; // retained copy
};

struct __CFRunLoop {
    struct cf_object base;
    pthread_cond_t cv; // CLOCK_MONOTONIC
    pthread_t thread_tid;
    struct __CFRunLoop *prev, *next; // global live list, protected by g_mu
    CFStringRef current_mode;        // owned ref while run_loop_common active, else NULL
    bool waiting;
    bool stop_requested;
    RLTimerSlot *timers;
    size_t ntimers, ctimers;
    RLSourceSlot *sources;
    size_t nsources, csources;
    RLObserverSlot *observers;
    size_t nobservers, cobservers;
    RLBlockItem *blocks;
    size_t nblocks, cblocks;
};

struct NotifEntry {
    const void *observer; // borrowed opaque token, never mutated
    CFNotificationCallback cb;
    CFStringRef name;     // retained copy or NULL (wildcard)
    const void *object;   // borrowed filter; NULL matches any object
    CFNotificationSuspensionBehavior behavior;
    bool active;          // only field mutated after registration (under g_mu)
};

struct __CFNotificationCenter {
    struct cf_object base;
    NotifEntry **entries; // tombstones (active=false) stay allocated until finalize
    size_t nentries, centries;
};

namespace {

pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
struct __CFRunLoop *g_loops_head = nullptr;
pthread_once_t g_once = PTHREAD_ONCE_INIT;
pthread_key_t g_loop_key;
pthread_t g_main_host_tid;
CFRunLoopRef g_main_loop = nullptr; // process-lifetime +1 ref on main loop
CFNotificationCenterRef g_local_center = nullptr; // process-lifetime singleton
pthread_once_t g_nc_once = PTHREAD_ONCE_INIT;

struct Lock {
    Lock() { pthread_mutex_lock(&g_mu); }
    ~Lock() { pthread_mutex_unlock(&g_mu); }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
};

double mono_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

struct timespec mono_timespec(double t) {
    if (t < 0)
        t = 0;
    struct timespec ts;
    ts.tv_sec = (time_t)t;
    ts.tv_nsec = (long)((t - (double)ts.tv_sec) * 1e9);
    if (ts.tv_nsec < 0)
        ts.tv_nsec = 0;
    if (ts.tv_nsec >= 1000000000L)
        ts.tv_nsec = 999999999L;
    return ts;
}

bool mode_equal(CFStringRef a, CFStringRef b) {
    // CFEqual on CFStrings only compares kind/length/UTF-16 buffers and never
    // calls guest code or acquires g_mu.
    return a == b || (a && b && CFEqual(a, b));
}

bool is_main_thread(void) {
    return pthread_equal(pthread_self(), g_main_host_tid) != 0;
}

void loop_tsd_dtor(void *p) {
    if (p)
        CFRelease((CFTypeRef)p);
}

void init_globals_once(void) {
    g_main_host_tid = pthread_self();
    if (pthread_key_create(&g_loop_key, loop_tsd_dtor) != 0)
        std::abort();
    kCFRunLoopDefaultMode = CFStringCreateWithCString(NULL, "kCFRunLoopDefaultMode", kCFStringEncodingUTF8);
    kCFRunLoopCommonModes = CFStringCreateWithCString(NULL, "kCFRunLoopCommonModes", kCFStringEncodingUTF8);
}

void ensure_globals(void) {
    pthread_once(&g_once, init_globals_once);
}

template <typename T>
bool grow_array(T **arr, size_t *cap, size_t need) {
    if (*cap >= need)
        return true;
    size_t nc = *cap ? *cap * 2 : 8;
    if (nc < need)
        nc = need;
    T *p = static_cast<T *>(realloc(*arr, nc * sizeof(T)));
    if (!p)
        return false;
    *arr = p;
    *cap = nc;
    return true;
}

void release_refs(const std::vector<CFTypeRef> &refs) {
    for (CFTypeRef r : refs)
        if (r)
            CFRelease(r);
}

void invoke_block0(void *b) {
    if (b) {
        auto *layout = static_cast<struct Block_layout *>(b);
        layout->invoke(b);
    }
}

void invoke_block1(void *b, void *arg1) {
    if (b) {
        auto *layout = static_cast<struct Block_layout *>(b);
        layout->invoke(b, arg1);
    }
}

void invoke_observer_block(void *b, CFRunLoopObserverRef obs, CFRunLoopActivity activity) {
    if (b) {
        auto *layout = static_cast<struct Block_layout *>(b);
        layout->invoke(b, obs, activity);
    }
}

// ---- Slot helpers (g_mu held) --------------------------------------------

size_t remove_timer_slots_locked(struct __CFRunLoop *rl, CFRunLoopTimerRef timer,
                                 CFStringRef mode, bool any_mode,
                                 std::vector<CFTypeRef> &rel) {
    size_t removed = 0;
    for (size_t i = 0; i < rl->ntimers;) {
        if ((!timer || rl->timers[i].timer == timer) &&
            (any_mode || mode_equal(rl->timers[i].mode, mode))) {
            rel.push_back(rl->timers[i].timer);
            rel.push_back(rl->timers[i].mode);
            rl->timers[i] = rl->timers[rl->ntimers - 1];
            --rl->ntimers;
            ++removed;
        } else {
            ++i;
        }
    }
    if (removed)
        pthread_cond_broadcast(&rl->cv);
    return removed;
}

size_t remove_source_slots_locked(struct __CFRunLoop *rl, struct __CFRunLoopSource *s,
                                  CFStringRef mode, bool any_mode,
                                  bool call_cancel,
                                  std::vector<CFRunLoopRef> &cancel_loops,
                                  std::vector<CFStringRef> &cancel_modes,
                                  std::vector<CFTypeRef> &rel) {
    size_t removed = 0;
    for (size_t i = 0; i < rl->nsources;) {
        if (rl->sources[i].source == (CFRunLoopSourceRef)s &&
            (any_mode || mode_equal(rl->sources[i].mode, mode))) {
            if (call_cancel && s->ctx.cancel) {
                CFRetain(rl); // keep loop alive while cancel runs outside lock
                cancel_loops.push_back(rl);
                cancel_modes.push_back(rl->sources[i].mode); // ownership moved from slot
            } else {
                rel.push_back(rl->sources[i].mode);
            }
            rel.push_back(rl->sources[i].source);
            rl->sources[i] = rl->sources[rl->nsources - 1];
            --rl->nsources;
            ++removed;
        } else {
            ++i;
        }
    }
    if (removed)
        pthread_cond_broadcast(&rl->cv);
    return removed;
}

size_t remove_observer_slots_locked(struct __CFRunLoop *rl, CFRunLoopObserverRef obs,
                                    CFStringRef mode, bool any_mode,
                                    std::vector<CFTypeRef> &rel) {
    size_t removed = 0;
    for (size_t i = 0; i < rl->nobservers;) {
        if ((!obs || rl->observers[i].obs == obs) &&
            (any_mode || mode_equal(rl->observers[i].mode, mode))) {
            rel.push_back(rl->observers[i].obs);
            rel.push_back(rl->observers[i].mode);
            rl->observers[i] = rl->observers[rl->nobservers - 1];
            --rl->nobservers;
            ++removed;
        } else {
            ++i;
        }
    }
    if (removed)
        pthread_cond_broadcast(&rl->cv);
    return removed;
}

void broadcast_timer_loops_locked(CFRunLoopTimerRef timer) {
    for (struct __CFRunLoop *l = g_loops_head; l; l = l->next) {
        for (size_t i = 0; i < l->ntimers; ++i) {
            if (l->timers[i].timer == timer) {
                pthread_cond_broadcast(&l->cv);
                break;
            }
        }
    }
}

// ---- Finalizers (called by cf_release; never free(obj) here) ---------------

void finalize_rl(void *p) {
    auto *rl = static_cast<struct __CFRunLoop *>(p);
    std::vector<CFTypeRef> rel;
    std::vector<void *> blocks;
    CFStringRef cur_mode = NULL;
    {
        Lock lk;
        if (rl->prev)
            rl->prev->next = rl->next;
        else
            g_loops_head = rl->next;
        if (rl->next)
            rl->next->prev = rl->prev;
        rl->prev = rl->next = NULL;
        for (size_t i = 0; i < rl->ntimers; ++i) {
            rel.push_back(rl->timers[i].timer);
            rel.push_back(rl->timers[i].mode);
        }
        for (size_t i = 0; i < rl->nsources; ++i) {
            rel.push_back(rl->sources[i].source);
            rel.push_back(rl->sources[i].mode);
        }
        for (size_t i = 0; i < rl->nobservers; ++i) {
            rel.push_back(rl->observers[i].obs);
            rel.push_back(rl->observers[i].mode);
        }
        for (size_t i = 0; i < rl->nblocks; ++i) {
            blocks.push_back(rl->blocks[i].block);
            rel.push_back(rl->blocks[i].mode);
        }
        cur_mode = rl->current_mode;
        rl->current_mode = NULL;
        rl->waiting = false;
        rl->ntimers = rl->nsources = rl->nobservers = rl->nblocks = 0;
        free(rl->timers); rl->timers = NULL;
        free(rl->sources); rl->sources = NULL;
        free(rl->observers); rl->observers = NULL;
        free(rl->blocks); rl->blocks = NULL;
        rl->ctimers = rl->csources = rl->cobservers = rl->cblocks = 0;
    }
    release_refs(rel);
    for (void *b : blocks)
        if (b)
            _Block_release(b);
    if (cur_mode)
        CFRelease(cur_mode);
    pthread_cond_destroy(&rl->cv);
}

void finalize_timer(void *p) {
    auto *t = static_cast<struct __CFRunLoopTimer *>(p);
    std::vector<CFTypeRef> rel;
    void *blk = NULL;
    CtxReleaseFn rel_fn = NULL;
    const void *rel_arg = NULL;
    {
        Lock lk;
        for (struct __CFRunLoop *l = g_loops_head; l; l = l->next)
            remove_timer_slots_locked(l, (CFRunLoopTimerRef)t, NULL, true, rel);
        rel_fn = ctxbox_request_release_locked(t->box, &rel_arg);
        blk = t->block;
        t->block = NULL;
    }
    release_refs(rel);
    if (rel_fn)
        rel_fn(rel_arg);
    if (blk)
        _Block_release(blk);
}

void finalize_source(void *p) {
    auto *s = static_cast<struct __CFRunLoopSource *>(p);
    std::vector<CFTypeRef> rel;
    CtxReleaseFn rel_fn = NULL;
    const void *rel_arg = NULL;
    {
        Lock lk;
        for (struct __CFRunLoop *l = g_loops_head; l; l = l->next) {
            size_t before = l->nsources;
            for (size_t i = 0; i < l->nsources;) {
                if (l->sources[i].source == (CFRunLoopSourceRef)s) {
                    rel.push_back(l->sources[i].source);
                    rel.push_back(l->sources[i].mode);
                    l->sources[i] = l->sources[l->nsources - 1];
                    --l->nsources;
                } else {
                    ++i;
                }
            }
            if (l->nsources != before)
                pthread_cond_broadcast(&l->cv);
        }
        rel_fn = ctxbox_request_release_locked(s->box, &rel_arg);
    }
    release_refs(rel);
    if (rel_fn)
        rel_fn(rel_arg);
}

void finalize_observer(void *p) {
    auto *o = static_cast<struct __CFRunLoopObserver *>(p);
    std::vector<CFTypeRef> rel;
    void *blk = NULL;
    CtxReleaseFn rel_fn = NULL;
    const void *rel_arg = NULL;
    {
        Lock lk;
        for (struct __CFRunLoop *l = g_loops_head; l; l = l->next)
            remove_observer_slots_locked(l, (CFRunLoopObserverRef)o, NULL, true, rel);
        rel_fn = ctxbox_request_release_locked(o->box, &rel_arg);
        blk = o->block;
        o->block = NULL;
    }
    release_refs(rel);
    if (rel_fn)
        rel_fn(rel_arg);
    if (blk)
        _Block_release(blk);
}

// ---- Run loop creation / lookup ------------------------------------------

CFRunLoopRef create_loop_object(pthread_t tid) {
    auto *rl = static_cast<struct __CFRunLoop *>(calloc(1, sizeof(struct __CFRunLoop)));
    if (!rl)
        return NULL;
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    if (pthread_cond_init(&rl->cv, &ca) != 0) {
        pthread_condattr_destroy(&ca);
        free(rl);
        return NULL;
    }
    pthread_condattr_destroy(&ca);
    rl->thread_tid = tid;
    cf_publish(&rl->base, static_cast<enum cf_kind>(kKindRL), finalize_rl);
    {
        Lock lk;
        rl->next = g_loops_head;
        if (g_loops_head)
            g_loops_head->prev = rl;
        g_loops_head = rl;
    }
    return rl;
}

CFRunLoopRef main_loop_instance(void) {
    ensure_globals();
    {
        Lock lk;
        if (g_main_loop)
            return g_main_loop;
    }
    CFRunLoopRef created = create_loop_object(g_main_host_tid);
    if (!created)
        return NULL;
    CFRunLoopRef result = NULL;
    bool drop_created = false;
    {
        Lock lk;
        if (!g_main_loop)
            g_main_loop = created;
        result = g_main_loop;
        drop_created = (result != created);
    }
    if (drop_created)
        CFRelease(created);
    return result;
}

bool mode_has_valid_timers(struct __CFRunLoop *rl, CFStringRef mode) {
    Lock lk;
    for (size_t i = 0; i < rl->ntimers; ++i) {
        auto *t = static_cast<struct __CFRunLoopTimer *>(
            cf_lookup(rl->timers[i].timer, static_cast<enum cf_kind>(kKindTimer), false));
        if (t && t->valid && mode_equal(rl->timers[i].mode, mode))
            return true;
    }
    return false;
}

bool mode_has_sources(struct __CFRunLoop *rl, CFStringRef mode) {
    Lock lk;
    for (size_t i = 0; i < rl->nsources; ++i) {
        auto *s = static_cast<struct __CFRunLoopSource *>(
            cf_lookup(rl->sources[i].source, static_cast<enum cf_kind>(kKindSource), false));
        if (s && s->valid && mode_equal(rl->sources[i].mode, mode))
            return true;
    }
    return false;
}

bool mode_is_empty_locked(struct __CFRunLoop *rl, CFStringRef mode) {
    for (size_t i = 0; i < rl->ntimers; ++i)
        if (mode_equal(rl->timers[i].mode, mode))
            return false;
    for (size_t i = 0; i < rl->nsources; ++i)
        if (mode_equal(rl->sources[i].mode, mode))
            return false;
    for (size_t i = 0; i < rl->nobservers; ++i)
        if (mode_equal(rl->observers[i].mode, mode))
            return false;
    for (size_t i = 0; i < rl->nblocks; ++i)
        if (mode_equal(rl->blocks[i].mode, mode))
            return false;
    return true;
}

bool has_ready_work_locked(struct __CFRunLoop *rl, CFStringRef mode, double now) {
    if (rl->stop_requested)
        return true;
    for (size_t i = 0; i < rl->nblocks; ++i)
        if (mode_equal(rl->blocks[i].mode, mode))
            return true;
    for (size_t i = 0; i < rl->ntimers; ++i) {
        auto *t = static_cast<struct __CFRunLoopTimer *>(
            cf_lookup(rl->timers[i].timer, static_cast<enum cf_kind>(kKindTimer), false));
        if (t && t->valid && !t->firing && t->next_mono <= now && mode_equal(rl->timers[i].mode, mode))
            return true;
    }
    for (size_t i = 0; i < rl->nsources; ++i) {
        auto *s = static_cast<struct __CFRunLoopSource *>(
            cf_lookup(rl->sources[i].source, static_cast<enum cf_kind>(kKindSource), false));
        if (s && s->valid && s->signaled && mode_equal(rl->sources[i].mode, mode))
            return true;
    }
    return false;
}

bool pop_and_run_one_block(struct __CFRunLoop *rl, CFStringRef mode) {
    void *blk = NULL;
    CFStringRef bmode = NULL;
    {
        Lock lk;
        for (size_t i = 0; i < rl->nblocks; ++i) {
            if (mode_equal(rl->blocks[i].mode, mode)) {
                blk = rl->blocks[i].block;
                bmode = rl->blocks[i].mode;
                if (i + 1 < rl->nblocks)
                    memmove(&rl->blocks[i], &rl->blocks[i + 1], (rl->nblocks - i - 1) * sizeof(RLBlockItem));
                --rl->nblocks;
                break;
            }
        }
    }
    if (!blk)
        return false;
    invoke_block0(blk);
    _Block_release(blk);
    if (bmode)
        CFRelease(bmode);
    return true;
}

bool run_one_due_timer(struct __CFRunLoop *rl, CFStringRef mode, double now) {
    CFRunLoopTimerRef tref = NULL;
    struct __CFRunLoopTimer *t = NULL;
    CFRunLoopTimerCallBack callout = NULL;
    void *blk_copy = NULL;
    void *info = NULL;
    bool has_ctx = false;
    {
        Lock lk;
        size_t best = rl->ntimers;
        for (size_t i = 0; i < rl->ntimers; ++i) {
            auto *cand = static_cast<struct __CFRunLoopTimer *>(
                cf_lookup(rl->timers[i].timer, static_cast<enum cf_kind>(kKindTimer), false));
            if (!cand || !cand->valid || cand->firing || cand->next_mono > now)
                continue;
            if (!mode_equal(rl->timers[i].mode, mode))
                continue;
            if (best == rl->ntimers) {
                best = i;
            } else {
                auto *prev = static_cast<struct __CFRunLoopTimer *>(cf_lookup(
                    rl->timers[best].timer, static_cast<enum cf_kind>(kKindTimer), false));
                if (prev && (cand->next_mono < prev->next_mono ||
                             (cand->next_mono == prev->next_mono && cand->order < prev->order)))
                    best = i;
            }
        }
        if (best == rl->ntimers)
            return false;
        t = static_cast<struct __CFRunLoopTimer *>(
            cf_lookup(rl->timers[best].timer, static_cast<enum cf_kind>(kKindTimer), false));
        tref = (CFRunLoopTimerRef)cf_lookup(rl->timers[best].timer, static_cast<enum cf_kind>(kKindTimer), true);
        if (!tref || !t)
            return false;
        t->firing = true;
        callout = t->callout;
        if (t->block)
            blk_copy = _Block_copy(t->block);
        has_ctx = ctxbox_acquire_locked(t->box, &info);
    }

    if (callout)
        callout(tref, info);
    else if (blk_copy)
        invoke_block1(blk_copy, tref);

    const void *rel_arg = NULL;
    CtxReleaseFn rel_fn = NULL;
    bool keep_valid = false;
    {
        Lock lk;
        t->firing = false;
        if (has_ctx)
            rel_fn = ctxbox_end_use_locked(t->box, &rel_arg);
        keep_valid = t->valid && t->interval > 0;
        if (keep_valid) {
            t->next_mono = mono_now() + t->interval;
            broadcast_timer_loops_locked(tref);
        }
    }
    if (rel_fn)
        rel_fn(rel_arg);
    if (blk_copy)
        _Block_release(blk_copy);
    // One-shot timers (interval <= 0) are auto-invalidated after firing.
    // CFRunLoopTimerInvalidate is idempotent if the callback already did it.
    if (!keep_valid)
        CFRunLoopTimerInvalidate(tref);
    CFRelease(tref);
    return true;
}

bool run_one_signaled_source(struct __CFRunLoop *rl, CFStringRef mode) {
    CFRunLoopSourceRef sref = NULL;
    struct __CFRunLoopSource *s = NULL;
    void (*perform_fn)(void *) = NULL;
    void *info = NULL;
    bool has_ctx = false;
    {
        Lock lk;
        for (size_t i = 0; i < rl->nsources; ++i) {
            s = static_cast<struct __CFRunLoopSource *>(
                cf_lookup(rl->sources[i].source, static_cast<enum cf_kind>(kKindSource), false));
            if (!s || !s->valid || !s->signaled || !mode_equal(rl->sources[i].mode, mode))
                continue;
            s->signaled = false; // consume signal even for context==NULL sources
            sref = (CFRunLoopSourceRef)cf_lookup(rl->sources[i].source, static_cast<enum cf_kind>(kKindSource), true);
            perform_fn = s->ctx.perform;
            has_ctx = ctxbox_acquire_locked(s->box, &info);
            break;
        }
    }
    if (!sref)
        return false;
    if (perform_fn)
        perform_fn(info);
    const void *rel_arg = NULL;
    CtxReleaseFn rel_fn = NULL;
    {
        Lock lk;
        if (has_ctx)
            rel_fn = ctxbox_end_use_locked(((struct __CFRunLoopSource *)sref)->box, &rel_arg);
    }
    if (rel_fn)
        rel_fn(rel_arg);
    CFRelease(sref);
    return true;
}

void notify_observers(struct __CFRunLoop *rl, CFStringRef mode, CFRunLoopActivity activity) {
    std::vector<CFRunLoopObserverRef> snap;
    {
        Lock lk;
        for (size_t i = 0; i < rl->nobservers; ++i) {
            auto *o = static_cast<struct __CFRunLoopObserver *>(
                cf_lookup(rl->observers[i].obs, static_cast<enum cf_kind>(kKindObserver), false));
            if (!o || !o->valid || !(o->activities & activity))
                continue;
            if (!mode_equal(rl->observers[i].mode, mode))
                continue;
            if (cf_lookup(rl->observers[i].obs, static_cast<enum cf_kind>(kKindObserver), true))
                snap.push_back(rl->observers[i].obs);
        }
    }
    // Sort ascending by immutable observer order (insertion sort on small N).
    for (size_t i = 1; i < snap.size(); ++i) {
        CFRunLoopObserverRef key = snap[i];
        CFIndex korder = ((struct __CFRunLoopObserver *)key)->order;
        size_t j = i;
        while (j > 0 && ((struct __CFRunLoopObserver *)snap[j - 1])->order > korder) {
            snap[j] = snap[j - 1];
            --j;
        }
        snap[j] = key;
    }

    for (CFRunLoopObserverRef oref : snap) {
        auto *o = (struct __CFRunLoopObserver *)oref;
        CFRunLoopObserverCallBack callout = NULL;
        void *blk_copy = NULL;
        void *info = NULL;
        bool has_ctx = false, ok = false, auto_inv = false;
        {
            Lock lk;
            if (o->valid) {
                ok = true;
                callout = o->callout;
                if (o->block)
                    blk_copy = _Block_copy(o->block);
                has_ctx = ctxbox_acquire_locked(o->box, &info);
                auto_inv = (o->repeats == false);
            }
        }
        if (ok) {
            if (callout)
                callout(oref, activity, info);
            else if (blk_copy)
                invoke_observer_block(blk_copy, oref, activity);
        }
        if (blk_copy)
            _Block_release(blk_copy);
        const void *rel_arg = NULL;
        CtxReleaseFn rel_fn = NULL;
        {
            Lock lk;
            if (has_ctx)
                rel_fn = ctxbox_end_use_locked(o->box, &rel_arg);
        }
        if (rel_fn)
            rel_fn(rel_arg);
        if (auto_inv)
            CFRunLoopObserverInvalidate(oref);
        CFRelease(oref);
    }
}

CFRunLoopRunResult run_loop_common(struct __CFRunLoop *rl, CFStringRef mode_in,
                                   CFTimeInterval seconds, Boolean return_after,
                                   bool forever) {
    CFStringRef mode = mode_in ? mode_in : kCFRunLoopDefaultMode;
    if (!mode)
        return kCFRunLoopRunFinished;
    CFStringRef new_mode_copy = CFStringCreateCopy(NULL, mode);
    if (!new_mode_copy)
        return kCFRunLoopRunFinished;

    CFStringRef prev_mode = NULL;
    {
        Lock lk;
        prev_mode = rl->current_mode;
        rl->current_mode = new_mode_copy;
        rl->stop_requested = false; // per-run stop flag like Apple per-run-data
    }

    double start_mono = mono_now();
    double end_mono = start_mono + (seconds > 0 ? seconds : 0.0);
    bool handled_any = false;

    auto finish = [&](CFRunLoopRunResult res) -> CFRunLoopRunResult {
        notify_observers(rl, mode, kCFRunLoopExit);
        CFStringRef to_release = NULL;
        {
            Lock lk;
            rl->current_mode = prev_mode;
            rl->waiting = false;
            to_release = new_mode_copy;
        }
        if (to_release)
            CFRelease(to_release);
        return res;
    };

    // Returns true if caller must return immediately with *res_out.
    auto after_handled = [&](bool from_timer_or_source, CFRunLoopRunResult *res_out) -> bool {
        bool stop = false;
        {
            Lock lk;
            if (rl->stop_requested) {
                rl->stop_requested = false;
                stop = true;
            }
        }
        if (stop) {
            *res_out = finish(kCFRunLoopRunStopped);
            return true;
        }
        if (return_after) {
            *res_out = finish(kCFRunLoopRunHandledSource);
            return true;
        }
        if (!forever && seconds <= 0 && from_timer_or_source) {
            *res_out = finish(kCFRunLoopRunHandledSource);
            return true;
        }
        return false;
    };

    notify_observers(rl, mode, kCFRunLoopEntry);

    for (;;) {
        CFRunLoopRunResult res = kCFRunLoopRunFinished;
        bool stop_now = false;
        {
            Lock lk;
            if (rl->stop_requested) {
                rl->stop_requested = false;
                stop_now = true;
            }
        }
        if (stop_now)
            return finish(kCFRunLoopRunStopped);

        if (mode_has_valid_timers(rl, mode)) {
            notify_observers(rl, mode, kCFRunLoopBeforeTimers);
            if (run_one_due_timer(rl, mode, mono_now())) {
                handled_any = true;
                if (after_handled(true, &res))
                    return res;
                continue;
            }
        }

        if (pop_and_run_one_block(rl, mode)) {
            handled_any = true;
            if (after_handled(false, &res))
                return res;
            continue;
        }

        if (mode_has_sources(rl, mode)) {
            notify_observers(rl, mode, kCFRunLoopBeforeSources);
            if (run_one_signaled_source(rl, mode)) {
                handled_any = true;
                if (after_handled(true, &res))
                    return res;
                continue;
            }
        }

        // No immediately handleable work in this mode.
        if (!forever && seconds <= 0)
            return finish(handled_any ? kCFRunLoopRunHandledSource : kCFRunLoopRunFinished);

        bool empty = false;
        {
            Lock lk;
            if (forever)
                empty = mode_is_empty_locked(rl, mode);
        }
        if (empty)
            return finish(kCFRunLoopRunFinished);

        double now = mono_now();
        if (!forever && now >= end_mono)
            return finish(kCFRunLoopRunTimedOut);

        notify_observers(rl, mode, kCFRunLoopBeforeWaiting);

        bool did_wait = false;
        {
            Lock lk;
            // Re-check under lock before sleeping (no lost wakeup: producers
            // mutate state and broadcast under g_mu).
            if (!rl->stop_requested && !has_ready_work_locked(rl, mode, mono_now())) {
                double wait_until = forever ? (now + 86400.0) : end_mono;
                for (size_t i = 0; i < rl->ntimers; ++i) {
                    auto *t = static_cast<struct __CFRunLoopTimer *>(cf_lookup(
                        rl->timers[i].timer, static_cast<enum cf_kind>(kKindTimer), false));
                    if (!t || !t->valid || t->firing || !mode_equal(rl->timers[i].mode, mode))
                        continue;
                    if (t->next_mono < wait_until)
                        wait_until = t->next_mono;
                }
                struct timespec ts = mono_timespec(wait_until);
                rl->waiting = true;
                pthread_cond_timedwait(&rl->cv, &g_mu, &ts);
                rl->waiting = false;
                did_wait = true;
            }
        }

        if (did_wait)
            notify_observers(rl, mode, kCFRunLoopAfterWaiting);
    }
}

} // namespace

__attribute__((constructor)) static void cf_runloop_min_bootstrap(void) {
    ensure_globals();
}

// ---- Public CFRunLoop API -------------------------------------------------

extern "C" {

CFTypeID CFRunLoopGetTypeID(void) { return (CFTypeID)kKindRL; }

CFRunLoopRef CFRunLoopGetCurrent(void) {
    ensure_globals();
    if (is_main_thread())
        return main_loop_instance();
    CFRunLoopRef rl = (CFRunLoopRef)pthread_getspecific(g_loop_key);
    if (rl)
        return rl;
    rl = create_loop_object(pthread_self());
    if (rl)
        pthread_setspecific(g_loop_key, rl);
    return rl;
}

CFRunLoopRef CFRunLoopGetMain(void) {
    return main_loop_instance();
}

CFRunLoopMode CFRunLoopCopyCurrentMode(CFRunLoopRef rl) {
    if (!cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
        return NULL;
    CFStringRef cur = NULL;
    {
        Lock lk;
        if (rl->current_mode)
            cur = CFStringCreateCopy(NULL, rl->current_mode);
    }
    return cur;
}

void CFRunLoopRun(void) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    if (!rl)
        return;
    (void)run_loop_common((struct __CFRunLoop *)rl, kCFRunLoopDefaultMode, 0, false, true);
}

CFRunLoopRunResult CFRunLoopRunInMode(CFRunLoopMode mode, CFTimeInterval seconds, Boolean returnAfterSourceHandled) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    if (!rl)
        return kCFRunLoopRunFinished;
    return run_loop_common((struct __CFRunLoop *)rl, mode, seconds, returnAfterSourceHandled, false);
}

Boolean CFRunLoopIsWaiting(CFRunLoopRef rl) {
    if (!cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
        return false;
    Lock lk;
    return rl->waiting ? 1 : 0;
}

void CFRunLoopWakeUp(CFRunLoopRef rl) {
    if (!cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
        return;
    Lock lk;
    pthread_cond_broadcast(&rl->cv);
}

void CFRunLoopStop(CFRunLoopRef rl) {
    if (!cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
        return;
    Lock lk;
    rl->stop_requested = true;
    pthread_cond_broadcast(&rl->cv);
}

void CFRunLoopPerformBlock(CFRunLoopRef rl, CFTypeRef mode, void *block) {
    if (!block || !cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
        return;
    CFStringRef m = (CFStringRef)mode;
    if (!m)
        m = kCFRunLoopDefaultMode;
    if (!m)
        return;
    void *copied = _Block_copy(block);
    CFStringRef mode_copy = CFStringCreateCopy(NULL, m);
    if (!copied || !mode_copy) {
        if (copied)
            _Block_release(copied);
        if (mode_copy)
            CFRelease(mode_copy);
        return;
    }
    bool queued = false;
    {
        Lock lk;
        if (grow_array(&rl->blocks, &rl->cblocks, rl->nblocks + 1)) {
            rl->blocks[rl->nblocks].block = copied;
            rl->blocks[rl->nblocks].mode = mode_copy;
            ++rl->nblocks;
            queued = true;
            pthread_cond_broadcast(&rl->cv);
        }
    }
    if (!queued) {
        _Block_release(copied);
        CFRelease(mode_copy);
    }
}

Boolean CFRunLoopContainsTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    if (!cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false) ||
        !cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return false;
    Lock lk;
    for (size_t i = 0; i < rl->ntimers; ++i)
        if (rl->timers[i].timer == timer && mode_equal(rl->timers[i].mode, mode))
            return true;
    return false;
}

void CFRunLoopAddTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    CFStringRef mode_copy = mode ? CFStringCreateCopy(NULL, mode) : NULL;
    if (!mode_copy)
        return;
    bool added = false;
    {
        Lock lk;
        auto *t = static_cast<struct __CFRunLoopTimer *>(
            cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false));
        if (t && t->valid && cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false)) {
            bool dup = false;
            for (size_t i = 0; i < rl->ntimers; ++i)
                if (rl->timers[i].timer == timer && mode_equal(rl->timers[i].mode, mode)) {
                    dup = true;
                    break;
                }
            if (!dup && grow_array(&rl->timers, &rl->ctimers, rl->ntimers + 1)) {
                CFRetain(timer);
                rl->timers[rl->ntimers].timer = timer;
                rl->timers[rl->ntimers].mode = mode_copy;
                ++rl->ntimers;
                added = true;
                pthread_cond_broadcast(&rl->cv);
            }
        }
    }
    if (!added)
        CFRelease(mode_copy);
}

void CFRunLoopRemoveTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    std::vector<CFTypeRef> rel;
    {
        Lock lk;
        if (mode && cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
            remove_timer_slots_locked((struct __CFRunLoop *)rl, timer, mode, false, rel);
    }
    release_refs(rel);
}

CFAbsoluteTime CFRunLoopGetNextTimerFireDate(CFRunLoopRef rl, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    if (!cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false) || !mode)
        return 0;
    double best = 0;
    bool found = false;
    {
        Lock lk;
        for (size_t i = 0; i < rl->ntimers; ++i) {
            auto *t = static_cast<struct __CFRunLoopTimer *>(
                cf_lookup(rl->timers[i].timer, static_cast<enum cf_kind>(kKindTimer), false));
            if (t && t->valid && mode_equal(rl->timers[i].mode, mode) && (!found || t->next_mono < best)) {
                best = t->next_mono;
                found = true;
            }
        }
    }
    return found ? (CFAbsoluteTimeGetCurrent() + (best - mono_now())) : 0.0;
}

// ---- Timer API ------------------------------------------------------------

CFTypeID CFRunLoopTimerGetTypeID(void) { return (CFTypeID)kKindTimer; }

CFRunLoopTimerRef CFRunLoopTimerCreate(CFAllocatorRef allocator, CFAbsoluteTime fireDate, CFTimeInterval interval,
                                      CFOptionFlags flags, CFIndex order, CFRunLoopTimerCallBack callout,
                                      CFRunLoopTimerContext *context) {
    (void)allocator; (void)flags; // flags accepted (0 expected); non-zero flags ignored by minimal subset
    auto *t = static_cast<struct __CFRunLoopTimer *>(calloc(1, sizeof(struct __CFRunLoopTimer)));
    if (!t)
        return NULL;
    double abs_now = CFAbsoluteTimeGetCurrent();
    double mono = mono_now();
    t->valid = true;
    t->firing = false;
    t->interval = interval;
    t->order = order;
    t->next_mono = mono + (fireDate - abs_now);
    t->callout = callout;
    t->block = NULL;
    if (context) {
        t->ctx = *context;
        ctxbox_init(t->box, context->info, context->retain, context->release, true);
        t->ctx.info = t->box.info;
    } else {
        memset(&t->ctx, 0, sizeof(t->ctx));
        ctxbox_init(t->box, NULL, NULL, NULL, false);
    }
    cf_publish(&t->base, static_cast<enum cf_kind>(kKindTimer), finalize_timer);
    return (CFRunLoopTimerRef)t;
}

CFRunLoopTimerRef CFRunLoopTimerCreateWithHandler(CFAllocatorRef allocator, CFAbsoluteTime fireDate,
                                                 CFTimeInterval interval, CFOptionFlags flags, CFIndex order,
                                                 void *block) {
    CFRunLoopTimerRef timer = CFRunLoopTimerCreate(allocator, fireDate, interval, flags, order, NULL, NULL);
    if (!timer || !block)
        return timer;
    void *copied = _Block_copy(block);
    if (!copied)
        return timer;
    auto *t = (struct __CFRunLoopTimer *)timer;
    {
        Lock lk;
        t->block = copied;
    }
    return timer;
}

CFAbsoluteTime CFRunLoopTimerGetNextFireDate(CFRunLoopTimerRef timer) {
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return 0;
    double nm;
    {
        Lock lk;
        nm = ((struct __CFRunLoopTimer *)timer)->next_mono;
    }
    return CFAbsoluteTimeGetCurrent() + (nm - mono_now());
}

void CFRunLoopTimerSetNextFireDate(CFRunLoopTimerRef timer, CFAbsoluteTime fireDate) {
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return;
    double nm = mono_now() + (fireDate - CFAbsoluteTimeGetCurrent());
    {
        Lock lk;
        auto *t = (struct __CFRunLoopTimer *)timer;
        if (!t->valid)
            return;
        t->next_mono = nm;
        broadcast_timer_loops_locked(timer);
    }
}

CFTimeInterval CFRunLoopTimerGetInterval(CFRunLoopTimerRef timer) {
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return 0;
    return ((struct __CFRunLoopTimer *)timer)->interval;
}

Boolean CFRunLoopTimerDoesRepeat(CFRunLoopTimerRef timer) {
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return false;
    return ((struct __CFRunLoopTimer *)timer)->interval > 0 ? 1 : 0;
}

CFIndex CFRunLoopTimerGetOrder(CFRunLoopTimerRef timer) {
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return 0;
    return ((struct __CFRunLoopTimer *)timer)->order;
}

void CFRunLoopTimerInvalidate(CFRunLoopTimerRef timer) {
    auto *t = static_cast<struct __CFRunLoopTimer *>(
        cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), true));
    if (!t)
        return;
    std::vector<CFTypeRef> rel;
    CtxReleaseFn rel_fn = NULL;
    const void *rel_arg = NULL;
    void *blk = NULL;
    {
        Lock lk;
        if (t->valid) {
            t->valid = false;
            for (struct __CFRunLoop *l = g_loops_head; l; l = l->next)
                remove_timer_slots_locked(l, timer, NULL, true, rel);
            rel_fn = ctxbox_request_release_locked(t->box, &rel_arg);
            blk = t->block;
            t->block = NULL;
        }
    }
    release_refs(rel);
    if (rel_fn)
        rel_fn(rel_arg);
    if (blk)
        _Block_release(blk);
    CFRelease(timer); // drop cf_lookup temporary retain
}

Boolean CFRunLoopTimerIsValid(CFRunLoopTimerRef timer) {
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return false;
    Lock lk;
    return ((struct __CFRunLoopTimer *)timer)->valid ? 1 : 0;
}

void CFRunLoopTimerGetContext(CFRunLoopTimerRef timer, CFRunLoopTimerContext *context) {
    if (!context)
        return;
    memset(context, 0, sizeof(*context));
    if (!cf_lookup(timer, static_cast<enum cf_kind>(kKindTimer), false))
        return;
    Lock lk;
    *context = ((struct __CFRunLoopTimer *)timer)->ctx;
}

// ---- Source API -----------------------------------------------------------

CFTypeID CFRunLoopSourceGetTypeID(void) { return (CFTypeID)kKindSource; }

CFRunLoopSourceRef CFRunLoopSourceCreate(CFAllocatorRef allocator, CFIndex order, CFRunLoopSourceContext *context) {
    (void)allocator;
    auto *s = static_cast<struct __CFRunLoopSource *>(calloc(1, sizeof(struct __CFRunLoopSource)));
    if (!s)
        return NULL;
    s->valid = true;
    s->signaled = false;
    s->order = order;
    if (context) {
        s->ctx = *context;
        ctxbox_init(s->box, context->info, context->retain, context->release, true);
        s->ctx.info = s->box.info;
    } else {
        memset(&s->ctx, 0, sizeof(s->ctx));
        ctxbox_init(s->box, NULL, NULL, NULL, false);
    }
    cf_publish(&s->base, static_cast<enum cf_kind>(kKindSource), finalize_source);
    return (CFRunLoopSourceRef)s;
}

CFIndex CFRunLoopSourceGetOrder(CFRunLoopSourceRef source) {
    if (!cf_lookup(source, static_cast<enum cf_kind>(kKindSource), false))
        return 0;
    return ((struct __CFRunLoopSource *)source)->order;
}

void CFRunLoopSourceInvalidate(CFRunLoopSourceRef source) {
    auto *s = static_cast<struct __CFRunLoopSource *>(
        cf_lookup(source, static_cast<enum cf_kind>(kKindSource), true));
    if (!s)
        return;
    std::vector<CFTypeRef> rel;
    std::vector<CFRunLoopRef> cancel_loops;
    std::vector<CFStringRef> cancel_modes;
    void *cancel_info = s->ctx.info; // immutable snapshot after create
    bool has_cancel_use = false;
    CtxReleaseFn rel_fn_now = NULL;
    const void *rel_arg_now = NULL;
    {
        Lock lk;
        if (s->valid) {
            s->valid = false;
            s->signaled = false;
            for (struct __CFRunLoop *l = g_loops_head; l; l = l->next)
                remove_source_slots_locked(l, s, NULL, true, true, cancel_loops, cancel_modes, rel);
            if (!cancel_loops.empty() && s->ctx.cancel)
                has_cancel_use = ctxbox_acquire_locked(s->box, &cancel_info);
            rel_fn_now = ctxbox_request_release_locked(s->box, &rel_arg_now);
        }
    }
    // Lock-free context.cancel callbacks and cleanup.
    void (*cancel_fn)(void *, CFRunLoopRef, CFRunLoopMode) = s->ctx.cancel;
    for (size_t i = 0; i < cancel_loops.size(); ++i)
        if (cancel_fn)
            cancel_fn(cancel_info, cancel_loops[i], cancel_modes[i]);
    for (CFStringRef m : cancel_modes)
        CFRelease(m);
    for (CFRunLoopRef l : cancel_loops)
        CFRelease(l);

    CtxReleaseFn rel_fn_after = NULL;
    const void *rel_arg_after = NULL;
    if (has_cancel_use) {
        Lock lk;
        rel_fn_after = ctxbox_end_use_locked(s->box, &rel_arg_after);
    }
    // At most one of rel_fn_now / rel_fn_after is non-NULL (exact-once release).
    if (rel_fn_now)
        rel_fn_now(rel_arg_now);
    if (rel_fn_after)
        rel_fn_after(rel_arg_after);
    release_refs(rel);
    CFRelease(source); // drop temporary cf_lookup retain
}

Boolean CFRunLoopSourceIsValid(CFRunLoopSourceRef source) {
    if (!cf_lookup(source, static_cast<enum cf_kind>(kKindSource), false))
        return false;
    Lock lk;
    return ((struct __CFRunLoopSource *)source)->valid ? 1 : 0;
}

void CFRunLoopSourceGetContext(CFRunLoopSourceRef source, CFRunLoopSourceContext *context) {
    if (!context)
        return;
    memset(context, 0, sizeof(*context));
    if (!cf_lookup(source, static_cast<enum cf_kind>(kKindSource), false))
        return;
    Lock lk;
    *context = ((struct __CFRunLoopSource *)source)->ctx;
}

void CFRunLoopSourceSignal(CFRunLoopSourceRef source) {
    if (!cf_lookup(source, static_cast<enum cf_kind>(kKindSource), false))
        return;
    Lock lk;
    auto *s = (struct __CFRunLoopSource *)source;
    if (!s->valid)
        return;
    s->signaled = true;
    for (struct __CFRunLoop *l = g_loops_head; l; l = l->next) {
        for (size_t i = 0; i < l->nsources; ++i) {
            if (l->sources[i].source == source) {
                pthread_cond_broadcast(&l->cv);
                break;
            }
        }
    }
}

// ---- RunLoop Source / Timer / Observer membership ------------------------

Boolean CFRunLoopContainsSource(CFRunLoopRef rl, CFRunLoopSourceRef source, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    if (!mode || !cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false) ||
        !cf_lookup(source, static_cast<enum cf_kind>(kKindSource), false))
        return false;
    Lock lk;
    for (size_t i = 0; i < rl->nsources; ++i)
        if (rl->sources[i].source == source && mode_equal(rl->sources[i].mode, mode))
            return true;
    return false;
}

void CFRunLoopAddSource(CFRunLoopRef rl, CFRunLoopSourceRef source, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    if (!mode)
        return;
    CFStringRef mode_copy = CFStringCreateCopy(NULL, mode);
    if (!mode_copy)
        return;
    auto *s = static_cast<struct __CFRunLoopSource *>(
        cf_lookup(source, static_cast<enum cf_kind>(kKindSource), false));
    bool added = false;
    void (*sched_fn)(void *, CFRunLoopRef, CFRunLoopMode) = NULL;
    void *sched_info = s ? s->ctx.info : NULL;
    bool has_sched_use = false;
    {
        Lock lk;
        if (s && s->valid && cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false)) {
            bool dup = false;
            for (size_t i = 0; i < rl->nsources; ++i)
                if (rl->sources[i].source == source && mode_equal(rl->sources[i].mode, mode)) {
                    dup = true;
                    break;
                }
            if (!dup && grow_array(&rl->sources, &rl->csources, rl->nsources + 1)) {
                CFRetain(source);
                rl->sources[rl->nsources].source = source;
                rl->sources[rl->nsources].mode = mode_copy;
                ++rl->nsources;
                added = true;
                pthread_cond_broadcast(&rl->cv);
                sched_fn = s->ctx.schedule;
                if (sched_fn)
                    has_sched_use = ctxbox_acquire_locked(s->box, &sched_info);
            }
        }
    }
    if (!added) {
        CFRelease(mode_copy);
        return;
    }
    if (sched_fn)
        sched_fn(sched_info, rl, mode);
    CtxReleaseFn rel_fn = NULL;
    const void *rel_arg = NULL;
    {
        Lock lk;
        if (has_sched_use)
            rel_fn = ctxbox_end_use_locked(s->box, &rel_arg);
    }
    if (rel_fn)
        rel_fn(rel_arg);
}

void CFRunLoopRemoveSource(CFRunLoopRef rl, CFRunLoopSourceRef source, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    if (!mode)
        return;
    std::vector<CFTypeRef> rel;
    std::vector<CFRunLoopRef> cancel_loops;
    std::vector<CFStringRef> cancel_modes;
    auto *s = static_cast<struct __CFRunLoopSource *>(
        cf_lookup(source, static_cast<enum cf_kind>(kKindSource), true));
    if (!s)
        return;
    void *cancel_info = s->ctx.info;
    bool has_cancel_use = false;
    {
        Lock lk;
        if (cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
            remove_source_slots_locked((struct __CFRunLoop *)rl, s, mode, false,
                                       true, cancel_loops, cancel_modes, rel);
        if (!cancel_loops.empty())
            has_cancel_use = ctxbox_acquire_locked(s->box, &cancel_info);
    }
    void (*cancel_fn)(void *, CFRunLoopRef, CFRunLoopMode) = s->ctx.cancel;
    for (size_t i = 0; i < cancel_loops.size(); ++i)
        if (cancel_fn)
            cancel_fn(cancel_info, cancel_loops[i], cancel_modes[i]);
    for (CFStringRef m : cancel_modes)
        CFRelease(m);
    for (CFRunLoopRef l : cancel_loops)
        CFRelease(l);
    const void *rel_arg = NULL;
    CtxReleaseFn rel_fn = NULL;
    {
        Lock lk;
        if (has_cancel_use)
            rel_fn = ctxbox_end_use_locked(s->box, &rel_arg);
    }
    if (rel_fn)
        rel_fn(rel_arg);
    release_refs(rel);
    CFRelease(source); // drop temporary cf_lookup retain
}

Boolean CFRunLoopContainsObserver(CFRunLoopRef rl, CFRunLoopObserverRef observer, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    if (!mode || !cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false) ||
        !cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false))
        return false;
    Lock lk;
    for (size_t i = 0; i < rl->nobservers; ++i)
        if (rl->observers[i].obs == observer && mode_equal(rl->observers[i].mode, mode))
            return true;
    return false;
}

void CFRunLoopAddObserver(CFRunLoopRef rl, CFRunLoopObserverRef observer, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    CFStringRef mode_copy = mode ? CFStringCreateCopy(NULL, mode) : NULL;
    if (!mode_copy)
        return;
    bool added = false;
    {
        Lock lk;
        auto *o = static_cast<struct __CFRunLoopObserver *>(
            cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false));
        if (o && o->valid && cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false)) {
            bool dup = false;
            for (size_t i = 0; i < rl->nobservers; ++i)
                if (rl->observers[i].obs == observer && mode_equal(rl->observers[i].mode, mode)) {
                    dup = true;
                    break;
                }
            if (!dup && grow_array(&rl->observers, &rl->cobservers, rl->nobservers + 1)) {
                CFRetain(observer);
                rl->observers[rl->nobservers].obs = observer;
                rl->observers[rl->nobservers].mode = mode_copy;
                ++rl->nobservers;
                added = true;
                pthread_cond_broadcast(&rl->cv);
            }
        }
    }
    if (!added)
        CFRelease(mode_copy);
}

void CFRunLoopRemoveObserver(CFRunLoopRef rl, CFRunLoopObserverRef observer, CFRunLoopMode mode) {
    if (!mode)
        mode = kCFRunLoopDefaultMode;
    std::vector<CFTypeRef> rel;
    {
        Lock lk;
        if (mode && cf_lookup(rl, static_cast<enum cf_kind>(kKindRL), false))
            remove_observer_slots_locked((struct __CFRunLoop *)rl, observer, mode, false, rel);
    }
    release_refs(rel);
}

// ---- Observer API ---------------------------------------------------------

CFTypeID CFRunLoopObserverGetTypeID(void) { return (CFTypeID)kKindObserver; }

CFRunLoopObserverRef CFRunLoopObserverCreate(CFAllocatorRef allocator, CFOptionFlags activities, Boolean repeats,
                                             CFIndex order, CFRunLoopObserverCallBack callout,
                                             CFRunLoopObserverContext *context) {
    (void)allocator;
    auto *o = static_cast<struct __CFRunLoopObserver *>(calloc(1, sizeof(struct __CFRunLoopObserver)));
    if (!o)
        return NULL;
    o->valid = true;
    o->activities = activities;
    o->repeats = repeats ? 1 : 0;
    o->order = order;
    o->callout = callout;
    o->block = NULL;
    if (context) {
        o->ctx = *context;
        ctxbox_init(o->box, context->info, context->retain, context->release, true);
        o->ctx.info = o->box.info;
    } else {
        memset(&o->ctx, 0, sizeof(o->ctx));
        ctxbox_init(o->box, NULL, NULL, NULL, false);
    }
    cf_publish(&o->base, static_cast<enum cf_kind>(kKindObserver), finalize_observer);
    return (CFRunLoopObserverRef)o;
}

CFRunLoopObserverRef CFRunLoopObserverCreateWithHandler(CFAllocatorRef allocator, CFOptionFlags activities,
                                                        Boolean repeats, CFIndex order, void *block) {
    CFRunLoopObserverRef obs = CFRunLoopObserverCreate(allocator, activities, repeats, order, NULL, NULL);
    if (!obs || !block)
        return obs;
    void *copied = _Block_copy(block);
    if (!copied)
        return obs;
    auto *o = (struct __CFRunLoopObserver *)obs;
    {
        Lock lk;
        o->block = copied;
    }
    return obs;
}

CFOptionFlags CFRunLoopObserverGetActivities(CFRunLoopObserverRef observer) {
    if (!cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false))
        return 0;
    return ((struct __CFRunLoopObserver *)observer)->activities;
}

Boolean CFRunLoopObserverDoesRepeat(CFRunLoopObserverRef observer) {
    if (!cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false))
        return false;
    return ((struct __CFRunLoopObserver *)observer)->repeats ? 1 : 0;
}

CFIndex CFRunLoopObserverGetOrder(CFRunLoopObserverRef observer) {
    if (!cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false))
        return 0;
    return ((struct __CFRunLoopObserver *)observer)->order;
}

void CFRunLoopObserverInvalidate(CFRunLoopObserverRef observer) {
    auto *o = static_cast<struct __CFRunLoopObserver *>(
        cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), true));
    if (!o)
        return;
    std::vector<CFTypeRef> rel;
    void *blk = NULL;
    CtxReleaseFn rel_fn = NULL;
    const void *rel_arg = NULL;
    {
        Lock lk;
        if (o->valid) {
            o->valid = false;
            for (struct __CFRunLoop *l = g_loops_head; l; l = l->next)
                remove_observer_slots_locked(l, observer, NULL, true, rel);
            rel_fn = ctxbox_request_release_locked(o->box, &rel_arg);
            blk = o->block;
            o->block = NULL;
        }
    }
    release_refs(rel);
    if (rel_fn)
        rel_fn(rel_arg);
    if (blk)
        _Block_release(blk);
    CFRelease(observer);
}

Boolean CFRunLoopObserverIsValid(CFRunLoopObserverRef observer) {
    if (!cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false))
        return false;
    Lock lk;
    return ((struct __CFRunLoopObserver *)observer)->valid ? 1 : 0;
}

void CFRunLoopObserverGetContext(CFRunLoopObserverRef observer, CFRunLoopObserverContext *context) {
    if (!context)
        return;
    memset(context, 0, sizeof(*context));
    if (!cf_lookup(observer, static_cast<enum cf_kind>(kKindObserver), false))
        return;
    Lock lk;
    *context = ((struct __CFRunLoopObserver *)observer)->ctx;
}

// ---- Local CFNotificationCenter ------------------------------------------

void finalize_nc(void *p) {
    auto *nc = static_cast<struct __CFNotificationCenter *>(p);
    std::vector<NotifEntry *> items;
    {
        Lock lk;
        for (size_t i = 0; i < nc->nentries; ++i)
            if (nc->entries[i])
                items.push_back(nc->entries[i]);
        free(nc->entries);
        nc->entries = NULL;
        nc->nentries = nc->centries = 0;
    }
    for (NotifEntry *e : items) {
        if (e->name)
            CFRelease(e->name);
        free(e);
    }
}

void init_local_center_once(void) {
    auto *nc = static_cast<struct __CFNotificationCenter *>(calloc(1, sizeof(struct __CFNotificationCenter)));
    if (!nc)
        return;
    cf_publish(&nc->base, static_cast<enum cf_kind>(kKindNC), finalize_nc);
    g_local_center = (CFNotificationCenterRef)nc;
}

CFTypeID CFNotificationCenterGetTypeID(void) { return (CFTypeID)kKindNC; }

CFNotificationCenterRef CFNotificationCenterGetLocalCenter(void) {
    pthread_once(&g_nc_once, init_local_center_once);
    return g_local_center; // borrowed process-lifetime singleton
}

void CFNotificationCenterAddObserver(CFNotificationCenterRef center, const void *observer,
                                     CFNotificationCallback callBack, CFStringRef name, const void *object,
                                     CFNotificationSuspensionBehavior suspensionBehavior) {
    if (!callBack || !cf_lookup(center, static_cast<enum cf_kind>(kKindNC), false))
        return;
    auto *e = static_cast<NotifEntry *>(calloc(1, sizeof(NotifEntry)));
    if (!e)
        return;
    e->observer = observer;
    e->cb = callBack;
    e->object = object;
    e->behavior = suspensionBehavior;
    e->active = true;
    if (name) {
        e->name = CFStringCreateCopy(NULL, name);
        if (!e->name) {
            free(e);
            return;
        }
    }
    bool added = false;
    auto *nc = (struct __CFNotificationCenter *)center;
    {
        Lock lk;
        if (grow_array(&nc->entries, &nc->centries, nc->nentries + 1)) {
            nc->entries[nc->nentries++] = e;
            added = true;
        }
    }
    if (!added) {
        if (e->name)
            CFRelease(e->name);
        free(e);
    }
}

void CFNotificationCenterRemoveObserver(CFNotificationCenterRef center, const void *observer,
                                        CFNotificationName name, const void *object) {
    if (!cf_lookup(center, static_cast<enum cf_kind>(kKindNC), false))
        return;
    auto *nc = (struct __CFNotificationCenter *)center;
    Lock lk;
    for (size_t i = 0; i < nc->nentries; ++i) {
        NotifEntry *e = nc->entries[i];
        if (!e || !e->active || e->observer != observer)
            continue;
        bool name_ok = (name == NULL) || (e->name && mode_equal(e->name, name));
        bool obj_ok = (object == NULL) || (e->object == object);
        if (name_ok && obj_ok)
            e->active = false; // tombstone; memory freed at center finalize
    }
}

void CFNotificationCenterRemoveEveryObserver(CFNotificationCenterRef center, const void *observer) {
    if (!cf_lookup(center, static_cast<enum cf_kind>(kKindNC), false))
        return;
    auto *nc = (struct __CFNotificationCenter *)center;
    Lock lk;
    for (size_t i = 0; i < nc->nentries; ++i) {
        NotifEntry *e = nc->entries[i];
        if (e && e->active && e->observer == observer)
            e->active = false;
    }
}

void CFNotificationCenterPostNotification(CFNotificationCenterRef center, CFNotificationName name, const void *object,
                                          CFDictionaryRef userInfo, Boolean deliverImmediately) {
    (void)deliverImmediately; // local center is never suspended: always synchronous
    if (!name || !cf_lookup(center, static_cast<enum cf_kind>(kKindNC), false))
        return;
    auto *nc = (struct __CFNotificationCenter *)center;
    std::vector<NotifEntry *> snap;
    {
        Lock lk;
        for (size_t i = 0; i < nc->nentries; ++i) {
            NotifEntry *e = nc->entries[i];
            if (!e || !e->active)
                continue;
            if (!(e->name == NULL || mode_equal(e->name, name)))
                continue;
            if (!(e->object == NULL || e->object == object))
                continue;
            snap.push_back(e);
        }
    }
    // Snapshot order = registration FIFO order. Before each callback, briefly
    // re-check active under g_mu so items removed earlier in this dispatch (by
    // a callback removing itself or another observer) are not called.
    for (NotifEntry *e : snap) {
        bool active = false;
        {
            Lock lk;
            active = e->active;
        }
        if (active)
            e->cb(center, const_cast<void *>(e->observer), name, object, userInfo);
    }
}

} // extern "C"
