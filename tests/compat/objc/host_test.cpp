// Host unit tests for guest_objc registration, selectors, category override,
// duplicate diagnostics, and lifecycle side-tables. Exercises synthetic Apple-ABI
// class_ro_t / method_list_t / ivar_t / category_t buffers and runs under
// ASan/UBSan as well as plain GCC and Clang builds.
#include "objc_rt.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>

namespace {

struct TestClassT {
    void *isa;
    void *superclass;
    uint64_t cache0, cache1;
    uintptr_t bits;
};
static_assert(sizeof(TestClassT) == 40 && offsetof(TestClassT, bits) == 32, "class_t ABI layout");

struct TestRoT {
    uint32_t flags, instanceStart, instanceSize, reserved;
    void *u;
    const char *name;
    void *baseMethodList;
    void *baseProtocols;
    void *ivars;
    void *weakIvarLayout;
    void *baseProperties;
};
static_assert(sizeof(TestRoT) == 72 && offsetof(TestRoT, name) == 24 &&
                  offsetof(TestRoT, baseMethodList) == 32 && offsetof(TestRoT, ivars) == 48,
              "class_ro_t ABI layout");

struct BigMethod {
    const char *name;
    const char *types;
    void *imp;
};
static_assert(sizeof(BigMethod) == 24, "big method_t size");

struct MethodListN {
    uint32_t entsize, count;
    BigMethod m[4];
};
static_assert(offsetof(MethodListN, m) == 8, "method_list_t entries start at +8");

struct IvarRaw {
    int32_t *offset;
    const char *name;
    const char *type;
    uint32_t align_raw, size;
};
static_assert(sizeof(IvarRaw) == 32, "ivar_t size");

struct IvarList2 {
    uint32_t entsize, count;
    IvarRaw v[2];
};
static_assert(offsetof(IvarList2, v) == 8, "ivar_list_t entries start at +8");

struct CatRaw {
    const char *name;
    void *cls;
    void *instMethods;
    void *clsMethods;
    void *prot;
    void *props;
};

static int g_host_root_dealloc = 0;
static int g_host_sub_dealloc = 0;
static int g_host_load_root = 0;
static int g_host_load_sub = 0;
static int g_host_load_cat = 0;
static int failures = 0;
static std::atomic<int> g_host_init_exec{0};
static void *g_reentrant_self = nullptr;
static bool g_reentrant_lookup_ok = false;

#define HCHECK(cond) do { \
    if (!(cond)) { ++failures; std::printf("HOST_FAIL line %d: %s\n", __LINE__, #cond); } \
} while (0)

int32_t g_iv_offset_storage = 8;

// Host IMPs (called directly by guest_objc::C functions on host objects).
extern "C" int host_root_value_imp(void *self, void *) {
    int v = 0;
    std::memcpy(&v, static_cast<char *>(self) + 8, 4);
    return v + 1;
}
extern "C" int host_sub_value_imp(void *self, void *) {
    int v = 0;
    std::memcpy(&v, static_cast<char *>(self) + 8, 4);
    return v + 100;
}
extern "C" int host_base_only_imp(void *, void *) { return 5; }
extern "C" int host_cat_override_imp(void *, void *) { return 55; }
extern "C" int host_cat_new_imp(void *, void *) { return 66; }
extern "C" void host_root_dealloc_imp(void *self, void *) {
    ++g_host_root_dealloc;
    guest_objc_free_instance(self);
}
extern "C" void host_sub_dealloc_imp(void *self, void *sel) {
    ++g_host_sub_dealloc;
    host_root_dealloc_imp(self, sel);
}
extern "C" void host_root_load_imp(void *, void *) { ++g_host_load_root; }
extern "C" void host_sub_load_imp(void *, void *) { ++g_host_load_sub; }
extern "C" void host_cat_load_imp(void *, void *) { ++g_host_load_cat; }
extern "C" void host_plus_init_imp(void *cls_or_obj, void *) {
    g_host_init_exec.fetch_add(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    // Reentrant message lookup during +initialize must not deadlock or re-enter +initialize.
    void *v = guest_objc_lookup_normal(g_reentrant_self ? g_reentrant_self : cls_or_obj, sel_registerName("value"));
    g_reentrant_lookup_ok = (v == reinterpret_cast<void *>(&host_root_value_imp));
}

} // namespace

int main() {
    using namespace guest_objc;

    // 1. Selector interning & pointer identity.
    void *s1 = sel_registerName("compute:");
    void *s2 = sel_registerName("compute:");
    void *s3 = sel_getUid("other:");
    HCHECK(s1 != nullptr && s1 == s2 && s1 != s3);
    HCHECK(sel_isEqual(s1, s2) && !sel_isEqual(s1, s3));
    HCHECK(std::strcmp(sel_getName(s1), "compute:") == 0);

    reset_for_testing();

    // 2. Synthetic Apple ABI class metadata (2 classes + metaclasses + 1 category).
    static TestClassT clsRoot{}, metaRoot{}, clsSub{}, metaSub{};
    static TestRoT roRoot{}, mroRoot{}, roSub{}, mroSub{};
    static MethodListN mlRootInst{}, mlRootMeta{}, mlSubInst{}, mlSubMeta{}, mlCat{};
    static IvarList2 ilRoot{32, 1, {{&g_iv_offset_storage, "iv", "i", 2, 4}}};
    static CatRaw cat{};
    static const void *classlist[2];
    static void *catlist[1];
    static const void *classlist_b[1];

    mlRootInst = {24, 3, {
        {"value", "i16@0:8", reinterpret_cast<void *>(&host_root_value_imp)},
        {"baseOnly", "i16@0:8", reinterpret_cast<void *>(&host_base_only_imp)},
        {"dealloc", "v16@0:8", reinterpret_cast<void *>(&host_root_dealloc_imp)},
        {nullptr, nullptr, nullptr}
    }};
    mlRootMeta = {24, 1, {{"load", "v16@0:8", reinterpret_cast<void *>(&host_root_load_imp)}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}}};
    mlSubInst = {24, 2, {
        {"value", "i16@0:8", reinterpret_cast<void *>(&host_sub_value_imp)},
        {"dealloc", "v16@0:8", reinterpret_cast<void *>(&host_sub_dealloc_imp)},
        {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}
    }};
    mlSubMeta = {24, 1, {{"load", "v16@0:8", reinterpret_cast<void *>(&host_sub_load_imp)}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}}};
    mlCat = {24, 2, {
        {"baseOnly", "i16@0:8", reinterpret_cast<void *>(&host_cat_override_imp)},
        {"catNew", "i16@0:8", reinterpret_cast<void *>(&host_cat_new_imp)},
        {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}
    }};
    // Category with +load also exercises category classMethods +load extraction.
    MethodListN mlCatCls = {24, 1, {{"load", "v16@0:8", reinterpret_cast<void *>(&host_cat_load_imp)}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}}};

    roRoot = {0, 8, 16, 0, nullptr, "HRoot", &mlRootInst, nullptr, &ilRoot, nullptr, nullptr};
    mroRoot = {1, 40, 40, 0, nullptr, "HRoot", &mlRootMeta, nullptr, nullptr, nullptr, nullptr};
    roSub = {0, 16, 24, 0, nullptr, "HSub", &mlSubInst, nullptr, nullptr, nullptr, nullptr};
    mroSub = {1, 40, 40, 0, nullptr, "HSub", &mlSubMeta, nullptr, nullptr, nullptr, nullptr};

    clsRoot = {&metaRoot, nullptr, 0, 0, reinterpret_cast<uintptr_t>(&roRoot)};
    metaRoot = {&metaRoot, &clsRoot, 0, 0, reinterpret_cast<uintptr_t>(&mroRoot)}; // root meta superclass = root class (Apple ABI)
    clsSub = {&metaSub, &clsRoot, 0, 0, reinterpret_cast<uintptr_t>(&roSub)};
    metaSub = {&metaRoot, &metaRoot, 0, 0, reinterpret_cast<uintptr_t>(&mroSub)};

    classlist[0] = &clsRoot;
    classlist[1] = &clsSub;
    cat.name = "HCat";
    cat.cls = &clsRoot;
    cat.instMethods = &mlCat;
    cat.clsMethods = &mlCatCls;
    catlist[0] = &cat;

    ImageSections im;
    im.image_key = &im; // stable unique host key
    im.classlist = classlist;
    im.class_count = 2;
    im.catlist = catlist;
    im.cat_count = 1;

    std::string err;
    HCHECK(register_images({im}, err));
    if (!err.empty())
        std::printf("unexpected err: %s\n", err.c_str());
    HCHECK(duplicate_registration_count() == 0 && name_conflict_count() == 0);

    // 3. Name registry, isa / metaclass semantics, methods, categories.
    HCHECK(objc_getClass("HRoot") == &clsRoot && objc_lookUpClass("HSub") == &clsSub);
    HCHECK(objc_getClass("NoSuchHostClass") == nullptr);
    HCHECK(class_getSuperclass(&clsSub) == &clsRoot && class_getSuperclass(&clsRoot) == nullptr);
    HCHECK(class_isMetaClass(&metaSub) && !class_isMetaClass(&clsSub));
    HCHECK(class_getInstanceSize(&clsSub) == 24 && class_getInstanceSize(&clsRoot) == 16);
    HCHECK(class_getInstanceMethod(&clsSub, sel_registerName("value")) != nullptr);
    void *m_baseonly = class_getInstanceMethod(&clsRoot, sel_registerName("baseOnly"));
    HCHECK(m_baseonly && method_getImplementation(m_baseonly) == reinterpret_cast<void *>(&host_cat_override_imp));
    HCHECK(class_getInstanceMethod(&clsSub, sel_registerName("catNew")) != nullptr);
    HCHECK(class_getClassMethod(&clsSub, sel_registerName("load")) != nullptr);
    HCHECK(method_getImplementation(m_baseonly) == class_getMethodImplementation(&clsRoot, sel_registerName("baseOnly")));
    HCHECK(std::strcmp(method_getTypeEncoding(m_baseonly), "i16@0:8") == 0);
    void *iv = class_getInstanceVariable(&clsSub, "iv");
    HCHECK(iv != nullptr && ivar_getOffset(iv) == 8);

    unsigned int mc = 0;
    void **list = class_copyMethodList(&clsRoot, &mc);
    HCHECK(list != nullptr && mc == 4);
    std::free(list);

    // 4. Duplicate re-registration diagnostics & name conflict (first wins).
    size_t dup0 = duplicate_registration_count();
    HCHECK(register_images({im}, err));
    HCHECK(duplicate_registration_count() > dup0);
    list = class_copyMethodList(&clsRoot, &mc);
    HCHECK(mc == 4); // categories/methods not duplicated on repeat registration
    std::free(list);

    static TestClassT clsOther{}, metaOther{};
    static TestRoT roOther{}, mroOther{};
    clsOther = {&metaOther, nullptr, 0, 0, reinterpret_cast<uintptr_t>(&roOther)};
    metaOther = {&metaOther, &clsOther, 0, 0, reinterpret_cast<uintptr_t>(&mroOther)};
    roOther = {0, 8, 16, 0, nullptr, "HRoot", nullptr, nullptr, nullptr, nullptr, nullptr};
    mroOther = {1, 40, 40, 0, nullptr, "HRoot", nullptr, nullptr, nullptr, nullptr, nullptr};
    classlist_b[0] = &clsOther;
    ImageSections im_b;
    im_b.image_key = &im_b;
    im_b.classlist = classlist_b;
    im_b.class_count = 1;
    HCHECK(register_images({im_b}, err));
    HCHECK(name_conflict_count() == 1);
    HCHECK(objc_getClass("HRoot") == &clsRoot); // first registration still wins

    // 5. +load via run_all_load_methods: superclass-first, category after class, at most once.
    run_all_load_methods();
    run_all_load_methods();
    if (!(g_host_load_root == 1 && g_host_load_sub == 1 && g_host_load_cat == 1)) std::printf("loads: root=%d sub=%d cat=%d\n", g_host_load_root, g_host_load_sub, g_host_load_cat);
    HCHECK(g_host_load_root == 1 && g_host_load_sub == 1 && g_host_load_cat == 1);

    // 6. Lifecycle + nested autorelease pools with host IMPs.
    void *obj = guest_objc_alloc_instance(&clsSub);
    HCHECK(obj != nullptr);
    void *isa_read = nullptr;
    std::memcpy(&isa_read, obj, sizeof(isa_read));
    HCHECK(isa_read == &clsSub);
    int one = 1;
    std::memcpy(static_cast<char *>(obj) + 8, &one, 4);
    void *m_v = class_getInstanceMethod(&clsSub, sel_registerName("value"));
    HCHECK(m_v && reinterpret_cast<int (*)(void *, void *)>(method_getImplementation(m_v))(obj, s1) == 101);
    objc_retain(obj);
    objc_release(obj); // refs 2 -> 1, still alive
    HCHECK(g_host_sub_dealloc == 0 && g_host_root_dealloc == 0);
    objc_release(obj); // refs 1 -> 0 -> dealloc chain (sub + root) exactly once
    HCHECK(g_host_sub_dealloc == 1 && g_host_root_dealloc == 1);
    HCHECK(instance_alloc_count() == instance_free_count());

    uint64_t a0 = instance_alloc_count(), f0 = instance_free_count();
    int rd0 = g_host_root_dealloc, sd0 = g_host_sub_dealloc;
    void *outer = objc_autoreleasePoolPush(nullptr);
    void *p1 = guest_objc_alloc_instance(&clsSub);
    void *p2 = guest_objc_alloc_instance(&clsSub);
    objc_autorelease(p1);
    objc_autorelease(p2);
    void *inner = objc_autoreleasePoolPush(nullptr);
    void *p3 = guest_objc_alloc_instance(&clsSub);
    objc_autoreleaseReturnValue(p3);
    objc_autoreleasePoolPop(inner);
    if (!(g_host_root_dealloc - rd0 == 1)) std::printf("pool inner delta rd=%d sd=%d a=%llu f=%llu\n", g_host_root_dealloc - rd0, g_host_sub_dealloc - sd0, (unsigned long long)(instance_alloc_count() - a0), (unsigned long long)(instance_free_count() - f0));
    HCHECK(g_host_root_dealloc - rd0 == 1);
    objc_autoreleasePoolPop(outer);
    HCHECK(g_host_root_dealloc - rd0 == 3 && g_host_sub_dealloc - sd0 == 3);
    HCHECK(instance_alloc_count() - a0 == 3 && instance_free_count() - f0 == 3);
    HCHECK(instance_alloc_count() == instance_free_count());

    reset_for_testing();
    HCHECK(objc_getClass("HRoot") == nullptr); // clean reset

    // 7. Concurrent +initialize from 8 threads: executes once, reentrant lookup safe.
    {
        static TestClassT ic{}, im{}; // ic is class object (its isa = im metaclass)
        static TestRoT iro{}, imro{};
        static MethodListN iml{};
        static MethodListN miml{};
        iml = {24, 1, {{"value", "i16@0:8", reinterpret_cast<void *>(&host_root_value_imp)}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}}};
        miml = {24, 1, {{"initialize", "v16@0:8", reinterpret_cast<void *>(&host_plus_init_imp)}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}}};
        iro = {0, 8, 16, 0, nullptr, "HInitThread", &iml, nullptr, nullptr, nullptr, nullptr};
        imro = {1, 40, 40, 0, nullptr, "HInitThread", &miml, nullptr, nullptr, nullptr, nullptr};
        ic = {&im, nullptr, 0, 0, reinterpret_cast<uintptr_t>(&iro)};
        im = {&im, &ic, 0, 0, reinterpret_cast<uintptr_t>(&imro)};
        static const void *cl8[1] = {&ic};
        ImageSections iim;
        iim.image_key = &iim;
        iim.classlist = cl8;
        iim.class_count = 1;
        HCHECK(register_images({iim}, err));
        void *inst = guest_objc_alloc_instance(&ic);
        HCHECK(inst != nullptr);
        g_reentrant_self = inst;
        void *sel_val = sel_registerName("value");
        std::vector<std::thread> ths;
        std::atomic<int> got_imp_ok{0};
        for (int t = 0; t < 8; ++t) {
            ths.emplace_back([&] {
                void *fn = guest_objc_lookup_normal(inst, sel_val);
                if (fn == reinterpret_cast<void *>(&host_root_value_imp))
                    got_imp_ok.fetch_add(1);
            });
        }
        for (auto &t : ths)
            t.join();
        HCHECK(got_imp_ok.load() == 8);
        HCHECK(g_host_init_exec.load() == 1 && g_reentrant_lookup_ok);
        objc_release(inst); // -dealloc IMP on ic? ic has no dealloc -> objc_release frees via guest_objc_free_instance fallback
        HCHECK(instance_alloc_count() == instance_free_count());
        reset_for_testing();
    }

    if (failures == 0) {
        std::printf("D14_HOST_PASS all checks passed\n");
        return 0;
    }
    std::printf("D14_HOST_FAIL failures=%d\n", failures);
    return 1;
}
