// The same Mach-O checks string and range arrays under Darling and macho-run.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
#define STRING(literal) CFStringCreateWithCharacters(NULL, u##literal, sizeof(u##literal) / sizeof(UniChar) - 1)

static int test_fields(void)
{
    CFStringRef text = STRING("::报告😀::::B\0C::"), sep = STRING("::");
    CFStringRef expect[] = {STRING(""), STRING("报告😀"), STRING(""), STRING("B\0C"), STRING("")};
    CFArrayRef parts = CFStringCreateArrayBySeparatingStrings(NULL, text, sep);
    CFRelease(text);
    CFRelease(sep);
    REQUIRE(parts && CFGetTypeID(parts) == CFArrayGetTypeID() && CFArrayGetCount(parts) == 5);
    for (CFIndex i = 0; i < 5; ++i) {
        CFStringRef part = CFArrayGetValueAtIndex(parts, i);
        REQUIRE(part && CFGetTypeID(part) == CFStringGetTypeID() && CFEqual(part, expect[i]));
        CFRelease(expect[i]);
    }
    CFStringRef tab = STRING("\t"), empty = STRING("");
    CFStringRef line = CFStringCreateByCombiningStrings(NULL, parts, tab);
    CFStringRef compact = CFStringCreateByCombiningStrings(NULL, parts, empty);
    CFRelease(parts);
    CFRelease(tab);
    CFRelease(empty);
    CFStringRef spaced = STRING("\t报告😀\t\tB\0C\t"), plain = STRING("报告😀B\0C");
    REQUIRE(line && compact && CFEqual(line, spaced) && CFEqual(compact, plain));
    CFRelease(line);
    CFRelease(compact);
    CFRelease(spaced);
    CFRelease(plain);
    return 0;
}

static int test_limits(void)
{
    CFStringRef empty = STRING(""), a = STRING("a"), aa = STRING("aa"), five = STRING("aaaaa");
    CFArrayRef none = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    CFStringRef joined = CFStringCreateByCombiningStrings(NULL, none, aa);
    REQUIRE(joined && CFEqual(joined, empty));
    CFRelease(joined);
    CFRelease(none);

    CFStringRef texts[] = {empty, empty, a, a}, separators[] = {empty, a, empty, aa};
    for (size_t i = 0; i < sizeof(texts) / sizeof(*texts); ++i) {
        CFArrayRef parts = CFStringCreateArrayBySeparatingStrings(NULL, texts[i], separators[i]);
        REQUIRE(parts && CFArrayGetCount(parts) == 1 && CFArrayGetValueAtIndex(parts, 0) == texts[i]);
        joined = CFStringCreateByCombiningStrings(NULL, parts, aa);
        CFRelease(parts);
        REQUIRE(joined == texts[i]);
        CFRelease(joined);
    }
    CFArrayRef pair = CFStringCreateArrayBySeparatingStrings(NULL, aa, aa);
    REQUIRE(pair && CFArrayGetCount(pair) == 2 && CFEqual(CFArrayGetValueAtIndex(pair, 0), empty));
    REQUIRE(CFEqual(CFArrayGetValueAtIndex(pair, 1), empty));
    CFRelease(pair);
    CFArrayRef parts = CFStringCreateArrayBySeparatingStrings(NULL, five, aa);
    REQUIRE(parts && CFArrayGetCount(parts) == 3);
    REQUIRE(CFEqual(CFArrayGetValueAtIndex(parts, 0), empty) && CFEqual(CFArrayGetValueAtIndex(parts, 1), empty));
    REQUIRE(CFEqual(CFArrayGetValueAtIndex(parts, 2), a));
    joined = CFStringCreateByCombiningStrings(NULL, parts, aa);
    REQUIRE(joined && CFEqual(joined, five));
    CFRelease(joined);
    CFRelease(parts);
    CFRelease(five);
    CFRelease(aa);
    CFRelease(a);
    CFRelease(empty);
    return 0;
}

static int ranges(CFStringRef text, CFStringRef pattern, CFRange range, CFStringCompareFlags flags,
                  CFIndex count, const CFRange *expected)
{
    CFArrayRef matches = CFStringCreateArrayWithFindResults(NULL, text, pattern, range, flags);
    CFRelease(text);
    CFRelease(pattern);
    if (!count) {
        REQUIRE(!matches);
        return 0;
    }
    REQUIRE(matches && CFGetTypeID(matches) == CFArrayGetTypeID() && CFArrayGetCount(matches) == count);
    CFArrayRef copy = CFArrayCreateCopy(NULL, matches);
    CFRelease(matches);
    REQUIRE(copy && CFArrayGetCount(copy) == count);
    for (CFIndex i = 0; i < count; ++i) {
        const CFRange *hit = CFArrayGetValueAtIndex(copy, i);
        REQUIRE(hit && hit->location == expected[i].location && hit->length == expected[i].length);
    }
    CFRelease(copy);
    return 0;
}

static int test_matches(void)
{
    CFStringCompareFlags back = kCFCompareBackwards, anchor = kCFCompareAnchored;
    CFRange all = CFRangeMake(0, 5);
    REQUIRE(!ranges(STRING("aaaaa"), STRING("aa"), all, 0, 2, (CFRange[]){{0, 2}, {2, 2}}));
    REQUIRE(!ranges(STRING("aaaaa"), STRING("aa"), all, back, 2, (CFRange[]){{3, 2}, {1, 2}}));
    REQUIRE(!ranges(STRING("aaaaa"), STRING(""), all, 0, 0, NULL));
    REQUIRE(!ranges(STRING("aaaaa"), STRING("b"), all, 0, 0, NULL));
    REQUIRE(!ranges(STRING("aaaaa"), STRING("a"), CFRangeMake(5, 0), back, 0, NULL));
    CFRange span = CFRangeMake(1, 7);
    REQUIRE(!ranges(STRING("xababxabz"), STRING("ab"), span, anchor, 2, (CFRange[]){{1, 2}, {3, 2}}));
    REQUIRE(!ranges(STRING("xababxabz"), STRING("ab"), span, back | anchor, 1, (CFRange[]){{6, 2}}));
    REQUIRE(!ranges(STRING("🌱\0a\0a"), STRING("\0a"), CFRangeMake(1, 5), back, 2, (CFRange[]){{4, 2}, {2, 2}}));
    REQUIRE(!ranges(STRING("ßSSß"), STRING("ss"), CFRangeMake(0, 4), kCFCompareCaseInsensitive, 3,
                    (CFRange[]){{0, 1}, {1, 2}, {3, 1}}));
    REQUIRE(!ranges(STRING("e\u0301ée\u0301"), STRING("é"), all, back | anchor | kCFCompareNonliteral,
                    3, (CFRange[]){{3, 2}, {2, 1}, {0, 2}}));
    return 0;
}

int main(void)
{
    if (test_fields() || test_limits() || test_matches())
        return 1;
    printf("CFSTRING_FIELDS_OK\n");
    return 0;
}
