// D20 CoreText Mach-O guest tests. Uses only public CF/CG/CoreText/CFAttributedString calls.
#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int fflush(FILE *);

#define REQUIRE(expr) do { \
    if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; } \
} while (0)

static double dabs(double x) { return x < 0 ? -x : x; }

static CFStringRef cfstr_utf8(const char *s) {
    return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

static CFStringRef cfstr_u16(const UniChar *u, CFIndex len) {
    return CFStringCreateWithCharacters(NULL, u, len);
}

#define CFSTR_LEN(lit) ((CFIndex)(sizeof(lit) / sizeof((lit)[0]) - 1))

static CFDictionaryRef font_attrs(CTFontRef font) {
    const void *keys[1] = {kCTFontAttributeName};
    const void *vals[1] = {font};
    return CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks,
                              &kCFTypeDictionaryValueCallBacks);
}

static CTFontRef run_font(CTRunRef run) {
    CFDictionaryRef a = CTRunGetAttributes(run);
    if (!a)
        return NULL;
    CTFontRef f = (CTFontRef)CFDictionaryGetValue(a, kCTFontAttributeName);
    return (f && CFGetTypeID(f) == CTFontGetTypeID()) ? f : NULL;
}

static int test_font(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    REQUIRE(latin != NULL);
    CTFontRef font = CTFontCreateWithName(latin, 16.0, NULL);
    REQUIRE(font != NULL);
    REQUIRE(CTGetCoreTextVersion() != 0);
    REQUIRE(CTFontGetTypeID() != 0 && CFGetTypeID(font) == CTFontGetTypeID());
    REQUIRE(CTFontGetTypeID() != CFStringGetTypeID());
    REQUIRE(CTFontGetSize(font) == 16.0);
    REQUIRE(CFGetRetainCount(font) == 1);
    REQUIRE(CFRetain(font) == font && CFGetRetainCount(font) == 2);
    CFRelease(font);
    REQUIRE(CFGetRetainCount(font) == 1);

    CFStringRef fam = CTFontCopyFamilyName(font);
    CFStringRef ps = CTFontCopyPostScriptName(font);
    CFStringRef full = CTFontCopyFullName(font);
    CFStringRef disp = CTFontCopyDisplayName(font);
    REQUIRE(fam && ps && full && disp);
    REQUIRE(CFGetTypeID(fam) == CFStringGetTypeID());
    REQUIRE(CFGetTypeID(ps) == CFStringGetTypeID());
    REQUIRE(CFGetTypeID(full) == CFStringGetTypeID());
    REQUIRE(CFGetTypeID(disp) == CFStringGetTypeID());
    REQUIRE(CFStringGetLength(fam) > 0 && CFStringGetLength(ps) > 0 && CFStringGetLength(full) > 0);
    REQUIRE(CFGetRetainCount(fam) == 1 && CFGetRetainCount(ps) == 1);
    CFRelease(fam);
    CFRelease(ps);
    CFRelease(full);
    CFRelease(disp);

    REQUIRE(CTFontGetUnitsPerEm(font) > 0);
    REQUIRE(CTFontGetGlyphCount(font) > 100);
    REQUIRE(CTFontGetAscent(font) > 0);
    REQUIRE(CTFontGetDescent(font) >= 0);
    REQUIRE(CTFontGetLeading(font) >= 0);
    REQUIRE(CTFontGetUnderlineThickness(font) > 0);
    REQUIRE(CTFontGetXHeight(font) > 0);
    REQUIRE(CTFontGetCapHeight(font) > CTFontGetXHeight(font));
    CGRect bbox = CTFontGetBoundingBox(font);
    REQUIRE(bbox.size.width > 0 && bbox.size.height > 0);
    CGAffineTransform m = CTFontGetMatrix(font);
    REQUIRE(m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1);

    // Boundary and invalid inputs must not crash.
    REQUIRE(CTFontCreateWithName(latin, -5.0, NULL) == NULL);
    REQUIRE(CTFontCreateWithName(latin, __builtin_nan(""), NULL) == NULL);
    REQUIRE(CTFontCreateWithName(NULL, 12.0, NULL) == NULL);
    CTFontRef zero_size = CTFontCreateWithName(latin, 0.0, NULL);
    REQUIRE(zero_size != NULL && CTFontGetSize(zero_size) == 12.0);
    CFRelease(zero_size);
    CFStringRef missing_name = cfstr_utf8("NoSuchFont-DefinitelyMissing-XYZ123");
    CTFontRef fallback_default = CTFontCreateWithName(missing_name, 14.0, NULL);
    REQUIRE(fallback_default != NULL);
    REQUIRE(CTFontGetUnitsPerEm(fallback_default) > 0);
    CFRelease(fallback_default);
    CFRelease(missing_name);

    REQUIRE(CTFontGetSize((CTFontRef)latin) == 0);
    REQUIRE(CTFontGetSize((CTFontRef)kCFBooleanTrue) == 0);
    REQUIRE(CTFontCopyFamilyName((CTFontRef)latin) == NULL);
    REQUIRE(CTFontCreateWithName((CFStringRef)font, 12.0, NULL) == NULL);

    CFRelease(font);
    CFRelease(latin);
    printf("CT_OK font\n");
    return 0;
}

