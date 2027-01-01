// Host ASan/LSan/UBSan stress harness for the D20 CoreText prototype.
// Exercises 1000 create/layout/draw/release iterations plus invalid-handle safety
// and multi-threaded shaping/drawing on shared font handles.
#include "coretext_min.h"
#include <cairo.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fontconfig/fontconfig.h>
#include <pthread.h>
#include <string>
#include <thread>
#include <vector>

#define CHECK(expr) do { \
    if (!(expr)) { std::fprintf(stderr, "HOST CHECK failed line %d: %s\n", __LINE__, #expr); std::abort(); } \
} while (0)

static CFStringRef make_str(const char *s) {
    return CFStringCreateWithCString(nullptr, s, kCFStringEncodingUTF8);
}

static CFStringRef resolve_latin_family(void) {
    FcPattern *pat = FcPatternCreate();
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8 *>("Liberation Sans"));
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult r = FcResultNoMatch;
    FcPattern *m = FcFontMatch(nullptr, pat, &r);
    FcPatternDestroy(pat);
    FcChar8 *fam = nullptr;
    CFStringRef out = make_str("DejaVu Sans");
    if (m && FcPatternGetString(m, FC_FAMILY, 0, &fam) == FcResultMatch && fam) {
        CFRelease(out);
        out = CFStringCreateWithCString(nullptr, reinterpret_cast<const char *>(fam), kCFStringEncodingUTF8);
    }
    if (m)
        FcPatternDestroy(m);
    return out;
}

static CFDictionaryRef make_font_attrs(CTFontRef font) {
    const void *k[1] = {kCTFontAttributeName};
    const void *v[1] = {font};
    return CFDictionaryCreate(nullptr, k, v, 1, &kCFTypeDictionaryKeyCallBacks,
                              &kCFTypeDictionaryValueCallBacks);
}

static CTFontRef g_shared_font = nullptr;

