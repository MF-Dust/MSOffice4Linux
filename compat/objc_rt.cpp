// Minimal Apple ABI Objective-C runtime prototype (x86_64 macOS ObjC 2 ABI).
// See reports/d14/d14-notes.md for layout references and verified offsets.
#include "objc_rt.h"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

constexpr uint64_t kFastDataMask = 0x00007ffffffffff8UL; // objc-runtime-new.h FAST_DATA_MASK
constexpr uint32_t kRoMeta = 1u << 0;                    // RO_META
constexpr uint32_t kSmallMethodListFlag = 0x80000000u;   // method_t::smallMethodListFlag
constexpr uint32_t kEntsizeMask = 0x0000fffcu;           // ~method_list_t FlagMask (0xffff0003)

// class_t (objc_class) field offsets (64-bit): isa@0, superclass@8, cache@16(16B), bits@32.
constexpr size_t kClsIsa = 0;
constexpr size_t kClsSuper = 8;
constexpr size_t kClsBits = 32;
constexpr size_t kClassSize = 40;

// class_ro_t offsets (64-bit): flags@0, instanceStart@4, instanceSize@8, reserved@12,
// ivarLayout/nonMetaclass@16, name@24, baseMethodList@32, baseProtocols@40, ivars@48.
constexpr size_t kRoFlags = 0;
constexpr size_t kRoInstanceStart = 4;
constexpr size_t kRoInstanceSize = 8;
constexpr size_t kRoName = 24;
constexpr size_t kRoBaseMethodList = 32;
constexpr size_t kRoIvars = 48;
constexpr size_t kRoSize = 72;

// ivar_t offsets (64-bit): offset@0, name@8, type@16, alignment_raw@24, size@28.
constexpr size_t kIvarListEntsize = 32;
// category_t offsets (64-bit): name@0, cls@8, instanceMethods@16, classMethods@24.
constexpr size_t kCatCls = 8;
constexpr size_t kCatInstanceMethods = 16;
constexpr size_t kCatClassMethods = 24;

uint32_t read_u32(const void *base, size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, static_cast<const unsigned char *>(base) + off, sizeof(v));
    return v;
}

int32_t read_i32(const void *base, size_t off) {
    int32_t v = 0;
    std::memcpy(&v, static_cast<const unsigned char *>(base) + off, sizeof(v));
    return v;
}

void *read_ptr(const void *base, size_t off) {
    void *v = nullptr;
    std::memcpy(&v, static_cast<const unsigned char *>(base) + off, sizeof(v));
    return v;
}

void write_ptr(void *base, size_t off, void *value) {
    std::memcpy(static_cast<unsigned char *>(base) + off, &value, sizeof(value));
}

struct MethodEntry {
    void *sel = nullptr; // interned SEL (also C-string pointer)
    std::string sel_name;
    std::string types;
    void *imp = nullptr;
};

struct IvarEntry {
    std::string name;
    std::string type;
    ptrdiff_t offset = 0;
};

struct ClassInfo {
    void *self_ptr = nullptr;     // class object address (non-meta) or metaclass address (meta)
    void *isa = nullptr;          // class_t->isa (metaclass pointer for non-meta)
    void *super_raw = nullptr;    // class_t->superclass (chain walked for method lookup)
    void *nonmeta_super = nullptr;// superclass class object for non-meta classes
    bool is_meta = false;
    ClassInfo *paired_nonmeta = nullptr; // for metaclass: its non-meta class ClassInfo
    std::string name;
    uint32_t instance_start = 0;
    uint32_t instance_size = 0;
    uint32_t ro_flags = 0;
    const void *image_key = nullptr;

    void *load_imp = nullptr;
    bool load_called = false;

    bool initialized = false;
    bool initializing = false;
    std::thread::id init_thread{};

    std::vector<std::unique_ptr<MethodEntry>> methods;
    std::vector<std::unique_ptr<IvarEntry>> ivars;
};

struct CategoryLoadEntry {
    void *cat_addr = nullptr;
    void *target_cls = nullptr; // class object passed as self to category +load
    void *imp = nullptr;
    const void *image_key = nullptr;
    std::string cat_name;
    bool load_called = false;
};

struct ObjRecord {
    size_t refs = 1;
    bool deallocating = false;
};

std::mutex g_mutex;
std::unordered_map<const void *, std::unique_ptr<ClassInfo>> g_class_storage; // owns all ClassInfo
std::unordered_map<const void *, ClassInfo *> g_by_ptr;                        // self_ptr -> ClassInfo
std::unordered_map<std::string, void *> g_by_name;                             // class name -> first Class*
std::vector<ClassInfo *> g_nonmeta_order;                                      // non-meta in registration order
std::vector<const void *> g_image_keys;                                        // registration order of images
std::unordered_set<const void *> g_seen_image_keys;
std::vector<CategoryLoadEntry> g_cat_loads;
std::unordered_set<const void *> g_applied_categories;
std::vector<std::pair<uintptr_t, uintptr_t>> g_image_ranges; // for pointer sanity checks
size_t g_duplicate_count = 0;
size_t g_name_conflict_count = 0;

std::mutex g_sel_mutex;
std::unordered_map<std::string, void *> g_sel_map;

std::mutex g_init_mutex;
std::condition_variable g_init_cv;

std::mutex g_obj_mutex;
std::unordered_map<void *, ObjRecord> g_objects;
std::unordered_set<void *> g_freed_objects;
uint64_t g_alloc_total = 0;
uint64_t g_free_total = 0;

struct ThreadPools {
    std::vector<std::vector<void *>> pools;
    ThreadPools() { pools.emplace_back(); } // base pool at index 0 never explicitly popped
};
thread_local ThreadPools t_pools;

using VoidImp = void (*)(void *, void *);

void fatal(const char *msg) {
    std::fputs(msg, stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);
    std::abort();
}

void fatal_sel(const char *fmt, const char *sel_name, const char *cls_name, const void *self_p) {
    std::fprintf(stderr, fmt, sel_name ? sel_name : "(null)",
                 cls_name ? cls_name : "(unknown)", self_p);
    std::fputc('\n', stderr);
    std::fflush(stderr);
    std::abort();
}

bool ptr_in_ranges(const void *p, size_t bytes) {
    if (g_image_ranges.empty())
        return true; // host unit tests without explicit image ranges
    uintptr_t lo = reinterpret_cast<uintptr_t>(p);
    if (lo > UINTPTR_MAX - bytes)
        return false;
    uintptr_t hi = lo + bytes;
    for (const auto &r : g_image_ranges)
        if (lo >= r.first && hi <= r.second)
            return true;
    return false;
}

bool valid_cstr_in_ranges(const char *s) {
    if (!s)
        return false;
    if (g_image_ranges.empty())
        return true;
    // Require the NUL terminator (within a reasonable bound) inside a mapped image range.
    for (size_t i = 0; i < 4096; ++i) {
        if (!ptr_in_ranges(s + i, 1))
            return false;
        if (s[i] == '\0')
            return true;
    }
    return false;
}