static int test_metrics(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CTFontRef font = CTFontCreateWithName(latin, 16.0, NULL);
    REQUIRE(font != NULL);

    UniChar cA = 'A', cZh = 0x4E2D, cPriv = 0xE000;
    CGGlyph gA = 0, gZh = 0xFFFF, gPriv = 0xFFFF;
    REQUIRE(CTFontGetGlyphsForCharacters(font, &cA, &gA, 1) && gA != 0);
    REQUIRE(!CTFontGetGlyphsForCharacters(font, &cZh, &gZh, 1) && gZh == 0);
    REQUIRE(!CTFontGetGlyphsForCharacters(font, &cPriv, &gPriv, 1) && gPriv == 0);

    UniChar batch_c[3] = {'A', 0xE000, 'B'};
    CGGlyph batch_g[3] = {0, 99, 0};
    REQUIRE(!CTFontGetGlyphsForCharacters(font, batch_c, batch_g, 3));
    REQUIRE(batch_g[0] != 0 && batch_g[1] == 0 && batch_g[2] != 0);
    REQUIRE(CTFontGetGlyphsForCharacters(font, NULL, NULL, 0));
    REQUIRE(!CTFontGetGlyphsForCharacters(NULL, &cA, &gA, 1));
    REQUIRE(!CTFontGetGlyphsForCharacters(font, NULL, &gA, 1));

    CGGlyph pair[2] = {gA, gA};
    CGSize adv2[2] = {{0, 0}, {0, 0}};
    double w2 = CTFontGetAdvancesForGlyphs(font, kCTFontOrientationDefault, pair, adv2, 2);
    REQUIRE(w2 > 0);
    REQUIRE(adv2[0].width > 0 && adv2[0].width == adv2[1].width);
    REQUIRE(dabs(w2 - (adv2[0].width + adv2[1].width)) < 1e-9);
    double w_only = CTFontGetAdvancesForGlyphs(font, kCTFontOrientationDefault, pair, NULL, 2);
    REQUIRE(dabs(w_only - w2) < 1e-9);

    CGGlyph four[4] = {gA, gA, gA, gA};
    double w4 = CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, four, NULL, 4);
    REQUIRE(dabs(w4 - 2.0 * w2) < 1e-9);
    REQUIRE(CTFontGetAdvancesForGlyphs(font, kCTFontOrientationVertical, pair, NULL, 2) == 0);

    CGRect rects[2];
    CGRect uni = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationDefault, pair, rects, 2);
    REQUIRE(uni.size.width > 0 && uni.size.height > 0);
    REQUIRE(rects[0].size.width > 0 && rects[0].size.height > 0);
    REQUIRE(rects[0].size.width > 0.3 * adv2[0].width && rects[0].size.width < 2.0 * adv2[0].width);

    CFRelease(font);
    CFRelease(latin);
    printf("CT_OK metrics\n");
    return 0;
}

static int test_fallback(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CTFontRef font = CTFontCreateWithName(latin, 16.0, NULL);
    REQUIRE(font != NULL);
    CFStringRef str = cfstr_u16(u"Hello 中文世界 office", CFSTR_LEN(u"Hello 中文世界 office"));
    REQUIRE(str != NULL);
    CFDictionaryRef attrs = font_attrs(font);
    REQUIRE(attrs != NULL);
    REQUIRE(kCTFontAttributeName != NULL && CFGetTypeID(kCTFontAttributeName) == CFStringGetTypeID());
    REQUIRE(CFDictionaryGetValue(attrs, kCTFontAttributeName) == font);

    CFAttributedStringRef as = CFAttributedStringCreate(NULL, str, attrs);
    REQUIRE(as != NULL && CFGetTypeID(as) == CFAttributedStringGetTypeID());
    REQUIRE(CFAttributedStringGetLength(as) == CFStringGetLength(str));
    CFStringRef as_str = CFAttributedStringGetString(as);
    REQUIRE(as_str != NULL && CFEqual(as_str, str));

    CTLineRef line = CTLineCreateWithAttributedString(as);
    REQUIRE(line != NULL && CFGetTypeID(line) == CTLineGetTypeID());
    CGFloat asc = 0, desc = 0, lead = 0;
    double w = CTLineGetTypographicBounds(line, &asc, &desc, &lead);
    REQUIRE(w > 50 && w < 300 && asc > 0 && desc >= 0 && lead >= 0);

    CFArrayRef runs = CTLineGetGlyphRuns(line);
    REQUIRE(runs != NULL && CFGetTypeID(runs) == CFArrayGetTypeID());
    CFIndex run_count = CFArrayGetCount(runs);
    REQUIRE(run_count >= 2);
    CFIndex runs_retain_before = CFGetRetainCount(runs);
    REQUIRE(CTLineGetGlyphRuns(line) == runs && CFGetRetainCount(runs) == runs_retain_before);

    UniChar zh_all[4] = {0x4E2D, 0x6587, 0x4E16, 0x754C};
    CGGlyph gzh[4] = {0};
    REQUIRE(!CTFontGetGlyphsForCharacters(font, &zh_all[0], &gzh[0], 1));

    CTFontRef fallback_font = NULL;
    for (CFIndex i = 0; i < run_count; ++i) {
        CTRunRef r = (CTRunRef)CFArrayGetValueAtIndex(runs, i);
        REQUIRE(r != NULL && CFGetTypeID(r) == CTRunGetTypeID());
        CFIndex ng = CTRunGetGlyphCount(r);
        REQUIRE(ng > 0);
        CFRange rr = CTRunGetStringRange(r);
        REQUIRE(rr.location >= 0 && rr.length > 0);
        CTFontRef rf = run_font(r);
        REQUIRE(rf != NULL);
        CFIndex *indices = (CFIndex *)calloc((size_t)ng, sizeof(CFIndex));
        CGPoint *pos = (CGPoint *)calloc((size_t)ng, sizeof(CGPoint));
        CGSize *adv = (CGSize *)calloc((size_t)ng, sizeof(CGSize));
        CGGlyph *gl = (CGGlyph *)calloc((size_t)ng, sizeof(CGGlyph));
        REQUIRE(indices && pos && adv && gl);
        CTRunGetStringIndices(r, CFRangeMake(0, 0), indices);
        CTRunGetPositions(r, CFRangeMake(0, 0), pos);
        CTRunGetAdvances(r, CFRangeMake(0, 0), adv);
        CTRunGetGlyphs(r, CFRangeMake(0, 0), gl);
        REQUIRE(CTRunGetStringIndicesPtr(r) != NULL && CTRunGetPositionsPtr(r) != NULL);
        REQUIRE(CTRunGetAdvancesPtr(r) != NULL && CTRunGetGlyphsPtr(r) != NULL);
        for (CFIndex j = 0; j < ng; ++j) {
            REQUIRE(adv[j].width >= 0);
            if (j > 0)
                REQUIRE(pos[j].x >= pos[j - 1].x - 1e-6);
        }
        free(indices);
        free(pos);
        free(adv);
        free(gl);
        double ra = 0, rd = 0, rl = 0;
        REQUIRE(CTRunGetTypographicBounds(r, CFRangeMake(0, 0), &ra, &rd, &rl) > 0);
        REQUIRE(ra > 0);

        for (CFIndex k = 0; k < rr.length; ++k) {
            UniChar ch = CFStringGetCharacterAtIndex(str, rr.location + k);
            for (CFIndex c = 0; c < 4; ++c) {
                if (ch == zh_all[c]) {
                    UniChar one = ch;
                    CGGlyph gg = 0;
                    REQUIRE(CTFontGetGlyphsForCharacters(rf, &one, &gg, 1) && gg != 0);
                    fallback_font = rf;
                }
            }
        }
    }
    REQUIRE(fallback_font != NULL);
    {
        CFStringRef ffam = CTFontCopyFamilyName(fallback_font);
        CFStringRef fps = CTFontCopyPostScriptName(fallback_font);
        char fam_buf[128] = {0}, ps_buf[128] = {0};
        CFStringGetCString(ffam, fam_buf, sizeof(fam_buf), kCFStringEncodingUTF8);
        CFStringGetCString(fps, ps_buf, sizeof(ps_buf), kCFStringEncodingUTF8);
        fprintf(stderr, "FALLBACK_FONT_INFO family=%s ps=%s upem=%u size=%.1f\n", fam_buf, ps_buf, CTFontGetUnitsPerEm(fallback_font), CTFontGetSize(fallback_font));
        CFRelease(ffam);
        CFRelease(fps);
    }
    UniChar all_zh[4] = {0x4E2D, 0x6587, 0x4E16, 0x754C};
    CGGlyph fb_glyphs[4] = {0};
    REQUIRE(CTFontGetGlyphsForCharacters(fallback_font, all_zh, fb_glyphs, 4));
    for (int i = 0; i < 4; ++i)
        REQUIRE(fb_glyphs[i] != 0);

    CGRect b = CTLineGetBoundsWithOptions(line, 0);
    REQUIRE(dabs(b.size.width - w) < 1e-6);
    CGRect ib = CTLineGetImageBounds(line, NULL);
    REQUIRE(ib.size.width > 0 && ib.size.height > 0);
    CGRect gb = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
    REQUIRE(gb.size.width > 0 && gb.size.height > 0);

    // Missing glyph: Unicode noncharacter U+FFFF maps to .notdef (glyph 0) in a CTLine without crashing.
    UniChar priv_u[] = {'X', 0xFFFF, 'Y'};
    CFStringRef priv_s = cfstr_u16(priv_u, 3);
    CFAttributedStringRef priv_as = CFAttributedStringCreate(NULL, priv_s, attrs);
    CTLineRef priv_line = CTLineCreateWithAttributedString(priv_as);
    REQUIRE(priv_line != NULL);
    CFArrayRef priv_runs = CTLineGetGlyphRuns(priv_line);
    REQUIRE(CFArrayGetCount(priv_runs) >= 1);
    bool saw_zero_glyph = false;
    for (CFIndex i = 0; i < CFArrayGetCount(priv_runs); ++i) {
        CTRunRef r = (CTRunRef)CFArrayGetValueAtIndex(priv_runs, i);
        CFIndex ng = CTRunGetGlyphCount(r);
        for (CFIndex j = 0; j < ng; ++j) {
            const CFIndex *si = CTRunGetStringIndicesPtr(r);
            const CGGlyph *gg = CTRunGetGlyphsPtr(r);
            if (si && gg && si[j] == 1 && gg[j] == 0)
                saw_zero_glyph = true;
        }
    }
    REQUIRE(saw_zero_glyph);
    CFRelease(priv_line);
    CFRelease(priv_as);
    CFRelease(priv_s);

    // Basic bidi/Hebrew smoke: shapes without crashing via fallback font.
    UniChar hebrew_u[] = {0x05E9, 0x05DC, 0x05D5, 0x05DD};
    CFStringRef heb_s = cfstr_u16(hebrew_u, 4);
    CFAttributedStringRef heb_as = CFAttributedStringCreate(NULL, heb_s, attrs);
    CTLineRef heb_line = CTLineCreateWithAttributedString(heb_as);
    REQUIRE(heb_line != NULL && CTLineGetGlyphCount(heb_line) >= 4);
    REQUIRE(CTLineGetTypographicBounds(heb_line, NULL, NULL, NULL) > 0);
    CFRelease(heb_line);
    CFRelease(heb_as);
    CFRelease(heb_s);

    CFRelease(line);
    CFRelease(as);
    CFRelease(attrs);
    CFRelease(str);
    CFRelease(font);
    CFRelease(latin);
    printf("CT_OK fallback\n");
    return 0;
}

