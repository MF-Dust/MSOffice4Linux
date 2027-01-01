// Host stress & lifecycle tests for foundation_min.cpp + objc_rt.cpp.
// Calls registered Objective-C IMPs via guest_objc method lookup and verifies
// MRC ref counts, dealloc ordering, custom CF collection callbacks (key copy /
// value retain), and explicit D17 CF bridge identity. Also verifies underlying
// CF objects are removed from cf_object's registry after last release (stronger
// than LSan alone, since cf_object's global hash buckets are GC roots).
// Runs under -fsanitize=address,undefined with LeakSanitizer (detect_leaks=1).

#include "foundation_min.h"
#include "objc_rt.h"
extern "C" {
#include "cf_internal.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int g_checks = 0;
int g_failures = 0;

#define HCHECK(cond) do { \
    ++g_checks; \
    if (!(cond)) { \
        ++g_failures; \
        if (g_failures <= 40) std::printf("HOST_FAIL line %d: %s\n", __LINE__, #cond); \
    } \
} while (0)

template <typename Fn>
Fn imp_for(void *target, const char *sel) {
    void *selp = sel_registerName(sel);
    void *fn = guest_objc_lookup_normal(target, selp);
    if (!fn) {
        std::fprintf(stderr, "host_test: null IMP for %s\n", sel);
        std::abort();
    }
    return reinterpret_cast<Fn>(fn);
}

using VoidImp = void (*)(void *, void *);
using IdImp = void *(*)(void *, void *);
using ConstPtrImp = const void *(*)(void *, void *);
using CStrImp = void *(*)(void *, void *, const char *);
using CStrEncImp = void *(*)(void *, void *, const char *, unsigned long);
using LenImp = unsigned long (*)(void *, void *);
using CharImp = unsigned short (*)(void *, void *, unsigned long);
using BytesLenImp = void *(*)(void *, void *, const void *, unsigned long);
using IntArgImp = void *(*)(void *, void *, int);
using DblArgImp = void *(*)(void *, void *, double);
using ObjArgImp = void *(*)(void *, void *, void *);
using StrBoolImp = signed char (*)(void *, void *, void *);
using BoolRetImp = signed char (*)(void *, void *);
using DblRetImp = double (*)(void *, void *);
using IntRetImp = int (*)(void *, void *);
using IdxImp = void *(*)(void *, void *, unsigned long);
using SubRangeImp = void *(*)(void *, void *, NSRange);
using UTF8RetImp = const char *(*)(void *, void *);

void rel(void *obj) { imp_for<VoidImp>(obj, "release")(obj, sel_registerName("release")); }
void ret(void *obj) { (void)imp_for<IdImp>(obj, "retain")(obj, sel_registerName("retain")); }
void *autorel(void *obj) { return imp_for<IdImp>(obj, "autorelease")(obj, sel_registerName("autorelease")); }
void *borrowed_cf(void *obj) { return const_cast<void *>(imp_for<ConstPtrImp>(obj, "cfObject")(obj, sel_registerName("cfObject"))); }

void *new_pool() {
    void *cls = objc_getClass("NSAutoreleasePool");
    void *o = imp_for<IdImp>(cls, "alloc")(cls, sel_registerName("alloc"));
    return imp_for<IdImp>(o, "init")(o, sel_registerName("init"));
}

void pool_drain(void *pool) {
    imp_for<VoidImp>(pool, "drain")(pool, sel_registerName("drain"));
}

void *new_cstr_string(const char *s) {
    void *cls = objc_getClass("NSString");
    void *o = imp_for<IdImp>(cls, "alloc")(cls, sel_registerName("alloc"));
    return imp_for<CStrImp>(o, "initWithUTF8String:")(o, sel_registerName("initWithUTF8String:"), s);
}

} // namespace

