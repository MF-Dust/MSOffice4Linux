#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

static void draw_test_pattern_solid(void *info, CGContextRef ctx) {
    (void)info;
    CGContextSetRGBFillColor(ctx, 0.8f, 0.25f, 0.1f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 0, 4, 4));
}

static void draw_test_pattern_checker(void *info, CGContextRef ctx) {
    (void)info;
    CGContextSetRGBFillColor(ctx, 1.0f, 0.0f, 0.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 0, 1, 1));
    CGContextSetRGBFillColor(ctx, 0.0f, 1.0f, 0.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(1, 0, 1, 1));
    CGContextSetRGBFillColor(ctx, 0.0f, 0.0f, 1.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 1, 1, 1));
    CGContextSetRGBFillColor(ctx, 1.0f, 1.0f, 0.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(1, 1, 1, 1));
}

static void draw_test_pattern_translucent(void *info, CGContextRef ctx) {
    (void)info;
    CGContextSetRGBFillColor(ctx, 1.0f, 0.0f, 0.0f, 0.5f);
    CGContextFillRect(ctx, CGRectMake(0, 0, 2, 2));
}

static void draw_test_pattern_vstripe(void *info, CGContextRef ctx) {
    (void)info;
    // 1x4 vertical stripe (matches PowerPoint's 1x50 NSThemeFrame background pattern shape)
    CGContextSetRGBFillColor(ctx, 1.0f, 0.0f, 0.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 0, 1, 1));
    CGContextSetRGBFillColor(ctx, 0.0f, 1.0f, 0.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 1, 1, 1));
    CGContextSetRGBFillColor(ctx, 0.0f, 0.0f, 1.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 2, 1, 1));
    CGContextSetRGBFillColor(ctx, 1.0f, 1.0f, 0.0f, 1.0f);
    CGContextFillRect(ctx, CGRectMake(0, 3, 1, 1));
}

