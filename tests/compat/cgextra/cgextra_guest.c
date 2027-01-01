// Mach-O guest exercising D19 CoreGraphics supplements through real exports.
// Only public CoreFoundation/CoreGraphics types and guest declarations of the
// symbols supplied by CoreGraphicsExtra.tbd are used.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t CGBlendMode;
enum {
    kCGBlendModeNormal = 0,
    kCGBlendModeMultiply = 1,
    kCGBlendModeScreen = 2,
    kCGBlendModeOverlay = 3,
    kCGBlendModeDarken = 4,
    kCGBlendModeLighten = 5,
    kCGBlendModeColorDodge = 6,
    kCGBlendModeColorBurn = 7,
    kCGBlendModeSoftLight = 8,
    kCGBlendModeHardLight = 9,
    kCGBlendModeDifference = 10,
    kCGBlendModeExclusion = 11,
    kCGBlendModeHue = 12,
    kCGBlendModeSaturation = 13,
    kCGBlendModeColor = 14,
    kCGBlendModeLuminosity = 15,
    kCGBlendModeClear = 16,
    kCGBlendModeCopy = 17,
    kCGBlendModeSourceIn = 18,
    kCGBlendModeSourceOut = 19,
    kCGBlendModeSourceAtop = 20,
    kCGBlendModeDestinationOver = 21,
    kCGBlendModeDestinationIn = 22,
    kCGBlendModeDestinationOut = 23,
    kCGBlendModeDestinationAtop = 24,
    kCGBlendModeXOR = 25,
    kCGBlendModePlusDarker = 26,
    kCGBlendModePlusLighter = 27,
};
typedef struct CG_LAYER *CGLayerRef;

CGImageRef CGImageCreateWithJPEGDataProvider(CGDataProviderRef, const CGFloat *, bool, CGColorRenderingIntent);
CGImageRef CGImageMaskCreate(size_t, size_t, size_t, size_t, size_t, CGDataProviderRef, const CGFloat[], bool);
CGImageRef CGImageCreateWithMask(CGImageRef, CGImageRef);
CGImageRef CGImageCreateWithMaskingColors(CGImageRef, const CGFloat[]);
CGLayerRef CGLayerCreateWithContext(CGContextRef, CGSize, CFDictionaryRef);
CGContextRef CGLayerGetContext(CGLayerRef);
void CGLayerRelease(CGLayerRef);
void CGContextDrawLayerAtPoint(CGContextRef, CGPoint, CGLayerRef);
void CGContextDrawLayerInRect(CGContextRef, CGRect, CGLayerRef);
void CGContextSetBlendMode(CGContextRef, CGBlendMode);
void CGContextReplacePathWithStrokedPath(CGContextRef);
void CGContextBeginTransparencyLayer(CGContextRef, CFDictionaryRef);
void CGContextBeginTransparencyLayerWithRect(CGContextRef, CGRect, CFDictionaryRef);
void CGContextEndTransparencyLayer(CGContextRef);
CGContextRef CGPDFContextCreateWithURL(CFURLRef, const CGRect *, CFDictionaryRef);

static const CGBitmapInfo rgba_premult = kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedLast;
static const CGBitmapInfo rgba_straight = kCGBitmapByteOrder32Big | kCGImageAlphaLast;

static int failures_in_test;

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "  CHECK failed at line %d: %s\n", __LINE__, #expr); \
        ++failures_in_test; \
        if (failures_in_test >= 12) return 0; \
    } \
} while (0)

