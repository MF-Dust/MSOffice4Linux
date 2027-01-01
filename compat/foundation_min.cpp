// Minimal Foundation NS wrapper objects over standalone CoreFoundation,
// integrated with J's ObjC runtime (compat/objc_rt.cpp) via synthetic Apple ABI
// class metadata registered by a default-priority C++ static initializer (after objc_rt globals).
//
// Ownership model:
// - Every wrapper instance is allocated by guest_objc_alloc_instance(cls)
//   (isa at +0, J-managed MRC ref count in g_objects) and owns exactly ONE +1 CF
//   reference stored at instance offset +8 (except NSAutoreleasePool, whose +8
//   slot stores its autorelease pool push token). Wrapper release to 0 dispatches
//   -dealloc, which CFRelease's the underlying CF object and calls
//   guest_objc_free_instance(self). NSString subclasses also own a malloc'd
//   UTF-8 cache pointer at offset +16, freed in NSString -dealloc.
// - Constant strings @"..." are Mach-O __cfstring objects (32 bytes) whose isa
//   slot binds ___CFConstantStringClassReference to our __NSCFConstantString
//   class_t address. They never go through +alloc; -retain/-autorelease are
//   no-ops returning self and -release is a no-op. Their CFString is materialized
//   once from (flags, str, length) and cached in a process-lifetime map.
// - No NS wrapper pointer is ever passed directly to CF functions as a CF object:
//   CF->NS / NS->CF crossing uses guest_foundation_wrap_cf_object /
//   guest_foundation_get_cf_object or the borrowed -cfObject accessor. CF
//   collections store NS wrapper pointers as void* values managed by custom
//   callbacks that invoke ObjC retain/release/copy (never CFRetain on wrappers).
//
// MRC conventions:
// - +alloc, -init*, -copy, guest_foundation_wrap_cf_object return +1 owned refs.
// - Class convenience factories (+stringWithUTF8String:, +numberWithInt:, etc.)
//   and object-returning non-copy instance methods (-substring..., -path, etc.)
//   return autoreleased (+0) objects via J's thread-local autorelease pools.