void *intern_sel(const char *name) {
    if (!name)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_sel_mutex);
    auto it = g_sel_map.find(name);
    if (it != g_sel_map.end())
        return it->second;
    size_t len = std::strlen(name) + 1;
    // Static BSS arena: addresses are permanent, need no free, and are never flagged
    // by LeakSanitizer. Pages are committed on demand (zero file size cost).
    static char sel_arena[4 * 1024 * 1024];
    static size_t sel_arena_used = 0;
    if (len > sizeof(sel_arena) - sel_arena_used) {
        std::fputs("objc_rt: selector intern arena exhausted\n", stderr);
        std::abort();
    }
    char *copy = sel_arena + sel_arena_used;
    sel_arena_used += len;
    std::memcpy(copy, name, len);
    // Never freed: selector pointers are stable for the process lifetime (even across
    // reset_for_testing) so pointer equality of SELs always implies string equality.
    void *sel_ptr = static_cast<void *>(copy);
    g_sel_map.emplace(std::string(copy), sel_ptr);
    return sel_ptr;
}

bool sel_equals(void *a, void *b) {
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    return std::strcmp(static_cast<const char *>(a), static_cast<const char *>(b)) == 0;
}

ClassInfo *find_cinfo_locked(const void *p) {
    if (!p)
        return nullptr;
    auto it = g_by_ptr.find(p);
    return it == g_by_ptr.end() ? nullptr : it->second;
}

MethodEntry *find_own_method_locked(ClassInfo *ci, const char *name) {
    if (!ci || !name)
        return nullptr;
    for (auto &m : ci->methods) {
        if (m->sel_name == name)
            return m.get();
    }
    return nullptr;
}

// Walk class_t.superclass chain starting from start_ci (matches lookUpImpOrForward).
MethodEntry *find_method_chain_locked(ClassInfo *start_ci, void *sel, int max_steps = 1024) {
    if (!sel)
        return nullptr;
    const char *sel_cstr = static_cast<const char *>(sel);
    ClassInfo *cur = start_ci;
    for (int step = 0; cur && step < max_steps; ++step) {
        for (auto &m : cur->methods) {
            if (m->sel == sel || (m->sel_name == sel_cstr))
                return m.get();
        }
        void *next_ptr = cur->super_raw;
        if (!next_ptr)
            return nullptr;
        cur = find_cinfo_locked(next_ptr);
    }
    return nullptr;
}

bool add_method_to_list(std::vector<std::unique_ptr<MethodEntry>> &vec,
                        void *raw_name, void *imp, const char *types, bool override_existing) {
    if (!raw_name || !imp)
        return false;
    const char *name_cstr = static_cast<const char *>(raw_name);
    void *is = intern_sel(name_cstr);
    if (!is)
        return false;
    std::string tstr = types ? types : "";
    for (auto &existing : vec) {
        if (existing->sel == is || existing->sel_name == name_cstr) {
            if (override_existing) {
                existing->sel = is;
                existing->types = tstr;
                existing->imp = imp;
            }
            return true;
        }
    }
    std::unique_ptr<MethodEntry> m = std::make_unique<MethodEntry>();
    m->sel = is;
    m->sel_name = name_cstr;
    m->types = tstr;
    m->imp = imp;
    vec.push_back(std::move(m));
    return true;
}

// Parse method_list_t from unrealized metadata (objc-runtime-new.h method_t big/small).
bool load_method_list(ClassInfo *ci, const void *mlist, bool override_existing,
                      std::string &err, void **load_imp_out = nullptr) {
    if (!mlist)
        return true;
    if (!ptr_in_ranges(mlist, 8)) {
        err = "ObjC method_list header outside mapped image ranges";
        return false;
    }
    uint32_t entsize_flags = read_u32(mlist, 0);
    uint32_t count = read_u32(mlist, 4);
    uint32_t entsize = entsize_flags & kEntsizeMask;
    bool small = (entsize_flags & kSmallMethodListFlag) != 0;
    if (count > 65536 || (small && (entsize < 12 || entsize > 256)) ||
        (!small && (entsize < 24 || entsize > 256))) {
        err = std::string("invalid ObjC method_list entsize/count in class ") + ci->name;
        return false;
    }
    if (!ptr_in_ranges(mlist, 8 + static_cast<size_t>(entsize) * count)) {
        err = std::string("ObjC method_list body outside mapped image ranges in ") + ci->name;
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const unsigned char *entry =
            static_cast<const unsigned char *>(mlist) + 8 + static_cast<size_t>(i) * entsize;
        const char *name_cstr = nullptr;
        const char *types = nullptr;
        void *imp = nullptr;
        if (!small) {
            name_cstr = static_cast<const char *>(read_ptr(entry, 0));
            types = static_cast<const char *>(read_ptr(entry, 8));
            imp = read_ptr(entry, 16);
        } else {
            // method_t::small: three RelativePointer int32 fields. Non-shared-cache
            // name field points to a selref slot holding the C-string selector name.
            int32_t name_off = read_i32(entry, 0);
            int32_t types_off = read_i32(entry, 4);
            int32_t imp_off = read_i32(entry, 8);
            const unsigned char *name_field = entry + name_off;
            if (!ptr_in_ranges(name_field, sizeof(void *))) {
                err = std::string("small method_t name rel offset out of range in ") + ci->name;
                return false;
            }
            const char *const *name_slot = reinterpret_cast<const char *const *>(name_field);
            name_cstr = *name_slot;
            types = reinterpret_cast<const char *>(entry + 4 + types_off);
            imp = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(entry + 8 + imp_off));
        }
        if (!valid_cstr_in_ranges(name_cstr)) {
            err = std::string("ObjC method name outside mapped ranges in ") + ci->name;
            return false;
        }
        if (types && !valid_cstr_in_ranges(types)) {
            err = std::string("ObjC method types encoding outside mapped ranges in ") + ci->name;
            return false;
        }
        if (name_cstr && std::strcmp(name_cstr, "load") == 0 && ci->is_meta && load_imp_out)
            *load_imp_out = imp;
        if (!add_method_to_list(ci->methods, const_cast<char *>(name_cstr), imp, types, override_existing)) {
            err = std::string("failed adding ObjC method in ") + ci->name;
            return false;
        }
    }
    return true;
}

bool load_ivar_list(ClassInfo *ci, const void *ilist, std::string &err) {
    if (!ilist)
        return true;
    if (!ptr_in_ranges(ilist, 8)) {
        err = "ObjC ivar_list header outside mapped image ranges";
        return false;
    }
    uint32_t entsize = read_u32(ilist, 0) & 0x0000ffffu;
    uint32_t count = read_u32(ilist, 4);
    if (entsize < kIvarListEntsize || entsize > 256 || count > 65536 ||
        !ptr_in_ranges(ilist, 8 + static_cast<size_t>(entsize) * count)) {
        err = std::string("invalid ObjC ivar_list in ") + ci->name;
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const unsigned char *entry =
            static_cast<const unsigned char *>(ilist) + 8 + static_cast<size_t>(i) * entsize;
        void *offset_ptr = read_ptr(entry, 0);
        const char *name = static_cast<const char *>(read_ptr(entry, 8));
        const char *type = static_cast<const char *>(read_ptr(entry, 16));
        if (!offset_ptr || !ptr_in_ranges(offset_ptr, 4) || !valid_cstr_in_ranges(name)) {
            err = std::string("invalid ObjC ivar entry in ") + ci->name;
            return false;
        }
        std::unique_ptr<IvarEntry> iv = std::make_unique<IvarEntry>();
        iv->name = name;
        iv->type = type ? type : "";
        iv->offset = static_cast<ptrdiff_t>(read_i32(offset_ptr, 0));
        ci->ivars.push_back(std::move(iv));
    }
    return true;
}