static size_t slen(const char *s)
{
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

static int abs_i(int v)
{
    return v < 0 ? -v : v;
}

static uint8_t *px(uint8_t *buf, int w, int h, int x, int y_cg)
{
    int row = h - 1 - y_cg;
    return buf + ((size_t)row * w + x) * 4;
}

static int near_u8(int actual, int expected, int tol)
{
    return abs_i(actual - expected) <= tol;
}

static int near_px(const uint8_t *p, int r, int g, int b, int a, int tol)
{
    return near_u8(p[0], r, tol) && near_u8(p[1], g, tol) &&
           near_u8(p[2], b, tol) && near_u8(p[3], a, tol);
}

// Emit actual + expected framebuffers in a parseable format so the host script
// can persist PPMs and a PNG difference heatmap on failures (and AA checks).
static void dump_ppm_block(const char *tag, const char *name, const uint8_t *rgba, int w, int h)
{
    printf("PPM_DUMP_BEGIN %s %s %d %d\n", tag, name, w, h);
    printf("P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; (int)i < w * h; ++i) {
        printf("%c%c%c", (int)rgba[i * 4], (int)rgba[i * 4 + 1], (int)rgba[i * 4 + 2]);
    }
    printf("\nPPM_DUMP_END\n");
}

static void dump_pair(const char *name, const uint8_t *actual, const uint8_t *expected, int w, int h)
{
    dump_ppm_block("ACTUAL", name, actual, w, h);
    dump_ppm_block("EXPECTED", name, expected, w, h);
}

static CGImageRef load_jpeg(const char *path, bool interp, CGColorRenderingIntent intent)
{
    CGDataProviderRef prov = CGDataProviderCreateWithFilename(path);
    if (!prov)
        return NULL;
    CGImageRef image = CGImageCreateWithJPEGDataProvider(prov, NULL, interp, intent);
    CGDataProviderRelease(prov);
    return image;
}

static int max_rgb_err(const uint8_t *p, int r, int g, int b)
{
    int er = abs_i(p[0] - r), eg = abs_i(p[1] - g), eb = abs_i(p[2] - b);
    int m = er > eg ? er : eg;
    return m > eb ? m : eb;
}

static int test_jpeg_decode(const char *blocks, const char *gray, const char *cmyk)
{
    static const int quad[4][3] = {
        {220, 30, 40}, {20, 200, 60}, {30, 50, 220}, {230, 210, 20}
    };
    CGImageRef img = load_jpeg(blocks, true, kCGRenderingIntentPerceptual);
    CHECK(img != NULL);
    if (!img)
        return 0;
    CHECK(CGImageGetWidth(img) == 64 && CGImageGetHeight(img) == 64);
    CHECK(CGImageGetBitsPerPixel(img) == 32 && CGImageGetBitsPerComponent(img) == 8);
    CHECK(CGImageGetBitmapInfo(img) == (kCGBitmapByteOrder32Big | kCGImageAlphaNoneSkipLast));
    CHECK(CGImageGetShouldInterpolate(img) && !CGImageIsMask(img));
    CHECK(CGImageGetRenderingIntent(img) == kCGRenderingIntentPerceptual);
    CHECK(CGColorSpaceGetModel(CGImageGetColorSpace(img)) == kCGColorSpaceModelRGB);

    // Inspect decoded image bytes directly via its provider (row 0 = top).
    CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(img));
    CHECK(data != NULL);
    const uint8_t *bytes = CFDataGetBytePtr(data);
    CHECK(CFDataGetLength(data) == 64 * 64 * 4);
    int max_direct = 0;
    const int spots[4][2] = {{8, 16}, {56, 16}, {8, 48}, {56, 48}};
    for (int i = 0; i < 4; ++i) {
        const uint8_t *p = bytes + (spots[i][1] * 64 + spots[i][0]) * 4;
        int err = max_rgb_err(p, quad[i][0], quad[i][1], quad[i][2]);
        if (err > max_direct)
            max_direct = err;
        CHECK(p[3] == 255 && err <= 3);
    }
    printf("  jpeg blocks direct max channel err=%d (tol<=3)\n", max_direct);

    // Draw decoded JPEG at a non-zero destination origin to verify orientation
    // and exact placement without any coordinate offset.
    uint8_t buf[96 * 96 * 4];
    memset(buf, 0, sizeof(buf));
    CGContextRef c = CGBitmapContextCreate(buf, 96, 96, 8, 96 * 4, CGImageGetColorSpace(img), rgba_premult);
    CHECK(c != NULL);
    CGContextSetRGBFillColor(c, 0, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 96, 96));
    CGContextDrawImage(c, CGRectMake(16, 16, 64, 64), img);
    // Image row 0 is drawn at the top of the destination rect (user y=80).
    // Top-left quadrant maps to memory rows 16..47, cols 16..47.
    const uint8_t *tl = px(buf, 96, 96, 32, 96 - 1 - 32); // row_top 32, col 32
    const uint8_t *tr = px(buf, 96, 96, 64, 96 - 1 - 32);
    const uint8_t *bl = px(buf, 96, 96, 32, 96 - 1 - 64);
    const uint8_t *br = px(buf, 96, 96, 64, 96 - 1 - 64);
    int e0 = max_rgb_err(tl, 220, 30, 40);
    int e1 = max_rgb_err(tr, 20, 200, 60);
    int e2 = max_rgb_err(bl, 30, 50, 220);
    int e3 = max_rgb_err(br, 230, 210, 20);
    int draw_max = e0 > e1 ? e0 : e1;
    if (e2 > draw_max) draw_max = e2;
    if (e3 > draw_max) draw_max = e3;
    CHECK(e0 <= 3 && e1 <= 3 && e2 <= 3 && e3 <= 3);
    CHECK(near_px(px(buf, 96, 96, 8, 88), 0, 0, 0, 255, 0));
    printf("  jpeg draw offset draw_max channel err=%d (tol<=3)\n", draw_max);
    CFRelease(data);
    CGImageRef snapshot = CGBitmapContextCreateImage(c);
    CHECK(snapshot && CGImageGetWidth(snapshot) == 96);
    if (snapshot)
        CGImageRelease(snapshot);
    CGContextRelease(c);
    CGImageRelease(img);

    CGImageRef g = load_jpeg(gray, false, kCGRenderingIntentDefault);
    CHECK(g != NULL);
    if (g) {
        uint8_t gbuf[32 * 32 * 4];
        memset(gbuf, 0, sizeof(gbuf));
        CGContextRef gc = CGBitmapContextCreate(gbuf, 32, 32, 8, 128,
                                                CGImageGetColorSpace(g), rgba_premult);
        CGContextDrawImage(gc, CGRectMake(0, 0, 32, 32), g);
        const uint8_t *dark = px(gbuf, 32, 32, 8, 23); // row_top 8
        const uint8_t *light = px(gbuf, 32, 32, 24, 23);
        CHECK(dark[0] == dark[1] && dark[1] == dark[2]);
        CHECK(light[0] == light[1] && light[1] == light[2]);
        CHECK(near_px(dark, 40, 40, 40, 255, 3) && near_px(light, 200, 200, 200, 255, 3));
        printf("  gray jpeg dark=(%d,%d,%d) light=(%d,%d,%d)\n",
               dark[0], dark[1], dark[2], light[0], light[1], light[2]);
        CGContextRelease(gc);
        CGImageRelease(g);
    }

    CGImageRef cm = load_jpeg(cmyk, false, kCGRenderingIntentDefault);
    CHECK(cm != NULL);
    if (cm) {
        uint8_t cbuf[32 * 32 * 4];
        memset(cbuf, 0, sizeof(cbuf));
        CGContextRef cc = CGBitmapContextCreate(cbuf, 32, 32, 8, 128,
                                                CGImageGetColorSpace(cm), rgba_premult);
        CGContextDrawImage(cc, CGRectMake(0, 0, 32, 32), cm);
        const uint8_t *left = px(cbuf, 32, 32, 8, 23);
        const uint8_t *right = px(cbuf, 32, 32, 24, 23);
        int lerr = max_rgb_err(left, 0, 255, 0), rerr = max_rgb_err(right, 255, 0, 0);
        CHECK(lerr <= 6 && rerr <= 6);
        printf("  cmyk jpeg left=(%d,%d,%d) err=%d right=(%d,%d,%d) err=%d\n",
               left[0], left[1], left[2], lerr, right[0], right[1], right[2], rerr);
        CGContextRelease(cc);
        CGImageRelease(cm);
    }
    return failures_in_test == 0;
}

static int test_jpeg_negative(const char *small, const char *garbage, const char *empty, const char *png)
{
    CHECK(!load_jpeg(garbage, false, kCGRenderingIntentDefault));
    CHECK(!load_jpeg(empty, false, kCGRenderingIntentDefault));
    CHECK(!load_jpeg(png, false, kCGRenderingIntentDefault));

    CGDataProviderRef prov = CGDataProviderCreateWithFilename(small);
    CHECK(prov != NULL);
    if (!prov)
        return 0;
    CGFloat decode[4] = {0, 1, 0, 1};
    CHECK(!CGImageCreateWithJPEGDataProvider(prov, decode, false, kCGRenderingIntentDefault));
    CHECK(!CGImageCreateWithJPEGDataProvider(prov, NULL, false, (CGColorRenderingIntent)-1));
    CHECK(!CGImageCreateWithJPEGDataProvider(prov, NULL, false, (CGColorRenderingIntent)5));
    CGDataProviderRelease(prov);

    // Non-provider handle must fail cleanly without dereferencing it.
    CFDataRef notprov = CFDataCreate(NULL, (const UInt8 *)"01234567", 8);
    CHECK(CGImageCreateWithJPEGDataProvider((CGDataProviderRef)notprov, NULL, false, 0) == NULL);
    CHECK(CGImageCreateWithJPEGDataProvider(NULL, NULL, false, 0) == NULL);
    if (notprov)
        CFRelease(notprov);

    // Exhaustively try every truncated byte prefix of a real JPEG.
    CGDataProviderRef file = CGDataProviderCreateWithFilename(small);
    CFDataRef full = file ? CGDataProviderCopyData(file) : NULL;
    if (file)
        CGDataProviderRelease(file);
    CHECK(full != NULL);
    if (!full)
        return 0;
    CFIndex len = CFDataGetLength(full);
    const UInt8 *bytes = CFDataGetBytePtr(full);
    CHECK(len > 100 && len < 20000);
    int accepted_truncated = 0, tested = 0;
    for (CFIndex n = 0; n < len; ++n) {
        CGDataProviderRef p = CGDataProviderCreateWithData(NULL, bytes, (size_t)n, NULL);
        if (!p)
            continue;
        ++tested;
        CGImageRef img = CGImageCreateWithJPEGDataProvider(p, NULL, false, kCGRenderingIntentDefault);
        if (img) {
            ++accepted_truncated;
            CGImageRelease(img);
        }
        CGDataProviderRelease(p);
    }
    printf("  jpeg exhaustive prefixes tested=%d accepted_truncated=%d\n", tested, accepted_truncated);
    CHECK(accepted_truncated == 0 && tested == (int)len);
    CFRelease(full);

    // Valid decode and subsequent drawing must still work after all failures.
    CGImageRef ok = load_jpeg(small, false, kCGRenderingIntentDefault);
    CHECK(ok != NULL);
    if (ok) {
        uint8_t b[16 * 16 * 4];
        memset(b, 0, sizeof(b));
        CGContextRef c = CGBitmapContextCreate(b, 16, 16, 8, 64,
                                               CGImageGetColorSpace(ok), rgba_premult);
        CGContextDrawImage(c, CGRectMake(0, 0, 16, 16), ok);
        CHECK(b[3] == 255 && px(b, 16, 16, 15, 15)[3] == 255);
        CGContextRelease(c);
        CGImageRelease(ok);
    }
    return failures_in_test == 0;
}