int main(void) {
    // 1. CGDisplayGetDrawingContext symbol must resolve and return NULL when uncaptured.
    CGContextRef ctx = CGDisplayGetDrawingContext(CGMainDisplayID());
    CHECK(ctx == NULL, "CGDisplayGetDrawingContext returns NULL cleanly");

    // 2. CGPathIsEmpty(NULL) must return true without dereferencing NULL.
    CHECK(CGPathIsEmpty(NULL) == true, "CGPathIsEmpty(NULL) returns true");

    // 3. CGPathContainsPoint(NULL, ...) must return false without si_addr=0x8 crash.
    CHECK(CGPathContainsPoint(NULL, NULL, CGPointMake(10, 10), false) == false,
          "CGPathContainsPoint(NULL, ...) returns false (eo=false)");
    CHECK(CGPathContainsPoint(NULL, NULL, CGPointMake(10, 10), true) == false,
          "CGPathContainsPoint(NULL, ...) returns false (eo=true)");

    // 4. Non-NULL path still behaves accurately.
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathAddRect(path, NULL, CGRectMake(0, 0, 100, 100));
    CHECK(CGPathIsEmpty(path) == false, "CGPathIsEmpty(rect) returns false");
    CHECK(CGPathContainsPoint(path, NULL, CGPointMake(50, 50), false) == true,
          "CGPathContainsPoint(rect, inside) returns true");
    CHECK(CGPathContainsPoint(path, NULL, CGPointMake(200, 200), false) == false,
          "CGPathContainsPoint(rect, outside) returns false");
    CGPathRelease(path);

    // 5. CGContextDrawTiledImage tiles a 2x2 image across a clipped 8x8 bitmap.
    {
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        uint8_t tilePixels[2 * 2 * 4] = {
            255,   0,   0, 255,    0, 255,   0, 255,
              0,   0, 255, 255,  255, 255,   0, 255,
        };
        CGContextRef tctx = CGBitmapContextCreate(tilePixels, 2, 2, 8, 8, cs,
                                                  kCGImageAlphaPremultipliedLast);
        CGImageRef tileImg = tctx ? CGBitmapContextCreateImage(tctx) : NULL;
        uint8_t dstPixels[8 * 8 * 4];
        for (int i = 0; i < (int)sizeof(dstPixels); i++) dstPixels[i] = 0;
        CGContextRef dctx = CGBitmapContextCreate(dstPixels, 8, 8, 8, 32, cs,
                                                  kCGImageAlphaPremultipliedLast);
        CHECK(tileImg != NULL && dctx != NULL, "CGContextDrawTiledImage setup succeeds");
        if (tileImg != NULL && dctx != NULL) {
            CGContextClipToRect(dctx, CGRectMake(0, 0, 8, 8));
            CGContextDrawTiledImage(dctx, CGRectMake(0, 0, 2, 2), tileImg);
            int litCount = 0;
            int matches = 1;
            for (int y = 0; y < 8; y++) {
                for (int x = 0; x < 8; x++) {
                    const uint8_t *p = dstPixels + (y * 8 + x) * 4;
                    if (p[3] > 200) litCount++;
                    const uint8_t *q = dstPixels + ((y % 2) * 8 + (x % 2)) * 4;
                    if (p[0] != q[0] || p[1] != q[1] || p[2] != q[2] || p[3] != q[3])
                        matches = 0;
                }
            }
            CHECK(litCount == 64 && matches == 1,
                  "CGContextDrawTiledImage fills clipped 8x8 rect with repeating 2x2 tiles");
        }
        if (tileImg) CGImageRelease(tileImg);
        if (tctx) CGContextRelease(tctx);
        if (dctx) CGContextRelease(dctx);
        CGColorSpaceRelease(cs);
    }

    // 6. Solid fill (SSE2 path, including unaligned widths) + axis-aligned pattern fills.
    {
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        const int W = 37, H = 19; // intentionally unaligned width for SSE2 tail coverage
        CGContextRef ctx32 = CGBitmapContextCreate(
                NULL, W, H, 8, 0, cs,
                kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
        CHECK(ctx32 != NULL, "32Little PRE context creation succeeds");
        if (ctx32 != NULL) {
            uint8_t *px = (uint8_t *)CGBitmapContextGetData(ctx32);
            size_t bpr = CGBitmapContextGetBytesPerRow(ctx32);

            // 6a. Solid fill across unaligned 37x19
            CGContextSetRGBFillColor(ctx32, 0.2f, 0.4f, 0.6f, 1.0f);
            CGContextFillRect(ctx32, CGRectMake(0, 0, W, H));
            uint32_t first = *(const uint32_t *)px;
            int allSame = 1;
            for (int y = 0; y < H; y++) {
                const uint32_t *row = (const uint32_t *)(px + y * bpr);
                for (int x = 0; x < W; x++) {
                    if (row[x] != first) { allSame = 0; break; }
                }
            }
            CHECK(allSame && (first >> 24) == 255,
                  "SSE2 solid fill fills unaligned 37x19 uniformly with opaque alpha");

            // 6b. Uniform 4x4 pattern fill
            CGPatternCallbacks solidCb = {0, draw_test_pattern_solid, NULL};
            CGPatternRef solidPat = CGPatternCreate(NULL, CGRectMake(0, 0, 4, 4),
                                                    CGAffineTransformIdentity, 4, 4,
                                                    kCGPatternTilingNoDistortion, true, &solidCb);
            CGColorSpaceRef patCS = CGColorSpaceCreatePattern(NULL);
            CGFloat patAlpha = 1.0f;
            CGColorRef solidPatColor = CGColorCreateWithPattern(patCS, solidPat, &patAlpha);
            CGContextSetFillColorWithColor(ctx32, solidPatColor);
            CGContextFillRect(ctx32, CGRectMake(3, 2, 23, 11));
            uint32_t pInside = *(const uint32_t *)(px + (H - 1 - 4) * bpr + 5 * 4);
            uint32_t pOutside = *(const uint32_t *)(px + (H - 1 - 0) * bpr + 0 * 4);
            CHECK(pInside != first && pOutside == first && (pInside >> 24) == 255,
                  "Uniform pattern fast path fills only target rect accurately");
            CGColorRelease(solidPatColor);
            CGPatternRelease(solidPat);

            // 6c. Opaque 2x2 repeating checker pattern fill
            CGPatternCallbacks chkCb = {0, draw_test_pattern_checker, NULL};
            CGPatternRef chkPat = CGPatternCreate(NULL, CGRectMake(0, 0, 2, 2),
                                                  CGAffineTransformIdentity, 2, 2,
                                                  kCGPatternTilingNoDistortion, true, &chkCb);
            CGColorRef chkColor = CGColorCreateWithPattern(patCS, chkPat, &patAlpha);
            CGContextSetFillColorWithColor(ctx32, chkColor);
            CGContextFillRect(ctx32, CGRectMake(0, 0, W, H));
            int tileOk = 1;
            for (int y = 0; y < H; y++) {
                const uint32_t *row = (const uint32_t *)(px + y * bpr);
                const uint32_t *ref = (const uint32_t *)(px + (y % 2) * bpr);
                for (int x = 0; x < W; x++) {
                    if (row[x] != ref[x % 2]) { tileOk = 0; break; }
                }
            }
            uint32_t c00 = *(const uint32_t *)px;
            uint32_t c10 = *((const uint32_t *)px + 1);
            CHECK(tileOk && c00 != c10 && (c00 >> 24) == 255,
                  "Opaque 2x2 pattern fast path repeats cleanly across unaligned 37x19");
            CGColorRelease(chkColor);
            CGPatternRelease(chkPat);

            // 6d. Translucent pattern blends over opaque blue base
            CGContextSetRGBFillColor(ctx32, 0.0f, 0.0f, 1.0f, 1.0f);
            CGContextFillRect(ctx32, CGRectMake(0, 0, W, H));
            CGPatternCallbacks trCb = {0, draw_test_pattern_translucent, NULL};
            CGPatternRef trPat = CGPatternCreate(NULL, CGRectMake(0, 0, 2, 2),
                                                 CGAffineTransformIdentity, 2, 2,
                                                 kCGPatternTilingNoDistortion, true, &trCb);
            CGColorRef trColor = CGColorCreateWithPattern(patCS, trPat, &patAlpha);
            CGContextSetFillColorWithColor(ctx32, trColor);
            CGContextFillRect(ctx32, CGRectMake(0, 0, W, H));
            uint32_t blended = *(const uint32_t *)px; // BGRA in memory (32Little)
            uint8_t b = blended & 0xFF, r = (blended >> 16) & 0xFF, a = (blended >> 24) & 0xFF;
            CHECK(a == 255 && r > 100 && r < 160 && b > 100 && b < 160,
                  "Translucent pattern fast path blends cleanly over opaque base");
            CGColorRelease(trColor);
            CGPatternRelease(trPat);

            // 6e. 1x4 vertical stripe pattern under multi-rect clipMask (hits fillSolidSpanMasked)
            CGContextSaveGState(ctx32);
            CGContextSetRGBFillColor(ctx32, 0.0f, 0.0f, 0.0f, 1.0f);
            CGContextFillRect(ctx32, CGRectMake(0, 0, W, H));
            CGRect clipRects[2] = { CGRectMake(2, 2, 10, 12), CGRectMake(20, 4, 13, 10) };
            CGContextClipToRects(ctx32, clipRects, 2);
            CGPatternCallbacks vsCb = {0, draw_test_pattern_vstripe, NULL};
            CGPatternRef vsPat = CGPatternCreate(NULL, CGRectMake(0, 0, 1, 4),
                                                 CGAffineTransformIdentity, 1, 4,
                                                 kCGPatternTilingNoDistortion, true, &vsCb);
            CGColorRef vsColor = CGColorCreateWithPattern(patCS, vsPat, &patAlpha);
            CGContextSetFillColorWithColor(ctx32, vsColor);
            CGContextFillRect(ctx32, CGRectMake(0, 0, W, H));
            CGContextRestoreGState(ctx32);

            int maskOk = 1;
            int litClipped = 0;
            for (int dy = 0; dy < H; dy++) {
                // bitmap row dy corresponds to CG y = H - 1 - dy
                int cgy = H - 1 - dy;
                const uint32_t *row = (const uint32_t *)(px + dy * bpr);
                for (int x = 0; x < W; x++) {
                    int inClip = ((x >= 2 && x < 12 && cgy >= 2 && cgy < 14) ||
                                  (x >= 20 && x < 33 && cgy >= 4 && cgy < 14));
                    uint32_t pix = row[x];
                    if (!inClip) {
                        if ((pix & 0x00FFFFFFu) != 0) maskOk = 0;
                    } else {
                        litClipped++;
                        if ((pix >> 24) != 255 || (pix & 0x00FFFFFFu) == 0) maskOk = 0;
                        if (x > (x >= 20 ? 20 : 2) && pix != row[x - 1]) maskOk = 0;
                    }
                }
            }
            CHECK(maskOk && litClipped == (10 * 12 + 13 * 10),
                  "1x4 vertical stripe pattern respects multi-rect clipMask cleanly");
            CGColorRelease(vsColor);
            CGPatternRelease(vsPat);
            CGColorSpaceRelease(patCS);
            CGContextRelease(ctx32);
        }
        CGColorSpaceRelease(cs);
    }

    if (g_fails != 0) {
        fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
        return 1;
    }
    printf("ALL M9.5 COREGRAPHICS/ONYX2D CHECKS PASSED\n");
    return 0;
}
