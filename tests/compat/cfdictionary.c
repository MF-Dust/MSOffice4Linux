// The same x86_64 guest runs against Darling and the standalone implementation.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CFHashCode) == 8 && sizeof(CFDictionaryKeyCallBacks) == 48 &&
               offsetof(CFDictionaryKeyCallBacks, hash) == 40 && sizeof(CFDictionaryValueCallBacks) == 40 &&
               offsetof(CFDictionaryValueCallBacks, equal) == 32, "Darwin x86_64 dictionary ABI");

static int test_documents(void)
{
    CFStringRef name = CFStringCreateWithCharacters(NULL, u"文\0A", 3);
    CFStringRef same = CFStringCreateWithCharacters(NULL, u"文\0A!", 3);
    CFStringRef other = CFStringCreateWithCharacters(NULL, u"文\0B", 3);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)"A\0B", 3);
    CFDataRef copy = CFDataCreateCopy(NULL, data);
    REQUIRE(name && same && other && data && copy && CFEqual(name, same) && !CFEqual(name, other));
    REQUIRE(CFHash(name) == CFHash(same) && CFHash(data) == CFHash(copy));
    REQUIRE(kCFTypeDictionaryKeyCallBacks.hash(name) == CFHash(same));
    const void *keys[] = {name, same, other}, *values[] = {data, other, data};
    CFDictionaryRef original = CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
                                                   &kCFTypeDictionaryValueCallBacks);
    REQUIRE(original && CFGetTypeID(original) == CFDictionaryGetTypeID());
    CFRelease(name);
    CFRelease(data);
    keys[0] = values[0] = NULL;
    REQUIRE(CFDictionaryGetCount(original) == 2 && CFDictionaryGetCountOfKey(original, same) == 1);
    REQUIRE(CFEqual(CFDictionaryGetValue(original, same), copy));
    REQUIRE(CFDictionaryContainsValue(original, copy) && CFDictionaryGetCountOfValue(original, copy) == 2);
    REQUIRE(!CFDictionaryContainsValue(original, other) && !CFDictionaryGetCountOfKey(original, copy));
    const void *out = other;
    REQUIRE(!CFDictionaryGetValueIfPresent(original, copy, &out) && out == other);
    REQUIRE(CFDictionaryGetValueIfPresent(original, same, NULL));
    REQUIRE(CFDictionaryGetValueIfPresent(original, other, &out) && CFEqual(out, copy));

    CFMutableDictionaryRef work = CFDictionaryCreateMutableCopy(NULL, 0, original);
    REQUIRE(work && CFEqual(work, original) && CFHash(work) == CFHash(original));
    CFRelease(original);
    CFDictionarySetValue(work, same, CFDictionaryGetValue(work, same));
    CFDictionaryRef saved = CFDictionaryCreateCopy(NULL, work);
    CFDictionarySetValue(work, same, other);
    REQUIRE(saved && !CFEqual(saved, work) && CFDictionaryGetCountOfValue(work, copy) == 1);
    CFDictionaryRemoveAllValues(work);
    CFDictionaryAddValue(work, other, copy);
    CFDictionaryAddValue(work, same, copy);
    REQUIRE(CFEqual(work, saved) && CFEqual(saved, work));
    CFRelease(saved);
    CFRelease(work);

    work = CFDictionaryCreateMutable(NULL, 0, &kCFCopyStringDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    REQUIRE(work);
    CFDictionarySetValue(work, same, copy);
    CFStringRef lookup = CFStringCreateCopy(NULL, same);
    CFRelease(same);
    CFRelease(copy);
    CFRelease(other);
    REQUIRE(lookup && CFDictionaryContainsKey(work, lookup));
    REQUIRE(CFDataGetLength(CFDictionaryGetValue(work, lookup)) == 3);
    CFStringRef desc = CFCopyDescription(work);
    REQUIRE(desc && CFStringGetLength(desc) > 0);
    CFRelease(desc);
    CFRelease(lookup);
    CFRelease(work);
    return 0;
}

