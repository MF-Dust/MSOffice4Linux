/*
 * M4.5 diagnostic tracer for Objective-C object lifetime (UAF / over-release).
 *
 * Diagnostic-only dylib injected via DYLD_INSERT_LIBRARIES. Never linked into
 * Darling or Office.
 *
 * Env vars:
 *   UAF_TRACE_CLASS  - comma-separated class names for full RR history (optional)
 *   UAF_TRACE_OUT    - output report path (default: /tmp/uaf_trace.log)
 *   UAF_TRACE_ZOMBIE - if "1", skip free on dealloc for UAF_TRACE_CLASS
 *   UAF_TRACE_ALL    - if "1", also record every NSObject dealloc in a ring buffer
 *                      and dump matches for RDI/R12 on SIGSEGV/SIGBUS/SIGTRAP.
 */

#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <execinfo.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

extern "C" {
id _objc_rootRetain(id obj);
void _objc_rootRelease(id obj);
id _objc_rootAutorelease(id obj);
void _objc_rootDealloc(id obj);
size_t _objc_rootRetainCount(id obj);
}

enum EventKind : uint8_t {
    EVT_RETAIN = 2,
    EVT_RELEASE = 3,
    EVT_AUTORELEASE = 4,
    EVT_DEALLOC = 5,
    EVT_OVER_RELEASE = 6,
};

struct TraceEvent {
    EventKind kind;
    int rc_after;
    int nframes;
    uint32_t seq;
    void *frames[14];
};

struct ObjHistory {
    const char *cls_name;
    bool deallocated;
    uint32_t total_events;
    uint32_t head;
    TraceEvent events[24];
};

struct DeallocEntry {
    uintptr_t obj;
    const char *cls_name;
    uint32_t seq;
    uint32_t nframes;
    void *frames[12];
};

static const uint32_t RING_SIZE = 131072;
static DeallocEntry *g_ring = nullptr;
static uint32_t g_ring_idx = 0;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static std::unordered_map<uintptr_t, ObjHistory *> *g_hist = nullptr;
static uint32_t g_seq = 0;
static int g_out_fd = -1;
static bool g_zombie = false;
static bool g_trace_all = false;
static bool g_reported = false;
static uint64_t g_hook_calls = 0;
static thread_local bool t_in_hook = false;

static IMP g_orig_nsobject_dealloc = nullptr;
static struct sigaction g_prev_segv = {};

struct ClassHook {
    Class cls;
    const char *name;
    IMP orig_retain;
    IMP orig_release;
    IMP orig_autorelease;
    IMP orig_dealloc;
};

static std::vector<ClassHook> *g_hooks = nullptr;

static const char *kind_str(EventKind k) {
    switch (k) {
        case EVT_RETAIN: return "RETAIN";
        case EVT_RELEASE: return "RELEASE";
        case EVT_AUTORELEASE: return "AUTORELEASE";
        case EVT_DEALLOC: return "DEALLOC";
        case EVT_OVER_RELEASE: return "OVER_RELEASE";
    }
    return "?";
}

static void write_all(int fd, const char *s) {
    size_t len = strlen(s);
    while (len > 0) {
        ssize_t n = write(fd, s, len);
        if (n <= 0) break;
        s += n;
        len -= n;
    }
}

static void dump_images(int fd) {
    char buf[1024];
    write_all(fd, "=== IMAGES ===\n");
    uint32_t count = _dyld_image_count();
    for (uint32_t i = 0; i < count; i++) {
        const struct mach_header *hdr = _dyld_get_image_header(i);
        intptr_t slide = _dyld_get_image_vmaddr_slide(i);
        const char *name = _dyld_get_image_name(i);
        snprintf(buf, sizeof(buf), "IMAGE %u base=0x%lx slide=0x%lx path=%s\n",
                 i, (unsigned long)hdr, (unsigned long)slide, name ? name : "?");
        write_all(fd, buf);
    }
    write_all(fd, "=== END_IMAGES ===\n");
}