void ensure_initialized_nonmeta(ClassInfo *cls) {
    if (!cls || cls->is_meta)
        return;
    ClassInfo *sup = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        sup = find_cinfo_locked(cls->nonmeta_super);
        if (sup && sup->is_meta)
            sup = nullptr;
    }
    if (sup && sup != cls)
        ensure_initialized_nonmeta(sup);

    void *imp_to_call = nullptr;
    {
        std::unique_lock<std::mutex> lk(g_init_mutex);
        if (cls->initialized)
            return;
        if (cls->initializing) {
            if (cls->init_thread == std::this_thread::get_id())
                return; // re-entrant message to class from inside its own +initialize
            g_init_cv.wait(lk, [cls] { return cls->initialized || !cls->initializing; });
            if (cls->initialized)
                return;
        }
        cls->initializing = true;
        cls->init_thread = std::this_thread::get_id();
        // Darwin objc4 rule used here: run each class's own +initialize at most once;
        // if subclass has no own +initialize, parent +initialize is not repeated.
        std::lock_guard<std::mutex> glk(g_mutex);
        ClassInfo *meta = find_cinfo_locked(cls->isa);
        MethodEntry *me = find_own_method_locked(meta, "initialize");
        imp_to_call = me ? me->imp : nullptr;
    }

    if (imp_to_call)
        reinterpret_cast<VoidImp>(imp_to_call)(cls->self_ptr, intern_sel("initialize"));

    {
        std::lock_guard<std::mutex> lk(g_init_mutex);
        cls->initialized = true;
        cls->initializing = false;
    }
    g_init_cv.notify_all();
}

MethodEntry *lookup_method_for_dispatch(void *self_obj, void *sel, bool run_initialize) {
    void *isa_ptr = read_ptr(self_obj, kClsIsa);
    ClassInfo *start_ci = nullptr;
    ClassInfo *receiver_nonmeta = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        start_ci = find_cinfo_locked(isa_ptr);
        if (start_ci)
            receiver_nonmeta = start_ci->is_meta ? start_ci->paired_nonmeta : start_ci;
    }
    if (!start_ci)
        return nullptr; // caller prints diagnostic with self/isa

    if (run_initialize && sel) {
        const char *sn = static_cast<const char *>(sel);
        if (std::strcmp(sn, "initialize") != 0 && std::strcmp(sn, "load") != 0)
            ensure_initialized_nonmeta(receiver_nonmeta);
    }

    std::lock_guard<std::mutex> lk(g_mutex);
    return find_method_chain_locked(start_ci, sel);
}

struct ImageMetaScan {
    std::vector<const void *> classes;
    std::vector<const void *> cats;
    std::vector<const void *> nlcats;
};

bool scan_classlist(const guest_objc::ImageSections &im, std::vector<const void *> &out, std::string &err) {
    if (!im.class_count)
        return true;
    if (!im.classlist || im.class_count > 65536 ||
        !ptr_in_ranges(im.classlist, im.class_count * sizeof(void *))) {
        err = "invalid __objc_classlist section";
        return false;
    }
    for (size_t i = 0; i < im.class_count; ++i) {
        void *cp = read_ptr(im.classlist, i * sizeof(void *));
        if (!cp || reinterpret_cast<uintptr_t>(cp) % 8 != 0 ||
            !ptr_in_ranges(cp, kClassSize)) {
            err = "invalid class_t pointer in __objc_classlist";
            return false;
        }
        out.push_back(cp);
    }
    return true;
}

bool scan_catlist(const void *list, size_t count, std::vector<const void *> &out,
                  const char *secname, std::string &err) {
    if (!count)
        return true;
    if (!list || count > 65536 || !ptr_in_ranges(list, count * sizeof(void *))) {
        err = std::string("invalid ") + secname + " section";
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        void *p = read_ptr(list, i * sizeof(void *));
        if (!p || !ptr_in_ranges(p, kCatClassMethods + sizeof(void *))) {
            err = std::string("invalid category_t pointer in ") + secname;
            return false;
        }
        out.push_back(p);
    }
    return true;
}

// Schedule pending +load for cls and un-loaded non-meta superclasses (superclass-first,
// mirrors schedule_class_load in objc-runtime-new.mm). Marks load_called under lock
// before guest IMP execution so re-entrant calls can never run a +load twice.
void schedule_class_load_locked(ClassInfo *ci, std::vector<std::pair<void *, void *>> &out,
                                std::unordered_set<void *> &visiting) {
    if (!ci || ci->is_meta || ci->load_called || !ci->load_imp)
        return;
    if (visiting.count(ci->self_ptr))
        return;
    visiting.insert(ci->self_ptr);
    schedule_class_load_locked(find_cinfo_locked(ci->nonmeta_super), out, visiting);
    visiting.erase(ci->self_ptr);
    ci->load_called = true;
    out.emplace_back(ci->self_ptr, ci->load_imp);
}

} // namespace

extern "C" {
unsigned char guest_objc_empty_cache[32] = {0};
}