static CGImageRef make_source_with_space(CGBitmapInfo info)
{
    static const uint8_t pixels[32] = {
        200, 100, 50, 255,  128, 64, 32, 128,  255, 255, 255, 255,  40, 80, 120, 200,
        10, 20, 30, 255,  60, 30, 15, 60,  0, 0, 0, 255,  100, 100, 100, 128
    };
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CFDataRef data = CFDataCreate(NULL, pixels, 32);
    CGDataProviderRef prov = data ? CGDataProviderCreateWithCFData(data) : NULL;
    if (data)
        CFRelease(data);
    CGImageRef img = (space && prov) ? CGImageCreate(4, 2, 8, 32, 16, space, info, prov, NULL, true, 0) : NULL;
    if (prov) CGDataProviderRelease(prov);
    if (space) CGColorSpaceRelease(space);
    return img;
}

static int test_mask_apply(void)
{
    static const uint8_t mbytes[12] = {0, 128, 255, 64, 0xEE, 0xEE, 255, 255, 0, 128, 0xEE, 0xEE};
    CGDataProviderRef mp = CGDataProviderCreateWithData(NULL, mbytes, sizeof(mbytes), NULL);
    CGImageRef mask = CGImageMaskCreate(4, 2, 8, 8, 6, mp, NULL, false);
    CGDataProviderRelease(mp);
    CHECK(mask != NULL);
    CHECK(mask && CGImageIsMask(mask) && CGImageGetWidth(mask) == 4 && CGImageGetHeight(mask) == 2);
    CHECK(mask && !CGImageGetShouldInterpolate(mask));

    CGImageRef src_p = make_source_with_space(rgba_premult);
    CGImageRef src_s = make_source_with_space(rgba_straight);
    CHECK(src_p && src_s);

    // Compute expected independently from straight-alpha model.
    static const uint8_t src_bytes[32] = {
        200, 100, 50, 255,  128, 64, 32, 128,  255, 255, 255, 255,  40, 80, 120, 200,
        10, 20, 30, 255,  60, 30, 15, 60,  0, 0, 0, 255,  100, 100, 100, 128
    };
    static const uint8_t mvals[8] = {0, 128, 255, 64, 255, 255, 0, 128};

    CGImageRef out_p = src_p ? CGImageCreateWithMask(src_p, mask) : NULL;
    CGImageRef out_s = src_s ? CGImageCreateWithMask(src_s, mask) : NULL;
    CHECK(out_p && out_s && !CGImageIsMask(out_p));
    if (out_p) {
        CFDataRef d = CGDataProviderCopyData(CGImageGetDataProvider(out_p));
        const uint8_t *got = CFDataGetBytePtr(d);
        int mismatches = 0;
        uint8_t exp_all[32];
        for (int i = 0; i < 8; ++i) {
            unsigned a = src_bytes[i * 4 + 3], m = mvals[i];
            unsigned ao = (a * m + 127) / 255;
            for (int c = 0; c < 3; ++c)
                exp_all[i * 4 + c] = (uint8_t)((src_bytes[i * 4 + c] * m + 127) / 255);
            exp_all[i * 4 + 3] = (uint8_t)ao;
            if (memcmp(got + i * 4, exp_all + i * 4, 4))
                ++mismatches;
        }
        CHECK(mismatches == 0 && CFDataGetLength(d) == 32);
        printf("  mask premult apply mismatches=%d/8\n", mismatches);
        if (mismatches)
            dump_pair("mask_premult", got, exp_all, 4, 2);
        CFRelease(d);
    }
    if (out_s) {
        // Straight input [r,g,b,a] -> expected premultiplied output with alpha*a mask.
        // Convert our premultiplied test source into straight equivalents is not
        // exact for all entries, so verify using straight bytes directly.
        static const uint8_t sraw[32] = {
            200, 100, 50, 255,  200, 100, 50, 128,  255, 255, 255, 255,  51, 102, 153, 200,
            10, 20, 30, 255,  255, 128, 64, 60,  0, 0, 0, 255,  200, 200, 200, 128
        };
        // Build a dedicated straight source matching sraw for exact comparison.
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef sp = CGDataProviderCreateWithData(NULL, sraw, 32, NULL);
        CGImageRef sim = CGImageCreate(4, 2, 8, 32, 16, space, rgba_straight, sp, NULL, true, 0);
        CGImageRef so = sim ? CGImageCreateWithMask(sim, mask) : NULL;
        CHECK(so != NULL);
        if (so) {
            CFDataRef d = CGDataProviderCopyData(CGImageGetDataProvider(so));
            const uint8_t *got = CFDataGetBytePtr(d);
            int mismatches = 0;
            for (int i = 0; i < 8; ++i) {
                unsigned a = sraw[i * 4 + 3], m = mvals[i];
                unsigned ao = (a * m + 127) / 255;
                uint8_t exp[4];
                for (int c = 0; c < 3; ++c)
                    exp[c] = (uint8_t)((sraw[i * 4 + c] * ao + 127) / 255);
                exp[3] = (uint8_t)ao;
                if (memcmp(got + i * 4, exp, 4))
                    ++mismatches;
            }
            CHECK(mismatches == 0);
            CFRelease(d);
        }
        if (so) CGImageRelease(so);
        if (sim) CGImageRelease(sim);
        if (sp) CGDataProviderRelease(sp);
        if (space) CGColorSpaceRelease(space);
    }

    // Masked output must composite properly through public drawing.
    if (out_p) {
        uint8_t canvas[4 * 2 * 4];
        memset(canvas, 0, sizeof(canvas));
        CGContextRef c = CGBitmapContextCreate(canvas, 4, 2, 8, 16,
                                               CGImageGetColorSpace(out_p), rgba_premult);
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, 4, 2));
        CGContextDrawImage(c, CGRectMake(0, 0, 4, 2), out_p);
        // Pixel x=0 has mask m=0 -> fully masked out -> white stays white.
        CHECK(near_px(canvas + 0, 255, 255, 255, 255, 1));
        // Pixel x=2 has mask m=255 -> unchanged (255,255,255).
        CHECK(near_px(canvas + 8, 255, 255, 255, 255, 1));
        CGContextRelease(c);
    }

    if (out_p) CGImageRelease(out_p);
    if (out_s) CGImageRelease(out_s);
    if (src_p) CGImageRelease(src_p);
    if (src_s) CGImageRelease(src_s);
    if (mask) CGImageRelease(mask);
    return failures_in_test == 0;
}

