#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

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

    if (g_fails != 0) {
        fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
        return 1;
    }
    printf("ALL M9.5 COREGRAPHICS/ONYX2D CHECKS PASSED\n");
    return 0;
}
