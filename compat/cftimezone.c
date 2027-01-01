// Immutable zones. Never change TZ or the host's default calendar to answer a query.
#define _POSIX_C_SOURCE 200809L
#include "cf_internal.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unicode/putil.h>
#include <unicode/ucal.h>
#include <unistd.h>

struct __CFTimeZone {
    struct cf_object object;
    CFStringRef name;
    int seconds;
    UCalendar *calendar; // NULL for fixed offsets.
    pthread_mutex_t lock;
};

CFTypeID CFTimeZoneGetTypeID(void)
{
    return CF_TIME_ZONE;
}

static void destroy_zone(void *ptr)
{
    struct __CFTimeZone *zone = ptr;
    if (zone->calendar) {
        ucal_close(zone->calendar);
        pthread_mutex_destroy(&zone->lock);
    }
    CFRelease(zone->name);
}

// Takes ownership of the calendar even on failure.
static CFTimeZoneRef create_zone(CFAllocatorRef allocator, const char *name, int seconds, UCalendar *calendar)
{
    struct __CFTimeZone *zone = CFAllocatorAllocate(allocator, sizeof(*zone), 0);
    if (zone) {
        zone->name = CFStringCreateWithCString(allocator, name, kCFStringEncodingASCII);
        if (zone->name && (!calendar || !pthread_mutex_init(&zone->lock, NULL))) {
            zone->seconds = seconds;
            zone->calendar = calendar;
            cf_publish(&zone->object, CF_TIME_ZONE, destroy_zone);
            return zone;
        }
        CFRelease(zone->name);
        free(zone);
    }
    if (calendar)
        ucal_close(calendar);
    return NULL;
}

CFTimeZoneRef CFTimeZoneCreateWithTimeIntervalFromGMT(CFAllocatorRef allocator, CFTimeInterval seconds)
{
    if (!isfinite(seconds) || fabs(seconds) > 18 * 3600)
        return NULL;
    int minutes = (int)round(seconds / 60);
    char name[16] = "GMT";
    if (minutes)
        snprintf(name, sizeof(name), "GMT%c%02d%02d", minutes < 0 ? '-' : '+', abs(minutes) / 60, abs(minutes) % 60);
    return create_zone(allocator, name, minutes * 60, NULL);
}

// The named form on m2 accepts GMT±HH and GMT±HHMM, with a smaller range than the numeric API.
static bool parse_gmt(const char *name, int *seconds)
{
    if (strncmp(name, "GMT", 3) || (name[3] != '+' && name[3] != '-'))
        return false;
    size_t n = strlen(name);
    if ((n != 6 && n != 8) || strspn(name + 4, "0123456789") != n - 4)
        return false;
    int hours = (name[4] - '0') * 10 + name[5] - '0';
    int minutes = n == 8 ? (name[6] - '0') * 10 + name[7] - '0' : 0;
    if (hours > 14 || minutes > 59)
        return false;
    *seconds = (hours * 60 + minutes) * (name[3] == '-' ? -60 : 60);
    return true;
}

