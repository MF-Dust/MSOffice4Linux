// Exercise both comparison entry points and the sorting callback ABI in
// the standalone runner and Darling with the same Mach-O.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
#define TEXT(literal) u##literal, (sizeof(u##literal) / sizeof(UniChar) - 1)
#define STRING(literal) CFStringCreateWithCharacters(NULL, TEXT(literal))

_Static_assert(sizeof(CFComparisonResult) == 8 && sizeof(CFStringCompareFlags) == 8 &&
               sizeof(CFRange) == 16, "Darwin x86_64 string comparison ABI");

static int test_pairs(void)
{
    const CFStringCompareFlags fold = kCFCompareCaseInsensitive, canon = kCFCompareNonliteral;
    const CFStringCompareFlags numeric = kCFCompareNumerically, force = kCFCompareForcedOrdering;
    const CFStringCompareFlags accent = kCFCompareDiacriticInsensitive, width = kCFCompareWidthInsensitive;
    const struct {
        const UniChar *a;
        CFIndex n;
        const UniChar *b;
        CFIndex m;
        CFStringCompareFlags flags;
        CFComparisonResult order;
    } cases[] = {
        {TEXT(""), TEXT(""), 0, 0},
        {TEXT(""), TEXT("a"), fold, -1},
        {TEXT("ab"), TEXT("abc"), 0, -1},
        {TEXT("abc"), TEXT("abc"), force, 0},
        {TEXT("az"), TEXT("ba"), kCFCompareBackwards | kCFCompareAnchored, -1},
        {TEXT("a\0x"), TEXT("a\0y"), 0, -1},
        {TEXT("abc\0"), TEXT("abc"), 0, 1},
        {TEXT("\u01ff"), TEXT("\u0200"), 0, -1},
        {TEXT("Ā"), TEXT("\1"), 0, 1},
        {TEXT("😀"), TEXT("😄"), 0, -1},
        {TEXT("😀"), TEXT("\ue000"), 0, -1},
        {TEXT("😀"), TEXT("\ue000"), fold, 1},
        {TEXT("Aa"), TEXT("aA"), fold, 0},
        {TEXT("Aa"), TEXT("aA"), fold | force, -1},
        {TEXT("a"), TEXT("Z"), fold | force, -1},
        {TEXT("Straße"), TEXT("STRASSE"), fold, 0},
        {TEXT("ßa"), TEXT("ssB"), fold | force, -1},
        {TEXT("Σσς"), TEXT("σσσ"), fold, 0},
        {TEXT("e\u0301"), TEXT("é"), 0, -1},
        {TEXT("e\u0301"), TEXT("é"), canon, 0},
        {TEXT("e\u0301"), TEXT("é"), canon | force, -1},
        {TEXT("é"), TEXT("f"), canon, -1},
        {TEXT("a\u0308\u0323"), TEXT("a\u0323\u0308"), canon, 0},
        {TEXT("A\u0301b"), TEXT("AB"), fold | accent, 0},
        {TEXT("é"), TEXT("e"), accent | force, 1},
        {TEXT("Ａ"), TEXT("a"), width | fold, 0},
        {TEXT("Ａ"), TEXT("A"), width | force, 1},
        {TEXT("file2"), TEXT("file10"), 0, 1},
        {TEXT("file2"), TEXT("file10"), numeric | kCFCompareBackwards, -1},
        {TEXT("2.10"), TEXT("2.3"), numeric, 1},
        {TEXT("000"), TEXT("0"), numeric, 0},
        {TEXT("02"), TEXT("2"), numeric, 0},
        {TEXT("02"), TEXT("2"), numeric | force, 1},
        {TEXT("0002a"), TEXT("2b"), numeric | force, -1},
        {TEXT("a2b9"), TEXT("A02b10"), numeric | fold | force, -1},
        {TEXT("A02"), TEXT("a2"), numeric | fold | force, -1},
        {TEXT("02A"), TEXT("2a"), numeric | fold | force, 1},
        {TEXT("1\0a"), TEXT("01\0b"), numeric, -1},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFStringRef a = CFStringCreateWithCharacters(NULL, cases[i].a, cases[i].n);
        CFStringRef b = CFStringCreateWithCharacters(NULL, cases[i].b, cases[i].m);
        REQUIRE(a && b);
        CFStringCompareFlags flags = cases[i].flags;
        CFComparisonResult forward = CFStringCompare(a, b, flags);
        CFComparisonResult reverse = CFStringCompare(b, a, flags);
        CFComparisonResult range = CFStringCompareWithOptions(a, b, CFRangeMake(0, cases[i].n), flags);
        if (forward != cases[i].order || reverse != -forward || range != forward) {
            fprintf(stderr, "failed case %ld: %ld %ld %ld\n", (long)i, forward, reverse, range);
            return 1;
        }
        CFRelease(a);
        CFRelease(b);
    }
    return 0;
}