// ---------------------------------------------------------------------------
// x86_64 SysV message dispatch trampolines.
// Tail-jump (`jmp *%r11`) to the found IMP with all argument registers, stack
// arguments, sret pointer and return address untouched, so every return ABI
// (rax, rax:rdx, xmm0/xmm1, sret memory) works without per-type wrappers.
// Frame: 184 bytes (184 % 16 == 8, entry rsp % 16 == 8 -> rsp 16-byte aligned).
// Offsets: 0(A), 8(B), 16(rdx), 24(rcx), 32(r8), 40(r9), 48..175(xmm0..7), 176(is_super2 scratch), 180(al).
// ---------------------------------------------------------------------------
__asm__(
    ".text\n\t"
    ".p2align 4\n\t"
    ".globl objc_msgSend\n\t"
    ".type objc_msgSend,@function\n"
    "objc_msgSend:\n\t"
    "testq %rdi, %rdi\n\t"
    "jz .Lobjc_nil_normal\n\t"
    "jmp .Lobjc_msg_non_nil_common\n"
    ".size objc_msgSend, .-objc_msgSend\n"

    ".p2align 4\n\t"
    ".globl objc_msgSend_fpret\n\t"
    ".type objc_msgSend_fpret,@function\n"
    "objc_msgSend_fpret:\n\t"
    "testq %rdi, %rdi\n\t"
    "jz .Lobjc_nil_fpret\n\t"
    "jmp .Lobjc_msg_non_nil_common\n"
    ".size objc_msgSend_fpret, .-objc_msgSend_fpret\n"

    ".p2align 4\n\t"
    ".type .Lobjc_msg_non_nil_common,@function\n"
    ".Lobjc_msg_non_nil_common:\n\t"
    "subq $184, %rsp\n\t"
    "movq %rdi, 0(%rsp)\n\t"
    "movq %rsi, 8(%rsp)\n\t"
    "movq %rdx, 16(%rsp)\n\t"
    "movq %rcx, 24(%rsp)\n\t"
    "movq %r8, 32(%rsp)\n\t"
    "movq %r9, 40(%rsp)\n\t"
    "movdqu %xmm0, 48(%rsp)\n\t"
    "movdqu %xmm1, 64(%rsp)\n\t"
    "movdqu %xmm2, 80(%rsp)\n\t"
    "movdqu %xmm3, 96(%rsp)\n\t"
    "movdqu %xmm4, 112(%rsp)\n\t"
    "movdqu %xmm5, 128(%rsp)\n\t"
    "movdqu %xmm6, 144(%rsp)\n\t"
    "movdqu %xmm7, 160(%rsp)\n\t"
    "movb %al, 180(%rsp)\n\t"
    "call guest_objc_lookup_normal\n\t"
    "movq %rax, %r11\n\t"
    "jmp .Lobjc_restore_and_jump\n"
    ".size .Lobjc_msg_non_nil_common, .-.Lobjc_msg_non_nil_common\n"

    ".p2align 4\n\t"
    ".globl objc_msgSend_stret\n\t"
    ".type objc_msgSend_stret,@function\n"
    "objc_msgSend_stret:\n\t"
    "testq %rsi, %rsi\n\t"
    "jz .Lobjc_nil_stret\n\t"
    "subq $184, %rsp\n\t"
    "movq %rdi, 0(%rsp)\n\t"   // st_addr
    "movq %rsi, 8(%rsp)\n\t"   // self
    "movq %rdx, 16(%rsp)\n\t"  // sel
    "movq %rcx, 24(%rsp)\n\t"
    "movq %r8, 32(%rsp)\n\t"
    "movq %r9, 40(%rsp)\n\t"
    "movdqu %xmm0, 48(%rsp)\n\t"
    "movdqu %xmm1, 64(%rsp)\n\t"
    "movdqu %xmm2, 80(%rsp)\n\t"
    "movdqu %xmm3, 96(%rsp)\n\t"
    "movdqu %xmm4, 112(%rsp)\n\t"
    "movdqu %xmm5, 128(%rsp)\n\t"
    "movdqu %xmm6, 144(%rsp)\n\t"
    "movdqu %xmm7, 160(%rsp)\n\t"
    "movb %al, 180(%rsp)\n\t"
    "movq %rsi, %rdi\n\t"
    "movq %rdx, %rsi\n\t"
    "call guest_objc_lookup_normal\n\t"
    "movq %rax, %r11\n\t"
    "movq 0(%rsp), %rdi\n\t"   // st_addr back into rdi (sret IMP expects it)
    "movq 8(%rsp), %rsi\n\t"   // self
    "jmp .Lobjc_restore_rest_and_jump\n"
    ".size objc_msgSend_stret, .-objc_msgSend_stret\n"

    ".p2align 4\n\t"
    ".globl objc_msgSendSuper\n\t"
    ".type objc_msgSendSuper,@function\n"
    "objc_msgSendSuper:\n\t"
    "movq (%rdi), %rax\n\t"
    "testq %rax, %rax\n\t"
    "jz .Lobjc_nil_normal\n\t"
    "subq $184, %rsp\n\t"
    "movq %rdi, 0(%rsp)\n\t"   // super_ptr
    "movq %rsi, 8(%rsp)\n\t"   // sel
    "movq %rdx, 16(%rsp)\n\t"
    "movq %rcx, 24(%rsp)\n\t"
    "movq %r8, 32(%rsp)\n\t"
    "movq %r9, 40(%rsp)\n\t"
    "movdqu %xmm0, 48(%rsp)\n\t"
    "movdqu %xmm1, 64(%rsp)\n\t"
    "movdqu %xmm2, 80(%rsp)\n\t"
    "movdqu %xmm3, 96(%rsp)\n\t"
    "movdqu %xmm4, 112(%rsp)\n\t"
    "movdqu %xmm5, 128(%rsp)\n\t"
    "movdqu %xmm6, 144(%rsp)\n\t"
    "movdqu %xmm7, 160(%rsp)\n\t"
    "movb %al, 180(%rsp)\n\t"
    "movl $0, %edx\n\t"
    "call guest_objc_lookup_super\n\t"
    "movq %rax, %r11\n\t"
    "movq 0(%rsp), %r10\n\t"
    "movq (%r10), %rdi\n\t"    // receiver
    "movq 8(%rsp), %rsi\n\t"
    "jmp .Lobjc_restore_rest_and_jump\n"
    ".size objc_msgSendSuper, .-objc_msgSendSuper\n"

    ".p2align 4\n\t"
    ".globl objc_msgSendSuper2\n\t"
    ".type objc_msgSendSuper2,@function\n"
    "objc_msgSendSuper2:\n\t"
    "movq (%rdi), %rax\n\t"
    "testq %rax, %rax\n\t"
    "jz .Lobjc_nil_normal\n\t"
    "subq $184, %rsp\n\t"
    "movq %rdi, 0(%rsp)\n\t"
    "movq %rsi, 8(%rsp)\n\t"
    "movq %rdx, 16(%rsp)\n\t"
    "movq %rcx, 24(%rsp)\n\t"
    "movq %r8, 32(%rsp)\n\t"
    "movq %r9, 40(%rsp)\n\t"
    "movdqu %xmm0, 48(%rsp)\n\t"
    "movdqu %xmm1, 64(%rsp)\n\t"
    "movdqu %xmm2, 80(%rsp)\n\t"
    "movdqu %xmm3, 96(%rsp)\n\t"
    "movdqu %xmm4, 112(%rsp)\n\t"
    "movdqu %xmm5, 128(%rsp)\n\t"
    "movdqu %xmm6, 144(%rsp)\n\t"
    "movdqu %xmm7, 160(%rsp)\n\t"
    "movb %al, 180(%rsp)\n\t"
    "movl $1, %edx\n\t"
    "call guest_objc_lookup_super\n\t"
    "movq %rax, %r11\n\t"
    "movq 0(%rsp), %r10\n\t"
    "movq (%r10), %rdi\n\t"
    "movq 8(%rsp), %rsi\n\t"
    "jmp .Lobjc_restore_rest_and_jump\n"
    ".size objc_msgSendSuper2, .-objc_msgSendSuper2\n"

    ".p2align 4\n\t"
    ".globl objc_msgSendSuper_stret\n\t"
    ".type objc_msgSendSuper_stret,@function\n"
    "objc_msgSendSuper_stret:\n\t"
    "movq (%rsi), %rax\n\t"
    "testq %rax, %rax\n\t"
    "jz .Lobjc_nil_stret\n\t"
    "subq $184, %rsp\n\t"
    "jmp .Lobjc_super_stret_body\n"
    ".size objc_msgSendSuper_stret, .-objc_msgSendSuper_stret\n"

    ".p2align 4\n\t"
    ".globl objc_msgSendSuper2_stret\n\t"
    ".type objc_msgSendSuper2_stret,@function\n"
    "objc_msgSendSuper2_stret:\n\t"
    "movq (%rsi), %rax\n\t"
    "testq %rax, %rax\n\t"
    "jz .Lobjc_nil_stret\n\t"
    "subq $184, %rsp\n\t"
    "movl $1, 176(%rsp)\n\t"
    "jmp .Lobjc_super_stret_have_flag\n"

    ".p2align 4\n\t"
    ".type .Lobjc_super_stret_body,@function\n"
    ".Lobjc_super_stret_body:\n\t"
    "movl $0, 176(%rsp)\n\t"
    ".Lobjc_super_stret_have_flag:\n\t"
    "movq %rdi, 0(%rsp)\n\t"   // st_addr
    "movq %rsi, 8(%rsp)\n\t"   // super_ptr
    "movq %rdx, 16(%rsp)\n\t"  // sel
    "movq %rcx, 24(%rsp)\n\t"
    "movq %r8, 32(%rsp)\n\t"
    "movq %r9, 40(%rsp)\n\t"
    "movdqu %xmm0, 48(%rsp)\n\t"
    "movdqu %xmm1, 64(%rsp)\n\t"
    "movdqu %xmm2, 80(%rsp)\n\t"
    "movdqu %xmm3, 96(%rsp)\n\t"
    "movdqu %xmm4, 112(%rsp)\n\t"
    "movdqu %xmm5, 128(%rsp)\n\t"
    "movdqu %xmm6, 144(%rsp)\n\t"
    "movdqu %xmm7, 160(%rsp)\n\t"
    "movb %al, 180(%rsp)\n\t"
    "movq %rsi, %rdi\n\t"      // arg1: super_ptr
    "movq %rdx, %rsi\n\t"      // arg2: sel
    "movl 176(%rsp), %edx\n\t" // arg3: is_super2
    "call guest_objc_lookup_super\n\t"
    "movq %rax, %r11\n\t"
    "movq 0(%rsp), %rdi\n\t"   // st_addr
    "movq 8(%rsp), %r10\n\t"   // super_ptr
    "movq (%r10), %rsi\n\t"    // receiver
    "jmp .Lobjc_restore_tail_only\n\n"

    ".Lobjc_nil_normal:\n\t"
    "xorl %eax, %eax\n\t"
    "xorl %edx, %edx\n\t"
    "pxor %xmm0, %xmm0\n\t"
    "pxor %xmm1, %xmm1\n\t"
    "ret\n"

    ".Lobjc_nil_fpret:\n\t"
    "fldz\n\t"
    "jmp .Lobjc_nil_normal\n"

    ".Lobjc_nil_stret:\n\t"
    // Matches Apple ZeroReturnSTRET: returns sret address in rax, does not write buffer.
    "movq %rdi, %rax\n\t"
    "ret\n"

    ".Lobjc_restore_and_jump:\n\t"
    "movq 0(%rsp), %rdi\n\t"
    "movq 8(%rsp), %rsi\n\t"
    ".Lobjc_restore_tail_only:\n\t"
    "movq 16(%rsp), %rdx\n\t"
    "movq 24(%rsp), %rcx\n\t"
    "movq 32(%rsp), %r8\n\t"
    "movq 40(%rsp), %r9\n\t"
    "movdqu 48(%rsp), %xmm0\n\t"
    "movdqu 64(%rsp), %xmm1\n\t"
    "movdqu 80(%rsp), %xmm2\n\t"
    "movdqu 96(%rsp), %xmm3\n\t"
    "movdqu 112(%rsp), %xmm4\n\t"
    "movdqu 128(%rsp), %xmm5\n\t"
    "movdqu 144(%rsp), %xmm6\n\t"
    "movdqu 160(%rsp), %xmm7\n\t"
    "movb 180(%rsp), %al\n\t"
    "addq $184, %rsp\n\t"
    "jmp *%r11\n"

    ".Lobjc_restore_rest_and_jump:\n\t"
    "jmp .Lobjc_restore_tail_only\n"

);