// CF abbreviations name regions, not constant offsets. Both PST and PDT observe summer time.
static const char *expand_abbreviation(const char *name)
{
    static const struct { const char *abbr, *region; } table[] = {
        {"ADT", "America/Halifax"}, {"AKDT", "America/Juneau"}, {"AKST", "America/Juneau"},
        {"ART", "America/Argentina/Buenos_Aires"}, {"AST", "America/Halifax"}, {"BDT", "Asia/Dhaka"},
        {"BRST", "America/Sao_Paulo"}, {"BRT", "America/Sao_Paulo"}, {"BST", "Europe/London"},
        {"CAT", "Africa/Harare"}, {"CDT", "America/Chicago"}, {"CEST", "Europe/Paris"},
        {"CET", "Europe/Paris"}, {"CLST", "America/Santiago"}, {"CLT", "America/Santiago"},
        {"COT", "America/Bogota"}, {"CST", "America/Chicago"}, {"EAT", "Africa/Addis_Ababa"},
        {"EDT", "America/New_York"}, {"EEST", "Europe/Istanbul"}, {"EET", "Europe/Istanbul"},
        {"EST", "America/New_York"}, {"GST", "Asia/Dubai"}, {"HKT", "Asia/Hong_Kong"},
        {"HST", "Pacific/Honolulu"}, {"ICT", "Asia/Bangkok"}, {"IRST", "Asia/Tehran"},
        {"IST", "Asia/Calcutta"}, {"JST", "Asia/Tokyo"}, {"KST", "Asia/Seoul"},
        {"MDT", "America/Denver"}, {"MSD", "Europe/Moscow"}, {"MSK", "Europe/Moscow"},
        {"MST", "America/Denver"}, {"NZDT", "Pacific/Auckland"}, {"NZST", "Pacific/Auckland"},
        {"PDT", "America/Los_Angeles"}, {"PET", "America/Lima"}, {"PHT", "Asia/Manila"},
        {"PKT", "Asia/Karachi"}, {"PST", "America/Los_Angeles"}, {"SGT", "Asia/Singapore"},
        {"WAT", "Africa/Lagos"}, {"WEST", "Europe/Lisbon"}, {"WET", "Europe/Lisbon"}, {"WIT", "Asia/Jakarta"},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(*table); ++i)
        if (!strcmp(name, table[i].abbr))
            return table[i].region;
    return name;
}

static bool valid_short_id(const char *name)
{
    // Exclude ICU's legacy Java aliases (e.g. PST) when abbreviation lookup is disabled.
    static const char *const ids[] = {"CET", "EET", "EST", "GMT", "HST", "MET", "MST", "PRC",
                                      "ROC", "ROK", "UCT", "UTC", "WET"};
    for (size_t i = 0; i < sizeof(ids) / sizeof(*ids); ++i)
        if (!strcasecmp(name, ids[i]))
            return true;
    return false;
}

static UCalendar *open_calendar(const char *name)
{
    // ucal_open silently substitutes GMT for an unknown ID. Match a real zone first,
    // preserving the spelling of aliases in CFTimeZoneGetName.
    size_t length = strlen(name);
    if (length >= 64 || (length == 3 && !valid_short_id(name)) || !strncasecmp(name, "SystemV/", 8))
        return NULL;
    UErrorCode status = U_ZERO_ERROR;
    UEnumeration *zones = ucal_openTimeZones(&status);
    if (!zones)
        return NULL;
    UCalendar *calendar = NULL;
    const char *id;
    while ((id = uenum_next(zones, NULL, &status))) {
        if (!strcasecmp(name, id)) {
            UChar key[64];
            u_charsToUChars(id, key, length);
            calendar = ucal_open(key, length, "en_US_POSIX", UCAL_GREGORIAN, &status);
            break;
        }
    }
    uenum_close(zones);
    return calendar;
}

static CFTimeZoneRef named_zone(CFAllocatorRef allocator, const char *id, bool try_abbrev, bool system)
{
    int seconds;
    if (parse_gmt(id, &seconds))
        return CFTimeZoneCreateWithTimeIntervalFromGMT(allocator, seconds);
    if (try_abbrev)
        id = expand_abbreviation(id);
    UCalendar *calendar = open_calendar(id);
    // An unrecognized TZ should not make the system zone unavailable. Linux
    // normally identifies the configured region via /etc/localtime.
    char path[256];
    if (!calendar && system) {
        ssize_t n = readlink("/etc/localtime", path, sizeof(path));
        if (n > 0 && (size_t)n < sizeof(path)) {
            path[n] = 0;
            const char *region = strstr(path, "/zoneinfo/");
            if (region) {
                id = region + strlen("/zoneinfo/");
                calendar = open_calendar(id);
            }
        }
        if (!calendar)
            return CFTimeZoneCreateWithTimeIntervalFromGMT(allocator, 0);
    }
    return calendar ? create_zone(allocator, id, 0, calendar) : NULL;
}