static int test_raw(void)
{
    int a = 1, b = 1, c = 2, value = 4;
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 1, NULL, NULL);
    REQUIRE(d);
    CFDictionaryAddValue(d, &a, &value);
    REQUIRE(!CFDictionaryContainsKey(d, &b));
    CFDictionarySetValue(d, &b, &value);
    CFDictionarySetValue(d, &c, NULL);
    CFDictionarySetValue(d, NULL, &a);
    REQUIRE(CFDictionaryGetCount(d) == 4 && CFDictionaryGetValue(d, NULL) == &a);
    const void *out = &value;
    REQUIRE(CFDictionaryGetValueIfPresent(d, &c, &out) && !out && CFDictionaryContainsKey(d, &c));
    REQUIRE(CFDictionaryContainsValue(d, NULL) && CFDictionaryGetCountOfValue(d, NULL) == 1);
    REQUIRE(CFDictionaryGetCountOfValue(d, &value) == 2);
    CFDictionaryRemoveValue(d, NULL);
    REQUIRE(!CFDictionaryContainsKey(d, NULL) && CFDictionaryGetCount(d) == 3);
    CFRelease(d);
    return 0;
}

struct item { int id, refs; };
static int hashes, comparisons, errors, retained, released;

static const void *keep(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    ++((struct item *)value)->refs;
    ++retained;
    return value;
}

static void drop(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    if (--((struct item *)value)->refs < 0)
        ++errors;
    ++released;
}

static Boolean same_id(const void *a, const void *b)
{
    ++comparisons;
    return ((const struct item *)a)->id == ((const struct item *)b)->id;
}

static CFHashCode collide(const void *key)
{
    (void)key;
    ++hashes;
    return 7;
}

static void visit(const void *key, const void *value, void *context)
{
    const struct item *k = key, *v = value;
    if (k->id != v->id || !k->refs || !v->refs)
        ++errors;
    ++*(int *)context;
}

static int test_callbacks(void)
{
    CFDictionaryKeyCallBacks kc = {0, keep, drop, NULL, same_id, collide};
    CFDictionaryValueCallBacks vc = {0, keep, drop, NULL, same_id};
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kc, &vc);
    REQUIRE(d);
    kc = (CFDictionaryKeyCallBacks){0};
    vc = (CFDictionaryValueCallBacks){0};
    struct item a = {1, 0}, b = {1, 0}, c = {2, 0}, x = {3, 0}, y = {4, 0};
    CFDictionaryAddValue(d, &a, &x);
    CFDictionaryAddValue(d, &b, &y);
    CFDictionaryReplaceValue(d, &c, &y);
    REQUIRE(retained == 2 && !released && CFDictionaryGetValue(d, &b) == &x);
    CFDictionaryReplaceValue(d, &b, &y);
    REQUIRE(!a.refs && !x.refs && b.refs == 1 && y.refs == 1);
    const void *key = NULL;
    CFDictionaryGetKeysAndValues(d, &key, NULL);
    REQUIRE(key == &b && CFDictionaryGetValue(d, &a) == &y);
    CFDictionarySetValue(d, &a, &x);
    REQUIRE(!b.refs && !y.refs && a.refs == 1 && x.refs == 1);
    CFDictionaryRemoveValue(d, &b);
    REQUIRE(!a.refs && !x.refs && retained == released && !CFDictionaryGetCount(d));

    enum { N = 80 };
    struct item keys[N], values[N];
    for (int i = 0; i < N; ++i) {
        keys[i] = values[i] = (struct item){i, 0};
        CFDictionaryAddValue(d, keys + i, values + i);
    }
    REQUIRE(CFDictionaryGetCount(d) == N && hashes && comparisons);
    CFDictionaryRef saved = CFDictionaryCreateCopy(NULL, d);
    REQUIRE(saved && CFEqual(saved, d) && retained - released == 4 * N);
    for (int i = 0; i < N; i += 2)
        CFDictionaryRemoveValue(d, values + i);
    REQUIRE(CFDictionaryGetCount(d) == N / 2);
    for (int i = 0; i < N; ++i) {
        REQUIRE(CFDictionaryGetValue(d, values + i) == (i % 2 ? values + i : NULL));
        REQUIRE(CFDictionaryGetValue(saved, values + i) == values + i);
        REQUIRE(CFDictionaryContainsValue(d, keys + i) == i % 2);
    }
    int visits = 0;
    CFDictionaryApplyFunction(d, visit, &visits);
    REQUIRE(visits == N / 2 && !errors);
    const void *ks[N], *vs[N];
    CFDictionaryGetKeysAndValues(d, ks, vs);
    for (int i = 0; i < visits; ++i)
        REQUIRE(CFDictionaryGetValue(d, ks[i]) == vs[i]);
    CFDictionaryRemoveAllValues(d);
    CFRelease(d);
    REQUIRE(retained - released == 2 * N);
    CFRelease(saved);
    REQUIRE(retained == released && !errors);
    return 0;
}

int main(void)
{
    if (test_documents() || test_raw() || test_callbacks())
        return 1;
    printf("CFDICTIONARY_OK\n");
    return 0;
}