extern "C" {

void *sel_registerName(const char *name) { return intern_sel(name); }
void *sel_getUid(const char *name) { return intern_sel(name); }

const char *sel_getName(void *sel) {
    return static_cast<const char *>(sel);
}

bool sel_isEqual(void *a, void *b) { return sel_equals(a, b); }

void *objc_getClass(const char *name) {
    if (!name)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_by_name.find(name);
    return it == g_by_name.end() ? nullptr : it->second;
}

void *objc_lookUpClass(const char *name) { return objc_getClass(name); }

void *objc_getRequiredClass(const char *name) {
    void *c = objc_getClass(name);
    if (!c) {
        std::fprintf(stderr, "objc_rt: required class '%s' is not registered\n", name ? name : "(null)");
        std::fflush(stderr);
        std::abort();
    }
    return c;
}

void *objc_getMetaClass(const char *name) {
    void *c = objc_getClass(name);
    if (!c)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(c);
    return ci ? ci->isa : nullptr;
}

const char *class_getName(void *cls) {
    if (!cls)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(cls);
    return ci ? ci->name.c_str() : nullptr;
}

void *class_getSuperclass(void *cls) {
    if (!cls)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(cls);
    if (!ci)
        return nullptr;
    // Return registered non-meta superclass object when applicable, otherwise raw field.
    if (!ci->is_meta) {
        ClassInfo *sup = find_cinfo_locked(ci->super_raw);
        if (sup && !sup->is_meta)
            return sup->self_ptr;
    }
    return ci->super_raw;
}

bool class_isMetaClass(void *cls) {
    if (!cls)
        return false;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(cls);
    return ci && ci->is_meta;
}

void *object_getClass(void *obj) {
    if (!obj)
        return nullptr;
    return read_ptr(obj, kClsIsa);
}

const char *object_getClassName(void *obj) {
    return class_getName(object_getClass(obj));
}

size_t class_getInstanceSize(void *cls) {
    if (!cls)
        return 0;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(cls);
    return ci ? ci->instance_size : 0;
}

void *class_getInstanceMethod(void *cls, void *sel) {
    if (!cls || !sel)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(cls);
    if (!ci)
        return nullptr;
    MethodEntry *m = find_method_chain_locked(ci, sel);
    return m;
}

void *class_getClassMethod(void *cls, void *sel) {
    if (!cls || !sel)
        return nullptr;
    void *meta = read_ptr(cls, kClsIsa);
    return class_getInstanceMethod(meta, sel);
}

void *class_getMethodImplementation(void *cls, void *sel) {
    void *m = class_getInstanceMethod(cls, sel);
    return m ? method_getImplementation(m) : nullptr;
}

bool class_respondsToSelector(void *obj, void *sel) {
    if (!obj || !sel)
        return false;
    void *isa = object_getClass(obj);
    return class_getInstanceMethod(isa, sel) != nullptr;
}

void **class_copyMethodList(void *cls, unsigned int *outCount) {
    if (!cls) {
        if (outCount)
            *outCount = 0;
        return nullptr;
    }
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *ci = find_cinfo_locked(cls);
    if (!ci || ci->methods.empty()) {
        if (outCount)
            *outCount = 0;
        return nullptr;
    }
    void **arr = static_cast<void **>(std::malloc(ci->methods.size() * sizeof(void *)));
    if (!arr) {
        if (outCount)
            *outCount = 0;
        return nullptr;
    }
    for (size_t i = 0; i < ci->methods.size(); ++i)
        arr[i] = ci->methods[i].get();
    if (outCount)
        *outCount = static_cast<unsigned int>(ci->methods.size());
    return arr;
}

void *method_getImplementation(void *method) {
    if (!method)
        return nullptr;
    return static_cast<MethodEntry *>(method)->imp;
}

void *method_getName(void *method) {
    if (!method)
        return nullptr;
    return static_cast<MethodEntry *>(method)->sel;
}

const char *method_getTypeEncoding(void *method) {
    if (!method)
        return nullptr;
    return static_cast<MethodEntry *>(method)->types.c_str();
}

void *class_getInstanceVariable(void *cls, const char *name) {
    if (!cls || !name)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *cur = find_cinfo_locked(cls);
    for (int depth = 0; cur && depth < 1024; ++depth) {
        for (auto &iv : cur->ivars) {
            if (iv->name == name)
                return iv.get();
        }
        void *next = cur->super_raw;
        if (!next)
            break;
        cur = find_cinfo_locked(next);
        if (cur && cur->is_meta)
            break;
    }
    return nullptr;
}

ptrdiff_t ivar_getOffset(void *ivar) {
    if (!ivar)
        return 0;
    return static_cast<IvarEntry *>(ivar)->offset;
}

const char *ivar_getName(void *ivar) {
    if (!ivar)
        return nullptr;
    return static_cast<IvarEntry *>(ivar)->name.c_str();
}

void *object_getIvar(void *obj, void *ivar) {
    if (!obj || !ivar)
        return nullptr;
    void *val = nullptr;
    std::memcpy(&val, static_cast<unsigned char *>(obj) + ivar_getOffset(ivar), sizeof(val));
    return val;
}

void object_setIvar(void *obj, void *ivar, void *value) {
    if (!obj || !ivar)
        return;
    std::memcpy(static_cast<unsigned char *>(obj) + ivar_getOffset(ivar), &value, sizeof(value));
}

void *guest_objc_alloc_instance(void *cls) {
    if (!cls)
        return nullptr;
    uint32_t size = 0;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        ClassInfo *ci = find_cinfo_locked(cls);
        if (!ci || ci->is_meta) {
            std::fprintf(stderr, "objc_rt: alloc called with invalid/non-class pointer %p\n", cls);
            std::fflush(stderr);
            std::abort();
        }
        size = ci->instance_size;
    }
    size_t alloc_sz = size < 16 ? 16 : ((static_cast<size_t>(size) + 15) & ~static_cast<size_t>(15));
    void *obj = std::calloc(1, alloc_sz);
    if (!obj)
        return nullptr;
    write_ptr(obj, kClsIsa, cls);
    {
        std::lock_guard<std::mutex> lk(g_obj_mutex);
        g_objects[obj] = ObjRecord{1, false};
        // A freshly allocated block may reuse an address that was freed earlier;
        // only consider an address freed while it is currently out of g_objects.
        g_freed_objects.erase(obj);
        ++g_alloc_total;
    }
    return obj;
}