static int is_allowed_cluster_index(CFIndex idx)
{
    return idx == 0 || idx == 1 || idx == 3 || idx == 5 || idx == 6;
}

static int test_clusters(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CTFontRef font = CTFontCreateWithName(latin, 16.0, NULL);
    REQUIRE(font != NULL);
    const UniChar u[6] = {'x', 'e', 0x0301, 0xD83D, 0xDE00, 'y'};
    CFStringRef s = cfstr_u16(u, 6);
    CFDictionaryRef attrs = font_attrs(font);
    CFAttributedStringRef as = CFAttributedStringCreate(NULL, s, attrs);
    CTLineRef line = CTLineCreateWithAttributedString(as);
    REQUIRE(line != NULL);
    CFRange lr = CTLineGetStringRange(line);
    REQUIRE(lr.location == 0 && lr.length == 6);

    CGFloat asc = 0, desc = 0, lead = 0;
    double w = CTLineGetTypographicBounds(line, &asc, &desc, &lead);
    REQUIRE(w > 30 && w < 250);

    // Locate the glyph(s) belonging to cluster starting at index 1 and index 3.
    double e_x0 = -1, e_x1 = -1, emoji_x0 = -1, emoji_x1 = -1;
    CFArrayRef runs = CTLineGetGlyphRuns(line);
    for (CFIndex ri = 0; ri < CFArrayGetCount(runs); ++ri) {
        CTRunRef r = (CTRunRef)CFArrayGetValueAtIndex(runs, ri);
        CFIndex ng = CTRunGetGlyphCount(r);
        for (CFIndex j = 0; j < ng; ++j) {
            const CFIndex *si = CTRunGetStringIndicesPtr(r);
            const CGPoint *ps = CTRunGetPositionsPtr(r);
            const CGSize *av = CTRunGetAdvancesPtr(r);
            if (!si || !ps || !av)
                return 1;
            if (si[j] == 1) {
                if (e_x0 < 0)
                    e_x0 = ps[j].x;
                e_x1 = ps[j].x + av[j].width;
            }
            if (si[j] == 3) {
                if (emoji_x0 < 0)
                    emoji_x0 = ps[j].x;
                emoji_x1 = ps[j].x + av[j].width;
            }
        }
    }
    REQUIRE(e_x0 >= 0 && e_x1 > e_x0 && emoji_x0 > e_x1 - 1e-6 && emoji_x1 > emoji_x0);

    // Dense scan across the whole line (0.5pt): indices must be cluster boundaries only.
    bool seen[7] = {false};
    CFIndex prev_idx = 0;
    for (double x = -20.0; x <= w + 20.0; x += 0.5) {
        CFIndex idx = CTLineGetStringIndexForPosition(line, CGPointMake(x, 0));
        if (!is_allowed_cluster_index(idx) || idx == 2 || idx == 4) {
            fprintf(stderr, "bad cluster index %ld at x=%.2f\n", (long)idx, x);
            return 1;
        }
        if (x >= 0 && idx < prev_idx)
            return 1;
        prev_idx = idx;
        if (x >= 0 && x <= w)
            seen[idx] = true;
    }
    for (int i = 0; i < 7; ++i) {
        if (is_allowed_cluster_index(i))
            REQUIRE(seen[i]);
        else
            REQUIRE(!seen[i]);
    }

    // Specific cluster interior scans: never return e_index+1 or emoji_index+1.
    for (double x = e_x0; x <= e_x1; x += 0.25) {
        CFIndex idx = CTLineGetStringIndexForPosition(line, CGPointMake(x, 0));
        REQUIRE(idx == 1 || idx == 3);
    }
    for (double x = emoji_x0; x <= emoji_x1; x += 0.25) {
        CFIndex idx = CTLineGetStringIndexForPosition(line, CGPointMake(x, 0));
        REQUIRE(idx == 3 || idx == 5);
    }

    double off1 = CTLineGetOffsetForStringIndex(line, 1, NULL);
    double off3 = CTLineGetOffsetForStringIndex(line, 3, NULL);
    double off5 = CTLineGetOffsetForStringIndex(line, 5, NULL);
    double sec = -1;
    double off2 = CTLineGetOffsetForStringIndex(line, 2, &sec);
    double off4 = CTLineGetOffsetForStringIndex(line, 4, NULL);
    REQUIRE(sec == 0);
    REQUIRE(dabs(off1 - e_x0) < 1e-6 && dabs(off3 - emoji_x0) < 1e-6);
    REQUIRE(off1 < off3 && off3 < off5);
    REQUIRE(dabs(off2 - off1) < 1e-6 && dabs(off4 - off3) < 1e-6);
    REQUIRE(dabs(CTLineGetOffsetForStringIndex(line, 6, NULL) - w) < 1e-6);

    CFRelease(line);
    CFRelease(as);
    CFRelease(attrs);
    CFRelease(s);
    CFRelease(font);
    CFRelease(latin);
    printf("CT_OK clusters\n");
    return 0;
}

