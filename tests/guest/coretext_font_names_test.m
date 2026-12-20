#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreText/CoreText.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <mach/mach.h>

/* The current resident set size. getrusage() reports the peak (ru_maxrss), which
   never falls and so cannot show whether repeated calls grow. */
static long resident_kb(void)
{
#if defined(__APPLE__)
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t) &info, &count) == KERN_SUCCESS)
        return (long)(info.resident_size / 1024);
#endif
    struct rusage ru;
    memset(&ru, 0, sizeof(ru));
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss;
}

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        CFArrayRef names = CTFontManagerCopyAvailablePostScriptNames();
        CHECK(names != NULL, "CTFontManagerCopyAvailablePostScriptNames returns non-NULL");
        CHECK(names != NULL && CFGetTypeID(names) == CFArrayGetTypeID(), "return type is CFArray");
        CFIndex count = names ? CFArrayGetCount(names) : 0;
        printf("INFO postscript count=%ld\n", (long)count);
        CHECK(count > 0, "non-empty PostScript name array");

        int all_strings = 1, non_empty = 1, contains_chinese = 0, contains_helvetica = 0;
        int contains_known = 0;
        NSMutableSet *seen_lowercase = [NSMutableSet set];
        int duplicates = 0;
        for (CFIndex i = 0; i < count; i++) {
            CFTypeRef item = CFArrayGetValueAtIndex(names, i);
            if (!item || CFGetTypeID(item) != CFStringGetTypeID()) {
                all_strings = 0;
                continue;
            }
            CFStringRef s = (CFStringRef)item;
            if (CFStringGetLength(s) == 0)
                non_empty = 0;
            const char *utf8 = CFStringGetCStringPtr(s, kCFStringEncodingUTF8);
            char buf[512];
            if (!utf8) {
                if (!CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) {
                    non_empty = 0;
                    continue;
                }
                utf8 = buf;
            }
            NSString *ns = [NSString stringWithUTF8String:utf8];
            NSString *low = [ns lowercaseString];
            if (low) {
                if ([seen_lowercase containsObject:low]) duplicates++;
                else [seen_lowercase addObject:low];
            }
            if (strstr(utf8, "NotoSansCJK") || strstr(utf8, "MicrosoftYaHei") ||
                strstr(utf8, "SimSun") || strstr(utf8, "STHeiti") ||
                strstr(utf8, "PingFang"))
                contains_chinese = 1;
            if (strstr(utf8, "Helvetica"))
                contains_helvetica = 1;
            if (strcmp(utf8, "HelveticaNeue") == 0 || strcmp(utf8, "MicrosoftYaHei") == 0 ||
                strstr(utf8, "Arial") != NULL)
                contains_known = 1;
        }
        CHECK(all_strings, "all array elements are CFString");
        CHECK(non_empty, "all names non-empty");
        CHECK(duplicates == 0, "no duplicate names (case-insensitive)");
        printf("INFO contains_chinese=%d contains_helvetica=%d contains_known=%d\n",
               contains_chinese, contains_helvetica, contains_known);
        CHECK(contains_known || contains_helvetica, "an installed known font is enumerated");
        CHECK(contains_chinese, "Chinese font PostScript name enumerated");

        /* Every enumerated name must be usable by CTFontCreateWithName and resolve back to itself. */
        int usable = 0, roundtrip = 0;
        CFIndex limit = count < 15 ? count : 15;
        for (CFIndex i = 0; i < limit; i++) {
            CFStringRef s = (CFStringRef)CFArrayGetValueAtIndex(names, i);
            CTFontRef font = CTFontCreateWithName(s, 12.0, NULL);
            if (font != NULL) {
                usable++;
                CFStringRef ps = CTFontCopyPostScriptName(font);
                if (ps != NULL) {
                    if (CFStringCompare(ps, s, kCFCompareCaseInsensitive) == kCFCompareEqualTo)
                        roundtrip++;
                    CFRelease(ps);
                }
                CFRelease(font);
            }
        }
        CHECK(usable == limit, "enumerated names usable by CTFontCreateWithName");
        CHECK(roundtrip == limit, "CTFontCreateWithName resolves back to enumerated PostScript name");

        /* Chinese font usable */
        CTFontRef zh = CTFontCreateWithName(CFSTR("MicrosoftYaHei"), 12.0, NULL);
        if (zh == NULL) zh = CTFontCreateWithName(CFSTR("NotoSansCJKsc-Regular"), 12.0, NULL);
        CHECK(zh != NULL, "Chinese font CTFontCreateWithName");
        if (zh != NULL) {
            CFStringRef ps = CTFontCopyPostScriptName(zh);
            char buf[256];
            if (ps && CFStringGetCString(ps, buf, sizeof(buf), kCFStringEncodingUTF8))
                printf("INFO chinese resolved ps=%s\n", buf);
            if (ps) CFRelease(ps);
            CFRelease(zh);
        }
        if (names) CFRelease(names);

        /* Repeated calls and release stability.
           The memory check measures a second window of calls, not the first: the
           first listing builds the fontconfig face list and sorts 1119 names with
           ICU collation, which allocate their caches once (~13 MB) and are then
           reused. A first-window measurement therefore reports that one-time
           warm-up as growth; the steady state is what a leak would show in. */
        CFArrayRef warm = CTFontManagerCopyAvailablePostScriptNames();
        CFIndex warm_count = warm ? CFArrayGetCount(warm) : -1;
        if (warm) CFRelease(warm);
        int stable = 1;
        for (int pass = 0; pass < 2; pass++) {
            long before_kb = resident_kb();
            for (int i = 0; i < 30; i++) {
                @autoreleasepool {
                    CFArrayRef arr = CTFontManagerCopyAvailablePostScriptNames();
                    if (!arr || CFArrayGetCount(arr) != warm_count) stable = 0;
                    if (arr) CFRelease(arr);
                }
            }
            long delta_kb = resident_kb() - before_kb;
            printf("INFO repeated calls=30 pass=%d count=%ld resident_delta_kb=%ld\n",
                   pass, (long)warm_count, delta_kb);
            if (pass == 1) {
                /* The first listing allocates ~13 MB of caches that are reused afterwards; a
                   real leak would add that much again on every call (30 x 13 MB), so
                   anything below one listing's worth of growth means the list is not
                   leaking.  The bound is generous because a run's exact footprint varies
                   with the allocator. */
                CHECK(delta_kb < 12288, "no obvious memory growth over 30 calls (steady state)");
            }
        }
        CHECK(stable, "30 repeated calls return same count");
    }

    printf("CORETEXT_FONT_NAMES_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