static int test_mask_negative(void)
{
    uint8_t data[64];
    memset(data, 128, sizeof(data));
    CGDataProviderRef prov = CGDataProviderCreateWithData(NULL, data, sizeof(data), NULL);
    CHECK(prov != NULL);
    CHECK(!CGImageMaskCreate(8, 8, 4, 8, 8, prov, NULL, false)); // bpc != 8
    CHECK(!CGImageMaskCreate(8, 8, 16, 8, 8, prov, NULL, false));
    CHECK(!CGImageMaskCreate(8, 8, 8, 16, 8, prov, NULL, false)); // bpp != 8
    CHECK(!CGImageMaskCreate(8, 8, 8, 32, 8, prov, NULL, false));
    CHECK(!CGImageMaskCreate(8, 8, 8, 8, 7, prov, NULL, false)); // bpr < width
    CHECK(!CGImageMaskCreate(8, 8, 8, 8, 0, prov, NULL, false));
    CHECK(!CGImageMaskCreate(0, 8, 8, 8, 8, prov, NULL, false));
    CHECK(!CGImageMaskCreate(8, 0, 8, 8, 8, prov, NULL, false));
    CHECK(!CGImageMaskCreate(8, 8, 8, 8, 8, NULL, NULL, false));
    CGFloat dec[2] = {0, 1};
    CHECK(!CGImageMaskCreate(8, 8, 8, 8, 8, prov, dec, false));

    // Provider shorter than required rows (only 3 bytes for 4x2 bpr=4).
    uint8_t tiny[3] = {1, 2, 3};
    CGDataProviderRef shortp = CGDataProviderCreateWithData(NULL, tiny, 3, NULL);
    CHECK(!CGImageMaskCreate(4, 2, 8, 8, 4, shortp, NULL, false));
    if (shortp) CGDataProviderRelease(shortp);

    uint8_t m4[16];
    memset(m4, 255, sizeof(m4));
    CGDataProviderRef m4p = CGDataProviderCreateWithData(NULL, m4, 16, NULL);
    CGImageRef m8x8 = CGImageMaskCreate(8, 8, 8, 8, 8, prov, NULL, false);
    CGImageRef m2x2 = CGImageMaskCreate(2, 2, 8, 8, 2, m4p, NULL, false);
    CGImageRef normal = make_source_with_space(rgba_premult); // 4x2 non-mask
    CHECK(m8x8 && m2x2 && normal && !CGImageIsMask(normal));
    if (normal && m8x8) {
        CHECK(!CGImageCreateWithMask(normal, normal)); // arg not a mask
        CHECK(!CGImageCreateWithMask(m8x8, m8x8));     // source is a mask
        CHECK(!CGImageCreateWithMask(normal, m2x2));   // dimension mismatch
        CHECK(!CGImageCreateWithMask((CGImageRef)prov, m8x8)); // non-image handle
    }

    CHECK(normal && !CGImageCreateWithMaskingColors(normal, NULL));
    const CGFloat bad_order[6] = {0.8, 0.2, 0.0, 1.0, 0.0, 1.0};
    CHECK(normal && !CGImageCreateWithMaskingColors(normal, bad_order));
    const CGFloat bad_nan[6] = {0.0, 1.0, __builtin_nan(""), 1.0, 0.0, 1.0};
    CHECK(normal && !CGImageCreateWithMaskingColors(normal, bad_nan));
    const CGFloat ok_range[6] = {0.0, 1.0, 0.0, 1.0, 0.0, 1.0};
    CGImageRef all_masked = normal ? CGImageCreateWithMaskingColors(normal, ok_range) : NULL;
    CHECK(all_masked != NULL);
    if (all_masked) {
        CFDataRef d = CGDataProviderCopyData(CGImageGetDataProvider(all_masked));
        const uint8_t *p = CFDataGetBytePtr(d);
        CHECK(p[3] == 0 && p[4 * 7 + 3] == 0); // all pixels transparent
        CFRelease(d);
        CGImageRelease(all_masked);
    }
    if (normal) CGImageRelease(normal);
    if (m2x2) CGImageRelease(m2x2);
    if (m8x8) CGImageRelease(m8x8);
    if (m4p) CGDataProviderRelease(m4p);
    if (prov) CGDataProviderRelease(prov);
    return failures_in_test == 0;
}

static int test_masking_colors(void)
{
    static const uint8_t raw[16] = {
        200, 50, 50, 255,  10, 200, 50, 255,
        100, 100, 100, 128, 90, 25, 25, 128,
    };
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef prov = CGDataProviderCreateWithData(NULL, raw, 16, NULL);
    CGImageRef img = CGImageCreate(2, 2, 8, 32, 8, space, rgba_premult, prov, NULL, false, 0);
    const CGFloat comps[6] = {
        170.0 / 255.0, 230.0 / 255.0,
        40.0 / 255.0, 70.0 / 255.0,
        40.0 / 255.0, 70.0 / 255.0,
    };
    CGImageRef out = img ? CGImageCreateWithMaskingColors(img, comps) : NULL;
    CHECK(out != NULL);
    if (out) {
        CFDataRef d = CGDataProviderCopyData(CGImageGetDataProvider(out));
        const uint8_t *got = CFDataGetBytePtr(d);
        const uint8_t exp[16] = {
            0, 0, 0, 0,  10, 200, 50, 255,
            100, 100, 100, 128,  0, 0, 0, 0,
        };
        CHECK(CFDataGetLength(d) == 16 && memcmp(got, exp, 16) == 0);
        CFRelease(d);
    }
    if (out) CGImageRelease(out);
    if (img) CGImageRelease(img);
    if (prov) CGDataProviderRelease(prov);
    if (space) CGColorSpaceRelease(space);
    return failures_in_test == 0;
}