static void dump_history(id obj, ObjHistory *h, const char *reason, const TraceEvent *trigger) {
    if (g_out_fd < 0) return;
    char buf[512];
    snprintf(buf, sizeof(buf), "\n=== UAF_TRACE_HIT reason=%s obj=%p class=%s total_events=%u ===\n",
             reason, (void *)obj, h ? h->cls_name : "?", h ? h->total_events : 0);
    write_all(g_out_fd, buf);

    auto dump_evt = [&](const TraceEvent &e, int idx) {
        snprintf(buf, sizeof(buf), "[%d] seq=%u %s rc=%d\n",
                 idx, e.seq, kind_str(e.kind), e.rc_after);
        write_all(g_out_fd, buf);
        for (int f = 0; f < e.nframes; f++) {
            snprintf(buf, sizeof(buf), "  FRAME %p\n", e.frames[f]);
            write_all(g_out_fd, buf);
        }
    };

    if (h) {
        uint32_t n = h->total_events < 24 ? h->total_events : 24;
        uint32_t start = h->total_events < 24 ? 0 : h->head;
        for (uint32_t i = 0; i < n; i++) {
            dump_evt(h->events[(start + i) % 24], (int)i);
        }
    }
    if (trigger) {
        write_all(g_out_fd, "--- TRIGGER ---\n");
        dump_evt(*trigger, -1);
    }
    if (!g_reported) {
        g_reported = true;
        dump_images(g_out_fd);
    }
    fsync(g_out_fd);
}

static void record_dealloc_ring(id self) {
    if (!g_ring) return;
    uint32_t slot = __atomic_fetch_add(&g_ring_idx, 1, __ATOMIC_RELAXED) % RING_SIZE;
    DeallocEntry *e = &g_ring[slot];
    e->obj = (uintptr_t)self;
    e->cls_name = class_getName(object_getClass(self));
    e->seq = __atomic_add_fetch(&g_seq, 1, __ATOMIC_RELAXED);
    void *raw[16];
    int n = backtrace(raw, 16);
    int out = 0;
    for (int i = 1; i < n && out < 12; i++) e->frames[out++] = raw[i];
    e->nframes = (uint32_t)out;
}

static void dump_ring_matches(uintptr_t target, const char *label) {
    if (!g_ring || g_out_fd < 0 || target < 0x1000) return;
    char buf[512];
    int found = 0;
    for (uint32_t i = 0; i < RING_SIZE; i++) {
        DeallocEntry *e = &g_ring[i];
        if (e->obj == target) {
            found++;
            snprintf(buf, sizeof(buf),
                     "\n=== RING_MATCH %s obj=0x%lx class=%s seq=%u ===\n",
                     label, (unsigned long)target, e->cls_name ? e->cls_name : "?", e->seq);
            write_all(g_out_fd, buf);
            for (uint32_t f = 0; f < e->nframes; f++) {
                snprintf(buf, sizeof(buf), "  FRAME %p\n", e->frames[f]);
                write_all(g_out_fd, buf);
            }
        }
    }
    snprintf(buf, sizeof(buf), "RING_SCAN %s target=0x%lx matches=%d total_deallocs=%u hook_calls=%llu\n",
             label, (unsigned long)target, found, g_ring_idx, (unsigned long long)g_hook_calls);
    write_all(g_out_fd, buf);
}

