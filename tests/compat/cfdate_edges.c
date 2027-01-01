// Standalone date handles, debug descriptions and floating-point boundaries.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_invalid(void)
{
    REQUIRE(!CFDateCreate(kCFAllocatorNull, 1) && !CFDateCreate((CFAllocatorRef)(uintptr_t)1, 1));
    CFDateRef date = CFDateCreate(NULL, -12.25);
    REQUIRE(date && CFGetRetainCount(date) == 1);
    CFStringRef text = CFCopyDescription(date);
    REQUIRE(text && !strcmp(CFStringGetCStringPtr(text, kCFStringEncodingASCII), "<CFDate -12.25>"));
    const void *bad[] = {NULL, (void *)(uintptr_t)1, kCFNumberNaN, kCFBooleanTrue, text};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        REQUIRE(!CFDateGetAbsoluteTime(bad[i]));
        REQUIRE(!CFDateGetTimeIntervalSinceDate(bad[i], date) && !CFDateGetTimeIntervalSinceDate(date, bad[i]));
        REQUIRE(!CFDateCompare(date, bad[i], NULL) && !CFDateCompare(bad[i], date, NULL));
    }
    CFRelease(text);
    REQUIRE(CFGetRetainCount(date) == 1);
    CFRelease(date);
    return 0;
}

static int test_special(void)
{
    CFDateRef nan = CFDateCreate(NULL, __builtin_nan("")), other = CFDateCreate(NULL, __builtin_nan(""));
    CFDateRef inf = CFDateCreate(NULL, __builtin_inf()), before = CFDateCreate(NULL, -__builtin_inf());
    REQUIRE(nan && other && inf && before);
    REQUIRE(__builtin_isnan(CFDateGetAbsoluteTime(nan)) && __builtin_isnan(CFDateGetTimeIntervalSinceDate(inf, inf)));
    REQUIRE(CFEqual(nan, nan) && !CFEqual(nan, other) && !CFEqual(nan, inf));
    REQUIRE(!CFDateCompare(nan, inf, NULL) && !CFDateCompare(before, nan, NULL));
    REQUIRE(CFDateCompare(before, inf, NULL) < 0 && CFDateCompare(inf, before, NULL) > 0);
    CFRelease(nan);
    CFRelease(other);
    CFRelease(inf);
    CFRelease(before);

    const CFHashCode high_bit = 1UL << 63;
    const struct { CFAbsoluteTime time; CFHashCode hash; } cases[] = {
        {-0x1p64, high_bit}, {-0x1p63, high_bit}, {-1.75, (CFHashCode)-1}, {0.75, 0},
        {0x1p63, high_bit}, {0x1.8p63, 3UL << 62}, {0x1p64, high_bit},
        {__builtin_inf(), high_bit}, {__builtin_nan(""), high_bit},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFDateRef date = CFDateCreate(NULL, cases[i].time);
        REQUIRE(date && CFHash(date) == cases[i].hash);
        CFRelease(date);
    }
    return 0;
}

int main(void)
{
    if (test_invalid() || test_special())
        return 1;
    printf("CFDATE_EDGES_OK\n");
    return 0;
}