static int test_breaks(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CTFontRef font = CTFontCreateWithName(latin, 13.0, NULL);
    REQUIRE(font != NULL);
    const UniChar *u = u"中文排版测试句子，用来验证自动换行和标点避头尾规则。Office Word breaking 测试英文字母与汉字混排效果，确保不会从标点符号开始新行。Another English sentence wraps across lines nicely.";
    CFIndex len = CFSTR_LEN(u"中文排版测试句子，用来验证自动换行和标点避头尾规则。Office Word breaking 测试英文字母与汉字混排效果，确保不会从标点符号开始新行。Another English sentence wraps across lines nicely.");
    CFStringRef str = cfstr_u16(u, len);
    CFDictionaryRef attrs = font_attrs(font);
    CFAttributedStringRef as = CFAttributedStringCreate(NULL, str, attrs);
    CTFramesetterRef fs = CTFramesetterCreateWithAttributedString(as);
    REQUIRE(fs != NULL && CFGetTypeID(fs) == CTFramesetterGetTypeID());

    CGRect rect = CGRectMake(0, 0, 150, 600);
    CGPathRef path = CGPathCreateWithRect(rect, NULL);
    REQUIRE(path != NULL);
    CFRange expected_full = CFRangeMake(0, len);
    CTFrameRef frame = CTFramesetterCreateFrame(fs, expected_full, path, NULL);
    REQUIRE(frame != NULL && CFGetTypeID(frame) == CTFrameGetTypeID());

    CFArrayRef lines = CTFrameGetLines(frame);
    REQUIRE(lines != NULL);
    CFIndex count = CFArrayGetCount(lines);
    REQUIRE(count >= 4);
    CFRange fr = CTFrameGetStringRange(frame);
    REQUIRE(fr.location == 0 && fr.length == len);
    CFRange vr = CTFrameGetVisibleStringRange(frame);
    REQUIRE(vr.location == 0 && vr.length == len);

    CGPoint *origins = (CGPoint *)calloc((size_t)count, sizeof(CGPoint));
    CGPoint *origins_extra = (CGPoint *)calloc((size_t)(count + 2), sizeof(CGPoint));
    REQUIRE(origins && origins_extra);
    CTFrameGetLineOrigins(frame, CFRangeMake(0, count + 1), origins_extra);
    for (CFIndex i = 0; i < count; ++i)
        REQUIRE(origins_extra[i].x == origins_extra[0].x);

    CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), origins);
    for (CFIndex i = 0; i < count; ++i)
        REQUIRE(origins[i].y == origins_extra[i].y);

    CGFloat max_asc = 0;
    for (CFIndex i = 0; i < count; ++i) {
        CGFloat a = 0;
        CTLineGetTypographicBounds((CTLineRef)CFArrayGetValueAtIndex(lines, i), &a, NULL, NULL);
        if (a > max_asc)
            max_asc = a;
    }
    double step = origins[0].y - origins[1].y;
    REQUIRE(step > max_asc);
    for (CFIndex i = 0; i + 1 < count; ++i) {
        double d = origins[i].y - origins[i + 1].y;
        REQUIRE(d > 0 && dabs(d - step) < 1e-6);
        REQUIRE(d >= max_asc);
    }

    CFIndex prev_end = 0;
    UniChar *rebuilt = (UniChar *)calloc((size_t)len, sizeof(UniChar));
    REQUIRE(rebuilt != NULL);
    CFIndex rebuilt_len = 0;
    for (CFIndex i = 0; i < count; ++i) {
        CTLineRef line = (CTLineRef)CFArrayGetValueAtIndex(lines, i);
        CFRange r = CTLineGetStringRange(line);
        REQUIRE(r.location == prev_end && r.length > 0);
        UniChar first = CFStringGetCharacterAtIndex(str, r.location);
        REQUIRE(first != 0xFF0C && first != 0x3002 && first != 0x3001);
        CFStringGetCharacters(str, r, rebuilt + rebuilt_len);
        rebuilt_len += r.length;
        prev_end = r.location + r.length;
        CGFloat lw = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
        CGRect lb = CTLineGetBoundsWithOptions(line, 0);
        REQUIRE(lw <= 150.0 + 1e-3);
        REQUIRE(dabs(lb.size.width - lw) < 1e-6);
        CGRect ib = CTLineGetImageBounds(line, NULL);
        REQUIRE(ib.size.width > 0);
    }
    REQUIRE(prev_end == len && rebuilt_len == len);
    REQUIRE(memcmp(rebuilt, u, (size_t)len * sizeof(UniChar)) == 0);

    // Subrange origin queries.
    CGPoint one = {0, 0};
    CTFrameGetLineOrigins(frame, CFRangeMake(1, 1), &one);
    REQUIRE(one.x == origins[1].x && one.y == origins[1].y);
    CGPoint *rest = (CGPoint *)calloc((size_t)count, sizeof(CGPoint));
    REQUIRE(rest != NULL);
    CTFrameGetLineOrigins(frame, CFRangeMake(1, 0), rest);
    REQUIRE(rest[count - 2].y == origins[count - 1].y);
    free(rest);
    free(rebuilt);
    free(origins);
    free(origins_extra);

    CFIndex path_refs = CFGetRetainCount(path);
    CGPathRef got_path = CTFrameGetPath(frame);
    REQUIRE(got_path != NULL && CFGetTypeID(got_path) == CGPathGetTypeID());
    REQUIRE(CFGetRetainCount(path) == path_refs);
    CGRect gb = CGPathGetBoundingBox(got_path);
    REQUIRE(gb.size.width == 150 && gb.size.height == 600);

    // Suggest frame size under width constraint.
    CFRange fit = {0, 0};
    CGSize suggested = CTFramesetterSuggestFrameSizeWithConstraints(
        fs, CFRangeMake(0, 0), NULL, CGSizeMake(150, 10000), &fit);
    REQUIRE(suggested.width > 0 && suggested.width <= 150.001);
    REQUIRE(suggested.height > 0 && fit.location == 0 && fit.length == len);

    // Invalid path/range edge cases.
    REQUIRE(CTFramesetterCreateFrame(fs, CFRangeMake(0, 0), NULL, NULL) == NULL);
    CGPathRef zero_w = CGPathCreateWithRect(CGRectMake(0, 0, 0, 100), NULL);
    REQUIRE(zero_w != NULL && CTFramesetterCreateFrame(fs, CFRangeMake(0, 0), zero_w, NULL) == NULL);
    CGPathRelease(zero_w);
    REQUIRE(CTFramesetterCreateFrame(fs, CFRangeMake(len + 5, 3), path, NULL) == NULL);
    REQUIRE(CTFramesetterCreateFrame((CTFramesetterRef)path, CFRangeMake(0, 0), path, NULL) == NULL);

    // Paragraph style: center alignment, value readback and copy.
    CTTextAlignment align = kCTTextAlignmentCenter;
    CTParagraphStyleSetting ps_set[1] = {{kCTParagraphStyleSpecifierAlignment, sizeof(align), &align}};
    CTParagraphStyleRef ps = CTParagraphStyleCreate(ps_set, 1);
    REQUIRE(ps != NULL && CFGetTypeID(ps) == CTParagraphStyleGetTypeID());
    CTTextAlignment got_align = kCTTextAlignmentLeft;
    REQUIRE(CTParagraphStyleGetValueForSpecifier(ps, kCTParagraphStyleSpecifierAlignment, sizeof(got_align), &got_align));
    REQUIRE(got_align == kCTTextAlignmentCenter);
    CTParagraphStyleRef ps_copy = CTParagraphStyleCreateCopy(ps);
    REQUIRE(ps_copy != NULL);
    got_align = kCTTextAlignmentLeft;
    REQUIRE(CTParagraphStyleGetValueForSpecifier(ps_copy, kCTParagraphStyleSpecifierAlignment, sizeof(got_align), &got_align) && got_align == kCTTextAlignmentCenter);

    const void *pk[2] = {kCTFontAttributeName, kCTParagraphStyleAttributeName};
    const void *pv[2] = {font, ps};
    CFDictionaryRef pattrs = CFDictionaryCreate(NULL, pk, pv, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef short_s = cfstr_u16(u"Center", 6);
    CFAttributedStringRef short_as = CFAttributedStringCreate(NULL, short_s, pattrs);
    CTFramesetterRef pfs = CTFramesetterCreateWithAttributedString(short_as);
    CGPathRef wide_path = CGPathCreateWithRect(CGRectMake(0, 0, 200, 100), NULL);
    CTFrameRef center_frame = CTFramesetterCreateFrame(pfs, CFRangeMake(0, 0), wide_path, NULL);
    REQUIRE(center_frame != NULL);
    CGPoint center_origin = {0, 0};
    CTFrameGetLineOrigins(center_frame, CFRangeMake(0, 1), &center_origin);
    REQUIRE(center_origin.x > 1.0);

    CFRelease(center_frame);
    CGPathRelease(wide_path);
    CFRelease(pfs);
    CFRelease(short_as);
    CFRelease(short_s);
    CFRelease(pattrs);
    CFRelease(ps_copy);
    CFRelease(ps);
    CFRelease(frame);
    CGPathRelease(path);
    CFRelease(fs);
    CFRelease(as);
    CFRelease(attrs);
    CFRelease(str);
    CFRelease(font);
    CFRelease(latin);
    printf("CT_OK breaks\n");
    return 0;
}