CFTimeZoneRef CFTimeZoneCreateWithName(CFAllocatorRef allocator, CFStringRef name, Boolean tryAbbrev)
{
    const char *id = CFStringGetCStringPtr(name, kCFStringEncodingASCII);
    if (!id || !*id || !cf_allocator_uses_malloc(allocator))
        return NULL;
    return named_zone(allocator, id, tryAbbrev, false);
}

CFTimeZoneRef CFTimeZoneCopySystem(void)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static CFTimeZoneRef system_zone;
    pthread_mutex_lock(&lock);
    if (!system_zone) {
        const char *id = getenv("TZ");
        char host[128] = "";
        if (!id || !*id) {
            UChar name[128];
            UErrorCode status = U_ZERO_ERROR;
            int32_t n = ucal_getDefaultTimeZone(name, sizeof(name) / sizeof(*name), &status);
            if (U_SUCCESS(status) && n > 0 && (size_t)n < sizeof(host))
                u_UCharsToChars(name, host, n);
            id = host;
        }
        system_zone = named_zone(NULL, id + (*id == ':'), true, true);
    }
    CFTimeZoneRef result = CFRetain(system_zone);
    pthread_mutex_unlock(&lock);
    return result;
}

CFTimeZoneRef CFTimeZoneCopyDefault(void)
{
    return CFTimeZoneCopySystem();
}

CFStringRef CFTimeZoneGetName(CFTimeZoneRef zone)
{
    return cf_lookup(zone, CF_TIME_ZONE, false) ? zone->name : NULL;
}

enum query { TOTAL_OFFSET, DST_OFFSET, NEXT_TRANSITION };

static double query_zone(CFTimeZoneRef ref, CFAbsoluteTime time, enum query query)
{
    struct __CFTimeZone *zone = cf_lookup(ref, CF_TIME_ZONE, false);
    if (!zone || !isfinite(time))
        return 0;
    if (!zone->calendar)
        return query == TOTAL_OFFSET ? zone->seconds : 0;

    // tzdata transitions occur on whole seconds. Round down before adding the epoch
    // so the last representable instant before a transition stays on the old side.
    UDate ms = (floor(time) + kCFAbsoluteTimeIntervalSince1970) * 1000;
    if (fabs(ms) > 8.64e15)
        return 0;
    UErrorCode status = U_ZERO_ERROR;
    double result = 0;
    pthread_mutex_lock(&zone->lock);
    ucal_setMillis(zone->calendar, ms, &status);
    if (query == NEXT_TRANSITION) {
        UDate next;
        if (ucal_getTimeZoneTransitionDate(zone->calendar, UCAL_TZ_TRANSITION_NEXT, &next, &status))
            result = next / 1000 - kCFAbsoluteTimeIntervalSince1970;
    } else {
        result = ucal_get(zone->calendar, UCAL_DST_OFFSET, &status);
        if (query == TOTAL_OFFSET)
            result += ucal_get(zone->calendar, UCAL_ZONE_OFFSET, &status);
        result /= 1000;
    }
    pthread_mutex_unlock(&zone->lock);
    return U_SUCCESS(status) ? result : 0;
}

CFTimeInterval CFTimeZoneGetSecondsFromGMT(CFTimeZoneRef zone, CFAbsoluteTime time)
{
    return query_zone(zone, time, TOTAL_OFFSET);
}

Boolean CFTimeZoneIsDaylightSavingTime(CFTimeZoneRef zone, CFAbsoluteTime time)
{
    return query_zone(zone, time, DST_OFFSET) != 0;
}

CFTimeInterval CFTimeZoneGetDaylightSavingTimeOffset(CFTimeZoneRef zone, CFAbsoluteTime time)
{
    return query_zone(zone, time, DST_OFFSET);
}

CFAbsoluteTime CFTimeZoneGetNextDaylightSavingTimeTransition(CFTimeZoneRef zone, CFAbsoluteTime time)
{
    return query_zone(zone, time, NEXT_TRANSITION);
}