static int test_ranges(void)
{
    CFStringRef text = STRING("😀9ß0234"), empty = STRING(""), part = STRING("SS2");
    CFStringRef low = CFStringCreateWithSubstring(NULL, text, CFRangeMake(1, 1));
    REQUIRE(text && empty && part && low);
    CFStringCompareFlags flags = kCFCompareCaseInsensitive | kCFCompareNumerically;
    REQUIRE(CFStringCompareWithOptions(text, part, CFRangeMake(3, 3), flags) == kCFCompareEqualTo);
    REQUIRE(CFStringCompareWithOptions(text, part, CFRangeMake(3, 4), flags) == kCFCompareGreaterThan);
    REQUIRE(CFStringCompareWithOptions(text, part, CFRangeMake(3, 2), flags) == kCFCompareLessThan);
    REQUIRE(CFStringCompareWithOptions(text, low, CFRangeMake(1, 1), 0) == kCFCompareEqualTo);
    REQUIRE(CFStringCompareWithOptions(text, low, CFRangeMake(0, 1), 0) == kCFCompareLessThan);
    REQUIRE(CFStringCompareWithOptions(text, empty, CFRangeMake(8, 0), flags) == kCFCompareEqualTo);
    REQUIRE(CFStringCompareWithOptions(text, part, CFRangeMake(2, 0), flags) == kCFCompareLessThan);
    REQUIRE(CFStringCompareWithOptions(text, text, CFRangeMake(0, 2), 0) == kCFCompareLessThan);
    CFRelease(low);
    CFRelease(part);
    CFRelease(empty);
    CFRelease(text);
    return 0;
}

static CFComparisonResult compare_names(const void *a, const void *b, void *context)
{
    return CFStringCompare(a, b, *(CFStringCompareFlags *)context);
}

static int test_sort(void)
{
    const void *names[] = {STRING("图10.png"), STRING("图02.png"), STRING("图1.png"), STRING("图2.png")};
    const int order[] = {2, 3, 1, 0};
    CFMutableArrayRef list = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    REQUIRE(list);
    for (int i = 0; i < 4; ++i) {
        REQUIRE(names[i]);
        CFArrayAppendValue(list, names[i]);
        CFRelease(names[i]);
    }
    CFStringCompareFlags flags = kCFCompareNumerically | kCFCompareForcedOrdering;
    CFRange all = CFRangeMake(0, 4);
    CFArraySortValues(list, all, compare_names, &flags);
    for (int i = 0; i < 4; ++i)
        REQUIRE(CFArrayGetValueAtIndex(list, i) == names[order[i]]);
    CFStringRef key = STRING("图3.png");
    REQUIRE(key && CFArrayBSearchValues(list, all, key, compare_names, &flags) == 3);
    CFRelease(key);
    CFRelease(list);
    return 0;
}

int main(void)
{
    if (test_pairs() || test_ranges() || test_sort())
        return 1;
    printf("CFSTRING_COMPARE_OK\n");
    return 0;
}