static int test_attrs(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CFStringRef font12_name = latin;
    CTFontRef f12 = CTFontCreateWithName(font12_name, 12.0, NULL);
    CTFontRef f24 = CTFontCreateWithName(font12_name, 24.0, NULL);
    REQUIRE(f12 && f24);
    CFStringRef sample = cfstr_u16(u"Hello World 123", CFSTR_LEN(u"Hello World 123"));
    CFDictionaryRef a12 = font_attrs(f12);
    CFStringRef sample24 = cfstr_u16(u"Hello World 123", CFSTR_LEN(u"Hello World 123"));
    (void)sample24;
    CFMutableDictionaryRef a24m = CFDictionaryCreateMutable(NULL, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(a24m, kCTFontAttributeName, f24);
    CFDictionaryRef a24 = a24m;
    CFAttributedStringRef as12 = CFAttributedStringCreate(NULL, sample, a12);
    CFAttributedStringRef as24 = CFAttributedStringCreate(NULL, sample, a24);
    CTLineRef l12 = CTLineCreateWithAttributedString(as12);
    CTLineRef l24 = CTLineCreateWithAttributedString(as24);
    double w12 = CTLineGetTypographicBounds(l12, NULL, NULL, NULL);
    double w24 = CTLineGetTypographicBounds(l24, NULL, NULL, NULL);
    REQUIRE(w12 > 0 && dabs(w24 - 2.0 * w12) / (2.0 * w12) <= 0.05);

    // Kerning attribute on identical glyph string "iiiiii".
    double kern_val = 5.0;
    CFNumberRef kern_num = CFNumberCreate(NULL, kCFNumberDoubleType, &kern_val);
    REQUIRE(kern_num != NULL);
    const void *kk[2] = {kCTFontAttributeName, kCTKernAttributeName};
    const void *vv[2] = {f12, kern_num};
    CFDictionaryRef ka = CFDictionaryCreate(NULL, kk, vv, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    REQUIRE(CFGetTypeID(kCTKernAttributeName) == CFStringGetTypeID());
    CFStringRef ks = cfstr_u16(u"iiiiii", 6);
    CFAttributedStringRef kas = CFAttributedStringCreate(NULL, ks, ka);
    CFAttributedStringRef bas = CFAttributedStringCreate(NULL, ks, a12);
    CTLineRef kl = CTLineCreateWithAttributedString(kas);
    CTLineRef bl = CTLineCreateWithAttributedString(bas);
    CFArrayRef kruns = CTLineGetGlyphRuns(kl);
    CFArrayRef bruns = CTLineGetGlyphRuns(bl);
    REQUIRE(CFArrayGetCount(kruns) == 1 && CFArrayGetCount(bruns) == 1);
    CTRunRef kr = (CTRunRef)CFArrayGetValueAtIndex(kruns, 0);
    CTRunRef br = (CTRunRef)CFArrayGetValueAtIndex(bruns, 0);
    REQUIRE(CTRunGetGlyphCount(kr) == 6 && CTRunGetGlyphCount(br) == 6);
    const CGPoint *kp = CTRunGetPositionsPtr(kr);
    const CGPoint *bp = CTRunGetPositionsPtr(br);
    REQUIRE(kp && bp);
    for (int i = 0; i < 5; ++i) {
        double kd = kp[i + 1].x - kp[i].x;
        double bd = bp[i + 1].x - bp[i].x;
        if (dabs((kd - bd) - 5.0) >= 0.01) {
            fprintf(stderr, "kern delta %d: %.6f (expected ~%.6f)\n", i, kd - bd, bd + 5.0);
            return 1;
        }
    }
    double kw = CTLineGetTypographicBounds(kl, NULL, NULL, NULL);
    double bw = CTLineGetTypographicBounds(bl, NULL, NULL, NULL);
    REQUIRE(dabs((kw - bw) - 30.0) < 0.1);

    // Mutable attributed string with multi-run font and kern attributes.
    CFMutableAttributedStringRef m = CFAttributedStringCreateMutable(NULL, 100);
    REQUIRE(m != NULL && CFGetTypeID(m) == CFAttributedStringGetTypeID());
    CFStringRef hello_world = cfstr_u16(u"HelloWorld", 10);
    CFAttributedStringReplaceString(m, CFRangeMake(0, 0), hello_world);
    REQUIRE(CFAttributedStringGetLength(m) == 10);
    CFAttributedStringSetAttribute(m, CFRangeMake(0, 5), kCTFontAttributeName, f12);
    CFAttributedStringSetAttribute(m, CFRangeMake(5, 5), kCTFontAttributeName, f24);
    double k3 = 3.0;
    CFNumberRef n3 = CFNumberCreate(NULL, kCFNumberDoubleType, &k3);
    CFAttributedStringAddAttribute(m, CFRangeMake(5, 5), kCTKernAttributeName, n3);

    CFRange eff = {0, 0};
    CFDictionaryRef m0 = CFAttributedStringGetAttributes(m, 0, &eff);
    REQUIRE(m0 != NULL && eff.location == 0 && eff.length == 5);
    REQUIRE(CFAttributedStringGetAttribute(m, 0, kCTFontAttributeName, NULL) == f12);
    REQUIRE(CFAttributedStringGetAttribute(m, 7, kCTFontAttributeName, &eff) == f24);
    REQUIRE(eff.location == 5 && eff.length == 5);
    CFTypeRef kv = CFAttributedStringGetAttribute(m, 6, kCTKernAttributeName, NULL);
    REQUIRE(kv != NULL && CFEqual(kv, n3));
    CFTypeRef missing_kv = CFAttributedStringGetAttribute(m, 0, kCTKernAttributeName, NULL);
    REQUIRE(missing_kv == NULL);

    CTLineRef ml = CTLineCreateWithAttributedString(m);
    REQUIRE(ml != NULL);
    CFArrayRef mruns = CTLineGetGlyphRuns(ml);
    CFIndex mr_count = CFArrayGetCount(mruns);
    REQUIRE(mr_count >= 2);
    bool saw12 = false, saw24 = false;
    for (CFIndex i = 0; i < mr_count; ++i) {
        CTRunRef r = (CTRunRef)CFArrayGetValueAtIndex(mruns, i);
        CTFontRef rf = run_font(r);
        REQUIRE(rf != NULL);
        CGFloat sz = CTFontGetSize(rf);
        CFRange rr = CTRunGetStringRange(r);
        if (rr.location == 0) {
            REQUIRE(sz == 12.0);
            saw12 = true;
        }
        if (rr.location < 6 && rr.location + rr.length >= 7) {
            REQUIRE(sz == 24.0);
            saw24 = true;
        }
    }
    REQUIRE(saw12 && saw24);

    // ReplaceString mutation and range inheritance.
    CFStringRef xy = cfstr_u16(u"XY", 2);
    CFAttributedStringReplaceString(m, CFRangeMake(2, 4), xy);
    REQUIRE(CFAttributedStringGetLength(m) == 8);
    REQUIRE(CFStringGetCharacterAtIndex(CFAttributedStringGetString(m), 2) == 'X');
    REQUIRE(CFStringGetCharacterAtIndex(CFAttributedStringGetString(m), 3) == 'Y');

    CFMutableAttributedStringRef mcopy = CFAttributedStringCreateMutableCopy(NULL, 0, m);
    REQUIRE(mcopy != NULL && CFAttributedStringGetLength(mcopy) == 8);
    CFAttributedStringReplaceString(mcopy, CFRangeMake(0, 8), xy);
    REQUIRE(CFAttributedStringGetLength(mcopy) == 2 && CFAttributedStringGetLength(m) == 8);

    CFAttributedStringRef icopy = CFAttributedStringCreateCopy(NULL, m);
    REQUIRE(icopy != NULL && CFAttributedStringGetLength(icopy) == 8);
    CFAttributedStringRef sub = CFAttributedStringCreateWithSubstring(NULL, m, CFRangeMake(0, 3));
    REQUIRE(sub != NULL && CFAttributedStringGetLength(sub) == 3);
    CFRange in_range = {0, 8}, longest = {0, 0};
    REQUIRE(CFAttributedStringGetAttributesAndLongestEffectiveRange(m, 0, in_range, &longest) != NULL);
    REQUIRE(longest.location == 0 && longest.length > 0 && longest.length <= 8);

    // maxLength bound is respected (mutation exceeding bound is a safe no-op).
    CFMutableAttributedStringRef bounded = CFAttributedStringCreateMutable(NULL, 5);
    CFAttributedStringReplaceString(bounded, CFRangeMake(0, 0), hello_world);
    REQUIRE(CFAttributedStringGetLength(bounded) == 0);
    CFRelease(bounded);

    CFRelease(icopy);
    CFRelease(sub);
    CFRelease(mcopy);
    CFRelease(ml);
    CFRelease(n3);
    CFRelease(hello_world);
    CFRelease(m);
    CFRelease(kl);
    CFRelease(bl);
    CFRelease(kas);
    CFRelease(bas);
    CFRelease(ka);
    CFRelease(kern_num);
    CFRelease(ks);
    CFRelease(l12);
    CFRelease(l24);
    CFRelease(as12);
    CFRelease(as24);
    CFRelease(a12);
    CFRelease(a24m);
    CFRelease(sample);
    CFRelease(sample24);
    CFRelease(f12);
    CFRelease(f24);
    CFRelease(latin);
    printf("CT_OK attrs\n");
    return 0;
}

// Shared two-line mixed CJK/Latin frame for bitmap and PDF rendering.
static CTFrameRef build_render_frame(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CTFontRef font = CTFontCreateWithName(latin, 15.0, NULL);
    if (!font) {
        CFRelease(latin);
        return NULL;
    }
    const UniChar *u = u"First 中文行 baseline check 第二行 mixed English";
    CFIndex len = CFSTR_LEN(u"First 中文行 baseline check 第二行 mixed English");
    CFStringRef str = cfstr_u16(u, len);
    CFDictionaryRef attrs = font_attrs(font);
    CFAttributedStringRef as = CFAttributedStringCreate(NULL, str, attrs);
    CTFramesetterRef fs = CTFramesetterCreateWithAttributedString(as);
    CGRect box = CGRectMake(0, 0, 250, 110);
    CGPathRef path = CGPathCreateWithRect(box, NULL);
    CTFrameRef frame = CTFramesetterCreateFrame(fs, CFRangeMake(0, 0), path, NULL);

    CGPathRelease(path);
    CFRelease(fs);
    CFRelease(as);
    CFRelease(attrs);
    CFRelease(str);
    CFRelease(font);
    CFRelease(latin);
    return frame;
}

static int test_bitmap(const char *latin_name)
{
    CTFrameRef frame = build_render_frame(latin_name);
    REQUIRE(frame != NULL);
    CFArrayRef lines = CTFrameGetLines(frame);
    CFIndex nlines = CFArrayGetCount(lines);
    fprintf(stderr, "bitmap frame lines=%ld range=%ld..%ld\n", (long)nlines,
            (long)CTFrameGetStringRange(frame).location, (long)CTFrameGetStringRange(frame).length);
    REQUIRE(nlines == 2);

    const size_t W = 250, H = 110, stride = W * 4;
    uint8_t *pixels = (uint8_t *)calloc(H, stride);
    REQUIRE(pixels != NULL);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGBitmapInfo info = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
    CGContextRef ctx = CGBitmapContextCreate(pixels, W, H, 8, stride, space, info);
    REQUIRE(ctx != NULL);
    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillRect(ctx, CGRectMake(0, 0, W, H));
    CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
    CTFrameDraw(frame, ctx);

    size_t nonwhite = 0;
    for (size_t y = 0; y < H; ++y) {
        for (size_t x = 0; x < W; ++x) {
            uint8_t g = pixels[y * stride + x * 4 + 1];
            if (g < 200)
                ++nonwhite;
        }
    }
    REQUIRE(nonwhite > 800);

    printf("GRAY %u %u\n", (unsigned)W, (unsigned)H);
    for (size_t y = 0; y < H; ++y)
        for (size_t x = 0; x < W; ++x)
            printf("%c", pixels[y * stride + x * 4 + 1]);
    fflush(stdout);

    CGContextRelease(ctx);
    CGColorSpaceRelease(space);
    free(pixels);
    CFRelease(frame);
    return 0;
}

static int test_pdf(const char *latin_name)
{
    CTFrameRef frame = build_render_frame(latin_name);
    REQUIRE(frame != NULL);
    REQUIRE(CFArrayGetCount(CTFrameGetLines(frame)) == 2);

    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data != NULL);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer != NULL);
    CGRect box = CGRectMake(0, 0, 250, 110);
    CGContextRef pdf = CGPDFContextCreate(consumer, &box, NULL);
    REQUIRE(pdf != NULL);
    CGPDFContextBeginPage(pdf, NULL);
    CGContextSetRGBFillColor(pdf, 1, 1, 1, 1);
    CGContextFillRect(pdf, box);
    CGContextSetRGBFillColor(pdf, 0, 0, 0, 1);
    CTFrameDraw(frame, pdf);
    CGPDFContextEndPage(pdf);
    CGPDFContextClose(pdf);

    CFIndex len = CFDataGetLength(data);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    REQUIRE(len > 100 && !memcmp(bytes, "%PDF-", 5));
    for (CFIndex i = 0; i < len; ++i)
        printf("%c", bytes[i]);
    fflush(stdout);

    CGContextRelease(pdf);
    CGDataConsumerRelease(consumer);
    CFRelease(data);
    CFRelease(frame);
    return 0;
}