static int test_layer(void)
{
    uint8_t buf[100 * 80 * 4];
    memset(buf, 0, sizeof(buf));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef target = CGBitmapContextCreate(buf, 100, 80, 8, 400, space, rgba_premult);
    CHECK(target != NULL);

    CHECK(!CGLayerCreateWithContext(target, CGSizeMake(20, 16), (CFDictionaryRef)kCFBooleanTrue));
    CHECK(!CGLayerCreateWithContext(target, CGSizeMake(0, 16), NULL));
    CHECK(!CGLayerCreateWithContext(target, CGSizeMake(-5, 16), NULL));
    CHECK(!CGLayerCreateWithContext(target, CGSizeMake(__builtin_nan(""), 16), NULL));
    CHECK(!CGLayerGetContext((CGLayerRef)kCFBooleanTrue) && !CGLayerGetContext(NULL));

    CGLayerRef layer = CGLayerCreateWithContext(target, CGSizeMake(20, 16), NULL);
    CHECK(layer != NULL);
    if (!layer) {
        if (target) CGContextRelease(target);
        if (space) CGColorSpaceRelease(space);
        return 0;
    }
    CGContextRef lc = CGLayerGetContext(layer);
    CHECK(lc != NULL && CGLayerGetContext(layer) == lc && CFGetTypeID(lc) == CGContextGetTypeID());
    uint8_t *ldata = (uint8_t *)CGBitmapContextGetData(lc);
    CHECK(ldata && CGBitmapContextGetWidth(lc) == 20 && CGBitmapContextGetHeight(lc) == 16);
    // Fresh layer context starts fully transparent.
    CHECK(px(ldata, 20, 16, 18, 2)[3] == 0);

    CGContextSetRGBFillColor(lc, 1, 0, 0, 1);
    CGContextFillRect(lc, CGRectMake(0, 0, 10, 8));
    CGContextSetRGBFillColor(lc, 0, 0, 1, 1);
    CGContextFillRect(lc, CGRectMake(10, 8, 10, 8));

    // Draw 1 at point (15, 20).
    CGContextSetRGBFillColor(target, 1, 1, 1, 1);
    CGContextFillRect(target, CGRectMake(0, 0, 100, 80));
    CGContextDrawLayerAtPoint(target, CGPointMake(15, 20), layer);
    // Layer red block: user x 15..24, y 20..27 -> sample user (18, 24).
    CHECK(near_px(px(buf, 100, 80, 18, 24), 255, 0, 0, 255, 0));
    // Layer blue block: user x 25..34, y 28..35 -> sample user (29, 31).
    CHECK(near_px(px(buf, 100, 80, 29, 31), 0, 0, 255, 255, 0));
    // Layer bottom-right region is transparent -> white background remains at user (33, 22).
    CHECK(near_px(px(buf, 100, 80, 33, 22), 255, 255, 255, 255, 0));

    // Draw 2 under CTM translation (40, 0), point (5, 50) -> origin (45, 50).
    CGContextSaveGState(target);
    CGContextTranslateCTM(target, 40, 0);
    CGContextDrawLayerAtPoint(target, CGPointMake(5, 50), layer);
    CGContextRestoreGState(target);
    CHECK(near_px(px(buf, 100, 80, 48, 54), 255, 0, 0, 255, 0));
    CHECK(near_px(px(buf, 100, 80, 59, 61), 0, 0, 255, 255, 0));
    // Draw 1 must remain intact.
    CHECK(near_px(px(buf, 100, 80, 18, 24), 255, 0, 0, 255, 0));

    // Draw 3 in rect (60, 0, 20, 16).
    CGContextDrawLayerInRect(target, CGRectMake(60, 0, 20, 16), layer);
    CHECK(near_px(px(buf, 100, 80, 64, 4), 255, 0, 0, 255, 0));
    CHECK(near_px(px(buf, 100, 80, 75, 11), 0, 0, 255, 255, 0));

    // Draw 4 with clip restricting to a small subrect.
    CGContextSaveGState(target);
    CGContextClipToRect(target, CGRectMake(0, 40, 10, 10));
    CGContextDrawLayerAtPoint(target, CGPointMake(2, 42), layer); // red block starts at x=2,y=42
    CGContextRestoreGState(target);
    CHECK(near_px(px(buf, 100, 80, 5, 45), 255, 0, 0, 255, 0));   // inside clip
    CHECK(near_px(px(buf, 100, 80, 15, 45), 255, 255, 255, 255, 0)); // outside clip unchanged

    // Ownership: layer owns its context; CGLayerGetContext is borrowed.
    CFIndex base_refs = CFGetRetainCount(lc);
    CHECK(base_refs == 1);
    CHECK(CFRetain(layer) == layer);
    CHECK(CFGetRetainCount(layer) == 2);
    CGLayerRelease(layer);
    CHECK(CFGetRetainCount(layer) == 1);
    CHECK(CGContextRetain(lc) == lc && CFGetRetainCount(lc) == base_refs + 1);
    CGLayerRelease(layer); // drops layer's own reference to lc
    CHECK(CFGetRetainCount(lc) == base_refs);
    CHECK(CGBitmapContextGetWidth(lc) == 20); // still alive via our extra retain
    CGContextRelease(lc);

    CGContextRelease(target);
    CGColorSpaceRelease(space);
    return failures_in_test == 0;
}

static void paint_blend_cell(CGContextRef c, CGFloat x, CGFloat y, CGBlendMode mode,
                             CGFloat r, CGFloat g, CGFloat b)
{
    // Establish a known opaque background inside the cell with Normal blend.
    CGContextSetBlendMode(c, kCGBlendModeNormal);
    CGContextSetRGBFillColor(c, 200.0 / 255.0, 100.0 / 255.0, 50.0 / 255.0, 1.0);
    CGContextFillRect(c, CGRectMake(x, y, 12, 32));
    CGContextSetBlendMode(c, mode);
    CGContextSetRGBFillColor(c, r, g, b, 1.0);
    CGContextFillRect(c, CGRectMake(x, y, 12, 32));
}

