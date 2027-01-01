// Same x86_64 Mach-O on Darling and on the standalone runner.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CFTimeInterval) == 8 && sizeof(CFAbsoluteTime) == 8 && sizeof(CFComparisonResult) == 8,
               "Darwin date ABI");

static int test_epochs(void)
{
    REQUIRE(kCFAbsoluteTimeIntervalSince1970 == 978307200.0);
    REQUIRE(kCFAbsoluteTimeIntervalSince1904 == 3061152000.0);
    CFDateRef mac = CFDateCreate(NULL, -kCFAbsoluteTimeIntervalSince1904);
    CFDateRef unix_epoch = CFDateCreate(kCFAllocatorMalloc, -kCFAbsoluteTimeIntervalSince1970);
    CFDateRef reference = CFDateCreate(kCFAllocatorSystemDefault, 0);
    REQUIRE(mac && unix_epoch && reference && CFDateGetTypeID() && CFGetTypeID(mac) == CFDateGetTypeID());
    REQUIRE(CFDateGetTypeID() != CFNumberGetTypeID() && CFDateGetTypeID() != CFUUIDGetTypeID());
    REQUIRE(CFDateGetTimeIntervalSinceDate(unix_epoch, mac) == 2082844800.0);
    REQUIRE(CFDateGetTimeIntervalSinceDate(reference, unix_epoch) == kCFAbsoluteTimeIntervalSince1970);
    REQUIRE(CFDateGetTimeIntervalSinceDate(mac, reference) == -kCFAbsoluteTimeIntervalSince1904);
    CFRelease(reference);
    CFRelease(unix_epoch);
    CFRelease(mac);

    // This is a wall clock, not a monotonic timer. Do not compare consecutive reads.
    CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    REQUIRE(now > 0 && now < 3155673600.0);
    CFDateRef current = CFDateCreate(NULL, now);
    REQUIRE(current && CFDateGetAbsoluteTime(current) == now);
    CFRelease(current);
    return 0;
}

static int test_intervals(void)
{
    static const CFAbsoluteTime times[] = {-86400.25, -0.75, -0x1p-40, 0, 0x1p-40, 0.5, 777777777, 777777777 + 0x1p-23};
    enum { count = sizeof(times) / sizeof(*times) };
    CFDateRef dates[count];
    for (int i = 0; i < count; ++i) {
        dates[i] = CFDateCreate(NULL, times[i]);
        REQUIRE(dates[i] && CFDateGetAbsoluteTime(dates[i]) == times[i]);
    }
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < count; ++j) {
            REQUIRE(CFDateCompare(dates[i], dates[j], &i) == (i > j) - (i < j));
            REQUIRE(CFDateGetTimeIntervalSinceDate(dates[i], dates[j]) == times[i] - times[j]);
            REQUIRE(CFEqual(dates[i], dates[j]) == (i == j));
        }
    }
    for (int i = 0; i < count; ++i)
        CFRelease(dates[i]);
    return 0;
}

static int test_keys(void)
{
    CFDateRef start = CFDateCreate(NULL, -0.0), end = CFDateCreate(NULL, 0.125);
    CFDateRef zero = CFDateCreate(NULL, 0.0), copy = CFDateCreate(NULL, 0.125);
    REQUIRE(start && end && zero && copy && __builtin_signbit(CFDateGetAbsoluteTime(start)));
    REQUIRE(CFDateCompare(start, zero, NULL) == kCFCompareEqualTo && CFEqual(start, zero));
    REQUIRE(CFHash(start) == CFHash(zero) && CFEqual(end, copy) && CFHash(end) == CFHash(copy));
    CFDictionaryRef d = CFDictionaryCreate(NULL, (const void *[]){start, end}, (const void *[]){end, start}, 2,
                                          &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(start);
    CFRelease(end);
    REQUIRE(d && CFDictionaryGetCount(d) == 2);
    REQUIRE(CFDateGetAbsoluteTime(CFDictionaryGetValue(d, zero)) == 0.125);
    REQUIRE(CFEqual(CFDictionaryGetValue(d, copy), zero));
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){0.125});
    REQUIRE(number && !CFEqual(number, copy) && !CFDictionaryContainsKey(d, number));
    CFRelease(number);
    CFRelease(d);
    CFRelease(copy);
    CFRelease(zero);
    return 0;
}

int main(void)
{
    if (test_epochs() || test_intervals() || test_keys())
        return 1;
    printf("CFDATE_OK\n");
    return 0;
}
