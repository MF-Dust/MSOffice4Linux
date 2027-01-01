// Standalone policy for invalid handles, callback reentry and failed retains.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int matches(CFStringRef str, const char *expected)
{
    const char *s = CFStringGetCStringPtr(str, kCFStringEncodingUTF8);
    return s && !strcmp(s, expected);
}

static int test_types(void)
{
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)"A\0B", 3);
    CFMutableDataRef copy = CFDataCreateMutableCopy(NULL, 0, data);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/a b", 4, true);
    CFURLRef parsed = CFURLCreateWithString(NULL, CFURLGetString(url), NULL);
    CFStringRef label = CFStringCreateWithCString(NULL, "kCGColorBlack", kCFStringEncodingASCII);
    CGColorRef black = CGColorCreateGenericGray(0, 1);
    CGColorRef constant = CGColorGetConstantColor(kCGColorBlack);
    CGPathRef path = CGPathCreateWithRect(CGRectMake(1, 2, 3, 4), NULL);
    CGPathRef clone = CGPathCreateCopy(path);
    REQUIRE(data && copy && url && parsed && label && black && constant && path && clone);
    const void *a[] = {data, url, label, black, CGColorGetColorSpace(black), path};
    const void *b[] = {copy, parsed, kCGColorBlack, constant, CGColorGetColorSpace(constant), clone};
    CFArrayRef left = CFArrayCreate(NULL, a, 6, &kCFTypeArrayCallBacks);
    CFArrayRef right = CFArrayCreate(NULL, b, 6, &kCFTypeArrayCallBacks);
    REQUIRE(left && right && CFEqual(left, right));
    CFRelease(url);
    CFRelease(label);
    CFRelease(data);
    CFRelease(parsed);
    CGColorRelease(black);
    CGPathRelease(path);
    CGPathRelease(clone);
    CFDataGetMutableBytePtr(copy)[2] = 'C';
    CFRelease(copy);
    REQUIRE(!CFEqual(left, right) && !CFEqual(right, left));
    CFStringRef desc = CFCopyDescription(CFArrayGetValueAtIndex(left, 1));
    CFRelease(left);
    CFRelease(right);
    REQUIRE(matches(desc, "file:///a%20b/"));
    CFRelease(desc);

    CFMutableArrayRef loop = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    REQUIRE(loop);
    CFArrayAppendValue(loop, loop);
    desc = CFCopyDescription(loop);
    REQUIRE(matches(desc, "((...))"));
    CFRelease(desc);
    CFArrayRemoveAllValues(loop);
    REQUIRE(CFGetRetainCount(loop) == 1);
    CFRelease(loop);
    return 0;
}

static int test_self_append(void)
{
    CFStringRef value = CFStringCreateWithCString(NULL, "abc", kCFStringEncodingASCII);
    CFMutableArrayRef a = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    REQUIRE(value && a);
    CFArrayAppendValue(a, kCGColorWhite);
    CFArrayAppendValue(a, value);
    CFArraySetValueAtIndex(a, 1, CFArrayGetValueAtIndex(a, 1));
    CFArrayAppendValue(a, kCGColorBlack);
    CFArrayAppendArray(a, a, CFRangeMake(1, 2));
    REQUIRE(CFArrayGetCount(a) == 5 && CFGetRetainCount(value) == 3);
    REQUIRE(CFArrayGetValueAtIndex(a, 3) == value && CFArrayGetValueAtIndex(a, 4) == kCGColorBlack);

    // A raw pointer array can contain a pointer unknown to the registry.
    // Failed retain in the middle must roll back every preceding retain.
    const void *items[] = {value, (const void *)(uintptr_t)1, value};
    CFArrayRef raw = CFArrayCreate(NULL, items, 3, NULL);
    REQUIRE(raw && !CFArrayCreate(NULL, items, 3, &kCFTypeArrayCallBacks));
    CFArrayAppendArray(a, raw, CFRangeMake(0, 3));
    CFArraySetValueAtIndex(a, 0, items[1]);
    REQUIRE(CFArrayGetCount(a) == 5 && CFArrayGetValueAtIndex(a, 0) == kCGColorWhite);
    REQUIRE(CFGetRetainCount(value) == 3);
    CFRelease(raw);
    CFRelease(a);
    REQUIRE(CFGetRetainCount(value) == 1);
    CFRelease(value);
    return 0;
}

static int stored, releases, errors, visits, descriptions;
static CFMutableArrayRef owner;

static const void *substitute(CFAllocatorRef allocator, const void *value)
{
    if (allocator != kCFAllocatorMalloc || value == &stored)
        ++errors;
    // A nested edit must not invalidate the outer operation's storage.
    if (owner)
        CFArrayRemoveAllValues(owner);
    return &stored;
}

static void release_item(CFAllocatorRef allocator, const void *value)
{
    if (allocator != kCFAllocatorMalloc || value != &stored)
        ++errors;
    ++releases;
}

