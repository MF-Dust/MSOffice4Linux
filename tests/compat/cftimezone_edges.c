// Standalone validation and alias behavior, independent of the zone creation order.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static CFTimeZoneRef named(const char *name, Boolean try_abbrev)
{
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef zone = CFTimeZoneCreateWithName(NULL, s, try_abbrev);
    CFRelease(s);
    return zone;
}

static int test_invalid(void)
{
    const void *bad[] = {NULL, (void *)(uintptr_t)1, kCFBooleanTrue, kCFNumberNaN};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        REQUIRE(!CFTimeZoneCreateWithName(NULL, bad[i], 1) && !CFTimeZoneGetName(bad[i]));
        REQUIRE(!CFTimeZoneGetSecondsFromGMT(bad[i], 0) && !CFTimeZoneIsDaylightSavingTime(bad[i], 0));
        REQUIRE(!CFTimeZoneGetDaylightSavingTimeOffset(bad[i], 0));
        REQUIRE(!CFTimeZoneGetNextDaylightSavingTimeTransition(bad[i], 0));
    }
    double invalid[] = {-64800.01, 64800.01, __builtin_inf(), -__builtin_inf(), __builtin_nan("")};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
        REQUIRE(!CFTimeZoneCreateWithTimeIntervalFromGMT(NULL, invalid[i]));
    const char *names[] = {"", "Invalid/Zone", "Etc/Unknown", "../UTC", "UTC+02", "GMT+1", "GMT+123",
                           "GMT+01:30", "GMT-0060", "GMT+0x00", "GMT+1500", "GMT-24", "GMT+0000x", "上海"};
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i)
        REQUIRE(!named(names[i], 1));
    CFStringRef s = CFStringCreateWithCharacters(NULL, u"UTC\0X", 5);
    REQUIRE(s && !CFTimeZoneCreateWithName(NULL, s, 1));
    CFRelease(s);
    s = CFStringCreateWithCharacters(NULL, (UniChar[]){'G','M','T',0xd800}, 4);
    REQUIRE(s && !CFTimeZoneCreateWithName(NULL, s, 0));
    CFRelease(s);
    s = CFStringCreateWithCharacters(NULL, u"UTC", 3);
    REQUIRE(!CFTimeZoneCreateWithName(kCFAllocatorNull, s, 0));
    REQUIRE(!CFTimeZoneCreateWithTimeIntervalFromGMT((CFAllocatorRef)(uintptr_t)1, 0));
    CFRelease(s);
    return 0;
}

static int test_names(void)
{
    CFTimeZoneRef pst = named("PST", 1), west = named("America/Los_Angeles", 0);
    REQUIRE(pst && west && !named("PST", 0) && CFEqual(pst, west) && CFHash(pst) == CFHash(west));
    REQUIRE(CFTimeZoneGetSecondsFromGMT(pst, 741484800) == -25200);
    CFStringRef text = CFCopyDescription(pst);
    CFRelease(pst);
    CFRelease(west);
    REQUIRE(text && !strcmp(CFStringGetCStringPtr(text, kCFStringEncodingASCII), "America/Los_Angeles"));
    CFRelease(text);
    CFTimeZoneRef fixed = named("GMT+1459", 0), reversed = named("Etc/GMT+8", 0);
    REQUIRE(fixed && CFTimeZoneGetSecondsFromGMT(fixed, 0) == 53940);
    REQUIRE(reversed && CFTimeZoneGetSecondsFromGMT(reversed, 0) == -28800);
    CFRelease(fixed);
    CFRelease(reversed);

    CFTimeZoneRef zone = named("america/new_york", 0);
    REQUIRE(zone && !strcmp(CFStringGetCStringPtr(CFTimeZoneGetName(zone), kCFStringEncodingASCII), "america/new_york"));
    REQUIRE(!CFTimeZoneGetSecondsFromGMT(zone, __builtin_inf()));
    REQUIRE(!CFTimeZoneGetDaylightSavingTimeOffset(zone, __builtin_nan("")));
    REQUIRE(!CFTimeZoneGetNextDaylightSavingTimeTransition(zone, 0x1p100));
    REQUIRE(CFTimeZoneGetSecondsFromGMT(zone, 731746800 - 0x1p-23) == -18000);
    REQUIRE(CFTimeZoneGetSecondsFromGMT(zone, 731746800) == -14400);
    REQUIRE(CFTimeZoneGetSecondsFromGMT(zone, 1246406400) == -14400); // July 2040, beyond signed 32-bit Unix time
    CFRelease(zone);
    return 0;
}

int main(void)
{
    if (test_invalid() || test_names())
        return 1;
    printf("CFTIMEZONE_EDGES_OK\n");
    return 0;
}
