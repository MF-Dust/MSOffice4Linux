#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

int main(void) {
    @autoreleasepool {
        int fails = 0;

        // Cold calls
        double t0 = now_ms();
        CFArrayRef fam1 = CTFontManagerCopyAvailableFontFamilyNames();
        double tFamCold = now_ms() - t0;

        t0 = now_ms();
        CFArrayRef ps1 = CTFontManagerCopyAvailablePostScriptNames();
        double tPsCold = now_ms() - t0;

        t0 = now_ms();
        CTFontCollectionRef col = CTFontCollectionCreateFromAvailableFonts(NULL);
        CFArrayRef desc1 = col ? CTFontCollectionCreateMatchingFontDescriptors(col) : NULL;
        double tColCold = now_ms() - t0;

        // Hot repeated calls (should hit cache / avoid O(N^2) hash collisions)
        t0 = now_ms();
        CFArrayRef fam2 = CTFontManagerCopyAvailableFontFamilyNames();
        double tFamHot = now_ms() - t0;

        t0 = now_ms();
        CFArrayRef ps2 = CTFontManagerCopyAvailablePostScriptNames();
        double tPsHot = now_ms() - t0;

        t0 = now_ms();
        CFArrayRef desc2 = col ? CTFontCollectionCreateMatchingFontDescriptors(col) : NULL;
        double tColHot = now_ms() - t0;

        t0 = now_ms();
        for (int i = 0; i < 5; i++) {
            CFArrayRef f = CTFontManagerCopyAvailableFontFamilyNames();
            CFArrayRef p = CTFontManagerCopyAvailablePostScriptNames();
            if (f) CFRelease(f);
            if (p) CFRelease(p);
        }
        double tPair5 = now_ms() - t0;

        CFIndex cFam1 = fam1 ? CFArrayGetCount(fam1) : -1;
        CFIndex cFam2 = fam2 ? CFArrayGetCount(fam2) : -1;
        CFIndex cPs1 = ps1 ? CFArrayGetCount(ps1) : -1;
        CFIndex cPs2 = ps2 ? CFArrayGetCount(ps2) : -1;
        CFIndex cDesc1 = desc1 ? CFArrayGetCount(desc1) : -1;
        CFIndex cDesc2 = desc2 ? CFArrayGetCount(desc2) : -1;

        printf("families: count=%ld/%ld cold=%.2fms hot=%.2fms\n", (long)cFam1, (long)cFam2, tFamCold, tFamHot);
        printf("postscript: count=%ld/%ld cold=%.2fms hot=%.2fms\n", (long)cPs1, (long)cPs2, tPsCold, tPsHot);
        printf("collection: count=%ld/%ld cold=%.2fms hot=%.2fms\n", (long)cDesc1, (long)cDesc2, tColCold, tColHot);
        printf("5x_pairs: %.2fms\n", tPair5);

        if (cFam1 <= 0 || cFam1 != cFam2) { fprintf(stderr, "FAIL: families mismatch\n"); fails++; }
        if (cPs1 <= 0 || cPs1 != cPs2) { fprintf(stderr, "FAIL: postscript mismatch\n"); fails++; }
        if (cDesc1 <= 0 || cDesc1 != cDesc2) { fprintf(stderr, "FAIL: collection mismatch\n"); fails++; }

        // Performance assertions: cached calls must stay well below the old 0.8-1.6s stalls
        if (tFamHot > 20.0) { fprintf(stderr, "FAIL: fam hot too slow (%.2fms)\n", tFamHot); fails++; }
        if (tPsHot > 20.0) { fprintf(stderr, "FAIL: ps hot too slow (%.2fms)\n", tPsHot); fails++; }
        if (tColHot > 50.0) { fprintf(stderr, "FAIL: collection hot too slow (%.2fms)\n", tColHot); fails++; }
        if (tPair5 > 50.0) { fprintf(stderr, "FAIL: 5x pairs too slow (%.2fms)\n", tPair5); fails++; }

        if (fam1) CFRelease(fam1);
        if (fam2) CFRelease(fam2);
        if (ps1) CFRelease(ps1);
        if (ps2) CFRelease(ps2);
        if (desc1) CFRelease(desc1);
        if (desc2) CFRelease(desc2);
        if (col) CFRelease(col);

        printf("fails=%d\n", fails);
        return fails == 0 ? 0 : 1;
    }
}