#include "foundation_min.h"
#include "objc_rt.h"
extern "C" {
#include "cf_internal.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" {
alignas(8) unsigned char guest_fd_cls_NSObject[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSObject[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSString[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSString[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSArray[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSArray[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSMutableArray[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSMutableArray[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSDictionary[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSDictionary[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSMutableDictionary[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSMutableDictionary[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSNumber[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSNumber[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSData[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSData[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSURL[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSURL[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSAutoreleasePool[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSAutoreleasePool[40] = {0};
alignas(8) unsigned char guest_fd_cls_NSConstantString[40] = {0};
alignas(8) unsigned char guest_fd_meta_NSConstantString[40] = {0};
}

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

struct MethodList64 {
    uint32_t entsize, count;
    BigMethod m[64];
};
static_assert(offsetof(MethodList64, m) == 8, "method_list_t entries start at +8");

static_assert(sizeof(NSRange) == 16, "NSRange LP64 layout");

// NSString encodings (verified in upstream corefoundation/CFStringUtilities.c).
constexpr unsigned long kNsAsciiEncoding = 1;
constexpr unsigned long kNsUtf8Encoding = 4;
constexpr uint32_t kEntsizeBig = 24;

// Instance byte offsets (inside the guest_objc_alloc_instance allocation).
constexpr size_t kOffCf = 8;        // +1 CFTypeRef (or pool token for NSAutoreleasePool)
constexpr size_t kOffUtf8 = 16;     // char* malloc'd UTF-8 cache (NSString & subclasses)
constexpr size_t kSizeBase = 16;    // NSObject instance size
constexpr size_t kSizeString = 24;  // NSString instance size

void *read_slot(const void *obj, size_t off) {
    void *v = nullptr;
    std::memcpy(&v, static_cast<const unsigned char *>(obj) + off, sizeof(v));
    return v;
}

void write_slot(void *obj, size_t off, const void *v) {
    std::memcpy(static_cast<unsigned char *>(obj) + off, &v, sizeof(v));
}

uint32_t read_u32(const void *p, size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, static_cast<const unsigned char *>(p) + off, sizeof(v));
    return v;
}

uint64_t read_u64(const void *p, size_t off) {
    uint64_t v = 0;
    std::memcpy(&v, static_cast<const unsigned char *>(p) + off, sizeof(v));
    return v;
}

[[noreturn]] void fd_fatal(const char *msg) {
    std::fputs("foundation_min: ", stderr);
    std::fputs(msg, stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);
    std::abort();
}

void fd_warn(const char *msg) {
    std::fputs("foundation_min: ", stderr);
    std::fputs(msg, stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);
}

void *cNSObject = nullptr, *cNSString = nullptr, *cNSArray = nullptr, *cNSMutableArray = nullptr;
void *cNSDictionary = nullptr, *cNSMutableDictionary = nullptr, *cNSNumber = nullptr;
void *cNSData = nullptr, *cNSURL = nullptr, *cNSAutoreleasePool = nullptr, *cConstString = nullptr;

bool is_class_or_subclass(void *cls, void *target) {
    if (!cls || !target)
        return false;
    for (int i = 0; cls && i < 256; ++i) {
        if (cls == target)
            return true;
        cls = class_getSuperclass(cls);
    }
    return false;
}

bool is_const_string(const void *obj) {
    return obj && object_getClass(const_cast<void *>(obj)) == cConstString;
}

bool is_fd_wrapper_class(void *cls) {
    return is_class_or_subclass(cls, cNSObject);
}

void *bridge_objc_retain(void *p);
void bridge_objc_release(void *p);
bool bridge_is_equal(const void *a, const void *b);

// ---------------- Constant string materialization cache ----------------

struct ConstStringEntry {
    CFStringRef cf = nullptr; // +1 CFString owned for process lifetime (never released)
    std::string utf8;
    bool utf8_ok = false;
};

struct ConstCache {
    std::mutex mtx;
    std::unordered_map<const void *, ConstStringEntry> map;
};

ConstCache &const_cache() {
    static ConstCache c;
    return c;
}

ConstStringEntry *const_entry_for(const void *key) {
    if (!key)
        return nullptr;
    ConstCache &cc = const_cache();
    {
        std::lock_guard<std::mutex> lk(cc.mtx);
        auto it = cc.map.find(key);
        if (it != cc.map.end())
            return &it->second;
    }

    // __cfstring layout (32B): isa@0, flags(u32)@8, str(ptr)@16, length(u64)@24.
    // Verified on Clang 23 output: ASCII literals use flags=0x7c8 with UTF-8
    // bytes and byte length; non-ASCII literals use flags=0x7d0 with UTF-16
    // code units and UTF-16 code unit length (bit 0x10 marks UTF-16 storage).
    uint32_t flags = read_u32(key, 8);
    const void *str = read_slot(key, 16);
    uint64_t len64 = read_u64(key, 24);
    if ((len64 && !str) || len64 > (1ULL << 28)) {
        fd_warn("malformed __cfstring header encountered");
        return nullptr;
    }
    CFIndex n = static_cast<CFIndex>(len64);
    CFStringRef cf = nullptr;
    if (flags & 0x10)
        cf = CFStringCreateWithCharacters(nullptr, static_cast<const UniChar *>(str), n);
    else
        cf = CFStringCreateWithBytes(nullptr, static_cast<const UInt8 *>(str), n,
                                     kCFStringEncodingUTF8, false);

    ConstStringEntry entry;
    entry.cf = cf;
    if (cf) {
        size_t cap = static_cast<size_t>(CFStringGetLength(cf)) * 3 + 4;
        std::vector<char> buf(cap);
        if (CFStringGetCString(cf, buf.data(), static_cast<CFIndex>(cap), kCFStringEncodingUTF8)) {
            entry.utf8.assign(buf.data(), std::strlen(buf.data()));
            entry.utf8_ok = true;
        }
    }

    std::lock_guard<std::mutex> lk(cc.mtx);
    auto res = cc.map.emplace(key, std::move(entry));
    if (!res.second) {
        // Lost a race to another thread materializing the same constant string.
        if (entry.cf)
            CFRelease(entry.cf);
    }
    return &res.first->second;
}

CFStringRef const_string_cf(const void *key) {
    ConstStringEntry *e = const_entry_for(key);
    return e ? e->cf : nullptr;
}

// Borrowed CFStringRef for NSString wrappers and constant strings; NULL if obj
// is not a bridged string (or an uninitialized wrapper). Never casts wrapper
// pointers themselves to CFStringRef.
CFStringRef string_as_cf(const void *obj) {
    if (!obj)
        return nullptr;
    if (is_const_string(obj))
        return const_string_cf(obj);
    void *cls = object_getClass(const_cast<void *>(obj));
    if (is_class_or_subclass(cls, cNSString))
        return static_cast<CFStringRef>(read_slot(obj, kOffCf));
    return nullptr;
}

CFArrayRef array_as_cf(const void *obj) {
    if (!obj || !is_class_or_subclass(object_getClass(const_cast<void *>(obj)), cNSArray))
        return nullptr;
    return static_cast<CFArrayRef>(read_slot(obj, kOffCf));
}

CFDictionaryRef dict_as_cf(const void *obj) {
    if (!obj || !is_class_or_subclass(object_getClass(const_cast<void *>(obj)), cNSDictionary))
        return nullptr;
    return static_cast<CFDictionaryRef>(read_slot(obj, kOffCf));
}

CFDataRef data_as_cf(const void *obj) {
    if (!obj || !is_class_or_subclass(object_getClass(const_cast<void *>(obj)), cNSData))
        return nullptr;
    return static_cast<CFDataRef>(read_slot(obj, kOffCf));
}

CFNumberRef number_as_cf(const void *obj) {
    if (!obj || !is_class_or_subclass(object_getClass(const_cast<void *>(obj)), cNSNumber))
        return nullptr;
    return static_cast<CFNumberRef>(read_slot(obj, kOffCf));
}

void *bridge_objc_retain(void *p) {
    if (!p || is_const_string(p))
        return p;
    if (is_fd_wrapper_class(object_getClass(p)))
        return objc_retain(p);
    return p;
}

void bridge_objc_release(void *p) {
    if (!p || is_const_string(p))
        return;
    if (is_fd_wrapper_class(object_getClass(p)))
        objc_release(p);
}

unsigned long hash_cf_string(CFStringRef cf) {
    if (!cf)
        return 0;
    CFIndex n = CFStringGetLength(cf);
    const UniChar *chars = CFStringGetCharactersPtr(cf);
    uint64_t h = 14695981039346656037ULL;
    for (CFIndex i = 0; i < n; ++i) {
        UniChar c = chars ? chars[i] : CFStringGetCharacterAtIndex(cf, i);
        h ^= static_cast<uint64_t>(c & 0xff);
        h *= 1099511628211ULL;
        h ^= static_cast<uint64_t>(c >> 8);
        h *= 1099511628211ULL;
    }
    return static_cast<unsigned long>(h);
}

bool bridge_is_equal(const void *a, const void *b) {
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    CFStringRef sa = string_as_cf(a), sb = string_as_cf(b);
    if (sa || sb)
        return sa && sb && CFStringCompare(sa, sb, 0) == kCFCompareEqualTo;
    CFNumberRef na = number_as_cf(a), nb = number_as_cf(b);
    if (na || nb)
        return na && nb && CFNumberCompare(na, nb, nullptr) == kCFCompareEqualTo;
    CFDataRef da = data_as_cf(a), db = data_as_cf(b);
    if (da || db) {
        if (!da || !db)
            return false;
        CFIndex la = CFDataGetLength(da), lb = CFDataGetLength(db);
        return la == lb && (la == 0 || std::memcmp(CFDataGetBytePtr(da), CFDataGetBytePtr(db), la) == 0);
    }
    return false;
}

void replace_cf_slot(void *self, const void *new_cf_owned) {
    void *old = read_slot(self, kOffCf);
    write_slot(self, kOffCf, new_cf_owned);
    if (old)
        CFRelease(old);
}

void clear_utf8_cache(void *self) {
    void *p = read_slot(self, kOffUtf8);
    if (p) {
        write_slot(self, kOffUtf8, nullptr);
        std::free(p);
    }
}

void *wrap_string_take_cf(CFStringRef cf_owned) {
    if (!cf_owned)
        return nullptr;
    void *obj = guest_objc_alloc_instance(cNSString);
    if (!obj) {
        CFRelease(cf_owned);
        return nullptr;
    }
    write_slot(obj, kOffCf, cf_owned);
    return obj;
}

void *wrap_string_autoreleased_take_cf(CFStringRef cf_owned) {
    void *obj = wrap_string_take_cf(cf_owned);
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

void *wrap_cf_take_in_class(void *cls, const void *cf_owned) {
    if (!cf_owned)
        return nullptr;
    void *obj = guest_objc_alloc_instance(cls);
    if (!obj) {
        CFRelease(cf_owned);
        return nullptr;
    }
    write_slot(obj, kOffCf, cf_owned);
    return obj;
}

CFStringRef copy_utf16_concat(CFStringRef a, CFStringRef b) {
    CFIndex na = CFStringGetLength(a), nb = CFStringGetLength(b);
    if (nb > PTRDIFF_MAX / 2 - na || na + nb > (CFIndex)(1u << 28))
        return nullptr;
    CFIndex total = na + nb;
    std::vector<UniChar> buf(static_cast<size_t>(total) ? static_cast<size_t>(total) : 1);
    if (na)
        CFStringGetCharacters(a, CFRangeMake(0, na), buf.data());
    if (nb)
        CFStringGetCharacters(b, CFRangeMake(0, nb), buf.data() + na);
    return CFStringCreateWithCharacters(nullptr, total ? buf.data() : nullptr, total);
}

// ---------------- NSObject IMPs ----------------

void *imp_alloc(void *cls, void *) {
    return guest_objc_alloc_instance(cls);
}

void *imp_init(void *self, void *) {
    return self;
}

void *imp_ns_retain(void *self, void *) {
    if (!self || is_const_string(self))
        return self;
    return objc_retain(self);
}

void imp_ns_release(void *self, void *) {
    if (!self || is_const_string(self))
        return;
    objc_release(self);
}

void *imp_ns_autorelease(void *self, void *) {
    if (!self || is_const_string(self))
        return self;
    return objc_autorelease(self);
}

void imp_ns_dealloc(void *self, void *) {
    const void *cf = read_slot(self, kOffCf);
    write_slot(self, kOffCf, nullptr);
    if (cf)
        CFRelease(cf);
    guest_objc_free_instance(self);
}

void *imp_ns_class(void *self, void *) {
    return self ? object_getClass(self) : nullptr;
}

unsigned long imp_ns_hash(void *self, void *) {
    return static_cast<unsigned long>(reinterpret_cast<uintptr_t>(self));
}

signed char imp_ns_isEqual(void *self, void *cmd, void *other) {
    (void)cmd;
    return bridge_is_equal(self, other) ? 1 : 0;
}

void *imp_ns_copy(void *self, void *) {
    return self ? bridge_objc_retain(self) : nullptr;
}

void *imp_ns_description(void *self, void *) {
    const char *cn = self ? class_getName(object_getClass(self)) : nullptr;
    return wrap_string_autoreleased_take_cf(
        CFStringCreateWithCString(nullptr, cn ? cn : "NSObject", kCFStringEncodingUTF8));
}

const void *imp_borrowed_cfobject(void *self, void *) {
    if (!self)
        return nullptr;
    if (is_const_string(self))
        return const_string_cf(self); // borrowed cached CFStringRef
    if (is_class_or_subclass(object_getClass(self), cNSAutoreleasePool))
        return nullptr;
    if (is_fd_wrapper_class(object_getClass(self)))
        return read_slot(self, kOffCf);
    return nullptr;
}

// ---------------- NSString IMPs ----------------

void *imp_string_init(void *self, void *) {
    if (self && !read_slot(self, kOffCf)) {
        CFStringRef empty = CFStringCreateWithCharacters(nullptr, nullptr, 0);
        write_slot(self, kOffCf, empty);
    }
    return self;
}

void *imp_initWithUTF8String(void *self, void *cmd, const char *s) {
    (void)cmd;
    if (!s || !self) {
        fd_warn("-initWithUTF8String: received NULL argument; returning nil");
        if (self)
            objc_release(self);
        return nullptr;
    }
    CFStringRef cf = CFStringCreateWithCString(nullptr, s, kCFStringEncodingUTF8);
    if (!cf) {
        fd_warn("-initWithUTF8String: invalid UTF-8 bytes; returning nil");
        objc_release(self);
        return nullptr;
    }
    clear_utf8_cache(self);
    replace_cf_slot(self, cf);
    return self;
}

void *imp_initWithString(void *self, void *cmd, void *other) {
    (void)cmd;
    CFStringRef cf = string_as_cf(other);
    if (!self || !cf) {
        fd_warn("-initWithString: argument is not a bridged NSString; returning nil");
        if (self)
            objc_release(self);
        return nullptr;
    }
    CFStringRef copy = CFStringCreateCopy(nullptr, cf);
    if (!copy) {
        objc_release(self);
        return nullptr;
    }
    clear_utf8_cache(self);
    replace_cf_slot(self, copy);
    return self;
}

unsigned long imp_length(void *self, void *) {
    CFStringRef cf = string_as_cf(self);
    return cf ? static_cast<unsigned long>(CFStringGetLength(cf)) : 0;
}

unsigned short imp_characterAtIndex(void *self, void *cmd, unsigned long idx) {
    (void)cmd;
    CFStringRef cf = string_as_cf(self);
    CFIndex n = cf ? CFStringGetLength(cf) : 0;
    if (!cf || idx >= static_cast<unsigned long>(n)) {
        std::fprintf(stderr, "foundation_min: NSString characterAtIndex: index %lu out of bounds (length %ld)\n",
                     idx, static_cast<long>(n));
        std::fflush(stderr);
        std::abort();
    }
    return static_cast<unsigned short>(CFStringGetCharacterAtIndex(cf, static_cast<CFIndex>(idx)));
}

const char *imp_UTF8String(void *self, void *) {
    if (!self)
        return nullptr;
    if (is_const_string(self)) {
        ConstStringEntry *e = const_entry_for(self);
        return (e && e->utf8_ok) ? e->utf8.c_str() : nullptr;
    }
    CFStringRef cf = static_cast<CFStringRef>(read_slot(self, kOffCf));
    if (!cf)
        return nullptr;
    char *cache = static_cast<char *>(read_slot(self, kOffUtf8));
    if (cache)
        return cache;
    CFIndex n = CFStringGetLength(cf);
    if (n < 0 || n > (1LL << 28))
        return nullptr;
    size_t cap = static_cast<size_t>(n) * 3 + 4;
    char *buf = static_cast<char *>(std::malloc(cap));
    if (!buf)
        return nullptr;
    if (!CFStringGetCString(cf, buf, static_cast<CFIndex>(cap), kCFStringEncodingUTF8)) {
        std::free(buf);
        return nullptr;
    }
    write_slot(self, kOffUtf8, buf);
    return buf;
}

const char *imp_cStringUsingEncoding(void *self, void *cmd, unsigned long encoding) {
    (void)cmd;
    CFStringRef cf = string_as_cf(self);
    if (!cf)
        return nullptr;
    if (encoding == kNsUtf8Encoding)
        return imp_UTF8String(self, nullptr);
    if (encoding == kNsAsciiEncoding) {
        CFIndex n = CFStringGetLength(cf);
        for (CFIndex i = 0; i < n; ++i)
            if (CFStringGetCharacterAtIndex(cf, i) > 0x7f)
                return nullptr; // lossless=false: non-ASCII has no pure ASCII encoding
        return imp_UTF8String(self, nullptr);
    }
    return nullptr; // unsupported encodings fail explicitly (never fake bytes)
}

signed char imp_isEqualToString(void *self, void *cmd, void *other) {
    (void)cmd;
    CFStringRef a = string_as_cf(self), b = string_as_cf(other);
    return (a && b && CFStringCompare(a, b, 0) == kCFCompareEqualTo) ? 1 : 0;
}

unsigned long imp_string_hash(void *self, void *) {
    return hash_cf_string(string_as_cf(self));
}

long imp_compare(void *self, void *cmd, void *other) {
    (void)cmd;
    CFStringRef a = string_as_cf(self), b = string_as_cf(other);
    if (!a || !b)
        fd_fatal("-compare: argument is not a bridged NSString");
    return static_cast<long>(CFStringCompare(a, b, 0)); // -1 / 0 / 1
}

void *make_substring(CFStringRef cf, CFIndex loc, CFIndex len) {
    CFStringRef sub = CFStringCreateWithSubstring(nullptr, cf, CFRangeMake(loc, len));
    return wrap_string_autoreleased_take_cf(sub);
}

void *imp_substringFromIndex(void *self, void *cmd, unsigned long loc) {
    (void)cmd;
    CFStringRef cf = string_as_cf(self);
    unsigned long total = cf ? static_cast<unsigned long>(CFStringGetLength(cf)) : 0;
    if (!cf || loc > total) {
        std::fprintf(stderr, "foundation_min: NSString substringFromIndex: index %lu out of bounds (length %lu)\n",
                     loc, total);
        std::fflush(stderr);
        std::abort();
    }
    return make_substring(cf, static_cast<CFIndex>(loc), CFStringGetLength(cf) - static_cast<CFIndex>(loc));
}

void *imp_substringToIndex(void *self, void *cmd, unsigned long loc) {
    (void)cmd;
    CFStringRef cf = string_as_cf(self);
    unsigned long total = cf ? static_cast<unsigned long>(CFStringGetLength(cf)) : 0;
    if (!cf || loc > total) {
        std::fprintf(stderr, "foundation_min: NSString substringToIndex: index %lu out of bounds (length %lu)\n",
                     loc, total);
        std::fflush(stderr);
        std::abort();
    }
    return make_substring(cf, 0, static_cast<CFIndex>(loc));
}

void *imp_substringWithRange(void *self, void *cmd, NSRange range) {
    (void)cmd;
    CFStringRef cf = string_as_cf(self);
    unsigned long total = cf ? static_cast<unsigned long>(CFStringGetLength(cf)) : 0;
    if (!cf || range.location > total || range.length > total - range.location) {
        std::fprintf(stderr,
                     "foundation_min: NSString substringWithRange: range {%lu, %lu} out of bounds (length %lu)\n",
                     range.location, range.length, total);
        std::fflush(stderr);
        std::abort();
    }
    return make_substring(cf, static_cast<CFIndex>(range.location), static_cast<CFIndex>(range.length));
}

void *imp_stringByAppendingString(void *self, void *cmd, void *other) {
    (void)cmd;
    CFStringRef a = string_as_cf(self), b = string_as_cf(other);
    if (!a || !b) {
        fd_warn("-stringByAppendingString: argument is not a bridged NSString; returning nil");
        return nullptr;
    }
    return wrap_string_autoreleased_take_cf(copy_utf16_concat(a, b));
}

void *imp_string_copy(void *self, void *) {
    CFStringRef cf = string_as_cf(self);
    return cf ? wrap_string_take_cf(CFStringCreateCopy(nullptr, cf)) : nullptr;
}

void imp_string_dealloc(void *self, void *cmd) {
    clear_utf8_cache(self);
    imp_ns_dealloc(self, cmd);
}

void *imp_stringWithUTF8String(void *cls, void *cmd, const char *s) {
    (void)cmd;
    if (!s)
        return nullptr;
    void *obj = objc_alloc(cls);
    if (!obj)
        return nullptr;
    void *sel = sel_registerName("initWithUTF8String:");
    void *fn = guest_objc_lookup_normal(obj, sel);
    void *res = reinterpret_cast<void *(*)(void *, void *, const char *)>(fn)(obj, sel, s);
    if (!res)
        return nullptr; // initWithUTF8String: already released obj on failure
    return objc_autorelease(res);
}

void *imp_stringWithCString_encoding(void *cls, void *cmd, const char *s, unsigned long encoding) {
    (void)cmd;
    if (!s)
        return nullptr;
    CFStringEncoding cfenc = 0;
    if (encoding == kNsUtf8Encoding)
        cfenc = kCFStringEncodingUTF8;
    else if (encoding == kNsAsciiEncoding)
        cfenc = kCFStringEncodingASCII;
    else {
        fd_warn("+stringWithCString:encoding: unsupported encoding; returning nil");
        return nullptr;
    }
    CFStringRef cf = CFStringCreateWithCString(nullptr, s, cfenc);
    if (!cf)
        return nullptr;
    void *obj = guest_objc_alloc_instance(cls);
    if (!obj) {
        CFRelease(cf);
        return nullptr;
    }
    write_slot(obj, kOffCf, cf);
    return objc_autorelease(obj);
}

void *imp_stringWithString(void *cls, void *cmd, void *other) {
    (void)cmd;
    CFStringRef cf = string_as_cf(other);
    if (!cf) {
        fd_warn("+stringWithString: argument is not a bridged NSString; returning nil");
        return nullptr;
    }
    void *obj = guest_objc_alloc_instance(cls);
    if (!obj)
        return nullptr;
    write_slot(obj, kOffCf, CFStringCreateCopy(nullptr, cf));
    return objc_autorelease(obj);
}

// ---------------- Collection custom CF callbacks (NS wrapper aware) ----------------

const void *cb_obj_retain(CFAllocatorRef, const void *v) { return bridge_objc_retain(const_cast<void *>(v)); }
void cb_obj_release(CFAllocatorRef, const void *v) { bridge_objc_release(const_cast<void *>(v)); }
Boolean cb_obj_equal(const void *a, const void *b) { return bridge_is_equal(a, b) ? 1 : 0; }

CFHashCode cb_key_hash(const void *key) {
    CFStringRef cfk = string_as_cf(key);
    if (cfk)
        return static_cast<CFHashCode>(hash_cf_string(cfk));
    // Non-string keys are rejected by setObject:forKey:; keep lookup hashing safe.
    return static_cast<CFHashCode>(reinterpret_cast<uintptr_t>(key) | 1u);
}

// Dictionary key copy callback: CFDictionary stores the returned pointer and
// later passes it to cb_key_release. Copying produces an independent immutable
// NSString wrapper owning its own +1 CFString copy (Cocoa copy-key semantics).
const void *cb_key_copy_retain(CFAllocatorRef, const void *key) {
    CFStringRef cfk = string_as_cf(key);
    if (!cfk)
        return nullptr;
    CFStringRef copy = CFStringCreateCopy(nullptr, cfk);
    return wrap_string_take_cf(copy);
}

const CFArrayCallBacks kFdArrayCallbacks = {
    0, cb_obj_retain, cb_obj_release, nullptr, cb_obj_equal
};
const CFDictionaryKeyCallBacks kFdDictKeyCallbacks = {
    0, cb_key_copy_retain, cb_obj_release, nullptr, cb_obj_equal, cb_key_hash
};
const CFDictionaryValueCallBacks kFdDictValueCallbacks = {
    0, cb_obj_retain, cb_obj_release, nullptr, cb_obj_equal
};

CFArrayRef create_cf_array(bool mut, const void *const *values, CFIndex count) {
    if (mut) {
        CFMutableArrayRef m = CFArrayCreateMutable(nullptr, count, &kFdArrayCallbacks);
        if (!m)
            return nullptr;
        for (CFIndex i = 0; i < count; ++i)
            CFArrayAppendValue(m, values[i]);
        return m;
    }
    return CFArrayCreate(nullptr, const_cast<const void **>(values), count, &kFdArrayCallbacks);
}

CFDictionaryRef create_cf_dict(bool mut, const void *const *keys, const void *const *values, CFIndex count) {
    if (mut) {
        CFMutableDictionaryRef d = CFDictionaryCreateMutable(nullptr, count, &kFdDictKeyCallbacks, &kFdDictValueCallbacks);
        if (!d)
            return nullptr;
        for (CFIndex i = 0; i < count; ++i)
            CFDictionarySetValue(d, keys[i], values[i]);
        return d;
    }
    return CFDictionaryCreate(nullptr, const_cast<const void **>(keys), const_cast<const void **>(values),
                              count, &kFdDictKeyCallbacks, &kFdDictValueCallbacks);
}

// ---------------- NSArray / NSMutableArray IMPs ----------------

void *imp_array_init(void *self, void *) {
    bool mut = is_class_or_subclass(object_getClass(self), cNSMutableArray);
    replace_cf_slot(self, create_cf_array(mut, nullptr, 0));
    return self;
}

unsigned long imp_count(void *self, void *) {
    CFArrayRef a = array_as_cf(self);
    return a ? static_cast<unsigned long>(CFArrayGetCount(a)) : 0;
}

void *imp_objectAtIndex(void *self, void *cmd, unsigned long idx) {
    (void)cmd;
    CFArrayRef a = array_as_cf(self);
    CFIndex n = a ? CFArrayGetCount(a) : 0;
    if (!a || idx >= static_cast<unsigned long>(n)) {
        std::fprintf(stderr, "foundation_min: NSArray objectAtIndex: index %lu out of bounds (count %ld)\n",
                     idx, static_cast<long>(n));
        std::fflush(stderr);
        std::abort();
    }
    return const_cast<void *>(CFArrayGetValueAtIndex(a, static_cast<CFIndex>(idx)));
}

signed char imp_containsObject(void *self, void *cmd, void *obj) {
    (void)cmd;
    CFArrayRef a = array_as_cf(self);
    if (!a || !obj)
        return 0;
    return CFArrayContainsValue(a, CFRangeMake(0, CFArrayGetCount(a)), obj) ? 1 : 0;
}

void imp_addObject(void *self, void *cmd, void *obj) {
    (void)cmd;
    CFArrayRef a = array_as_cf(self);
    if (!a || !obj)
        fd_fatal("-[NSMutableArray addObject:]: nil/invalid object or receiver");
    CFArrayAppendValue(const_cast<CFMutableArrayRef>(a), obj);
}

void imp_removeLastObject(void *self, void *cmd) {
    (void)cmd;
    CFArrayRef a = array_as_cf(self);
    CFIndex n = a ? CFArrayGetCount(a) : 0;
    if (!a || n <= 0)
        fd_fatal("-[NSMutableArray removeLastObject]: empty or invalid array");
    CFArrayRemoveValueAtIndex(const_cast<CFMutableArrayRef>(a), n - 1);
}

void *imp_array_copy(void *self, void *) {
    CFArrayRef a = array_as_cf(self);
    if (!a)
        return nullptr;
    CFIndex n = CFArrayGetCount(a);
    std::vector<const void *> vals(static_cast<size_t>(n) ? static_cast<size_t>(n) : 1, nullptr);
    if (n)
        CFArrayGetValues(a, CFRangeMake(0, n), vals.data());
    return wrap_cf_take_in_class(cNSArray, create_cf_array(false, vals.data(), n));
}

void *imp_arrayWithObjectsCount(void *cls, void *cmd, const void *const *objects, unsigned long count) {
    (void)cmd;
    if (count > (1ULL << 20) || (count && !objects))
        fd_fatal("+arrayWithObjects:count: invalid objects pointer/count");
    for (unsigned long i = 0; i < count; ++i)
        if (!objects[i])
            fd_fatal("+arrayWithObjects:count: NULL element");
    bool mut = is_class_or_subclass(cls, cNSMutableArray);
    const void *cf = create_cf_array(mut, objects, static_cast<CFIndex>(count));
    void *obj = wrap_cf_take_in_class(cls, cf);
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

void *imp_arrayWithArray(void *cls, void *cmd, void *other) {
    (void)cmd;
    CFArrayRef a = array_as_cf(other);
    if (!a) {
        fd_warn("+arrayWithArray: argument is not a bridged NSArray; returning nil");
        return nullptr;
    }
    CFIndex n = CFArrayGetCount(a);
    std::vector<const void *> vals(static_cast<size_t>(n) ? static_cast<size_t>(n) : 1, nullptr);
    if (n)
        CFArrayGetValues(a, CFRangeMake(0, n), vals.data());
    bool mut = is_class_or_subclass(cls, cNSMutableArray);
    void *obj = wrap_cf_take_in_class(cls, create_cf_array(mut, vals.data(), n));
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

void *imp_array_factory(void *cls, void *cmd) {
    return imp_arrayWithObjectsCount(cls, cmd, nullptr, 0);
}

// ---------------- NSDictionary / NSMutableDictionary IMPs ----------------

void *imp_dict_init(void *self, void *) {
    bool mut = is_class_or_subclass(object_getClass(self), cNSMutableDictionary);
    replace_cf_slot(self, create_cf_dict(mut, nullptr, nullptr, 0));
    return self;
}

unsigned long imp_dict_count(void *self, void *) {
    CFDictionaryRef d = dict_as_cf(self);
    return d ? static_cast<unsigned long>(CFDictionaryGetCount(d)) : 0;
}

void *imp_objectForKey(void *self, void *cmd, void *key) {
    (void)cmd;
    CFDictionaryRef d = dict_as_cf(self);
    if (!d || !key)
        return nullptr;
    return const_cast<void *>(CFDictionaryGetValue(d, key));
}

void imp_setObjectForKey(void *self, void *cmd, void *object, void *key) {
    (void)cmd;
    CFDictionaryRef d = dict_as_cf(self);
    if (!d || !object || !key || !string_as_cf(key))
        fd_fatal("-[NSMutableDictionary setObject:forKey:]: requires non-nil object and NSString key");
    CFDictionarySetValue(const_cast<CFMutableDictionaryRef>(d), key, object);
}

void *imp_dictWithObjectsForKeysCount(void *cls, void *cmd, const void *const *objects,
                                      const void *const *keys, unsigned long count) {
    (void)cmd;
    if (count > (1ULL << 20) || (count && (!objects || !keys)))
        fd_fatal("+dictionaryWithObjects:forKeys:count: invalid pointers/count");
    for (unsigned long i = 0; i < count; ++i) {
        if (!objects[i] || !keys[i] || !string_as_cf(keys[i]))
            fd_fatal("+dictionaryWithObjects:forKeys:count: nil value or non-NSString key");
    }
    bool mut = is_class_or_subclass(cls, cNSMutableDictionary);
    void *obj = wrap_cf_take_in_class(cls, create_cf_dict(mut, keys, objects, static_cast<CFIndex>(count)));
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

void *imp_dict_factory(void *cls, void *cmd) {
    return imp_dictWithObjectsForKeysCount(cls, cmd, nullptr, nullptr, 0);
}

// ---------------- NSNumber IMPs ----------------

CFNumberRef make_cf_number(CFNumberType type, const void *p) {
    return CFNumberCreate(nullptr, type, p);
}

void *wrap_number_autoreleased(CFNumberRef cf) {
    void *obj = wrap_cf_take_in_class(cNSNumber, cf);
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

void *imp_number_init(void *self, void *) {
    int v = 0;
    replace_cf_slot(self, make_cf_number(kCFNumberSInt32Type, &v));
    return self;
}

int imp_intValue(void *self, void *) {
    int v = 0;
    CFNumberRef n = number_as_cf(self);
    if (n)
        CFNumberGetValue(n, kCFNumberSInt32Type, &v);
    return v;
}

long imp_integerValue(void *self, void *) {
    int64_t v = 0;
    CFNumberRef n = number_as_cf(self);
    if (n)
        CFNumberGetValue(n, kCFNumberSInt64Type, &v);
    return static_cast<long>(v);
}

double imp_doubleValue(void *self, void *) {
    double v = 0.0;
    CFNumberRef n = number_as_cf(self);
    if (n)
        CFNumberGetValue(n, kCFNumberFloat64Type, &v);
    return v;
}

float imp_floatValue(void *self, void *) {
    float v = 0.0f;
    CFNumberRef n = number_as_cf(self);
    if (n)
        CFNumberGetValue(n, kCFNumberFloat32Type, &v);
    return v;
}

signed char imp_boolValue(void *self, void *) {
    double v = imp_doubleValue(self, nullptr);
    return v != 0.0 ? 1 : 0;
}

signed char imp_isEqualToNumber(void *self, void *cmd, void *other) {
    (void)cmd;
    CFNumberRef a = number_as_cf(self), b = number_as_cf(other);
    return (a && b && CFNumberCompare(a, b, nullptr) == kCFCompareEqualTo) ? 1 : 0;
}

void *imp_numberWithInt(void *cls, void *cmd, int value) {
    (void)cls; (void)cmd;
    return wrap_number_autoreleased(make_cf_number(kCFNumberSInt32Type, &value));
}

void *imp_numberWithInteger(void *cls, void *cmd, long value) {
    (void)cls; (void)cmd;
    int64_t v = static_cast<int64_t>(value);
    return wrap_number_autoreleased(make_cf_number(kCFNumberSInt64Type, &v));
}

void *imp_numberWithBool(void *cls, void *cmd, signed char value) {
    (void)cls; (void)cmd;
    int8_t v = value ? 1 : 0;
    return wrap_number_autoreleased(make_cf_number(kCFNumberSInt8Type, &v));
}

void *imp_numberWithDouble(void *cls, void *cmd, double value) {
    (void)cls; (void)cmd;
    return wrap_number_autoreleased(make_cf_number(kCFNumberFloat64Type, &value));
}

// ---------------- NSData IMPs ----------------

void *imp_data_init(void *self, void *) {
    replace_cf_slot(self, CFDataCreate(nullptr, nullptr, 0));
    return self;
}

const void *imp_bytes(void *self, void *) {
    CFDataRef d = data_as_cf(self);
    return d ? CFDataGetBytePtr(d) : nullptr;
}

unsigned long imp_data_length(void *self, void *) {
    CFDataRef d = data_as_cf(self);
    return d ? static_cast<unsigned long>(CFDataGetLength(d)) : 0;
}

signed char imp_isEqualToData(void *self, void *cmd, void *other) {
    (void)cmd;
    CFDataRef a = data_as_cf(self), b = data_as_cf(other);
    if (!a || !b)
        return 0;
    CFIndex la = CFDataGetLength(a), lb = CFDataGetLength(b);
    if (la != lb)
        return 0;
    return (la == 0 || std::memcmp(CFDataGetBytePtr(a), CFDataGetBytePtr(b), la) == 0) ? 1 : 0;
}

void *imp_dataWithBytesLength(void *cls, void *cmd, const void *bytes, unsigned long length) {
    (void)cmd;
    if (length > (1ULL << 31) || (length && !bytes)) {
        fd_warn("+dataWithBytes:length: invalid bytes/length; returning nil");
        return nullptr;
    }
    void *obj = wrap_cf_take_in_class(cls, CFDataCreate(nullptr, static_cast<const UInt8 *>(bytes),
                                                       static_cast<CFIndex>(length)));
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

// ---------------- NSURL IMPs ----------------

void *imp_url_path(void *self, void *) {
    CFURLRef u = static_cast<CFURLRef>(self && is_class_or_subclass(object_getClass(self), cNSURL)
                                          ? read_slot(self, kOffCf) : nullptr);
    if (!u)
        return nullptr;
    return wrap_string_autoreleased_take_cf(CFURLCopyFileSystemPath(u, kCFURLPOSIXPathStyle));
}

void *imp_url_absoluteString(void *self, void *) {
    CFURLRef u = static_cast<CFURLRef>(self && is_class_or_subclass(object_getClass(self), cNSURL)
                                          ? read_slot(self, kOffCf) : nullptr);
    if (!u)
        return nullptr;
    return wrap_string_autoreleased_take_cf(CFStringCreateCopy(nullptr, CFURLGetString(u)));
}

void *imp_fileURLWithPath(void *cls, void *cmd, void *pathObj) {
    (void)cmd;
    CFStringRef path = string_as_cf(pathObj);
    if (!path) {
        fd_warn("+fileURLWithPath: argument is not a bridged NSString; returning nil");
        return nullptr;
    }
    CFURLRef url = CFURLCreateWithFileSystemPath(nullptr, path, kCFURLPOSIXPathStyle, false);
    if (!url)
        return nullptr;
    void *obj = wrap_cf_take_in_class(cls, url);
    if (!obj)
        return nullptr;
    return objc_autorelease(obj);
}

// ---------------- NSAutoreleasePool IMPs ----------------

void *imp_pool_init(void *self, void *) {
    if (self && !read_slot(self, kOffCf)) {
        void *tok = objc_autoreleasePoolPush(nullptr);
        write_slot(self, kOffCf, tok);
    }
    return self;
}

void imp_pool_release_or_drain(void *self, void *) {
    if (!self)
        return;
    void *tok = read_slot(self, kOffCf);
    if (tok) {
        write_slot(self, kOffCf, nullptr);
        objc_autoreleasePoolPop(tok);
    }
    objc_release(self);
}

void imp_pool_dealloc(void *self, void *) {
    void *tok = read_slot(self, kOffCf);
    if (tok) {
        write_slot(self, kOffCf, nullptr);
        objc_autoreleasePoolPop(tok);
    }
    guest_objc_free_instance(self);
}

// ---------------- Synthetic metadata construction ----------------

unsigned char *g_cls_bytes[11];
unsigned char *g_meta_bytes[11];
MethodList64 g_inst_ml[11];
MethodList64 g_meta_ml[11];
const void *g_classlist[11];
int g_registered = 0;
int g_image_cookie = 0;

void fill_ml(MethodList64 &ml, std::initializer_list<BigMethod> items) {
    if (items.size() > 64)
        fd_fatal("internal method list capacity exceeded");
    ml.entsize = kEntsizeBig;
    ml.count = static_cast<uint32_t>(items.size());
    uint32_t i = 0;
    for (const auto &b : items)
        ml.m[i++] = b;
}

// Add explicit core MRC lifecycle methods to each class's own instance list.
void append_lifecycle(MethodList64 &ml) {
    if (ml.count + 3 > 64)
        fd_fatal("method list capacity for lifecycle exceeded");
    ml.m[ml.count++] = {"retain", "@16@0:8", reinterpret_cast<void *>(&imp_ns_retain)};
    ml.m[ml.count++] = {"release", "v16@0:8", reinterpret_cast<void *>(&imp_ns_release)};
    ml.m[ml.count++] = {"autorelease", "@16@0:8", reinterpret_cast<void *>(&imp_ns_autorelease)};
}

bool build_metadata_and_register() {
    unsigned char *cls_bufs[11] = {
        guest_fd_cls_NSObject, guest_fd_cls_NSString, guest_fd_cls_NSArray, guest_fd_cls_NSMutableArray,
        guest_fd_cls_NSDictionary, guest_fd_cls_NSMutableDictionary, guest_fd_cls_NSNumber,
        guest_fd_cls_NSData, guest_fd_cls_NSURL, guest_fd_cls_NSAutoreleasePool, guest_fd_cls_NSConstantString
    };
    unsigned char *meta_bufs[11] = {
        guest_fd_meta_NSObject, guest_fd_meta_NSString, guest_fd_meta_NSArray, guest_fd_meta_NSMutableArray,
        guest_fd_meta_NSDictionary, guest_fd_meta_NSMutableDictionary, guest_fd_meta_NSNumber,
        guest_fd_meta_NSData, guest_fd_meta_NSURL, guest_fd_meta_NSAutoreleasePool, guest_fd_meta_NSConstantString
    };
    for (int i = 0; i < 11; ++i) {
        g_cls_bytes[i] = cls_bufs[i];
        g_meta_bytes[i] = meta_bufs[i];
    }

    // Fill instance method tables.
    fill_ml(g_inst_ml[0], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_init)},
        {"dealloc", "v16@0:8", reinterpret_cast<void *>(&imp_ns_dealloc)},
        {"isEqual:", "c24@0:8@16", reinterpret_cast<void *>(&imp_ns_isEqual)},
        {"hash", "Q16@0:8", reinterpret_cast<void *>(&imp_ns_hash)},
        {"copy", "@16@0:8", reinterpret_cast<void *>(&imp_ns_copy)},
        {"class", "#16@0:8", reinterpret_cast<void *>(&imp_ns_class)},
        {"description", "@16@0:8", reinterpret_cast<void *>(&imp_ns_description)},
        {"cfObject", "^v16@0:8", reinterpret_cast<void *>(&imp_borrowed_cfobject)}
    });
    append_lifecycle(g_inst_ml[0]);

    fill_ml(g_inst_ml[1], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_string_init)},
        {"initWithUTF8String:", "@24@0:8*16", reinterpret_cast<void *>(&imp_initWithUTF8String)},
        {"initWithString:", "@24@0:8@16", reinterpret_cast<void *>(&imp_initWithString)},
        {"length", "Q16@0:8", reinterpret_cast<void *>(&imp_length)},
        {"characterAtIndex:", "S24@0:8Q16", reinterpret_cast<void *>(&imp_characterAtIndex)},
        {"UTF8String", "*16@0:8", reinterpret_cast<void *>(&imp_UTF8String)},
        {"cStringUsingEncoding:", "*24@0:8Q16", reinterpret_cast<void *>(&imp_cStringUsingEncoding)},
        {"isEqualToString:", "c24@0:8@16", reinterpret_cast<void *>(&imp_isEqualToString)},
        {"isEqual:", "c24@0:8@16", reinterpret_cast<void *>(&imp_isEqualToString)},
        {"hash", "Q16@0:8", reinterpret_cast<void *>(&imp_string_hash)},
        {"compare:", "q24@0:8@16", reinterpret_cast<void *>(&imp_compare)},
        {"substringFromIndex:", "@24@0:8Q16", reinterpret_cast<void *>(&imp_substringFromIndex)},
        {"substringToIndex:", "@24@0:8Q16", reinterpret_cast<void *>(&imp_substringToIndex)},
        {"substringWithRange:", "@40@0:8{NSRange=QQ}16", reinterpret_cast<void *>(&imp_substringWithRange)},
        {"stringByAppendingString:", "@24@0:8@16", reinterpret_cast<void *>(&imp_stringByAppendingString)},
        {"copy", "@16@0:8", reinterpret_cast<void *>(&imp_string_copy)},
        {"dealloc", "v16@0:8", reinterpret_cast<void *>(&imp_string_dealloc)}
    });
    append_lifecycle(g_inst_ml[1]);

    fill_ml(g_inst_ml[2], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_array_init)},
        {"count", "Q16@0:8", reinterpret_cast<void *>(&imp_count)},
        {"objectAtIndex:", "@24@0:8Q16", reinterpret_cast<void *>(&imp_objectAtIndex)},
        {"containsObject:", "c24@0:8@16", reinterpret_cast<void *>(&imp_containsObject)},
        {"copy", "@16@0:8", reinterpret_cast<void *>(&imp_array_copy)}
    });
    append_lifecycle(g_inst_ml[2]);

    fill_ml(g_inst_ml[3], {
        {"addObject:", "v24@0:8@16", reinterpret_cast<void *>(&imp_addObject)},
        {"removeLastObject", "v16@0:8", reinterpret_cast<void *>(&imp_removeLastObject)}
    });
    append_lifecycle(g_inst_ml[3]);

    fill_ml(g_inst_ml[4], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_dict_init)},
        {"count", "Q16@0:8", reinterpret_cast<void *>(&imp_dict_count)},
        {"objectForKey:", "@24@0:8@16", reinterpret_cast<void *>(&imp_objectForKey)}
    });
    append_lifecycle(g_inst_ml[4]);

    fill_ml(g_inst_ml[5], {
        {"setObject:forKey:", "v32@0:8@16@24", reinterpret_cast<void *>(&imp_setObjectForKey)}
    });
    append_lifecycle(g_inst_ml[5]);

    fill_ml(g_inst_ml[6], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_number_init)},
        {"intValue", "i16@0:8", reinterpret_cast<void *>(&imp_intValue)},
        {"integerValue", "q16@0:8", reinterpret_cast<void *>(&imp_integerValue)},
        {"doubleValue", "d16@0:8", reinterpret_cast<void *>(&imp_doubleValue)},
        {"floatValue", "f16@0:8", reinterpret_cast<void *>(&imp_floatValue)},
        {"boolValue", "c16@0:8", reinterpret_cast<void *>(&imp_boolValue)},
        {"isEqualToNumber:", "c24@0:8@16", reinterpret_cast<void *>(&imp_isEqualToNumber)},
        {"isEqual:", "c24@0:8@16", reinterpret_cast<void *>(&imp_isEqualToNumber)}
    });
    append_lifecycle(g_inst_ml[6]);

    fill_ml(g_inst_ml[7], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_data_init)},
        {"bytes", "r^v16@0:8", reinterpret_cast<void *>(&imp_bytes)},
        {"length", "Q16@0:8", reinterpret_cast<void *>(&imp_data_length)},
        {"isEqualToData:", "c24@0:8@16", reinterpret_cast<void *>(&imp_isEqualToData)},
        {"isEqual:", "c24@0:8@16", reinterpret_cast<void *>(&imp_isEqualToData)}
    });
    append_lifecycle(g_inst_ml[7]);

    fill_ml(g_inst_ml[8], {
        {"path", "@16@0:8", reinterpret_cast<void *>(&imp_url_path)},
        {"absoluteString", "@16@0:8", reinterpret_cast<void *>(&imp_url_absoluteString)}
    });
    append_lifecycle(g_inst_ml[8]);

    fill_ml(g_inst_ml[9], {
        {"init", "@16@0:8", reinterpret_cast<void *>(&imp_pool_init)},
        {"release", "v16@0:8", reinterpret_cast<void *>(&imp_pool_release_or_drain)},
        {"drain", "v16@0:8", reinterpret_cast<void *>(&imp_pool_release_or_drain)},
        {"dealloc", "v16@0:8", reinterpret_cast<void *>(&imp_pool_dealloc)}
    });
    // Pool has custom release in its own list; add retain/autorelease explicitly.
    g_inst_ml[9].m[g_inst_ml[9].count++] = {"retain", "@16@0:8", reinterpret_cast<void *>(&imp_ns_retain)};
    g_inst_ml[9].m[g_inst_ml[9].count++] = {"autorelease", "@16@0:8", reinterpret_cast<void *>(&imp_ns_autorelease)};

    fill_ml(g_inst_ml[10], {}); // __NSCFConstantString: inherits all NSString methods
    append_lifecycle(g_inst_ml[10]);

    // Fill metaclass method tables (class methods). +alloc explicit on each.
    fill_ml(g_meta_ml[0], {{"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)}});
    fill_ml(g_meta_ml[1], {
        {"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)},
        {"stringWithUTF8String:", "@24@0:8*16", reinterpret_cast<void *>(&imp_stringWithUTF8String)},
        {"stringWithCString:encoding:", "@32@0:8*16Q24", reinterpret_cast<void *>(&imp_stringWithCString_encoding)},
        {"stringWithString:", "@24@0:8@16", reinterpret_cast<void *>(&imp_stringWithString)}
    });
    fill_ml(g_meta_ml[2], {
        {"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)},
        {"array", "@16@0:8", reinterpret_cast<void *>(&imp_array_factory)},
        {"arrayWithObjects:count:", "@32@0:8^@16Q24", reinterpret_cast<void *>(&imp_arrayWithObjectsCount)},
        {"arrayWithArray:", "@24@0:8@16", reinterpret_cast<void *>(&imp_arrayWithArray)}
    });
    fill_ml(g_meta_ml[3], {{"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)}});
    fill_ml(g_meta_ml[4], {
        {"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)},
        {"dictionary", "@16@0:8", reinterpret_cast<void *>(&imp_dict_factory)},
        {"dictionaryWithObjects:forKeys:count:",
         "@40@0:8^@16^@24Q32", reinterpret_cast<void *>(&imp_dictWithObjectsForKeysCount)}
    });
    fill_ml(g_meta_ml[5], {{"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)}});
    fill_ml(g_meta_ml[6], {
        {"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)},
        {"numberWithInt:", "@24@0:8i16", reinterpret_cast<void *>(&imp_numberWithInt)},
        {"numberWithInteger:", "@24@0:8q16", reinterpret_cast<void *>(&imp_numberWithInteger)},
        {"numberWithBool:", "@24@0:8c16", reinterpret_cast<void *>(&imp_numberWithBool)},
        {"numberWithDouble:", "@24@0:8d16", reinterpret_cast<void *>(&imp_numberWithDouble)}
    });
    fill_ml(g_meta_ml[7], {
        {"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)},
        {"dataWithBytes:length:", "@32@0:8r^v16Q24", reinterpret_cast<void *>(&imp_dataWithBytesLength)}
    });
    fill_ml(g_meta_ml[8], {
        {"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)},
        {"fileURLWithPath:", "@24@0:8@16", reinterpret_cast<void *>(&imp_fileURLWithPath)}
    });
    fill_ml(g_meta_ml[9], {{"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)}});
    fill_ml(g_meta_ml[10], {{"alloc", "@16@0:8", reinterpret_cast<void *>(&imp_alloc)}});

    const char *names[11] = {
        "NSObject", "NSString", "NSArray", "NSMutableArray", "NSDictionary", "NSMutableDictionary",
        "NSNumber", "NSData", "NSURL", "NSAutoreleasePool", "__NSCFConstantString"
    };
    int super_idx[11] = {-1, 0, 0, 2, 0, 4, 0, 0, 0, 0, 1};
    uint32_t sizes[11] = {
        kSizeBase, kSizeString, kSizeBase, kSizeBase, kSizeBase, kSizeBase,
        kSizeBase, kSizeBase, kSizeBase, kSizeBase, kSizeString
    };

    static MethodList64 *s_inst_ml_ptrs[11];
    static MethodList64 *s_meta_ml_ptrs[11];
    static TestRoT s_ro[11], s_mro[11];

    for (int i = 0; i < 11; ++i) {
        s_inst_ml_ptrs[i] = &g_inst_ml[i];
        s_meta_ml_ptrs[i] = &g_meta_ml[i];
        void *cls_ptr = g_cls_bytes[i];
        void *meta_ptr = g_meta_bytes[i];
        void *sup_cls = super_idx[i] >= 0 ? static_cast<void *>(g_cls_bytes[super_idx[i]]) : nullptr;
        void *sup_meta = super_idx[i] >= 0 ? static_cast<void *>(g_meta_bytes[super_idx[i]])
                                           : static_cast<void *>(g_cls_bytes[0]); // root meta super = root class

        memset(&s_ro[i], 0, sizeof(TestRoT));
        s_ro[i].flags = (i == 0) ? 2u : 0u; // RO_ROOT on NSObject
        s_ro[i].instanceStart = (i == 0) ? 8u : 16u;
        s_ro[i].instanceSize = sizes[i];
        s_ro[i].name = names[i];
        s_ro[i].baseMethodList = s_inst_ml_ptrs[i];

        memset(&s_mro[i], 0, sizeof(TestRoT));
        s_mro[i].flags = 1u; // RO_META
        s_mro[i].instanceStart = 40;
        s_mro[i].instanceSize = 40;
        s_mro[i].name = names[i];
        s_mro[i].baseMethodList = s_meta_ml_ptrs[i];

        TestClassT cls_val = {meta_ptr, sup_cls, 0, 0, reinterpret_cast<uintptr_t>(&s_ro[i])};
        TestClassT meta_val = {g_meta_bytes[0], sup_meta, 0, 0, reinterpret_cast<uintptr_t>(&s_mro[i])};
        std::memcpy(g_cls_bytes[i], &cls_val, sizeof(TestClassT));
        std::memcpy(g_meta_bytes[i], &meta_val, sizeof(TestClassT));
        g_classlist[i] = cls_ptr;
    }

    cNSObject = g_cls_bytes[0];
    cNSString = g_cls_bytes[1];
    cNSArray = g_cls_bytes[2];
    cNSMutableArray = g_cls_bytes[3];
    cNSDictionary = g_cls_bytes[4];
    cNSMutableDictionary = g_cls_bytes[5];
    cNSNumber = g_cls_bytes[6];
    cNSData = g_cls_bytes[7];
    cNSURL = g_cls_bytes[8];
    cNSAutoreleasePool = g_cls_bytes[9];
    cConstString = g_cls_bytes[10];

    guest_objc::ImageSections im;
    im.image_key = &g_image_cookie; // unique host key; never re-registered
    im.image_begin = 0;
    im.image_end = 0; // do not add a host range to g_image_ranges
    im.classlist = g_classlist;
    im.class_count = 11;

    std::string err;
    if (!guest_objc::register_images({im}, err)) {
        std::fprintf(stderr, "foundation_min: class registration failed: %s\n", err.c_str());
        std::fflush(stderr);
        return false;
    }
    g_registered = 1;
    return true;
}

} // namespace

extern "C" int guest_foundation_register_classes(void) {
    static std::mutex reg_mtx;
    std::lock_guard<std::mutex> lk(reg_mtx);
    if (g_registered)
        return 1;
    return build_metadata_and_register() ? 1 : 0;
}

// Registration is intentionally NOT run from .init_array: calling objc_rt's
// global std::unordered_map/mutex objects from another translation unit's static
// constructor is a cross-TU init-order fiasco if link order changes (UBSan
// observed modulo-by-zero bucket_count). macho-run calls this function via a weak
// hook from LoadedProgram::validate_tables_and_tls (allow_execution) after all
// host C++ static initialization has completed and before guest ObjC classes are
// registered. Host unit tests call guest_foundation_register_classes() directly.

extern "C" void *guest_foundation_get_cf_object(void *obj) {
    if (!obj)
        return nullptr;
    if (is_const_string(obj)) {
        CFStringRef cf = const_string_cf(obj);
        return cf ? const_cast<void *>(CFRetain(cf)) : nullptr;
    }
    void *cls = object_getClass(obj);
    if (is_class_or_subclass(cls, cNSAutoreleasePool))
        return nullptr;
    if (is_fd_wrapper_class(cls)) {
        const void *cf = read_slot(obj, kOffCf);
        return cf ? const_cast<void *>(CFRetain(cf)) : nullptr;
    }
    return nullptr;
}

extern "C" void *guest_foundation_wrap_cf_object(const void *cf_obj) {
    if (!cf_obj)
        return nullptr;
    CFTypeID tid = CFGetTypeID(cf_obj);
    const void *cf = nullptr;
    void *cls = nullptr;
    if (tid == CFStringGetTypeID()) {
        cf = CFRetain(cf_obj);
        cls = cNSString;
    } else if (tid == CFArrayGetTypeID()) {
        cf = CFRetain(cf_obj);
        cls = cNSArray;
    } else if (tid == CFDictionaryGetTypeID()) {
        cf = CFRetain(cf_obj);
        cls = cNSDictionary;
    } else if (tid == CFDataGetTypeID()) {
        cf = CFRetain(cf_obj);
        cls = cNSData;
    } else if (tid == CFURLGetTypeID()) {
        cf = CFRetain(cf_obj);
        cls = cNSURL;
    } else if (tid == CFNumberGetTypeID()) {
        cf = CFRetain(cf_obj);
        cls = cNSNumber;
    } else if (tid == CFBooleanGetTypeID()) {
        // Box CFBoolean as a CFNumber so NSNumber -intValue/-boolValue use CFNumber APIs.
        Boolean b = CFBooleanGetValue(static_cast<CFBooleanRef>(cf_obj));
        int8_t v = b ? 1 : 0;
        cf = CFNumberCreate(nullptr, kCFNumberSInt8Type, &v);
        cls = cNSNumber;
    } else {
        return nullptr; // unsupported CF type: never guess or pointer-cast
    }
    return wrap_cf_take_in_class(cls, cf); // +1 owned ObjC wrapper reference
}

extern "C" void *guest_foundation_class_pointer(const char *name) {
    if (!name || !g_registered)
        return nullptr;
    return objc_getClass(name);
}
