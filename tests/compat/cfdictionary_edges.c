// Standalone checks for object keys, ownership, reentry and invalid inputs.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static CFMutableDictionaryRef objects(void)
{
    return CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static int test_hash(void)
{
    CFStringRef name = CFStringCreateWithCharacters(NULL, u"kCGColorBlack", 13);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)"a\0b", 3);
    CFMutableDataRef copy = CFDataCreateMutableCopy(NULL, 0, data);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/dir/file", 9, false);
    CFURLRef parsed = CFURLCreateWithString(NULL, CFURLGetString(url), NULL);
    CGColorRef black = CGColorCreateGenericGray(-0.0, 1), constant = CGColorGetConstantColor(kCGColorBlack);
    CGPathRef path = CGPathCreateWithRect(CGRectMake(1, 2, 3, 4), NULL);
    CGPathRef clone = CGPathCreateWithRect(CGRectMake(1, 2, 3, 4), NULL);
    CFArrayRef array = CFArrayCreate(NULL, (const void *[]){name}, 1, &kCFTypeArrayCallBacks);
    CFArrayRef other = CFArrayCreateCopy(NULL, array);
    CFDictionaryRef dict = CFDictionaryCreate(NULL, (const void *[]){name}, (const void *[]){data}, 1,
                                               &kCFCopyStringDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionaryRef saved = CFDictionaryCreateCopy(NULL, dict);
    const void *a[] = {name, data, url, black, CGColorGetColorSpace(black), path, array, dict};
    const void *b[] = {kCGColorBlack, copy, parsed, constant, CGColorGetColorSpace(constant), clone, other, saved};
    CFMutableDictionaryRef d = objects();
    REQUIRE(d);
    for (int i = 0; i < 8; ++i) {
        REQUIRE(a[i] && b[i] && CFEqual(a[i], b[i]) && CFHash(a[i]) == CFHash(b[i]));
        CFDictionarySetValue(d, a[i], a[i]);
        REQUIRE(CFDictionaryGetValue(d, b[i]) == a[i]);
    }
    REQUIRE(CFDictionaryGetCount(d) == 8);
    for (int i = 0; i < 8; ++i) {
        CFDictionaryRemoveValue(d, b[i]);
        REQUIRE(!CFDictionaryContainsKey(d, a[i]) && CFDictionaryGetCount(d) == 7 - i);
    }
    CFRelease(d);
    CFRelease(saved);
    CFRelease(dict);
    CFRelease(array);
    CFRelease(other);
    CGPathRelease(path);
    CGPathRelease(clone);
    CGColorRelease(black);
    CFRelease(url);
    CFRelease(parsed);
    CFRelease(data);
    CFRelease(copy);
    CFRelease(name);
    return 0;
}

static int test_cycles(void)
{
    CFMutableDictionaryRef a = objects(), b = objects();
    CFArrayRef left = CFArrayCreate(NULL, (const void *[]){a}, 1, &kCFTypeArrayCallBacks);
    CFArrayRef right = CFArrayCreate(NULL, (const void *[]){b}, 1, &kCFTypeArrayCallBacks);
    REQUIRE(a && b && left && right);
    CFDictionarySetValue(a, kCGColorWhite, left);
    CFDictionarySetValue(b, kCGColorWhite, right);
    REQUIRE(CFEqual(a, b) && CFEqual(right, left) && CFHash(a) == CFHash(b));
    CFStringRef text = CFCopyDescription(a);
    REQUIRE(text && !strcmp(CFStringGetCStringPtr(text, kCFStringEncodingUTF8), "{kCGColorWhite = ({...})}"));
    CFRelease(text);
    CFDictionaryAddValue(a, kCGColorBlack, a);
    REQUIRE(!CFEqual(left, right));
    CFDictionaryRemoveAllValues(a);
    CFDictionaryRemoveAllValues(b);
    CFRelease(left);
    CFRelease(right);
    REQUIRE(CFGetRetainCount(a) == 1 && CFGetRetainCount(b) == 1);
    CFRelease(a);
    CFRelease(b);
    return 0;
}

static CFHashCode bucket(const void *key)
{
    return *(const unsigned *)key;
}

static int test_deletion(void)
{
    // At capacity 8 the cluster starts at 6 and wraps. When slot 7
    // is removed, the key at its home slot 0 must stay there, while
    // later probes starting at 6 or 7 still need to cross the gap.
    unsigned keys[] = {6, 7, 8, 6, 7, 6};
    CFDictionaryKeyCallBacks kc = {.hash = bucket};
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kc, NULL);
    REQUIRE(d);
    for (int i = 0; i < 6; ++i)
        CFDictionaryAddValue(d, keys + i, keys + i);
    int order[] = {1, 0, 4, 2, 3, 5};
    for (int i = 0; i < 6; ++i) {
        CFDictionaryRemoveValue(d, keys + order[i]);
        REQUIRE(CFDictionaryGetCount(d) == 5 - i);
        for (int j = 0; j < 6; ++j) {
            const unsigned *key = keys + order[j];
            REQUIRE(CFDictionaryGetValue(d, key) == (j <= i ? NULL : key));
        }
    }
    CFRelease(d);
    return 0;
}

static CFMutableDictionaryRef owner;
static int stored, errors, visits, releases, descriptions;
static int keys[] = {7, 9}, duplicate = 7;

static Boolean same_int(const void *a, const void *b)
{
    CFDictionaryRemoveAllValues(owner);
    return *(const int *)a == *(const int *)b;
}

static const void *substitute(CFAllocatorRef allocator, const void *value)
{
    if (allocator != kCFAllocatorMalloc || value != &visits)
        ++errors;
    CFDictionaryRemoveAllValues(owner);
    return &stored;
}

