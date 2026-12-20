/*
 * M5 guest unit test: multithreaded fontconfig / CoreText / AppKit font queries.
 *
 * Reproduces the PowerPoint startup race where concurrent threads entered
 * O2FontSharedFontConfig() and FcFontSort/FcFontList/FcFontMatch without
 * serialization, crashing inside libfontconfig.so (si_addr=0x8).
 */

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#include <pthread.h>
#include <stdio.h>

static int g_checks = 0;
static int g_fails = 0;
static pthread_mutex_t g_stat_lock = PTHREAD_MUTEX_INITIALIZER;

static void record_result(int ok, const char *msg) {
    pthread_mutex_lock(&g_stat_lock);
    g_checks++;
    if (!ok) {
        printf("TEST_FAIL: %s\n", msg);
        g_fails++;
    }
    pthread_mutex_unlock(&g_stat_lock);
}

static void *font_worker(void *arg) {
    int tid = *(int *)arg;
    const char *families[] = { "Arial", "Helvetica", "Times New Roman", "Courier New", "Sans", "Serif", "Monospace" };
    int nf = (int)(sizeof(families) / sizeof(families[0]));
    int ok = 1;
    for (int i = 0; i < 20; i++) {
        @autoreleasepool {
            NSString *fam = [NSString stringWithUTF8String: families[(tid + i) % nf]];
            NSFontManager *fm = [NSFontManager sharedFontManager];
            if (i % 5 == 0) {
                NSArray *all = [fm availableFontFamilies];
                if (all == nil) ok = 0;
            }
            NSArray *members = [fm availableMembersOfFontFamily: fam];
            (void)members;
            CTFontRef f = CTFontCreateWithName((CFStringRef)fam, 12.0, NULL);
            if (f != NULL) {
                CFRelease(f);
            }
            if (i % 4 == 0) {
                CFArrayRef names = CTFontManagerCopyAvailableFontFamilyNames();
                if (names != NULL) CFRelease(names);
            }
        }
    }
    record_result(ok, "concurrent fontconfig/CoreText queries");
    return NULL;
}

int main(void) {
    @autoreleasepool {
        // Deliberately do NOT warm up O2FontSharedFontConfig() before spawning threads!
        enum { NTHREADS = 8 };
        pthread_t th[NTHREADS];
        int tids[NTHREADS];
        for (int i = 0; i < NTHREADS; i++) {
            tids[i] = i;
            pthread_create(&th[i], NULL, font_worker, &tids[i]);
        }
        for (int i = 0; i < NTHREADS; i++) {
            pthread_join(th[i], NULL);
        }
    }
    printf("fontconfig_mt_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