static int test_repeat(const char *latin_name)
{
    CFStringRef latin = cfstr_utf8(latin_name);
    CTFontRef font = CTFontCreateWithName(latin, 15.0, NULL);
    REQUIRE(font != NULL);
    const UniChar u[] = {'A', 'V', ' ', 'e', 0x0301, ' ', 0xD83D, 0xDE00, ' ', 0x4E2D, 0x6587};
    CFStringRef s = cfstr_u16(u, 11);
    CFDictionaryRef attrs = font_attrs(font);
    CFAttributedStringRef as = CFAttributedStringCreate(NULL, s, attrs);
    CTLineRef a = CTLineCreateWithAttributedString(as);
    CTLineRef b = CTLineCreateWithAttributedString(as);
    REQUIRE(a && b);

    CFArrayRef ra = CTLineGetGlyphRuns(a);
    CFArrayRef rb = CTLineGetGlyphRuns(b);
    CFIndex nruns = CFArrayGetCount(ra);
    REQUIRE(nruns == CFArrayGetCount(rb) && nruns > 0);
    unsigned long long checksum = 0;
    for (CFIndex i = 0; i < nruns; ++i) {
        CTRunRef r1 = (CTRunRef)CFArrayGetValueAtIndex(ra, i);
        CTRunRef r2 = (CTRunRef)CFArrayGetValueAtIndex(rb, i);
        CFIndex ng = CTRunGetGlyphCount(r1);
        REQUIRE(ng == CTRunGetGlyphCount(r2));
        CGGlyph *g1 = (CGGlyph *)calloc((size_t)ng, sizeof(CGGlyph));
        CGGlyph *g2 = (CGGlyph *)calloc((size_t)ng, sizeof(CGGlyph));
        CGPoint *p1 = (CGPoint *)calloc((size_t)ng, sizeof(CGPoint));
        CGPoint *p2 = (CGPoint *)calloc((size_t)ng, sizeof(CGPoint));
        CGSize *ad1 = (CGSize *)calloc((size_t)ng, sizeof(CGSize));
        CGSize *ad2 = (CGSize *)calloc((size_t)ng, sizeof(CGSize));
        CFIndex *s1 = (CFIndex *)calloc((size_t)ng, sizeof(CFIndex));
        CFIndex *s2 = (CFIndex *)calloc((size_t)ng, sizeof(CFIndex));
        REQUIRE(g1 && g2 && p1 && p2 && ad1 && ad2 && s1 && s2);
        CTRunGetGlyphs(r1, CFRangeMake(0, 0), g1);
        CTRunGetGlyphs(r2, CFRangeMake(0, 0), g2);
        CTRunGetPositions(r1, CFRangeMake(0, 0), p1);
        CTRunGetPositions(r2, CFRangeMake(0, 0), p2);
        CTRunGetAdvances(r1, CFRangeMake(0, 0), ad1);
        CTRunGetAdvances(r2, CFRangeMake(0, 0), ad2);
        CTRunGetStringIndices(r1, CFRangeMake(0, 0), s1);
        CTRunGetStringIndices(r2, CFRangeMake(0, 0), s2);
        for (CFIndex j = 0; j < ng; ++j) {
            REQUIRE(g1[j] == g2[j] && s1[j] == s2[j]);
            REQUIRE(dabs(p1[j].x - p2[j].x) <= 1e-6 && dabs(p1[j].y - p2[j].y) <= 1e-6);
            REQUIRE(dabs(ad1[j].width - ad2[j].width) <= 1e-6);
            checksum = checksum * 1000003u + (unsigned long long)g1[j] * 7u + (unsigned long long)s1[j];
            checksum = checksum * 1000003u + (unsigned long long)(long long)(p1[j].x * 64.0);
        }
        free(g1); free(g2); free(p1); free(p2); free(ad1); free(ad2); free(s1); free(s2);
    }
    double wa = CTLineGetTypographicBounds(a, NULL, NULL, NULL);
    double wb = CTLineGetTypographicBounds(b, NULL, NULL, NULL);
    REQUIRE(dabs(wa - wb) <= 1e-9);
    printf("repeat glyphruns=%ld checksum=%llu width=%.9f\n", (long)nruns, checksum, wa);

    CFRelease(a);
    CFRelease(b);
    CFRelease(as);
    CFRelease(attrs);
    CFRelease(s);
    CFRelease(font);
    CFRelease(latin);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    const char *mode = argv[1];
    const char *latin = argv[2];
    if (!strcmp(mode, "font"))
        return test_font(latin);
    if (!strcmp(mode, "metrics"))
        return test_metrics(latin);
    if (!strcmp(mode, "fallback"))
        return test_fallback(latin);
    if (!strcmp(mode, "clusters"))
        return test_clusters(latin);
    if (!strcmp(mode, "breaks"))
        return test_breaks(latin);
    if (!strcmp(mode, "attrs"))
        return test_attrs(latin);
    if (!strcmp(mode, "bitmap"))
        return test_bitmap(latin);
    if (!strcmp(mode, "pdf"))
        return test_pdf(latin);
    if (!strcmp(mode, "repeat"))
        return test_repeat(latin);
    return 2;
}