static void segv_handler(int sig, siginfo_t *info, void *uctx) {
    if (g_out_fd >= 0 && uctx) {
        ucontext_t *uc = (ucontext_t *)uctx;
        uintptr_t rdi = (uintptr_t)uc->uc_mcontext->__ss.__rdi;
        uintptr_t rsi = (uintptr_t)uc->uc_mcontext->__ss.__rsi;
        uintptr_t rip = (uintptr_t)uc->uc_mcontext->__ss.__rip;
        uintptr_t r12 = (uintptr_t)uc->uc_mcontext->__ss.__r12;
        uintptr_t rbx = (uintptr_t)uc->uc_mcontext->__ss.__rbx;
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "=== CRASH sig=%d si_addr=%p RIP=0x%lx RDI=0x%lx RSI=0x%lx RBX=0x%lx R12=0x%lx ===\n",
                 sig, info ? info->si_addr : nullptr,
                 (unsigned long)rip, (unsigned long)rdi, (unsigned long)rsi,
                 (unsigned long)rbx, (unsigned long)r12);
        write_all(g_out_fd, buf);

        if (g_hist) {
            for (uintptr_t cand : {rdi, rbx, r12}) {
                auto it = g_hist->find(cand);
                if (it != g_hist->end()) {
                    dump_history((id)cand, it->second, "CRASH_CANDIDATE", nullptr);
                }
            }
        }
        dump_ring_matches(rdi, "RDI");
        dump_ring_matches(rbx, "RBX");
        dump_ring_matches(r12, "R12");
        if (!g_reported) {
            g_reported = true;
            dump_images(g_out_fd);
        }
        fsync(g_out_fd);
    }
    if (g_prev_segv.sa_sigaction && (g_prev_segv.sa_flags & SA_SIGINFO)) {
        g_prev_segv.sa_sigaction(sig, info, uctx);
        return;
    }
    _exit(128 + sig);
}

static void capture_event(TraceEvent *e, EventKind kind, int rc_after) {
    e->kind = kind;
    e->rc_after = rc_after;
    e->seq = __atomic_add_fetch(&g_seq, 1, __ATOMIC_RELAXED);
    void *raw[18];
    int n = backtrace(raw, 18);
    int out = 0;
    for (int i = 2; i < n && out < 14; i++) e->frames[out++] = raw[i];
    e->nframes = out;
}

static ClassHook *find_hook(Class cls) {
    if (!g_hooks) return nullptr;
    for (Class c = cls; c; c = class_getSuperclass(c)) {
        for (auto &hk : *g_hooks) {
            if (hk.cls == c) return &hk;
        }
    }
    return nullptr;
}

static id hook_retain(id self, SEL _cmd) {
    if (t_in_hook) return _objc_rootRetain(self);
    t_in_hook = true;
    __atomic_add_fetch(&g_hook_calls, 1, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_lock);
    auto it = g_hist->find((uintptr_t)self);
    if (it != g_hist->end() && it->second->deallocated) {
        TraceEvent trig;
        capture_event(&trig, EVT_OVER_RELEASE, -1);
        dump_history(self, it->second, "RETAIN_AFTER_DEALLOC", &trig);
        pthread_mutex_unlock(&g_lock);
        t_in_hook = false;
        return self;
    }
    id ret = _objc_rootRetain(self);
    int rc = (int)_objc_rootRetainCount(self);
    ObjHistory *h = (it == g_hist->end()) ? (ObjHistory *)calloc(1, sizeof(ObjHistory)) : it->second;
    if (it == g_hist->end()) {
        h->cls_name = class_getName(object_getClass(self));
        (*g_hist)[(uintptr_t)self] = h;
    }
    TraceEvent *e = &h->events[h->head];
    h->head = (h->head + 1) % 24;
    h->total_events++;
    capture_event(e, EVT_RETAIN, rc);
    pthread_mutex_unlock(&g_lock);
    t_in_hook = false;
    return ret;
}

