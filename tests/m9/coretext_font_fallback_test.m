#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

static int is_cjk_name(const char *s) {
    return strstr(s, "YaHei") || strstr(s, "SimSun") || strstr(s, "NSimSun") ||
           strstr(s, "JhengHei") || strstr(s, "PingFang") || strstr(s, "Sarasa") ||
           strstr(s, "Songti") || strstr(s, "Heiti") || strstr(s, "Noto Sans CJK") ||
           strstr(s, "Noto Serif CJK") || strstr(s, "微软") || strstr(s, "宋体");
}

static void get_family(CTFontRef f, char *buf, size_t n) {
    buf[0] = 0;
    if (!f) return;
    CFStringRef s = CTFontCopyFamilyName(f);
    if (s) { CFStringGetCString(s, buf, (CFIndex)n, kCFStringEncodingUTF8); CFRelease(s); }
}

static void get_adv(CTFontRef f, UniChar c, CGFloat *out) {
    CGGlyph g = 0;
    CGSize sz = {0, 0};
    CTFontGetGlyphsForCharacters(f, &c, &g, 1);
    CTFontGetAdvancesForGlyphs(f, kCTFontOrientationHorizontal, &g, &sz, 1);
    *out = sz.width;
}

static int check_latin(const char *name, int expect_mono, const char *exact) {
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CTFontRef f = CTFontCreateWithName(s, 14.0, NULL);
    CFRelease(s);
    if (!f) { fprintf(stderr, "FAIL: %s -> NULL\n", name); return 1; }
    char fam[128]; get_family(f, fam, sizeof(fam));
    CGFloat advA = 0, advi = 0;
    get_adv(f, 'A', &advA);
    get_adv(f, 'i', &advi);
    CFRelease(f);
    if (is_cjk_name(fam)) {
        fprintf(stderr, "FAIL: %s hijacked by CJK font '%s'\n", name, fam);
        return 2;
    }
    if (exact && strcmp(fam, exact) != 0) {
        fprintf(stderr, "FAIL: %s expected '%s', got '%s'\n", name, exact, fam);
        return 3;
    }
    if (expect_mono) {
        if (fabs(advA - advi) > 0.05) {
            fprintf(stderr, "FAIL: %s ('%s') not monospace: adv(A)=%.2f adv(i)=%.2f\n", name, fam, advA, advi);
            return 4;
        }
    } else {
        if (!(advA > advi + 1.0)) {
            fprintf(stderr, "FAIL: %s ('%s') not proportional: adv(A)=%.2f adv(i)=%.2f\n", name, fam, advA, advi);
            return 5;
        }
    }
    printf("  OK %-20s -> '%s' adv(A)=%.2f adv(i)=%.2f\n", name, fam, advA, advi);
    return 0;
}

static int check_coverage(const char *label, CTFontRef base, CFStringRef txt, int expect_cjk, int expect_math) {
    CFIndex len = CFStringGetLength(txt);
    CTFontRef fb = CTFontCreateForString(base, txt, CFRangeMake(0, len));
    if (!fb) { fprintf(stderr, "FAIL: %s fallback NULL\n", label); return 1; }
    char fam[128]; get_family(fb, fam, sizeof(fam));
    UniChar chars[32];
    CGGlyph glyphs[32];
    CFStringGetCharacters(txt, CFRangeMake(0, len), chars);
    bool all = CTFontGetGlyphsForCharacters(fb, chars, glyphs, len);
    CFRelease(fb);
    if (!all) {
        fprintf(stderr, "FAIL: %s ('%s') missing glyphs\n", label, fam);
        return 2;
    }
    if (expect_cjk && !is_cjk_name(fam)) {
        fprintf(stderr, "FAIL: %s expected CJK font, got '%s'\n", label, fam);
        return 3;
    }
    if (expect_math && !strstr(fam, "Math") && !strstr(fam, "Symbol") && !strstr(fam, "STIX")) {
        fprintf(stderr, "FAIL: %s expected math font, got '%s'\n", label, fam);
        return 4;
    }
    printf("  OK %-24s -> '%s' (all %ld glyphs covered)\n", label, fam, (long)len);
    return 0;
}

int main(void) {
    int fails = 0;
    fails += check_latin("Helvetica", 0, NULL);
    fails += check_latin("Helvetica Neue", 0, NULL);
    fails += check_latin("Arial", 0, "Arial");
    fails += check_latin("San Francisco", 0, NULL);
    fails += check_latin(".AppleSystemUIFont", 0, NULL);
    fails += check_latin("Lucida Grande", 0, NULL);
    fails += check_latin("Times", 0, NULL);
    fails += check_latin("Times New Roman", 0, "Times New Roman");
    fails += check_latin("Calibri", 0, "Calibri");
    fails += check_latin("Cambria Math", 0, "Cambria Math");
    fails += check_latin("Courier", 1, NULL);
    fails += check_latin("Courier New", 1, "Courier New");
    fails += check_latin("Menlo", 1, NULL);
    fails += check_latin("Monaco", 1, NULL);
    fails += check_latin("Consolas", 1, "Consolas");
    fails += check_latin("sans-serif", 0, NULL);
    fails += check_latin("serif", 0, NULL);
    fails += check_latin("monospace", 1, NULL);

    CTFontRef helv = CTFontCreateWithName(CFSTR("Helvetica"), 14.0, NULL);
    CTFontRef cal  = CTFontCreateWithName(CFSTR("Calibri"), 14.0, NULL);
    fails += check_coverage("Helv + CJK", helv, CFSTR("中文测试"), 1, 0);
    fails += check_coverage("Calibri + CJK", cal, CFSTR("中文测试"), 1, 0);
    fails += check_coverage("Helv + AdvMath", helv, CFSTR("∮∯∰∱∲∳"), 0, 1);
    fails += check_coverage("Helv + MathScript", helv, CFSTR("𝒜ℬ𝒞𝒟"), 0, 1);
    if (helv) CFRelease(helv);
    if (cal) CFRelease(cal);

    if (fails) { fprintf(stderr, "TEST_FAIL coretext_font_fallback_test fails=%d\n", fails); return 1; }
    printf("PASS: coretext_font_fallback_test\n");
    return 0;
}
