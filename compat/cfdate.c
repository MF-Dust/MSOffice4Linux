// Absolute times are seconds since 2001-01-01 00:00:00 UTC, independent of the local time zone.
#include "cf_internal.h"
#include <time.h>

const CFTimeInterval kCFAbsoluteTimeIntervalSince1970 = 978307200.0;
const CFTimeInterval kCFAbsoluteTimeIntervalSince1904 = 3061152000.0;

struct __CFDate {
    struct cf_object object;
    CFAbsoluteTime time;
};

CFAbsoluteTime CFAbsoluteTimeGetCurrent(void)
{
    struct timespec now;
    if (timespec_get(&now, TIME_UTC) != TIME_UTC)
        return 0;
    return (now.tv_sec - kCFAbsoluteTimeIntervalSince1970) + now.tv_nsec / 1e9;
}

CFTypeID CFDateGetTypeID(void)
{
    return CF_DATE;
}

CFDateRef CFDateCreate(CFAllocatorRef allocator, CFAbsoluteTime time)
{
    struct __CFDate *date = CFAllocatorAllocate(allocator, sizeof(*date), 0);
    if (!date)
        return NULL;
    date->time = time;
    cf_publish(&date->object, CF_DATE, NULL);
    return date;
}

CFAbsoluteTime CFDateGetAbsoluteTime(CFDateRef date)
{
    return cf_lookup(date, CF_DATE, false) ? date->time : 0;
}

CFTimeInterval CFDateGetTimeIntervalSinceDate(CFDateRef date, CFDateRef other)
{
    if (!cf_lookup(date, CF_DATE, false) || !cf_lookup(other, CF_DATE, false))
        return 0;
    return date->time - other->time;
}

CFComparisonResult CFDateCompare(CFDateRef left, CFDateRef right, void *context)
{
    (void)context;
    if (!cf_lookup(left, CF_DATE, false) || !cf_lookup(right, CF_DATE, false))
        return kCFCompareEqualTo;
    return (left->time > right->time) - (left->time < right->time);
}