static CFStringRef describe_item(const void *value)
{
    if (value != &stored)
        ++errors;
    ++descriptions;
    return CFStringCreateWithCString(NULL, "文", kCFStringEncodingUTF8);
}

static void visit_and_release(const void *value, void *context)
{
    if (context != &visits || value != &stored || CFArrayGetCount(owner) != 2 || releases)
        ++errors;
    CFArrayRemoveValueAtIndex(owner, 1);
    if (!visits++)
        CFRelease(owner);
}

static int test_reentry(void)
{
    CFArrayCallBacks callbacks = {0, substitute, release_item, describe_item, NULL};
    owner = CFArrayCreateMutable(kCFAllocatorMalloc, 0, &callbacks);
    REQUIRE(owner);
    CFArrayAppendValue(owner, &visits);
    CFArrayAppendValue(owner, &releases);
    REQUIRE(CFArrayGetCount(owner) == 2 && CFArrayGetValueAtIndex(owner, 1) == &stored);
    CFStringRef text = CFCopyDescription(owner);
    REQUIRE(descriptions == 2 && matches(text, "(文, 文)"));
    CFRelease(text);
    CFArrayApplyFunction(owner, CFRangeMake(0, 2), visit_and_release, &visits);
    owner = NULL;
    REQUIRE(visits == 2 && releases == 2 && !errors);
    return 0;
}

static CFComparisonResult unexpected(const void *a, const void *b, void *context)
{
    (void)a;
    (void)b;
    (void)context;
    ++errors;
    return 0;
}

static int test_invalid(void)
{
    CFArrayRef bad = (CFArrayRef)kCGColorWhite;
    REQUIRE(!CFArrayGetCount(bad) && !CFArrayGetValueAtIndex(bad, 0));
    REQUIRE(!CFArrayCreateCopy(NULL, bad) && !CFArrayCreateMutableCopy(NULL, 0, NULL));
    REQUIRE(!CFArrayCreateMutable(kCFAllocatorNull, 0, NULL));
    REQUIRE(!CFArrayCreateMutable(NULL, -1, NULL));
    REQUIRE(!CFArrayCreateMutable(NULL, 0, &(CFArrayCallBacks){.version = 1}));
    REQUIRE(!CFArrayCreate(NULL, NULL, 1, NULL));
    REQUIRE(!CFArrayCreate(NULL, (const void *[]){NULL}, 1, NULL));
    REQUIRE(!CFArrayCreate(NULL, (const void *[]){bad}, PTRDIFF_MAX, NULL));
    REQUIRE(!CFArrayCreate(NULL, (const void **)(UINTPTR_MAX - 1), 1, NULL));
    REQUIRE(!CFEqual(NULL, NULL) && !CFCopyDescription((CFTypeRef)(uintptr_t)1));
    CFArrayRef empty = CFArrayCreate(NULL, NULL, 0, NULL);
    REQUIRE(empty && !CFArrayGetCount(empty));
    CFArrayAppendValue((CFMutableArrayRef)empty, bad);
    REQUIRE(!CFArrayGetCount(empty));
    CFMutableArrayRef a = CFArrayCreateMutableCopy(NULL, 0, empty);
    CFRelease(empty);
    REQUIRE(a);
    CFArrayAppendValue(a, bad);
    CFArrayInsertValueAtIndex(a, -1, bad);
    CFArrayInsertValueAtIndex(a, 2, bad);
    CFArraySetValueAtIndex(a, 0, NULL);
    CFArrayRemoveValueAtIndex(a, 1);
    CFArrayRemoveValueAtIndex((CFMutableArrayRef)bad, 0);
    REQUIRE(CFArrayGetCount(a) == 1 && !CFArrayGetValueAtIndex(a, -1) && !CFArrayGetValueAtIndex(a, 1));
    REQUIRE(CFArrayBSearchValues(a, CFRangeMake(1, 0), bad, unexpected, NULL) == 1);
    const CFRange ranges[] = {{-1, 1}, {1, -1}, {1, 1}, {0, PTRDIFF_MAX}, {PTRDIFF_MAX, 1}};
    for (size_t i = 0; i < sizeof(ranges) / sizeof(*ranges); ++i) {
        const void *out = NULL;
        CFArrayGetValues(a, ranges[i], &out);
        CFArrayAppendArray(a, a, ranges[i]);
        CFArraySortValues(a, ranges[i], unexpected, NULL);
        REQUIRE(CFArrayBSearchValues(a, ranges[i], bad, unexpected, NULL) == kCFNotFound);
        REQUIRE(!CFArrayContainsValue(a, ranges[i], bad) && !out && !errors);
    }
    REQUIRE(CFArrayGetCount(a) == 1 && CFArrayGetValueAtIndex(a, 0) == bad);
    CFRelease(a);
    return 0;
}

int main(void)
{
    if (test_types() || test_self_append() || test_reentry() || test_invalid())
        return 1;
    printf("CFARRAY_EDGES_OK\n");
    return 0;
}