void guest_objc_free_instance(void *obj) {
    if (!obj)
        return;
    {
        std::lock_guard<std::mutex> lk(g_obj_mutex);
        auto it = g_objects.find(obj);
        if (it == g_objects.end() || g_freed_objects.count(obj)) {
            std::fprintf(stderr, "objc_rt: double free/dealloc or unmanaged object %p detected\n", obj);
            std::fflush(stderr);
            std::abort();
        }
        g_objects.erase(it);
        if (g_freed_objects.size() < 65536)
            g_freed_objects.insert(obj);
        ++g_free_total;
    }
    std::free(obj);
}

void *objc_alloc(void *cls) {
    if (!cls)
        return nullptr;
    // Mirror +alloc dispatch on the class object; fixture root implements +alloc
    // via guest_objc_alloc_instance, and non-root overrides of +alloc also work.
    void *sel_alloc = intern_sel("alloc");
    using AllocFn = void *(*)(void *, void *);
    MethodEntry *m = lookup_method_for_dispatch(cls, sel_alloc, true);
    if (!m) {
        std::fprintf(stderr, "objc_rt: class at %p does not respond to +alloc\n", cls);
        std::fflush(stderr);
        std::abort();
    }
    return reinterpret_cast<AllocFn>(m->imp)(cls, sel_alloc);
}

void *objc_alloc_init(void *cls) {
    if (!cls)
        return nullptr;
    void *obj = objc_alloc(cls);
    if (!obj)
        return nullptr;
    void *sel_init = intern_sel("init");
    MethodEntry *m = lookup_method_for_dispatch(obj, sel_init, false);
    if (!m) {
        std::fprintf(stderr, "objc_rt: allocated instance %p does not respond to -init\n", obj);
        std::fflush(stderr);
        std::abort();
    }
    using InitFn = void *(*)(void *, void *);
    return reinterpret_cast<InitFn>(m->imp)(obj, sel_init);
}

void *objc_retain(void *obj) {
    if (!obj)
        return nullptr;
    std::lock_guard<std::mutex> lk(g_obj_mutex);
    auto it = g_objects.find(obj);
    if (it == g_objects.end() || it->second.deallocating) {
        std::fprintf(stderr, "objc_rt: retain on deallocated/unmanaged object %p\n", obj);
        std::fflush(stderr);
        std::abort();
    }
    ++it->second.refs;
    return obj;
}

void objc_release(void *obj) {
    if (!obj)
        return;
    {
        std::lock_guard<std::mutex> lk(g_obj_mutex);
        auto it = g_objects.find(obj);
        if (it == g_objects.end() || it->second.deallocating || it->second.refs == 0) {
            std::fprintf(stderr, "objc_rt: over-release of object %p\n", obj);
            std::fflush(stderr);
            std::abort();
        }
        --it->second.refs;
        if (it->second.refs > 0)
            return;
        it->second.deallocating = true;
    }
    // Call -dealloc outside the lock through normal ObjC dispatch so subclass
    // dealloc overrides and [super dealloc] chains run in the right order.
    void *sel_dealloc = intern_sel("dealloc");
    using DeallocFn = void (*)(void *, void *);
    MethodEntry *m = lookup_method_for_dispatch(obj, sel_dealloc, false);
    if (!m) {
        // Root class must implement -dealloc; fall back to freeing directly only if
        // no -dealloc exists (still exact-once via guest_objc_free_instance).
        guest_objc_free_instance(obj);
        return;
    }
    reinterpret_cast<DeallocFn>(m->imp)(obj, sel_dealloc);
}

void *objc_autorelease(void *obj) {
    if (!obj)
        return nullptr;
    t_pools.pools.back().push_back(obj);
    return obj;
}

void *objc_autoreleaseReturnValue(void *obj) {
    // Semantically an autoreleased return value (caller-callee handshake optimization omitted).
    return objc_autorelease(obj);
}

void *objc_autoreleasePoolPush(void *ctx) {
    (void)ctx;
    t_pools.pools.emplace_back();
    return reinterpret_cast<void *>(t_pools.pools.size());
}

void objc_autoreleasePoolPop(void *token) {
    uintptr_t depth = reinterpret_cast<uintptr_t>(token);
    if (depth < 2 || depth != t_pools.pools.size()) {
        std::fprintf(stderr, "objc_rt: unbalanced autoreleasePoolPop(token=%lu, depth=%zu)\n",
                     static_cast<unsigned long>(depth), t_pools.pools.size());
        std::fflush(stderr);
        std::abort();
    }
    std::vector<void *> objs = std::move(t_pools.pools.back());
    t_pools.pools.pop_back();
    for (auto it = objs.rbegin(); it != objs.rend(); ++it)
        objc_release(*it);
}

void *guest_objc_lookup_normal(void *self_obj, void *sel) {
    if (!self_obj)
        return nullptr;
    if (!sel)
        fatal("objc_rt: NULL selector passed to message dispatch");
    MethodEntry *m = lookup_method_for_dispatch(self_obj, sel, true);
    if (!m) {
        void *isa = read_ptr(self_obj, kClsIsa);
        ClassInfo *ci = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            ci = find_cinfo_locked(isa);
        }
        if (!ci) {
            std::fprintf(stderr,
                         "objc_rt: message '%s' to object %p with unregistered isa %p\n",
                         static_cast<const char *>(sel), self_obj, isa);
            std::fflush(stderr);
            std::abort();
        }
        fatal_sel("objc_rt: unrecognized selector '%s' sent to class '%s' (self=%p)\n",
                  static_cast<const char *>(sel), ci->name.c_str(), self_obj);
    }
    return m->imp;
}