static int test_blend(void)
{
    uint8_t buf[96 * 64 * 4];
    memset(buf, 0, sizeof(buf));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(buf, 96, 64, 8, 96 * 4, space, rgba_premult);
    CHECK(c != NULL);

    const CGFloat sr = 100.0 / 255.0, sg = 200.0 / 255.0, sb = 40.0 / 255.0;
    // Expected premultiplied arithmetic for S=(100,200,40) over D=(200,100,50).
    int em_r = (100 * 200 + 127) / 255, em_g = (200 * 100 + 127) / 255, em_b = (40 * 50 + 127) / 255;
    int es_r = 100 + 200 - em_r, es_g = 200 + 100 - em_g, es_b = 40 + 50 - em_b;

    // Top row of cells (user y=32..64 -> memory rows 0..31), x origins 0, 16, 32.
    paint_blend_cell(c, 0, 32, kCGBlendModeMultiply, sr, sg, sb);
    paint_blend_cell(c, 16, 32, kCGBlendModeScreen, sr, sg, sb);
    paint_blend_cell(c, 32, 32, kCGBlendModeNormal, sr, sg, sb);

    const uint8_t *mp = px(buf, 96, 64, 6, 48);
    const uint8_t *sp = px(buf, 96, 64, 22, 48);
    const uint8_t *np = px(buf, 96, 64, 38, 48);
    int m_ok = near_px(mp, em_r, em_g, em_b, 255, 2);
    int s_ok = near_px(sp, es_r, es_g, es_b, 255, 2);
    int n_ok = near_px(np, 100, 200, 40, 255, 1);
    CHECK(m_ok && s_ok && n_ok);
    printf("  blend multiply=(%d,%d,%d) exp~(%d,%d,%d) screen=(%d,%d,%d) exp~(%d,%d,%d) normal=(%d,%d,%d)\n",
           mp[0], mp[1], mp[2], em_r, em_g, em_b, sp[0], sp[1], sp[2], es_r, es_g, es_b, np[0], np[1], np[2]);

    // SaveGState/RestoreGState must restore blend mode via graphics_state.blend_mode hook.
    CGContextSetBlendMode(c, kCGBlendModeNormal);
    CGContextSetRGBFillColor(c, 200.0 / 255.0, 100.0 / 255.0, 50.0 / 255.0, 1.0);
    CGContextFillRect(c, CGRectMake(0, 0, 64, 32)); // clean bottom background (user y 0..32 -> memory rows 32..63)

    CGContextSetBlendMode(c, kCGBlendModeMultiply);
    CGContextSaveGState(c);
    CGContextSetBlendMode(c, kCGBlendModeScreen);
    CGContextSetRGBFillColor(c, sr, sg, sb, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 16, 32)); // bottom-left 16px: Screen over clean bg
    CGContextRestoreGState(c);
    CGContextSetRGBFillColor(c, sr, sg, sb, 1);
    CGContextFillRect(c, CGRectMake(16, 0, 16, 32)); // bottom-mid 16px: restored Multiply over clean bg

    CHECK(near_px(px(buf, 96, 64, 8, 16), es_r, es_g, es_b, 255, 2));
    CHECK(near_px(px(buf, 96, 64, 24, 16), em_r, em_g, em_b, 255, 2));

    // Invalid / unsupported blend values leave Multiply unchanged (on a clean cell).
    CGContextSetBlendMode(c, kCGBlendModeNormal);
    CGContextSetRGBFillColor(c, 200.0 / 255.0, 100.0 / 255.0, 50.0 / 255.0, 1.0);
    CGContextFillRect(c, CGRectMake(48, 0, 16, 32)); // fresh clean background cell
    CGContextSetBlendMode(c, kCGBlendModeMultiply);
    CGContextSetBlendMode(c, (CGBlendMode)-1);
    CGContextSetBlendMode(c, (CGBlendMode)999);
    CGContextSetBlendMode(c, kCGBlendModePlusDarker);
    CGContextSetRGBFillColor(c, sr, sg, sb, 1);
    CGContextFillRect(c, CGRectMake(48, 0, 12, 32));
    CHECK(near_px(px(buf, 96, 64, 53, 16), em_r, em_g, em_b, 255, 2));

    // PlusLighter (27) maps to Cairo ADD on its own clean cell.
    paint_blend_cell(c, 64, 0, kCGBlendModePlusLighter, 50.0 / 255.0, 30.0 / 255.0, 10.0 / 255.0);
    CHECK(near_px(px(buf, 96, 64, 70, 16), 250, 130, 60, 255, 2));

    // Blend applies to CGContextDrawImage too (Multiply over fresh background cell).
    uint8_t ibuf[16 * 16 * 4], srcb[4 * 4 * 4];
    memset(ibuf, 0, sizeof(ibuf));
    memset(srcb, 0, sizeof(srcb));
    CGContextRef bc = CGBitmapContextCreate(ibuf, 16, 16, 8, 64, space, rgba_premult);
    CGContextRef ic = CGBitmapContextCreate(srcb, 4, 4, 8, 16, space, rgba_premult);
    CGContextSetRGBFillColor(bc, 200.0 / 255.0, 100.0 / 255.0, 50.0 / 255.0, 1.0);
    CGContextFillRect(bc, CGRectMake(0, 0, 16, 16));
    CGContextSetRGBFillColor(ic, sr, sg, sb, 1.0);
    CGContextFillRect(ic, CGRectMake(0, 0, 4, 4));
    CGImageRef im = CGBitmapContextCreateImage(ic);
    CHECK(im != NULL);
    if (im) {
        CGContextSetBlendMode(bc, kCGBlendModeMultiply);
        CGContextDrawImage(bc, CGRectMake(0, 0, 4, 4), im);
        CHECK(near_px(px(ibuf, 16, 16, 1, 1), em_r, em_g, em_b, 255, 2));
        CGImageRelease(im);
    }
    CGContextRelease(ic);
    CGContextRelease(bc);

    CGContextRelease(c);
    CGColorSpaceRelease(space);
    return failures_in_test == 0;
}

static int test_replace_stroked_path(void)
{
    uint8_t buf[64 * 64 * 4];
    memset(buf, 0, sizeof(buf));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(buf, 64, 64, 8, 256, space, rgba_premult);

    // Horizontal line (10,32)..(50,32), width 4 -> 4px band, butt caps at x=10,50.
    CGContextSetLineWidth(c, 4);
    CGContextSetLineCap(c, kCGLineCapButt);
    CGContextMoveToPoint(c, 10, 32);
    CGContextAddLineToPoint(c, 50, 32);
    CHECK(!CGContextIsPathEmpty(c));
    CGContextReplacePathWithStrokedPath(c);
    CHECK(!CGContextIsPathEmpty(c));
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillPath(c);
    CHECK(CGContextIsPathEmpty(c)); // fill consumes path

    int interior_bad = 0, outside_bad = 0;
    for (int col = 12; col < 48; ++col) {
        for (int y = 30; y < 34; ++y) {
            const uint8_t *p = px(buf, 64, 64, col, y);
            if (p[0] != 255 || p[3] != 255)
                ++interior_bad;
        }
    }
    for (int col = 12; col < 48; ++col) {
        if (px(buf, 64, 64, col, 28)[3] != 0 || px(buf, 64, 64, col, 35)[3] != 0)
            ++outside_bad;
    }
    for (int y = 30; y < 34; ++y) {
        if (px(buf, 64, 64, 7, y)[3] != 0 || px(buf, 64, 64, 54, y)[3] != 0)
            ++outside_bad;
    }
    CHECK(interior_bad == 0 && outside_bad == 0);
    printf("  stroked path band interior_bad=%d outside_bad=%d\n", interior_bad, outside_bad);
    if (interior_bad || outside_bad) {
        uint8_t expected[64 * 64 * 4];
        memset(expected, 0, sizeof(expected));
        for (int col = 10; col < 50; ++col)
            for (int y = 30; y < 34; ++y) {
                uint8_t *p = px(expected, 64, 64, col, y);
                p[0] = 255; p[3] = 255;
            }
        dump_pair("stroked_band", buf, expected, 64, 64);
    }

    // Second stroke with round cap on an empty path; also empty-path no-op.
    CGContextReplacePathWithStrokedPath(c); // path empty now: must be safe no-op
    CHECK(CGContextIsPathEmpty(c));
    CGContextSetLineWidth(c, 6);
    CGContextSetLineCap(c, kCGLineCapSquare);
    CGContextMoveToPoint(c, 30, 8);
    CGContextAddLineToPoint(c, 30, 24);
    CGContextReplacePathWithStrokedPath(c);
    CGContextFillPath(c);
    // Vertical band centered x=30 width 6 -> cols 27..32, user y 5..27 (square cap extends 3).
    CHECK(px(buf, 64, 64, 29, 10)[3] == 255 && px(buf, 64, 64, 30, 10)[3] == 255);
    CHECK(px(buf, 64, 64, 24, 10)[3] == 0 && px(buf, 64, 64, 35, 10)[3] == 0);

    CGContextRelease(c);
    CGColorSpaceRelease(space);
    return failures_in_test == 0;
}