static void *thread_worker(void *arg) {
    long id = static_cast<long>(reinterpret_cast<intptr_t>(arg));
    for (int i = 0; i < 50; ++i) {
        const char16_t u[] = u"Shared 共享线程 AV kerning";
        CFStringRef str = CFStringCreateWithCharacters(nullptr, reinterpret_cast<const UniChar *>(u), static_cast<CFIndex>(sizeof(u) / sizeof(u[0]) - 1));
        CFDictionaryRef attrs = make_font_attrs(g_shared_font);
        CFAttributedStringRef as = CFAttributedStringCreate(nullptr, str, attrs);
        CTLineRef line = CTLineCreateWithAttributedString(as);
        CHECK(line != nullptr);
        double w = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
        CHECK(w > 10 && w < 1000);
        for (double x = 0; x < w; x += 3.0)
            (void)CTLineGetStringIndexForPosition(line, CGPointMake(x, 0));
        size_t W = 160, H = 40, stride = W * 4;
        std::vector<uint8_t> px(H * stride, 255);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(px.data(), W, H, 8, stride, space,
                                                 kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
        CHECK(ctx != nullptr);
        CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
        CTLineDraw(line, ctx);
        CGContextRelease(ctx);
        CGColorSpaceRelease(space);
        CFRelease(line);
        CFRelease(as);
        CFRelease(attrs);
        CFRelease(str);
    }
    return reinterpret_cast<void *>(id + 1);
}

int main(void) {
    CFStringRef latin = resolve_latin_family();
    CTFontRef shared = CTFontCreateWithName(latin, 14.0, nullptr);
    CHECK(shared != nullptr);
    g_shared_font = shared;

    // Spawn 4 host threads doing 200 layouts/draws total concurrently on one CTFont face.
    std::vector<std::thread> threads;
    for (long t = 0; t < 4; ++t) {
        threads.emplace_back([t]() {
            thread_worker(reinterpret_cast<void *>(t));
        });
    }
    for (auto &t : threads)
        t.join();
    CHECK(CFGetRetainCount(shared) == 1);

    for (int it = 0; it < 1000; ++it) {
        CTFontRef f1 = CTFontCreateWithName(latin, 12.0 + (it % 5), nullptr);
        CHECK(f1 != nullptr && CFGetRetainCount(f1) == 1);
        CTFontRef f2 = CTFontCreateWithName(latin, 22.0, nullptr);
        CHECK(f2 != nullptr);
        CFStringRef fam1 = CTFontCopyFamilyName(f1);
        CHECK(fam1 != nullptr && CFGetTypeID(fam1) == CFStringGetTypeID());
        CFRelease(fam1);

        CFMutableAttributedStringRef m = CFAttributedStringCreateMutable(nullptr, 0);
        CHECK(m != nullptr);
        const char16_t mixed_units[] = u"Mixed 中文文本段落，测试标点。 English word 123 e\u0301";
        CFStringRef txt = CFStringCreateWithCharacters(
            nullptr, reinterpret_cast<const UniChar *>(mixed_units), static_cast<CFIndex>(sizeof(mixed_units) / sizeof(mixed_units[0]) - 1));
        CFAttributedStringReplaceString(m, CFRangeMake(0, 0), txt);
        CFAttributedStringSetAttribute(m, CFRangeMake(0, 6), kCTFontAttributeName, f1);
        CFAttributedStringSetAttribute(m, CFRangeMake(6, 5), kCTFontAttributeName, f2);
        double kern = 2.5;
        CFNumberRef kn = CFNumberCreate(nullptr, kCFNumberDoubleType, &kern);
        CFAttributedStringSetAttribute(m, CFRangeMake(11, 5), kCTKernAttributeName, kn);

        CTTextAlignment al = (it % 3 == 0) ? kCTTextAlignmentCenter : kCTTextAlignmentLeft;
        CTParagraphStyleSetting ps_set = {kCTParagraphStyleSpecifierAlignment, sizeof(al), &al};
        CTParagraphStyleRef ps = CTParagraphStyleCreate(&ps_set, 1);
        CFAttributedStringSetAttribute(m, CFRangeMake(0, CFAttributedStringGetLength(m)),
                                       kCTParagraphStyleAttributeName, ps);

        CTLineRef line = CTLineCreateWithAttributedString(m);
        CHECK(line != nullptr);
        CFArrayRef runs = CTLineGetGlyphRuns(line);
        CHECK(CFArrayGetCount(runs) >= 1);
        (void)CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);

        CTFramesetterRef fs = CTFramesetterCreateWithAttributedString(m);
        CGRect rbox = CGRectMake(0, 0, 110.0 + (it % 50), 260);
        CGPathRef path = CGPathCreateWithRect(rbox, nullptr);
        CTFrameRef frame = CTFramesetterCreateFrame(fs, CFRangeMake(0, 0), path, nullptr);
        CHECK(frame != nullptr);
        CFArrayRef flines = CTFrameGetLines(frame);
        CFIndex lc = CFArrayGetCount(flines);
        std::vector<CGPoint> origins(static_cast<size_t>(lc > 0 ? lc : 1));
        CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), origins.data());

        // Draw CTLine to a bitmap context.
        size_t W = 200, H = 200, stride = W * 4;
        std::vector<uint8_t> pixels(H * stride, 0);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef bctx = CGBitmapContextCreate(pixels.data(), W, H, 8, stride, space,
                                                  kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
        CHECK(bctx != nullptr);
        CGContextSetRGBFillColor(bctx, 1, 1, 1, 1);
        CGContextFillRect(bctx, rbox);
        CGContextSetRGBFillColor(bctx, 0, 0, 0, 1);
        CTLineDraw(line, bctx);
        if (it % 2 == 0)
            CTFrameDraw(frame, bctx);
        CGContextRelease(bctx);
        CGColorSpaceRelease(space);

        // Periodically produce and close a vector PDF page to stress cairo-ft PDF font paths.
        if (it % 20 == 0) {
            CFMutableDataRef pdf_data = CFDataCreateMutable(nullptr, 0);
            CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(pdf_data);
            CGRect pbox = CGRectMake(0, 0, 220, 260);
            CGContextRef pctx = CGPDFContextCreate(consumer, &pbox, nullptr);
            CHECK(pctx != nullptr);
            CGPDFContextBeginPage(pctx, nullptr);
            CTFrameDraw(frame, pctx);
            CGPDFContextEndPage(pctx);
            CGPDFContextClose(pctx);
            CHECK(CFDataGetLength(pdf_data) > 100);
            CGContextRelease(pctx);
            CGDataConsumerRelease(consumer);
            CFRelease(pdf_data);
        }

        CFRelease(path);
        CFRelease(fs);
        CFRelease(frame);
        CFRelease(line);
        CFRelease(ps);
        CFRelease(kn);
        CFRelease(m);
        CFRelease(txt);
        CFRelease(f1);
        CFRelease(f2);
    }

    // Bogus/unrecognized handles must be rejected without dereferencing memory.
    CHECK(CTFontGetSize(reinterpret_cast<CTFontRef>(0x12345)) == 0);
    CHECK(CTLineGetGlyphCount(reinterpret_cast<CTLineRef>(0x12345)) == 0);
    CHECK(CTRunGetGlyphCount(reinterpret_cast<CTRunRef>(0x12345)) == 0);
    CFRange r = CTFrameGetStringRange(reinterpret_cast<CTFrameRef>(0x12345));
    CHECK(r.location == 0 && r.length == 0);

    CFRelease(shared);
    CFRelease(latin);
    std::printf("HOST_STRESS_OK iterations=1000 threads=4\n");
    return 0;
}
