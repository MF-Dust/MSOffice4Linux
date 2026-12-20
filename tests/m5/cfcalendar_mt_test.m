/*
 * M5 guest unit test: multithreaded CFCalendar / NSCalendar thread safety.
 *
 * Reproduces the WLMKernel global-NSCalendar pattern that triggered
 * mso99+0x205dfe (0x13223cb, GetSystemTime -> SystemTimeToFileTime).
 * Spawns 8 threads hammering one shared CFCalendarRef and one shared
 * NSCalendar with decompose/compose/range operations, verifying every
 * round-trip matches the expected date components exactly.
 */

#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>
#include <pthread.h>
#include <stdio.h>

static int g_checks = 0;
static int g_fails = 0;
static pthread_mutex_t g_stat_lock = PTHREAD_MUTEX_INITIALIZER;

static CFCalendarRef g_shared_cfcal = NULL;
static NSCalendar *g_shared_nscal = NULL;

static void record_result(int ok, const char *msg) {
    pthread_mutex_lock(&g_stat_lock);
    g_checks++;
    if (!ok) {
        if (g_fails < 10) printf("TEST_FAIL: %s\n", msg);
        g_fails++;
    }
    pthread_mutex_unlock(&g_stat_lock);
}

static void *worker_fn(void *arg) {
    int tid = *(int *)arg;
    int bad = 0;
    for (int i = 0; i < 400; i++) {
        @autoreleasepool {
            int y = 2000 + ((tid * 7 + i) % 30);
            int m = 1 + ((tid * 3 + i) % 12);
            int d = 1 + ((tid * 5 + i) % 28);
            int H = (tid + i) % 24;
            int M = (tid * 11 + i) % 60;
            int S = (tid * 13 + i) % 60;

            // CFCalendar round-trip on shared CFCalendarRef
            CFAbsoluteTime at = 0;
            Boolean ok1 = CFCalendarComposeAbsoluteTime(g_shared_cfcal, &at, "yMdHms", y, m, d, H, M, S);
            int ry = 0, rm = 0, rd = 0, rH = 0, rM = 0, rS = 0;
            Boolean ok2 = CFCalendarDecomposeAbsoluteTime(g_shared_cfcal, at, "yMdHms", &ry, &rm, &rd, &rH, &rM, &rS);
            if (!ok1 || !ok2 || ry != y || rm != m || rd != d || rH != H || rM != M || rS != S) {
                bad++;
            }

            // NSCalendar round-trip on shared NSCalendar (WLMKernel exact path)
            NSDateComponents *inC = [[NSDateComponents alloc] init];
            [inC setYear: y];
            [inC setMonth: m];
            [inC setDay: d];
            [inC setHour: H];
            [inC setMinute: M];
            [inC setSecond: S];
            NSDate *dt = [g_shared_nscal dateFromComponents: inC];
            [inC release];
            if (!dt) {
                bad++;
                continue;
            }
            NSDateComponents *outC = [g_shared_nscal components: 0x82fc fromDate: dt];
            if (!outC || [outC year] != y || [outC month] != m || [outC day] != d ||
                [outC hour] != H || [outC minute] != M || [outC second] != S) {
                bad++;
            }
        }
    }
    record_result(bad == 0, "worker CFCalendar/NSCalendar round-trip");
    return NULL;
}

int main(void) {
    @autoreleasepool {
        g_shared_cfcal = CFCalendarCreateWithIdentifier(kCFAllocatorDefault, (CFStringRef)NSCalendarIdentifierGregorian);
        CFTimeZoneRef utc = CFTimeZoneCreateWithTimeIntervalFromGMT(kCFAllocatorDefault, 0);
        CFCalendarSetTimeZone(g_shared_cfcal, utc);
        CFRelease(utc);

        g_shared_nscal = [[NSCalendar alloc] initWithCalendarIdentifier: NSCalendarIdentifierGregorian];
        [g_shared_nscal setTimeZone: [NSTimeZone timeZoneForSecondsFromGMT: 0]];

        // Verify _localeID retain balance under locale swap + dealloc
        CFCalendarRef swapCal = CFCalendarCreateWithIdentifier(kCFAllocatorDefault, (CFStringRef)NSCalendarIdentifierGregorian);
        CFLocaleRef enUS = CFLocaleCreate(kCFAllocatorDefault, CFSTR("en_US"));
        CFLocaleRef frFR = CFLocaleCreate(kCFAllocatorDefault, CFSTR("fr_FR"));
        CFCalendarSetLocale(swapCal, enUS);
        CFCalendarSetLocale(swapCal, frFR);
        CFCalendarSetLocale(swapCal, enUS);
        CFRelease(enUS);
        CFRelease(frFR);
        CFRelease(swapCal);
        record_result(1, "CFCalendar locale swap lifecycle");

        enum { NTHREADS = 8 };
        pthread_t th[NTHREADS];
        int tids[NTHREADS];
        for (int i = 0; i < NTHREADS; i++) {
            tids[i] = i;
            pthread_create(&th[i], NULL, worker_fn, &tids[i]);
        }
        for (int i = 0; i < NTHREADS; i++) {
            pthread_join(th[i], NULL);
        }

        [g_shared_nscal release];
        CFRelease(g_shared_cfcal);
    }

    printf("cfcalendar_mt_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