static void release_value(CFAllocatorRef allocator, const void *value)
{
    if (allocator != kCFAllocatorMalloc || value != &stored)
        ++errors;
    ++releases;
}

static CFStringRef describe(const void *value)
{
    if (value != &stored && value != keys && value != keys + 1)
        ++errors;
    ++descriptions;
    CFDictionaryRemoveAllValues(owner);
    return CFStringCreateWithCharacters(NULL, u"文\0", 2);
}

static void visit(const void *key, const void *value, void *context)
{
    if (context != &visits || CFDictionaryGetValue(owner, key) != value || value != &stored || releases)
        ++errors;
    CFDictionaryRemoveValue(owner, key);
    if (!visits++)
        CFRelease(owner);
}

static int test_reentry(void)
{
    CFDictionaryKeyCallBacks kc = {.equal = same_int, .copyDescription = describe};
    CFDictionaryValueCallBacks vc = {0, substitute, release_value, describe, NULL};
    owner = CFDictionaryCreateMutable(kCFAllocatorMalloc, 0, &kc, &vc);
    REQUIRE(owner);
    CFDictionaryAddValue(owner, keys, &visits);
    CFDictionarySetValue(owner, keys + 1, &visits);
    REQUIRE(CFDictionaryGetCount(owner) == 2 && CFDictionaryGetValue(owner, &duplicate) == &stored);
    CFStringRef text = CFCopyDescription(owner);
    CFStringRef expected = CFStringCreateWithCharacters(NULL, u"{文\0 = 文\0, 文\0 = 文\0}", 18);
    REQUIRE(descriptions == 4 && CFEqual(text, expected));
    CFRelease(text);
    CFRelease(expected);
    CFDictionaryApplyFunction(owner, visit, &visits);
    owner = NULL;
    REQUIRE(visits == 2 && releases == 2 && !errors);
    return 0;
}

static int test_invalid(void)
{
    CFDictionaryRef bad = (CFDictionaryRef)(uintptr_t)1;
    const void *out = kCGColorWhite;
    const void **wrap = (const void **)(UINTPTR_MAX - 1);
    REQUIRE(!CFHash(bad) && !CFHash(NULL) && !CFDictionaryGetCount(bad));
    REQUIRE(!CFDictionaryGetValueIfPresent(bad, NULL, &out) && out == kCGColorWhite);
    REQUIRE(!CFDictionaryCreateCopy(NULL, bad) && !CFDictionaryCreateMutableCopy(NULL, 0, NULL));
    REQUIRE(!CFDictionaryCreate(NULL, &out, NULL, 1, NULL, NULL));
    REQUIRE(!CFDictionaryCreate(NULL, NULL, &out, 1, NULL, NULL));
    REQUIRE(!CFDictionaryCreate(NULL, &out, &out, -1, NULL, NULL));
    REQUIRE(!CFDictionaryCreate(NULL, &out, &out, PTRDIFF_MAX, NULL, NULL));
    REQUIRE(!CFDictionaryCreate(NULL, wrap, &out, 1, NULL, NULL));
    REQUIRE(!CFDictionaryCreate(NULL, &out, wrap, 1, NULL, NULL));
    REQUIRE(!CFDictionaryCreateMutable(kCFAllocatorNull, 0, NULL, NULL));
    REQUIRE(!CFDictionaryCreateMutable(NULL, -1, NULL, NULL));
    REQUIRE(!CFDictionaryCreateMutable(NULL, PTRDIFF_MAX, NULL, NULL));
    REQUIRE(!CFDictionaryCreateMutable(NULL, 0, &(CFDictionaryKeyCallBacks){.version = 1}, NULL));
    REQUIRE(!CFDictionaryCreateMutable(NULL, 0, NULL, &(CFDictionaryValueCallBacks){.version = 1}));
    CFDictionaryRef empty = CFDictionaryCreate(NULL, NULL, NULL, 0, NULL, NULL);
    REQUIRE(empty);
    CFDictionarySetValue((CFMutableDictionaryRef)empty, &out, bad);
    CFDictionaryAddValue((CFMutableDictionaryRef)bad, &out, bad);
    REQUIRE(!CFDictionaryGetCount(empty) && !CFDictionaryCreateMutableCopy(NULL, -1, empty));
    CFRelease(empty);

    CFStringRef a = CFStringCreateWithCharacters(NULL, u"A", 1);
    CFMutableDictionaryRef d = objects();
    REQUIRE(d && a);
    CFDictionarySetValue(d, NULL, a);
    CFDictionarySetValue(d, a, NULL);
    CFDictionaryAddValue(d, bad, a);
    REQUIRE(!CFDictionaryGetCount(d) && CFGetRetainCount(a) == 1);
    CFDictionarySetValue(d, a, a);
    CFDictionaryReplaceValue(d, a, bad);
    CFDictionaryGetKeysAndValues(d, wrap, &out);
    REQUIRE(out == kCGColorWhite && CFDictionaryGetValue(d, a) == a && CFGetRetainCount(a) == 3);
    CFDictionaryGetKeysAndValues(d, NULL, &out);
    REQUIRE(out == a);
    CFRelease(d);
    const void *ks[] = {a, bad}, *vs[] = {a, a};
    REQUIRE(!CFDictionaryCreate(NULL, ks, vs, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    REQUIRE(CFGetRetainCount(a) == 1);
    CFRelease(a);
    return 0;
}

int main(void)
{
    if (test_hash() || test_cycles() || test_deletion() || test_reentry() || test_invalid())
        return 1;
    printf("CFDICTIONARY_EDGES_OK\n");
    return 0;
}