static int test_transparency_layer(void)
{
    uint8_t buf[64 * 64 * 4];
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(buf, 64, 64, 8, 256, space, rgba_premult);

    // A. Unpaired End must be ignored safely and not affect drawing.
    CGContextEndTransparencyLayer(c);
    CGContextEndTransparencyLayer(c);
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 64, 64));

    // Overlapping 50% red and 50% blue in one transparency layer.
    CGContextBeginTransparencyLayer(c, NULL);
    CGContextSetRGBFillColor(c, 1, 0, 0, 0.5);
    CGContextFillRect(c, CGRectMake(0, 0, 40, 40));
    CGContextSetRGBFillColor(c, 0, 0, 1, 0.5);
    CGContextFillRect(c, CGRectMake(20, 20, 40, 40));
    CGContextEndTransparencyLayer(c);

    // Group overlap premult (R=0.25, G=0, B=0.5, A=0.75) over white:
    // R = 0.25 + 0.25 = 0.5 (~128), G = 0.25 (~64), B = 0.5 + 0.25 = 0.75 (~191).
    const uint8_t *ov = px(buf, 64, 64, 25, 25);
    const uint8_t *ro = px(buf, 64, 64, 5, 5);
    const uint8_t *bo = px(buf, 64, 64, 50, 50);
    const uint8_t *out = px(buf, 64, 64, 50, 5);
    CHECK(near_px(ov, 128, 64, 191, 255, 3));
    CHECK(near_px(ro, 255, 128, 128, 255, 2));
    CHECK(near_px(bo, 128, 128, 255, 255, 2));
    CHECK(near_px(out, 255, 255, 255, 255, 0));
    printf("  layer overlap=(%d,%d,%d,%d) red_only=(%d,%d,%d) blue_only=(%d,%d,%d)\n",
           ov[0], ov[1], ov[2], ov[3], ro[0], ro[1], ro[2], bo[0], bo[1], bo[2]);

    // After End, inner fill/alpha must not leak into outer state (RestoreGState popped Begin's save).
    // Set outer fill green explicitly and verify normal solid fill still works.
    CGContextSetRGBFillColor(c, 0, 1, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 52, 4, 4));
    CHECK(near_px(px(buf, 64, 64, 1, 54), 0, 255, 0, 255, 1));

    // B. Blend-mode isolation: Multiply inside layer composites as group OVER,
    // not Multiply with the green background. Same Multiply outside gives black.
    memset(buf, 0, sizeof(buf));
    CGContextSetRGBFillColor(c, 0, 200.0 / 255.0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 64, 64));
    CGContextBeginTransparencyLayer(c, NULL);
    CGContextSetBlendMode(c, kCGBlendModeMultiply);
    CGContextSetRGBFillColor(c, 200.0 / 255.0, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 30, 30));
    CGContextEndTransparencyLayer(c);

    CGContextSetBlendMode(c, kCGBlendModeMultiply);
    CGContextSetRGBFillColor(c, 200.0 / 255.0, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(32, 0, 30, 30));

    const uint8_t *layer_red = px(buf, 64, 64, 15, 15);
    const uint8_t *direct_mult = px(buf, 64, 64, 47, 15);
    CHECK(near_px(layer_red, 200, 0, 0, 255, 2));
    CHECK(near_px(direct_mult, 0, 0, 0, 255, 2));
    printf("  layer Multiply isolation: inside_group=(%d,%d,%d) direct_multiply=(%d,%d,%d)\n",
           layer_red[0], layer_red[1], layer_red[2],
           direct_mult[0], direct_mult[1], direct_mult[2]);

    // Also test normal-mode group on non-opaque destination with Clear inside
    // to prove Clear only clears group pixels, not parent destination.
    CGContextSetBlendMode(c, kCGBlendModeNormal);
    CGContextBeginTransparencyLayer(c, NULL);
    CGContextSetBlendMode(c, kCGBlendModeClear);
    CGContextFillRect(c, CGRectMake(30, 32, 10, 10)); // Clear inside layer
    CGContextEndTransparencyLayer(c);
    // Parent pixel in that rect must still be the green background, not cleared.
    CHECK(near_px(px(buf, 64, 64, 34, 38), 0, 200, 0, 255, 2));

    // C. BeginTransparencyLayerWithRect bounds layer content to rect.
    CGContextSetBlendMode(c, kCGBlendModeNormal);
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 64, 64));
    CGContextBeginTransparencyLayerWithRect(c, CGRectMake(10, 10, 20, 20), NULL);
    CGContextSetRGBFillColor(c, 0, 0, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 64, 64));
    CGContextEndTransparencyLayer(c);
    CHECK(near_px(px(buf, 64, 64, 15, 15), 0, 0, 255, 255, 1));
    CHECK(near_px(px(buf, 64, 64, 40, 15), 255, 255, 255, 255, 0));

    // Invalid rect (negative size / NaN) ignored without pushing group; following End ignored.
    CGContextBeginTransparencyLayerWithRect(c, CGRectMake(0, 0, -5, 10), NULL);
    CGContextEndTransparencyLayer(c);
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(50, 50, 4, 4));
    CHECK(near_px(px(buf, 64, 64, 52, 52), 255, 0, 0, 255, 1));

    CGContextRelease(c);
    CGColorSpaceRelease(space);
    return failures_in_test == 0;
}

