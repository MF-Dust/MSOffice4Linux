// Same Mach-O for the standalone runner and Darling. All offsets are UTF-16.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
#define STRING(literal) CFStringCreateWithCharacters(NULL, u##literal, sizeof(u##literal) / sizeof(UniChar) - 1)

_Static_assert(sizeof(CFStringCompareFlags) == 8 && sizeof(CFRange) == 16, "Darwin x86_64 search ABI");

static int check(CFStringRef text, CFStringRef pattern, CFRange range, CFStringCompareFlags options,
                 CFIndex location, CFIndex length)
{
    REQUIRE(text && pattern);
    CFRange result = {91, 92};
    Boolean expected = location != kCFNotFound;
    REQUIRE(CFStringFindWithOptions(text, pattern, range, options, &result) == expected);
    REQUIRE(CFStringFindWithOptions(text, pattern, range, options, NULL) == expected);
    if (expected)
        REQUIRE(result.location == location && result.length == length);
    else
        REQUIRE(result.location == 91 && result.length == 92);
    if (!range.location && range.length == CFStringGetLength(text)) {
        result = CFStringFind(text, pattern, options);
        REQUIRE(result.location == location && result.length == length);
    }
    return 0;
}

static int test_ranges(void)
{
    CFStringRef text = STRING("ababa"), pattern = STRING("aba"), empty = STRING("");
    REQUIRE(text && pattern && empty);
    REQUIRE(CFStringHasPrefix(text, pattern) && CFStringHasSuffix(text, pattern));
    REQUIRE(CFStringHasPrefix(text, text) && CFStringHasSuffix(text, text));
    REQUIRE(!CFStringHasPrefix(pattern, text) && !CFStringHasSuffix(pattern, text));
    REQUIRE(!CFStringHasPrefix(text, empty) && !CFStringHasSuffix(text, empty));
    REQUIRE(!CFStringHasPrefix(empty, empty) && !CFStringHasSuffix(empty, empty));
    const CFStringCompareFlags back = kCFCompareBackwards, anchor = kCFCompareAnchored;
    const CFStringCompareFlags directions[] = {0, back, anchor, back | anchor};
    for (size_t i = 0; i < sizeof(directions) / sizeof(*directions); ++i) {
        CFStringCompareFlags f = directions[i];
        REQUIRE(!check(text, pattern, CFRangeMake(0, 5), f, f & back ? 2 : 0, 3));
        REQUIRE(!check(text, pattern, CFRangeMake(2, 3), f, 2, 3));
        REQUIRE(!check(text, pattern, CFRangeMake(1, 3), f, kCFNotFound, 0));
        REQUIRE(!check(text, pattern, CFRangeMake(5, 0), f, kCFNotFound, 0));
        REQUIRE(!check(text, empty, CFRangeMake(0, 5), f, kCFNotFound, 0));
        REQUIRE(!check(empty, empty, CFRangeMake(0, 0), f, kCFNotFound, 0));
        REQUIRE(!check(empty, text, CFRangeMake(0, 0), f, kCFNotFound, 0));
    }
    REQUIRE(!check(text, pattern, CFRangeMake(1, 4), anchor, kCFNotFound, 0));
    REQUIRE(!check(text, pattern, CFRangeMake(1, 4), back | anchor, 2, 3));
    REQUIRE(!check(text, pattern, CFRangeMake(0, 4), back | anchor, kCFNotFound, 0));
    REQUIRE(!check(text, pattern, CFRangeMake(0, 4), back, 0, 3));
    CFRelease(text);
    CFRelease(pattern);
    CFRelease(empty);
    return 0;
}