int main() {
    HCHECK(guest_foundation_register_classes() == 1);
    HCHECK(guest_foundation_register_classes() == 1);
    void *clsNS = objc_getClass("NSString");
    HCHECK(clsNS != nullptr);
    HCHECK(class_getSuperclass(objc_getClass("NSMutableArray")) == objc_getClass("NSArray"));
    HCHECK(class_getSuperclass(objc_getClass("NSMutableDictionary")) == objc_getClass("NSDictionary"));
    HCHECK(guest_foundation_class_pointer("NoSuchFoundationClassXYZ") == nullptr);

    const uint64_t base_alloc0 = guest_objc_alloc_total();
    const uint64_t base_free0 = guest_objc_free_total();

    // 1. Synthetic __cfstring constant strings (UTF-16 flags=0x7d0, UTF-8 flags=0x7c8).
    {
        void *ccls = objc_getClass("__NSCFConstantString");
        HCHECK(ccls != nullptr);
        static const uint16_t u16_buf[] = {0x56FE, 0xD83D, 0xDE00, 'A'}; // 4 UTF-16 units
        struct CfConst16 { void *isa; uint32_t flags, pad; const void *str; uint64_t len; } c16;
        c16 = {ccls, 0x7d0, 0, u16_buf, 4};
        HCHECK(imp_for<LenImp>(&c16, "length")(&c16, nullptr) == 4);
        HCHECK(imp_for<CharImp>(&c16, "characterAtIndex:")(&c16, nullptr, 1) == 0xD83D);
        HCHECK(imp_for<CharImp>(&c16, "characterAtIndex:")(&c16, nullptr, 2) == 0xDE00);
        const char *c16u8 = imp_for<UTF8RetImp>(&c16, "UTF8String")(&c16, nullptr);
        HCHECK(c16u8 && std::strcmp(c16u8, "图😀A") == 0);
        HCHECK(imp_for<IdImp>(&c16, "retain")(&c16, nullptr) == &c16);
        imp_for<VoidImp>(&c16, "release")(&c16, nullptr);
        HCHECK(imp_for<IdImp>(&c16, "autorelease")(&c16, nullptr) == &c16);

        void *cmp = new_cstr_string("图😀A");
        HCHECK(imp_for<StrBoolImp>(&c16, "isEqualToString:")(&c16, nullptr, cmp) == 1);
        rel(cmp);

        struct CfConst8 { void *isa; uint32_t flags, pad; const char *str; uint64_t len; } c8;
        c8 = {ccls, 0x7c8, 0, "const-ascii", 11};
        HCHECK(imp_for<LenImp>(&c8, "length")(&c8, nullptr) == 11);
        const char *c8u8 = imp_for<UTF8RetImp>(&c8, "UTF8String")(&c8, nullptr);
        HCHECK(c8u8 && std::strcmp(c8u8, "const-ascii") == 0);
    }
    HCHECK(guest_objc_alloc_total() - base_alloc0 == guest_objc_free_total() - base_free0);

    // 2. Non-aborting invalid arguments (ASan/UBSan memory safety + no leaked self).
    for (int i = 0; i < 3; ++i) {
        uint64_t a0 = guest_objc_alloc_total(), f0 = guest_objc_free_total();
        void *o = imp_for<IdImp>(clsNS, "alloc")(clsNS, sel_registerName("alloc"));
        void *r = imp_for<CStrImp>(o, "initWithUTF8String:")(o, sel_registerName("initWithUTF8String:"), nullptr);
        HCHECK(r == nullptr); // releases o internally and returns nil
        HCHECK(guest_objc_alloc_total() - a0 == 1 && guest_objc_free_total() - f0 == 1);
        HCHECK(guest_objc_alloc_total() - guest_objc_free_total() == a0 - f0);

        HCHECK(imp_for<CStrImp>(clsNS, "stringWithUTF8String:")(clsNS, sel_registerName("stringWithUTF8String:"), nullptr) == nullptr);
        HCHECK(imp_for<CStrEncImp>(clsNS, "stringWithCString:encoding:")(clsNS, sel_registerName("stringWithCString:encoding:"), nullptr, 4) == nullptr);
        void *dcls = objc_getClass("NSData");
        HCHECK(imp_for<BytesLenImp>(dcls, "dataWithBytes:length:")(dcls, sel_registerName("dataWithBytes:length:"), nullptr, 16) == nullptr);
        HCHECK(guest_foundation_wrap_cf_object(nullptr) == nullptr);
        HCHECK(guest_foundation_get_cf_object(nullptr) == nullptr);
        HCHECK(guest_foundation_wrap_cf_object(CFAllocatorGetDefault()) == nullptr); // CF_ALLOCATOR unsupported
    }

    // 3. Nested NSAutoreleasePool lifecycle with exact allocation/free balance.
    {
        uint64_t a0 = guest_objc_alloc_total(), f0 = guest_objc_free_total();
        void *outer = new_pool();
        void *o1 = new_cstr_string("outer-pool-str");
        autorel(o1); // outer pool holds the sole reference
        void *inner = new_pool();
        void *i1 = new_cstr_string("inner-pool-str");
        autorel(i1); // inner pool holds the sole reference
        void *keep = new_cstr_string("keep-across");
        ret(keep);      // refs 2
        autorel(keep);  // inner pool will release one ref on drain

        HCHECK(imp_for<LenImp>(o1, "length")(o1, nullptr) == 14);
        imp_for<VoidImp>(inner, "release")(inner, sel_registerName("release")); // drains & releases pool itself
        // inner, i1 pointers must no longer be touched; keep and o1 remain alive.
        HCHECK(std::strcmp(imp_for<UTF8RetImp>(keep, "UTF8String")(keep, nullptr), "keep-across") == 0);
        HCHECK(std::strcmp(imp_for<UTF8RetImp>(o1, "UTF8String")(o1, nullptr), "outer-pool-str") == 0);
        rel(keep); // releases external ref -> keep destroyed here; never touch again
        pool_drain(outer); // releases o1 and outer pool instance; never touch again
        HCHECK(guest_objc_alloc_total() - a0 == 5 && guest_objc_free_total() - f0 == 5);
    }

    // 4. High-volume stress of strings, collections, numbers, data, URLs and D17 bridge.
    const int kIters = 4000;
    for (int i = 0; i < kIters; ++i) {
        uint64_t ia = guest_objc_alloc_total(), ifr = guest_objc_free_total();
        void *pool = new_pool();

        char srcbuf[64];
        std::snprintf(srcbuf, sizeof(srcbuf), "迭代%d-中文-😀", i);
        void *str = new_cstr_string(srcbuf); // +1 owned
        void *cfstr_borrowed = borrowed_cf(str);
        HCHECK(cfstr_borrowed && cf_lookup(cfstr_borrowed, CF_STRING, false) == cfstr_borrowed);
        const char *u8 = imp_for<UTF8RetImp>(str, "UTF8String")(str, nullptr);
        HCHECK(u8 && std::strcmp(u8, srcbuf) == 0);
        HCHECK(imp_for<LenImp>(str, "length")(str, nullptr) ==
               static_cast<unsigned long>(CFStringGetLength(static_cast<CFStringRef>(cfstr_borrowed))));
        void *scp = imp_for<IdImp>(str, "copy")(str, sel_registerName("copy")); // +1
        void *cf_scp = borrowed_cf(scp);
        void *cat = imp_for<ObjArgImp>(str, "stringByAppendingString:")(str, sel_registerName("stringByAppendingString:"), scp); // autoreleased
        HCHECK(cat && imp_for<LenImp>(cat, "length")(cat, nullptr) == 2 * imp_for<LenImp>(str, "length")(str, nullptr));
        void *sub = imp_for<SubRangeImp>(str, "substringWithRange:")(str, sel_registerName("substringWithRange:"), NSRange{0, 2}); // autoreleased
        HCHECK(sub && imp_for<LenImp>(sub, "length")(sub, nullptr) == 2);

        void *acls = objc_getClass("NSMutableArray");
        void *arr = imp_for<IdImp>(acls, "alloc")(acls, sel_registerName("alloc"));
        arr = imp_for<IdImp>(arr, "init")(arr, sel_registerName("init")); // +1 mutable array
        imp_for<void (*)(void *, void *, void *)>(arr, "addObject:")(arr, sel_registerName("addObject:"), str);
        imp_for<void (*)(void *, void *, void *)>(arr, "addObject:")(arr, sel_registerName("addObject:"), scp);
        rel(str); // str refs 2->1 (array holds)
        rel(scp); // scp refs 2->1 (array holds)
        HCHECK(imp_for<LenImp>(arr, "count")(arr, nullptr) == 2);
        HCHECK(imp_for<IdxImp>(arr, "objectAtIndex:")(arr, sel_registerName("objectAtIndex:"), 0) == str);
        HCHECK(imp_for<IdxImp>(arr, "objectAtIndex:")(arr, sel_registerName("objectAtIndex:"), 1) == scp);
        HCHECK(imp_for<StrBoolImp>(arr, "containsObject:")(arr, sel_registerName("containsObject:"), scp) == 1);
        void *mdcls = objc_getClass("NSMutableDictionary");
        void *dict = imp_for<IdImp>(mdcls, "alloc")(mdcls, sel_registerName("alloc"));
        dict = imp_for<IdImp>(dict, "init")(dict, sel_registerName("init")); // +1 mutable dict (dcls remains NSData)
        void *k = new_cstr_string("key-x");
        void *v = new_cstr_string("val-y");
        imp_for<void (*)(void *, void *, void *, void *)>(dict, "setObject:forKey:")(dict, sel_registerName("setObject:forKey:"), v, k);
        rel(k); // original key wrapper freed (key copy owned by dict)
        rel(v); // v refs 2->1 (dict holds)
        void *tmpk = new_cstr_string("key-x");
        autorel(tmpk); // pool owns
        void *gotv = imp_for<ObjArgImp>(dict, "objectForKey:")(dict, sel_registerName("objectForKey:"), tmpk);
        HCHECK(gotv == v);

        void *arrk = new_cstr_string("arr-key");
        imp_for<void (*)(void *, void *, void *, void *)>(dict, "setObject:forKey:")(dict, sel_registerName("setObject:forKey:"), arr, arrk);
        rel(arrk);
        HCHECK(imp_for<LenImp>(dict, "count")(dict, nullptr) == 2);
        rel(dict); // releases arr one ref and all dict keys/values
        rel(arr);  // final release of arr -> releases str & scp -> CFStrings freed
        HCHECK(cf_lookup(cfstr_borrowed, CF_STRING, false) == nullptr);
        HCHECK(cf_lookup(cf_scp, CF_STRING, false) == nullptr);

        // NSNumber, NSData, NSURL (autoreleased convenience returns in pool).
        void *ncls = objc_getClass("NSNumber");
        void *num = imp_for<IntArgImp>(ncls, "numberWithInt:")(ncls, sel_registerName("numberWithInt:"), 123);
        HCHECK(imp_for<IntRetImp>(num, "intValue")(num, nullptr) == 123);
        void *dnum = imp_for<DblArgImp>(ncls, "numberWithDouble:")(ncls, sel_registerName("numberWithDouble:"), 2.5);
        HCHECK(imp_for<DblRetImp>(dnum, "doubleValue")(dnum, nullptr) == 2.5);
        HCHECK(imp_for<BoolRetImp>(dnum, "boolValue")(dnum, nullptr) == 1);

        unsigned char raw[5] = {0x00, 0xAB, 0x00, 0xFF, 0x10};
        void *dcls = objc_getClass("NSData");
        void *dat = imp_for<BytesLenImp>(dcls, "dataWithBytes:length:")(dcls, sel_registerName("dataWithBytes:length:"), raw, 5);
        HCHECK(dat && imp_for<LenImp>(dat, "length")(dat, nullptr) == 5);
        const unsigned char *dbp = static_cast<const unsigned char *>(imp_for<ConstPtrImp>(dat, "bytes")(dat, sel_registerName("bytes")));
        HCHECK(dbp && std::memcmp(dbp, raw, 5) == 0);

        void *pstr = new_cstr_string("/tmp/p-测试 file.txt");
        autorel(pstr); // pool owns sole ref
        void *ucls = objc_getClass("NSURL");
        void *url = imp_for<ObjArgImp>(ucls, "fileURLWithPath:")(ucls, sel_registerName("fileURLWithPath:"), pstr); // autoreleased
        HCHECK(url != nullptr);
        void *upath = imp_for<IdImp>(url, "path")(url, sel_registerName("path")); // autoreleased
        HCHECK(imp_for<StrBoolImp>(upath, "isEqualToString:")(upath, sel_registerName("isEqualToString:"), pstr) == 1);

        // D17 explicit bridge: CF -> NS -> CF identity and exact CF ref counts.
        CFStringRef ext = CFStringCreateWithCString(nullptr, "ext-cf-roundtrip", kCFStringEncodingUTF8);
        HCHECK(ext && CFGetRetainCount(ext) == 1);
        void *wns = guest_foundation_wrap_cf_object(ext); // +1 ObjC wrapper; ext refs 2
        HCHECK(wns != nullptr && CFGetRetainCount(ext) == 2);
        void *gcf = guest_foundation_get_cf_object(wns); // +1 CF ref -> ext refs 3
        HCHECK(gcf == ext && CFGetRetainCount(ext) == 3);
        CFRelease(gcf); // ext refs 2
        rel(wns);       // wrapper dealloc -> CFRelease(ext) -> ext refs 1
        HCHECK(CFGetRetainCount(ext) == 1);
        CFRelease(ext); // ext refs 0 -> finalized & freed
        HCHECK(cf_lookup(ext, CF_ANY, false) == nullptr);

        pool_drain(pool); // releases cat, sub, tmpk, num, dnum, dat, pstr, url, upath and pool itself
        HCHECK(guest_objc_alloc_total() - ia == guest_objc_free_total() - ifr);
        if (g_failures)
            break;
    }

    // Drain J's base pool leftovers (there should be none) and verify global totals.
    HCHECK(guest_objc_alloc_total() == guest_objc_free_total());
    std::printf("FOUNDATION_HOST_%s checks=%d failures=%d alloc=%llu free=%llu\n",
                g_failures ? "FAIL" : "PASS", g_checks, g_failures,
                static_cast<unsigned long long>(guest_objc_alloc_total()),
                static_cast<unsigned long long>(guest_objc_free_total()));
    return g_failures ? 1 : 0;
}