static int test_antialias_diff(void)
{
    uint8_t buf[80 * 80 * 4];
    memset(buf, 0, sizeof(buf));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(buf, 80, 80, 8, 320, space, rgba_premult);
    CGContextSetRGBFillColor(c, 0, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 80, 80));
    CGContextSetShouldAntialias(c, true);
    CGContextSetRGBFillColor(c, 1, 0.5, 0, 1); // orange circle
    CGContextFillEllipseInRect(c, CGRectMake(15, 15, 50, 50));

    CHECK(near_px(px(buf, 80, 80, 40, 40), 255, 128, 0, 255, 1));
    CHECK(near_px(px(buf, 80, 80, 2, 2), 0, 0, 0, 255, 0));
    int mid_coverage = 0, max_mirror_diff = 0;
    uint8_t expected[80 * 80 * 4];
    for (int row = 0; row < 80; ++row) {
        for (int col = 0; col < 80; ++col) {
            const uint8_t *p = buf + (row * 80 + col) * 4;
            if (p[3] == 255 && p[0] > 20 && p[0] < 230 && p[1] > 30 && p[1] < 110)
                ++mid_coverage;
            // Mirror column around center col=40 (cols 0..79 mirror x -> 79-x? Ellipse x 15..65 center x=40 -> mirror col m = 80 - col).
            int mcol = 79 - col;
            if (mcol >= 0 && mcol < 80) {
                const uint8_t *m = buf + (row * 80 + mcol) * 4;
                for (int ch = 0; ch < 3; ++ch) {
                    int d = abs_i(p[ch] - m[ch]);
                    if (d > max_mirror_diff)
                        max_mirror_diff = d;
                }
            }
            uint8_t *e = expected + (row * 80 + col) * 4;
            e[0] = p[0]; e[1] = p[1]; e[2] = p[2]; e[3] = 255;
        }
    }
    CHECK(mid_coverage > 20 && max_mirror_diff <= 32);
    printf("  antialias partial-alpha pixels=%d max horizontal mirror diff=%d (tol<=32 cairo cubic asymmetry)\n",
           mid_coverage, max_mirror_diff);
    // Always emit AA pair so run.sh saves PPM + PNG difference image as artifacts.
    // Use a mirror-generated expected image for a meaningful difference heatmap.
    for (int row = 0; row < 80; ++row)
        for (int col = 0; col < 80; ++col) {
            int mcol = 79 - col;
            const uint8_t *src = (mcol >= 0 && mcol < 80) ? buf + (row * 80 + mcol) * 4 : buf + (row * 80 + col) * 4;
            uint8_t *e = expected + (row * 80 + col) * 4;
            e[0] = src[0]; e[1] = src[1]; e[2] = src[2]; e[3] = 255;
        }
    dump_pair("aa_circle", buf, expected, 80, 80);
    CGContextRelease(c);
    CGColorSpaceRelease(space);
    return failures_in_test == 0;
}

static CFURLRef url_from_path(const char *path)
{
    return CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)slen(path), false);
}

static int test_pdf_url(const char *pdf_path, const char *bad_pdf_path, const char *dir_path)
{
    CGRect box = CGRectMake(0, 0, 100, 80);
    CFURLRef url = url_from_path(pdf_path);
    CFURLRef bad_url = url_from_path(bad_pdf_path);
    CFURLRef dir_url = url_from_path(dir_path);
    CHECK(url && bad_url && dir_url);

    CHECK(!CGPDFContextCreateWithURL(NULL, &box, NULL));
    CHECK(!CGPDFContextCreateWithURL(bad_url, &box, (CFDictionaryRef)kCFBooleanTrue));
    CGRect bad_box = CGRectMake(1, 0, 100, 80);
    CHECK(!CGPDFContextCreateWithURL(bad_url, &bad_box, NULL));
    CGRect zero_box = CGRectMake(0, 0, 0, 80);
    CHECK(!CGPDFContextCreateWithURL(bad_url, &zero_box, NULL));
    CHECK(!CGPDFContextCreateWithURL(dir_url, &box, NULL));
    CHECK(!CGPDFContextCreateWithURL((CFURLRef)kCFBooleanTrue, &box, NULL));
    // Failed creations must not leave files behind at bad_pdf_path.
    CGDataProviderRef leftover = CGDataProviderCreateWithFilename(bad_pdf_path);
    CHECK(leftover == NULL);
    if (leftover)
        CGDataProviderRelease(leftover);

    CGContextRef pdf = CGPDFContextCreateWithURL(url, &box, NULL);
    CHECK(pdf != NULL);
    if (!pdf) {
        if (url) CFRelease(url);
        if (bad_url) CFRelease(bad_url);
        if (dir_url) CFRelease(dir_url);
        return 0;
    }

    CGPDFContextBeginPage(pdf, NULL);
    CGContextSetRGBFillColor(pdf, 1, 0, 0, 1);
    CGContextFillRect(pdf, CGRectMake(0, 0, 50, 80));
    CGContextSetRGBFillColor(pdf, 0, 0, 1, 1);
    CGContextFillRect(pdf, CGRectMake(50, 0, 50, 80));
    CGPDFContextEndPage(pdf);

    CGRect box2 = CGRectMake(0, 0, 120, 90);
    CGContextBeginPage(pdf, &box2);
    CGContextSetRGBFillColor(pdf, 0, 1, 0, 1);
    CGContextFillRect(pdf, CGRectMake(10, 10, 30, 20));
    CGContextSetRGBFillColor(pdf, 1, 1, 0, 1);
    CGContextFillRect(pdf, CGRectMake(60, 50, 20, 20));

    // Vector stroked-path band on PDF page 2: black bar (80..110, y 7..13).
    CGContextSetLineWidth(pdf, 6);
    CGContextSetLineCap(pdf, kCGLineCapButt);
    CGContextMoveToPoint(pdf, 80, 10);
    CGContextAddLineToPoint(pdf, 110, 10);
    CGContextReplacePathWithStrokedPath(pdf);
    CGContextSetRGBFillColor(pdf, 0, 0, 0, 1);
    CGContextFillPath(pdf);
    CGContextEndPage(pdf);

    CGPDFContextClose(pdf);
    CGContextRelease(pdf);
    if (url) CFRelease(url);
    if (bad_url) CFRelease(bad_url);
    if (dir_url) CFRelease(dir_url);
    return failures_in_test == 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (argc != 11) {
        fprintf(stderr, "usage: expected 11 argv entries (program + 10 paths), got %d\n", argc);
        return 2;
    }

    int passed = 0, failed = 0;
    struct named_result { const char *name; int ok; } results[16];
    int n = 0;

    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_jpeg_decode", test_jpeg_decode(argv[1], argv[2], argv[3])};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_jpeg_negative", test_jpeg_negative(argv[4], argv[5], argv[6], argv[7])};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_mask_apply", test_mask_apply()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_mask_negative", test_mask_negative()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_masking_colors", test_masking_colors()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_layer", test_layer()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_blend", test_blend()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_replace_stroked_path", test_replace_stroked_path()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_transparency_layer", test_transparency_layer()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_antialias_diff", test_antialias_diff()};
    failures_in_test = 0;
    results[n++] = (struct named_result){"cgextra_pdf_context_url", test_pdf_url(argv[8], argv[9], argv[10])};

    // Re-run cleanly printing PASS lines from recorded results in execution order.
    // (Each test ran once above and populated results in order.)
    for (int i = 0; i < n; ++i) {
        if (results[i].ok) {
            ++passed;
            printf("PASS %s\n", results[i].name);
        } else {
            ++failed;
            printf("FAIL %s\n", results[i].name);
        }
    }
    printf("CGEXTRA_GUEST_SUMMARY passed=%d failed=%d\n", passed, failed);
    return failed ? 1 : 0;
}