static id hook_autorelease(id self, SEL _cmd) {
    if (t_in_hook) return _objc_rootAutorelease(self);
    t_in_hook = true;
    __atomic_add_fetch(&g_hook_calls, 1, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_lock);
    auto it = g_hist->find((uintptr_t)self);
    if (it != g_hist->end() && it->second->deallocated) {
        TraceEvent trig;
        capture_event(&trig, EVT_OVER_RELEASE, -1);
        dump_history(self, it->second, "AUTORELEASE_AFTER_DEALLOC", &trig);
        pthread_mutex_unlock(&g_lock);
        t_in_hook = false;
        return self;
    }
    int rc = (int)_objc_rootRetainCount(self);
    ObjHistory *h = (it == g_hist->end()) ? (ObjHistory *)calloc(1, sizeof(ObjHistory)) : it->second;
    if (it == g_hist->end()) {
        h->cls_name = class_getName(object_getClass(self));
        (*g_hist)[(uintptr_t)self] = h;
    }
    TraceEvent *e = &h->events[h->head];
    h->head = (h->head + 1) % 24;
    h->total_events++;
    capture_event(e, EVT_AUTORELEASE, rc);
    pthread_mutex_unlock(&g_lock);
    id ret = _objc_rootAutorelease(self);
    t_in_hook = false;
    return ret;
}

static void hook_release(id self, SEL _cmd) {
    if (t_in_hook) { _objc_rootRelease(self); return; }
    t_in_hook = true;
    __atomic_add_fetch(&g_hook_calls, 1, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_lock);
    auto it = g_hist->find((uintptr_t)self);
    if (it != g_hist->end() && it->second->deallocated) {
        TraceEvent trig;
        capture_event(&trig, EVT_OVER_RELEASE, -1);
        dump_history(self, it->second, "RELEASE_AFTER_DEALLOC", &trig);
        fprintf(stderr, "UAF_TRACE_HIT RELEASE_AFTER_DEALLOC obj=%p class=%s\n",
                (void *)self, it->second->cls_name);
        pthread_mutex_unlock(&g_lock);
        t_in_hook = false;
        if (!g_zombie) _objc_rootRelease(self);
        return;
    }
    ObjHistory *h = (it == g_hist->end()) ? (ObjHistory *)calloc(1, sizeof(ObjHistory)) : it->second;
    if (it == g_hist->end()) {
        h->cls_name = class_getName(object_getClass(self));
        (*g_hist)[(uintptr_t)self] = h;
    }
    int rc_before = (int)_objc_rootRetainCount(self);
    TraceEvent *e = &h->events[h->head];
    h->head = (h->head + 1) % 24;
    h->total_events++;
    capture_event(e, EVT_RELEASE, rc_before - 1);
    pthread_mutex_unlock(&g_lock);
    t_in_hook = false;

    _objc_rootRelease(self);
}

static void hook_dealloc(id self, SEL _cmd) {
    if (t_in_hook) {
        ClassHook *hk = find_hook(object_getClass(self));
        if (hk && hk->orig_dealloc) ((void(*)(id, SEL))hk->orig_dealloc)(self, _cmd);
        return;
    }
    t_in_hook = true;
    __atomic_add_fetch(&g_hook_calls, 1, __ATOMIC_RELAXED);
    if (g_trace_all) record_dealloc_ring(self);
    pthread_mutex_lock(&g_lock);
    auto it = g_hist->find((uintptr_t)self);
    ObjHistory *h = (it == g_hist->end()) ? (ObjHistory *)calloc(1, sizeof(ObjHistory)) : it->second;
    if (it == g_hist->end()) {
        h->cls_name = class_getName(object_getClass(self));
        (*g_hist)[(uintptr_t)self] = h;
    }
    if (h->deallocated) {
        TraceEvent trig;
        capture_event(&trig, EVT_OVER_RELEASE, 0);
        dump_history(self, h, "DOUBLE_DEALLOC", &trig);
        fprintf(stderr, "UAF_TRACE_HIT DOUBLE_DEALLOC obj=%p class=%s\n",
                (void *)self, h->cls_name);
        pthread_mutex_unlock(&g_lock);
        t_in_hook = false;
        return;
    }
    h->deallocated = true;
    TraceEvent *e = &h->events[h->head];
    h->head = (h->head + 1) % 24;
    h->total_events++;
    capture_event(e, EVT_DEALLOC, 0);
    pthread_mutex_unlock(&g_lock);
    t_in_hook = false;

    if (!g_zombie) {
        pthread_mutex_lock(&g_lock);
        g_hist->erase((uintptr_t)self);
        pthread_mutex_unlock(&g_lock);
        ClassHook *hk = find_hook(object_getClass(self));
        if (hk && hk->orig_dealloc) {
            ((void(*)(id, SEL))hk->orig_dealloc)(self, _cmd);
        } else {
            _objc_rootDealloc(self);
        }
    }
}