static int test_units(void)
{
    CFStringRef text = STRING("图\0😀\0😀"), start = STRING("图\0"), end = STRING("\0😀");
    CFStringRef other = STRING("图\0Z");
    REQUIRE(text && start && end && other);
    REQUIRE(CFStringHasPrefix(text, start) && !CFStringHasSuffix(text, start));
    REQUIRE(!CFStringHasPrefix(text, end) && CFStringHasSuffix(text, end));
    REQUIRE(!CFStringHasPrefix(text, other));
    CFRange all = CFRangeMake(0, 7);
    REQUIRE(!check(text, end, all, 0, 1, 3));
    REQUIRE(!check(text, end, all, kCFCompareBackwards, 4, 3));
    REQUIRE(!check(text, other, all, 0, kCFNotFound, 0));
    CFStringRef high = CFStringCreateWithSubstring(NULL, text, CFRangeMake(2, 1));
    CFStringRef low = CFStringCreateWithSubstring(NULL, text, CFRangeMake(3, 1));
    REQUIRE(!check(text, high, CFRangeMake(1, 2), kCFCompareBackwards | kCFCompareAnchored, 2, 1));
    REQUIRE(!check(text, low, CFRangeMake(3, 3), kCFCompareAnchored, 3, 1));
    REQUIRE(!check(text, low, all, kCFCompareBackwards, 6, 1));
    REQUIRE(CFStringHasSuffix(text, low));
    CFRelease(high);
    CFRelease(low);
    CFRelease(text);
    CFRelease(start);
    CFRelease(end);
    CFRelease(other);
    return 0;
}

static int test_options(void)
{
    const CFStringCompareFlags fold = kCFCompareCaseInsensitive, back = kCFCompareBackwards;
    const CFStringCompareFlags canon = kCFCompareNonliteral, accent = kCFCompareDiacriticInsensitive;
    const CFStringCompareFlags width = kCFCompareWidthInsensitive;
    const struct {
        CFStringRef text, pattern;
        CFStringCompareFlags flags;
        CFIndex location, length;
    } cases[] = {
        {STRING("aBcAbc"), STRING("abc"), 0, kCFNotFound, 0},
        {STRING("aBcAbc"), STRING("abc"), fold | back, 3, 3},
        {STRING("abc"), STRING("b"), kCFCompareNumerically | kCFCompareForcedOrdering, 1, 1},
        {STRING("a2"), STRING("02"), kCFCompareNumerically, kCFNotFound, 0},
        {STRING("Straße"), STRING("STRASSE"), fold | back | kCFCompareAnchored, 0, 6},
        {STRING("SS"), STRING("ß"), fold, 0, 2},
        {STRING("ß"), STRING("s"), fold, kCFNotFound, 0},
        {STRING("sß"), STRING("ss"), fold, 1, 1},
        {STRING("Σσς"), STRING("Σ"), fold | back, 2, 1},
        {STRING("e\u0301"), STRING("é"), 0, kCFNotFound, 0},
        {STRING("e\u0301"), STRING("e"), 0, 0, 1},
        {STRING("e\u0301"), STRING("e"), canon, kCFNotFound, 0},
        {STRING("e\u0301é"), STRING("é"), canon, 0, 2},
        {STRING("e\u0301é"), STRING("é"), canon | back, 2, 1},
        {STRING("é"), STRING("e\u0301"), canon, 0, 1},
        {STRING("a\u0308\u0323"), STRING("a\u0323\u0308"), canon, 0, 3},
        {STRING("CAFE\u0301"), STRING("café"), fold | canon, 0, 5},
        {STRING("a\u0301b"), STRING("ab"), accent, 0, 3},
        {STRING("é"), STRING("e"), accent, 0, 1},
        {STRING("ＡＢ"), STRING("AB"), width, 0, 2},
        {STRING("Ａ"), STRING("a"), width | fold, 0, 1},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFRange all = CFRangeMake(0, CFStringGetLength(cases[i].text));
        if (check(cases[i].text, cases[i].pattern, all, cases[i].flags, cases[i].location, cases[i].length)) {
            fprintf(stderr, "failed case %ld\n", (long)i);
            return 1;
        }
        CFRelease(cases[i].text);
        CFRelease(cases[i].pattern);
    }
    return 0;
}

int main(void)
{
    if (test_ranges() || test_units() || test_options())
        return 1;
    printf("CFSTRING_FIND_OK\n");
    return 0;
}