void *guest_objc_lookup_super(void *super_ptr, void *sel, int is_super2) {
    if (!super_ptr || !sel)
        fatal("objc_rt: NULL super struct or selector passed to objc_msgSendSuper");
    void *cls_field = read_ptr(super_ptr, 8);
    void *search_start = is_super2 ? (cls_field ? read_ptr(cls_field, kClsSuper) : nullptr) : cls_field;
    std::lock_guard<std::mutex> lk(g_mutex);
    ClassInfo *start_ci = find_cinfo_locked(search_start);
    if (!start_ci) {
        std::fprintf(stderr, "objc_rt: super lookup from unregistered class pointer %p\n", search_start);
        std::fflush(stderr);
        std::abort();
    }
    MethodEntry *m = find_method_chain_locked(start_ci, sel);
    if (!m) {
        void *receiver = read_ptr(super_ptr, 0);
        fatal_sel("objc_rt: unrecognized super selector '%s' for class '%s' (self=%p)\n",
                  static_cast<const char *>(sel), start_ci->name.c_str(), receiver);
    }
    return m->imp;
}

} // extern "C"

namespace guest_objc {

bool register_images(const std::vector<ImageSections> &images, std::string &err) {
    std::lock_guard<std::mutex> lk(g_mutex);

    for (const auto &im : images) {
        if (im.image_end > im.image_begin)
            g_image_ranges.emplace_back(im.image_begin, im.image_end);
    }

    // Pass 1: create ClassInfo nodes for every class object and its metaclass first,
    // so cross-image and forward superclass pointers resolve regardless of order.
    struct PendingClass {
        ClassInfo *ci;
        ClassInfo *meta;
        const ImageSections *im;
    };
    std::vector<PendingClass> pending;

    for (const auto &im : images) {
        if (im.image_key && !g_seen_image_keys.count(im.image_key)) {
            g_seen_image_keys.insert(im.image_key);
            g_image_keys.push_back(im.image_key);
        }
        std::vector<const void *> class_ptrs;
        if (!scan_classlist(im, class_ptrs, err))
            return false;

        for (const void *cp_const : class_ptrs) {
            void *cp = const_cast<void *>(cp_const);
            auto existing = g_by_ptr.find(cp);
            if (existing != g_by_ptr.end()) {
                ++g_duplicate_count;
                ClassInfo *prev = existing->second;
                std::fprintf(stderr,
                             "objc_rt: duplicate class registration for '%s' at %p from image %p "
                             "(already registered from image %p) — ignoring duplicate\n",
                             prev->name.c_str(), cp, im.image_key, prev->image_key);
                std::fflush(stderr);
                continue;
            }
            void *bits = read_ptr(cp, kClsBits);
            void *ro = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(bits) & kFastDataMask);
            if (!ro || !ptr_in_ranges(ro, kRoSize)) {
                err = "class_t data bits (FAST_DATA_MASK) point outside mapped image";
                return false;
            }
            const char *name_cstr = static_cast<const char *>(read_ptr(ro, kRoName));
            if (!valid_cstr_in_ranges(name_cstr)) {
                err = "class_ro_t name pointer outside mapped image";
                return false;
            }
            void *meta_ptr = read_ptr(cp, kClsIsa);
            if (!meta_ptr || reinterpret_cast<uintptr_t>(meta_ptr) % 8 != 0 ||
                !ptr_in_ranges(meta_ptr, kClassSize)) {
                err = std::string("invalid metaclass isa pointer for class ") + name_cstr;
                return false;
            }

            auto cls_node = std::make_unique<ClassInfo>();
            cls_node->self_ptr = cp;
            cls_node->isa = meta_ptr;
            cls_node->super_raw = read_ptr(cp, kClsSuper);
            cls_node->nonmeta_super = cls_node->super_raw;
            cls_node->is_meta = false;
            cls_node->name = name_cstr;
            cls_node->image_key = im.image_key;
            ClassInfo *ci = cls_node.get();

            if (g_by_ptr.count(meta_ptr)) {
                err = std::string("shared or duplicate metaclass pointer for ") + name_cstr;
                return false;
            }

            auto meta_node = std::make_unique<ClassInfo>();
            meta_node->self_ptr = meta_ptr;
            meta_node->isa = read_ptr(meta_ptr, kClsIsa);
            meta_node->super_raw = read_ptr(meta_ptr, kClsSuper);
            meta_node->is_meta = true;
            meta_node->name = name_cstr;
            meta_node->image_key = im.image_key;
            meta_node->paired_nonmeta = ci;
            ClassInfo *meta_ci = meta_node.get();
            ci->paired_nonmeta = ci;

            g_class_storage.emplace(meta_ptr, std::move(meta_node));
            g_by_ptr.emplace(meta_ptr, meta_ci);
            g_class_storage.emplace(cp, std::move(cls_node));
            g_by_ptr.emplace(cp, ci);
            g_nonmeta_order.push_back(ci);
            pending.push_back(PendingClass{ci, meta_ci, &im});

            auto name_it = g_by_name.find(ci->name);
            if (name_it == g_by_name.end()) {
                g_by_name.emplace(ci->name, cp);
            } else if (name_it->second != cp) {
                ++g_name_conflict_count;
                ++g_duplicate_count;
                std::fprintf(stderr,
                             "objc_rt: class name conflict '%s': new Class* %p vs existing %p "
                             "(first registration wins for objc_getClass)\n",
                             ci->name.c_str(), cp, name_it->second);
                std::fflush(stderr);
            }
        }
    }

    // Pass 2: link metaclass nonmeta pairing and load class_ro_t methods/ivars/sizes.
    for (const auto &pc : pending) {
        void *bits = read_ptr(pc.ci->self_ptr, kClsBits);
        void *ro = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(bits) & kFastDataMask);
        pc.ci->ro_flags = read_u32(ro, kRoFlags);
        pc.ci->instance_start = read_u32(ro, kRoInstanceStart);
        pc.ci->instance_size = read_u32(ro, kRoInstanceSize);
        pc.ci->instance_start = read_u32(ro, kRoInstanceStart);
        // Sanity: non-meta class must not carry RO_META flag.
        if (pc.ci->ro_flags & kRoMeta) {
            err = std::string("class_ro_t has unexpected RO_META flag for ") + pc.ci->name;
            return false;
        }
        if (!load_method_list(pc.ci, read_ptr(ro, kRoBaseMethodList), false, err, nullptr) ||
            !load_ivar_list(pc.ci, read_ptr(ro, kRoIvars), err))
            return false;

