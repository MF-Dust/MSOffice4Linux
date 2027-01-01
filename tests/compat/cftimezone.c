// Same x86_64 Mach-O on Darling and on the standalone runner.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static CFTimeZoneRef named(const char *name, Boolean try_abbrev)
{
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingASCII);
    CFTimeZoneRef zone = CFTimeZoneCreateWithName(NULL, s, try_abbrev);
    CFRelease(s);
    return zone;
}

static int has_name(CFTimeZoneRef zone, const char *name)
{
    char text[64];
    return zone && CFStringGetCString(CFTimeZoneGetName(zone), text, sizeof(text), kCFStringEncodingASCII) &&
           !strcmp(text, name);
}

static int test_system(void)
{
    CFTimeZoneRef system = CFTimeZoneCopySystem(), current = CFTimeZoneCopyDefault();
    REQUIRE(system && current && CFTimeZoneGetTypeID() && CFGetTypeID(system) == CFTimeZoneGetTypeID());
    REQUIRE(CFTimeZoneGetTypeID() != CFDateGetTypeID() && CFEqual(system, current));
    CFStringRef name = CFRetain(CFTimeZoneGetName(system));
    CFRelease(system);
    REQUIRE(CFStringGetLength(name) > 0 && CFEqual(name, CFTimeZoneGetName(current)));
    CFRelease(current);
    system = CFTimeZoneCopySystem();
    REQUIRE(system && CFEqual(name, CFTimeZoneGetName(system)));
    CFRelease(system);
    CFRelease(name);
    return 0;
}

static int test_fixed(void)
{
    static const struct { double input, offset; const char *name; } cases[] = {
        {-29.99, 0, "GMT"}, {30, 60, "GMT+0001"}, {-90, -120, "GMT-0002"},
        {-12600, -12600, "GMT-0330"}, {20700, 20700, "GMT+0545"}, {64800, 64800, "GMT+1800"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFTimeZoneRef zone = CFTimeZoneCreateWithTimeIntervalFromGMT(kCFAllocatorMalloc, cases[i].input);
        REQUIRE(has_name(zone, cases[i].name));
        REQUIRE(CFTimeZoneGetSecondsFromGMT(zone, -kCFAbsoluteTimeIntervalSince1904) == cases[i].offset);
        REQUIRE(CFTimeZoneGetSecondsFromGMT(zone, 741484800) == cases[i].offset);
        REQUIRE(!CFTimeZoneIsDaylightSavingTime(zone, 0) && !CFTimeZoneGetDaylightSavingTimeOffset(zone, 0));
        REQUIRE(!CFTimeZoneGetNextDaylightSavingTimeTransition(zone, 0));
        CFRelease(zone);
    }
    CFTimeZoneRef utc = named("UTC", 0), gmt = named("GMT+00", 0);
    REQUIRE(has_name(utc, "UTC") && has_name(gmt, "GMT"));
    REQUIRE(!CFTimeZoneGetSecondsFromGMT(utc, 0) && !CFTimeZoneGetSecondsFromGMT(gmt, 0));
    CFRelease(utc);
    CFRelease(gmt);
    CFTimeZoneRef fixed = CFTimeZoneCreateWithTimeIntervalFromGMT(NULL, -12600), copy = named("GMT-0330", 0);
    REQUIRE(fixed && copy && CFEqual(fixed, copy) && CFHash(fixed) == CFHash(copy));
    CFRelease(fixed);
    CFRelease(copy);
    return 0;
}

static int test_transitions(void)
{
    // 2024-03-10 07:00 UTC and 2024-11-03 06:00 UTC, at the start of the new offset.
    const CFAbsoluteTime spring = 731746800, autumn = 752306400;
    CFTimeZoneRef ny = named("America/New_York", 0), east = named("EDT", 1);
    REQUIRE(has_name(ny, "America/New_York") && east && CFEqual(ny, east));
    REQUIRE(CFTimeZoneGetSecondsFromGMT(ny, spring - 0.25) == -18000);
    REQUIRE(CFTimeZoneGetNextDaylightSavingTimeTransition(ny, spring - 0.25) == spring);
    REQUIRE(CFTimeZoneGetSecondsFromGMT(ny, spring) == -14400 && CFTimeZoneIsDaylightSavingTime(ny, spring));
    REQUIRE(CFTimeZoneGetDaylightSavingTimeOffset(ny, spring) == 3600);
    REQUIRE(CFTimeZoneGetNextDaylightSavingTimeTransition(ny, spring) == autumn);
    REQUIRE(CFTimeZoneGetSecondsFromGMT(ny, autumn - 1) == -14400);
    REQUIRE(CFTimeZoneGetSecondsFromGMT(ny, autumn) == -18000 && !CFTimeZoneIsDaylightSavingTime(ny, autumn));
    REQUIRE(CFTimeZoneGetNextDaylightSavingTimeTransition(ny, autumn) == 763196400);
    CFDateRef date = CFDateCreate(NULL, spring);
    CFDictionaryRef d = CFDictionaryCreate(NULL, (const void *[]){ny}, (const void *[]){date}, 1,
                                          &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(ny);
    CFRelease(date);
    REQUIRE(d && CFDateGetAbsoluteTime(CFDictionaryGetValue(d, east)) == spring);
    CFRelease(d);
    CFRelease(east);

    CFTimeZoneRef island = named("Australia/Lord_Howe", 0);
    REQUIRE(island && CFTimeZoneGetDaylightSavingTimeOffset(island, 725760000) == 1800);
    REQUIRE(CFTimeZoneGetNextDaylightSavingTimeTransition(island, 725760000) == 734108400);
    REQUIRE(CFTimeZoneGetSecondsFromGMT(island, 734108400) == 37800);
    CFRelease(island);
    CFTimeZoneRef shanghai = named("Asia/Shanghai", 0);
    REQUIRE(shanghai && CFTimeZoneGetSecondsFromGMT(shanghai, -331516800) == 32400); // July 1990
    REQUIRE(CFTimeZoneGetSecondsFromGMT(shanghai, 741484800) == 28800); // July 2024
    CFRelease(shanghai);
    return 0;
}

int main(void)
{
    if (test_system() || test_fixed() || test_transitions())
        return 1;
    printf("CFTIMEZONE_OK\n");
    return 0;
}
