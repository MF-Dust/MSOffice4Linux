// Exercise the same public array ABI in the standalone runner and Darling.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CFComparisonResult) == 8 && sizeof(CFArrayCallBacks) == 40 &&
               offsetof(CFArrayCallBacks, equal) == 32, "Darwin x86_64 array ABI");

static int test_documents(void)
{
    CFStringRef name = CFStringCreateWithFileSystemRepresentation(NULL, "报告 #1.docx");
    CFStringRef other = CFStringCreateWithCString(NULL, "报告 #1.docx", kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, name, kCFURLPOSIXPathStyle, 0);
    REQUIRE(name && other && url && CFEqual(name, other) && !CFEqual(name, url));
    const void *items[] = {url, name, name};
    CFArrayRef original = CFArrayCreate(NULL, items, 3, &kCFTypeArrayCallBacks);
    REQUIRE(original && CFGetTypeID(original) == CFArrayGetTypeID());
    CFRelease(url);
    CFRelease(name);
    items[0] = NULL;
    CFMutableArrayRef work = CFArrayCreateMutableCopy(NULL, 0, original);
    REQUIRE(work && CFEqual(original, work));
    CFRelease(original);
    CFArrayRef saved = CFArrayCreateCopy(NULL, work);
    REQUIRE(saved && CFArrayGetCount(saved) == 3);
    REQUIRE(CFArrayGetFirstIndexOfValue(saved, CFRangeMake(0, 3), other) == 1);
    REQUIRE(CFArrayGetFirstIndexOfValue(saved, CFRangeMake(2, 1), other) == 2);
    REQUIRE(CFArrayGetFirstIndexOfValue(saved, CFRangeMake(0, 1), other) == kCFNotFound);
    REQUIRE(CFArrayContainsValue(saved, CFRangeMake(1, 2), other));
    CFArrayRemoveValueAtIndex(work, 1);
    CFArraySetValueAtIndex(work, 1, other);
    CFArrayInsertValueAtIndex(work, 0, other);
    REQUIRE(!CFEqual(saved, work));
    CFArrayAppendArray(work, saved, CFRangeMake(1, 2));
    CFRelease(saved);
    CFRelease(other);
    REQUIRE(CFArrayGetCount(work) == 5);
    const void *out[4] = {0};
    CFArrayGetValues(work, CFRangeMake(1, 3), out);
    REQUIRE(out[0] == CFArrayGetValueAtIndex(work, 1) && CFEqual(out[1], out[2]) && !out[3]);
    CFStringRef last = CFURLCopyLastPathComponent(out[0]);
    REQUIRE(last && CFEqual(last, out[1]));
    CFArrayRemoveAllValues(work);
    REQUIRE(!CFArrayGetCount(work));
    CFArrayAppendValue(work, last);
    CFRelease(last);
    CFStringRef desc = CFCopyDescription(work);
    REQUIRE(desc && CFStringGetLength(desc) > 0);
    CFRelease(desc);
    CFRelease(work);
    return 0;
}

struct stats { int visits, sum, comparisons, descending; };

static void visit(const void *value, void *context)
{
    struct stats *stats = context;
    ++stats->visits;
    stats->sum = stats->sum * 10 + *(const int *)value;
}

static CFComparisonResult compare(const void *a, const void *b, void *context)
{
    struct stats *stats = context;
    int x = *(const int *)a, y = *(const int *)b;
    ++stats->comparisons;
    return stats->descending ? (y > x) - (y < x) : (x > y) - (x < y);
}

static int test_order(void)
{
    int values[] = {9, 7, 1, 3, 0}, key = 3;
    CFMutableArrayRef a = CFArrayCreateMutable(NULL, 1, NULL);
    REQUIRE(a);
    for (int i = 0; i < 4; ++i)
        CFArrayAppendValue(a, &values[i]);
    CFArraySetValueAtIndex(a, 4, values + 4);
    REQUIRE(CFArrayGetCount(a) == 5);
    CFRange middle = CFRangeMake(1, 3);
    REQUIRE(!CFArrayContainsValue(a, middle, &key));
    struct stats stats = {0};
    CFArraySortValues(a, middle, compare, &stats);
    REQUIRE(stats.comparisons && CFArrayGetValueAtIndex(a, 0) == values && CFArrayGetValueAtIndex(a, 4) == values + 4);
    CFArrayApplyFunction(a, middle, visit, &stats);
    REQUIRE(stats.visits == 3 && stats.sum == 137);
    const int keys[] = {-1, 1, 2, 3, 6, 7, 8};
    const CFIndex indices[] = {1, 1, 2, 2, 3, 3, 4};
    for (int i = 0; i < 7; ++i)
        REQUIRE(CFArrayBSearchValues(a, middle, keys + i, compare, &stats) == indices[i]);
    stats = (struct stats){.descending = 1};
    CFArraySortValues(a, middle, compare, &stats);
    CFArrayApplyFunction(a, middle, visit, &stats);
    REQUIRE(stats.sum == 731 && CFArrayBSearchValues(a, middle, &key, compare, &stats) == 2);
    CFRelease(a);
    return 0;
}

static int retained, released, compared;
static const void *keep(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    ++retained;
    return value;
}

static void drop(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    (void)value;
    ++released;
}

static Boolean same(const void *a, const void *b)
{
    ++compared;
    return *(const int *)a == *(const int *)b;
}

static int test_callbacks(void)
{
    int a = 1, b = 2, match = 2;
    CFArrayCallBacks callbacks = {0, keep, drop, NULL, same};
    CFMutableArrayRef array = CFArrayCreateMutable(NULL, 0, &callbacks);
    REQUIRE(array);
    callbacks = (CFArrayCallBacks){0};
    CFArrayAppendValue(array, &a);
    CFArrayAppendValue(array, &b);
    CFArrayRef copy = CFArrayCreateCopy(NULL, array);
    REQUIRE(copy && retained == 4 && !released);
    CFArrayRemoveAllValues(array);
    CFRelease(array);
    REQUIRE(released == 2 && CFArrayContainsValue(copy, CFRangeMake(0, 2), &match) && compared);
    CFRelease(copy);
    REQUIRE(released == retained);
    return 0;
}

int main(void)
{
    if (test_documents() || test_order() || test_callbacks())
        return 1;
    printf("CFARRAY_OK\n");
    return 0;
}