        void *mbits = read_ptr(pc.meta->self_ptr, kClsBits);
        void *mro = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(mbits) & kFastDataMask);
        if (!mro || !ptr_in_ranges(mro, kRoSize)) {
            err = std::string("metaclass class_ro_t outside mapped image for ") + pc.ci->name;
            return false;
        }
        pc.meta->ro_flags = read_u32(mro, kRoFlags);
        pc.meta->instance_start = read_u32(mro, kRoInstanceStart);
        pc.meta->instance_size = read_u32(mro, kRoInstanceSize);
        void *meta_load_imp = nullptr;
        if (!load_method_list(pc.meta, read_ptr(mro, kRoBaseMethodList), false, err, &meta_load_imp))
            return false;
        // Class +load lives on the metaclass but is scheduled via non-meta class info.
        pc.ci->load_imp = meta_load_imp;
        pc.meta->load_imp = meta_load_imp;
        // Ensure nonmeta_super points to a known non-meta ClassInfo (or nullptr for root).
        if (pc.ci->nonmeta_super) {
            ClassInfo *sup_ci = find_cinfo_locked(pc.ci->nonmeta_super);
            if (sup_ci && sup_ci->is_meta) {
                err = std::string("non-meta superclass points to metaclass for ") + pc.ci->name;
                return false;
            }
            if (!sup_ci) {
                err = std::string("superclass Class* not registered in loaded ObjC images for ") + pc.ci->name;
                return false;
            }
        }
    }

    // Pass 3: apply categories in image discovery / section order. Category methods
    // override same-selector class methods of an earlier-loaded class/category in place.
    for (const auto &im : images) {
        // __objc_catlist contains every category; __objc_nlcatlist is a subset alias
        // (same category_t pointers) used by dyld for non-lazy discovery. Use catlist
        // when present so categories are applied exactly once.
        std::vector<const void *> cats;
        if (im.catlist) {
            if (!scan_catlist(im.catlist, im.cat_count, cats, "__objc_catlist", err))
                return false;
        } else if (!scan_catlist(im.nlcatlist, im.nlcat_count, cats, "__objc_nlcatlist", err)) {
            return false;
        }
        for (const void *cat_const : cats) {
            void *cat = const_cast<void *>(cat_const);
            if (g_applied_categories.count(cat)) {
                ++g_duplicate_count;
                std::fprintf(stderr, "objc_rt: duplicate category registration %p skipped\n", cat);
                std::fflush(stderr);
                continue;
            }
            g_applied_categories.insert(cat);
            void *target_cls = read_ptr(cat, kCatCls);
            ClassInfo *tci = find_cinfo_locked(target_cls);
            if (!tci || tci->is_meta) {
                err = "category_t cls does not refer to a registered non-meta class";
                return false;
            }
            ClassInfo *tmeta = find_cinfo_locked(tci->isa);
            const char *cat_name = static_cast<const char *>(read_ptr(cat, 0));
            std::string cat_label = cat_name ? cat_name : "";
            if (!load_method_list(tci, read_ptr(cat, kCatInstanceMethods), true, err, nullptr) ||
                !load_method_list(tmeta, read_ptr(cat, kCatClassMethods), true, err, nullptr))
                return false;

            // Category +load is read from category_t.classMethods own list only (not class methods).
            void *cmlist = read_ptr(cat, kCatClassMethods);
            if (cmlist && tmeta) {
                uint32_t entsize = read_u32(cmlist, 0) & kEntsizeMask;
                uint32_t count = read_u32(cmlist, 4);
                bool small = (read_u32(cmlist, 0) & kSmallMethodListFlag) != 0;
                if (!small) {
                    for (uint32_t i = 0; i < count; ++i) {
                        const unsigned char *e = static_cast<const unsigned char *>(cmlist) +
                                                 8 + static_cast<size_t>(i) * entsize;
                        const char *mn = static_cast<const char *>(read_ptr(e, 0));
                        if (mn && std::strcmp(mn, "load") == 0) {
                            CategoryLoadEntry cle;
                            cle.cat_addr = cat;
                            cle.target_cls = tci->self_ptr;
                            cle.imp = read_ptr(e, 16);
                            cle.image_key = im.image_key;
                            cle.cat_name = cat_label;
                            g_cat_loads.push_back(std::move(cle));
                            break;
                        }
                    }
                }
            }
        }
    }

    // Intern __objc_selrefs slots in place so _cmd inside guest methods and explicit
    // sel_registerName calls share identical canonical pointers (like libobjc fixup).
    for (const auto &im : images) {
        if (!im.selrefs || !im.selref_count)
            continue;
        if (im.selrefs_writable) {
            if (im.selref_count > 65536 || !ptr_in_ranges(im.selrefs, im.selref_count * sizeof(void *))) {
                err = "__objc_selrefs range outside mapped image";
                return false;
            }
            for (size_t i = 0; i < im.selref_count; ++i) {
                void *slot_base = static_cast<char *>(const_cast<void *>(im.selrefs)) +
                                  i * sizeof(void *);
                const char *s = static_cast<const char *>(read_ptr(slot_base, 0));
                if (s)
                    write_ptr(slot_base, 0, intern_sel(s));
            }
        }
    }
    return true;
}

void run_load_methods_for_image(const void *image_key) {
    std::vector<std::pair<void *, void *>> class_loads;
    std::vector<CategoryLoadEntry> cat_loads_copy;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        std::unordered_set<void *> visiting;
        for (ClassInfo *ci : g_nonmeta_order) {
            if (ci->image_key == image_key)
                schedule_class_load_locked(ci, class_loads, visiting);
        }
        for (auto &cl : g_cat_loads) {
            if (cl.image_key == image_key && !cl.load_called) {
                // Ensure the parent class's own +load runs before category +load.
                schedule_class_load_locked(find_cinfo_locked(cl.target_cls), class_loads, visiting);
            }
        }
        for (auto &cl : g_cat_loads) {
            if (cl.image_key == image_key && !cl.load_called) {
                cl.load_called = true;
                cat_loads_copy.push_back(cl);
            }
        }
    }
    void *sel_load = intern_sel("load");
    for (const auto &[cls, imp] : class_loads)
        reinterpret_cast<VoidImp>(imp)(cls, sel_load);
    for (const auto &cl : cat_loads_copy)
        reinterpret_cast<VoidImp>(cl.imp)(cl.target_cls, sel_load);
}

void run_all_load_methods() {
    std::vector<const void *> keys;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        keys = g_image_keys;
        bool has_null_key = false;
        for (ClassInfo *ci : g_nonmeta_order)
            if (!ci->image_key)
                has_null_key = true;
        if (has_null_key)
            keys.push_back(nullptr);
    }
    for (const void *k : keys)
        run_load_methods_for_image(k);
}

size_t duplicate_registration_count() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_duplicate_count;
}

size_t name_conflict_count() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_name_conflict_count;
}

extern "C" uint64_t guest_objc_alloc_total(void) { return instance_alloc_count(); }
extern "C" uint64_t guest_objc_free_total(void) { return instance_free_count(); }

uint64_t instance_alloc_count() {
    std::lock_guard<std::mutex> lk(g_obj_mutex);
    return g_alloc_total;
}

uint64_t instance_free_count() {
    std::lock_guard<std::mutex> lk(g_obj_mutex);
    return g_free_total;
}

void reset_for_testing() {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_class_storage.clear();
        g_by_ptr.clear();
        g_by_name.clear();
        g_nonmeta_order.clear();
        g_image_keys.clear();
        g_seen_image_keys.clear();
        g_cat_loads.clear();
        g_applied_categories.clear();
        g_image_ranges.clear();
        g_duplicate_count = 0;
        g_name_conflict_count = 0;
    }
    {
        std::lock_guard<std::mutex> lk(g_init_mutex);
    }
    {
        std::lock_guard<std::mutex> lk(g_obj_mutex);
        g_objects.clear();
        g_freed_objects.clear();
        g_alloc_total = 0;
        g_free_total = 0;
    }
}

} // namespace guest_objc