static void hook_nsobject_dealloc(id self, SEL _cmd) {
    if (!t_in_hook && g_trace_all) {
        t_in_hook = true;
        record_dealloc_ring(self);
        t_in_hook = false;
    }
    ((void(*)(id, SEL))g_orig_nsobject_dealloc)(self, _cmd);
}

static void install_hooks_for_class(const char *cname) {
    Class cls = objc_getClass(cname);
    if (!cls) {
        fprintf(stderr, "UAF_TRACE: class %s not found\n", cname);
        return;
    }
    ClassHook hk = {};
    hk.cls = cls;
    hk.name = strdup(cname);

    Method mr = class_getInstanceMethod(cls, @selector(retain));
    Method ml = class_getInstanceMethod(cls, @selector(release));
    Method ma = class_getInstanceMethod(cls, @selector(autorelease));
    Method md = class_getInstanceMethod(cls, @selector(dealloc));

    hk.orig_retain = mr ? method_getImplementation(mr) : nullptr;
    hk.orig_release = ml ? method_getImplementation(ml) : nullptr;
    hk.orig_autorelease = ma ? method_getImplementation(ma) : nullptr;
    hk.orig_dealloc = md ? method_getImplementation(md) : nullptr;

    class_replaceMethod(cls, @selector(retain), (IMP)hook_retain, "@@:");
    class_replaceMethod(cls, @selector(release), (IMP)hook_release, "v@:");
    class_replaceMethod(cls, @selector(autorelease), (IMP)hook_autorelease, "@@:");
    class_replaceMethod(cls, @selector(dealloc), (IMP)hook_dealloc, "v@:");

    g_hooks->push_back(hk);
    fprintf(stderr, "UAF_TRACE: hooked %s (%p)\n", cname, (void *)cls);
}

__attribute__((constructor))
static void uaf_trace_init() {
    g_hist = new std::unordered_map<uintptr_t, ObjHistory *>();
    g_hooks = new std::vector<ClassHook>();

    const char *out = getenv("UAF_TRACE_OUT");
    if (!out || !*out) out = "/tmp/uaf_trace.log";
    g_out_fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    const char *z = getenv("UAF_TRACE_ZOMBIE");
    g_zombie = (z && strcmp(z, "1") == 0);

    const char *a = getenv("UAF_TRACE_ALL");
    g_trace_all = (a && strcmp(a, "1") == 0);

    if (g_trace_all) {
        g_ring = (DeallocEntry *)calloc(RING_SIZE, sizeof(DeallocEntry));
        Class nso = objc_getClass("NSObject");
        Method md = class_getInstanceMethod(nso, @selector(dealloc));
        g_orig_nsobject_dealloc = md ? method_getImplementation(md) : nullptr;
        if (g_orig_nsobject_dealloc) {
            class_replaceMethod(nso, @selector(dealloc), (IMP)hook_nsobject_dealloc, "v@:");
        }
    }

    const char *spec = getenv("UAF_TRACE_CLASS");
    if (spec && *spec) {
        char *copy = strdup(spec);
        for (char *tok = strtok(copy, ","); tok; tok = strtok(nullptr, ",")) {
            install_hooks_for_class(tok);
        }
        free(copy);
    }

    struct sigaction sa = {};
    sa.sa_sigaction = segv_handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &g_prev_segv);
    sigaction(SIGBUS, &sa, nullptr);
    fprintf(stderr, "UAF_TRACE: loaded out=%s zombie=%d all=%d\n", out, (int)g_zombie, (int)g_trace_all);
}
