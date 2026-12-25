#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

int main(void) {
    const size_t w = 8, h = 4;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();

    // 1. 4-byte RGBX with bpc=8, bpp=24, bpr=w*4, bitmapInfo=kCGImageAlphaNoneSkipLast (5).
    //    Office uses this layout for opaque thumbnails and slide images.
    size_t rgbx_bpr = w * 4;
    uint8_t *rgbx = calloc(h, rgbx_bpr);
    for (size_t y = 0; y < h; y++) {
        for (size_t x = 0; x < w; x++) {
            uint8_t *p = rgbx + y * rgbx_bpr + x * 4;
            p[0] = (uint8_t)(20 + x * 25);   // R
            p[1] = (uint8_t)(40 + y * 45);   // G
            p[2] = (uint8_t)(200 - x * 20);  // B
            p[3] = 0x13;                     // X (must be ignored / treated as opaque 255)
        }
    }
    CGDataProviderRef prov1 = CGDataProviderCreateWithData(NULL, rgbx, h * rgbx_bpr, NULL);
    CGImageRef img1 = CGImageCreate(w, h, 8, 24, rgbx_bpr, cs,
                                    (CGBitmapInfo)kCGImageAlphaNoneSkipLast,
                                    prov1, NULL, false, kCGRenderingIntentDefault);
    CHECK(img1 != NULL, "CGImageCreate(bpc=8, bpp=24, bpr=w*4, NoneSkipLast) succeeds");

    uint8_t *out1 = calloc(h * w, 4);
    CGContextRef ctx1 = CGBitmapContextCreate(out1, w, h, 8, w * 4, cs,
                                              (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGContextDrawImage(ctx1, CGRectMake(0, 0, w, h), img1);

    int ok1 = 1;
    for (size_t y = 0; y < h && ok1; y++) {
        for (size_t x = 0; x < w; x++) {
            uint8_t *src = rgbx + y * rgbx_bpr + x * 4;
            uint8_t *dst = out1 + y * (w * 4) + x * 4;
            if (dst[0] != src[0] || dst[1] != src[1] || dst[2] != src[2] || dst[3] != 255) {
                fprintf(stderr, "RGBX mismatch at (%zu,%zu): got (%u,%u,%u,%u) expected (%u,%u,%u,255)\n",
                        x, y, dst[0], dst[1], dst[2], dst[3], src[0], src[1], src[2]);
                ok1 = 0;
                break;
            }
        }
    }
    CHECK(ok1, "RGBX bpp=24 NoneSkipLast decodes exact RGB pixels with alpha=255 and zero skew");

    CGContextRelease(ctx1);
    CGImageRelease(img1);
    CGDataProviderRelease(prov1);
    free(out1);
    free(rgbx);

    // 2. Tightly packed 3-byte RGB with bpc=8, bpp=24, bpr=w*3, NoneSkipLast.
    size_t rgb_bpr = w * 3;
    uint8_t *rgb = calloc(h, rgb_bpr);
    for (size_t y = 0; y < h; y++) {
        for (size_t x = 0; x < w; x++) {
            uint8_t *p = rgb + y * rgb_bpr + x * 3;
            p[0] = (uint8_t)(10 + x * 30);
            p[1] = (uint8_t)(120 + y * 20);
            p[2] = (uint8_t)(220 - x * 15);
        }
    }
    CGDataProviderRef prov2 = CGDataProviderCreateWithData(NULL, rgb, h * rgb_bpr, NULL);
    CGImageRef img2 = CGImageCreate(w, h, 8, 24, rgb_bpr, cs,
                                    (CGBitmapInfo)kCGImageAlphaNoneSkipLast,
                                    prov2, NULL, false, kCGRenderingIntentDefault);
    CHECK(img2 != NULL, "CGImageCreate(bpc=8, bpp=24, bpr=w*3, NoneSkipLast) succeeds");

    uint8_t *out2 = calloc(h * w, 4);
    CGContextRef ctx2 = CGBitmapContextCreate(out2, w, h, 8, w * 4, cs,
                                              (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGContextDrawImage(ctx2, CGRectMake(0, 0, w, h), img2);

    int ok2 = 1;
    for (size_t y = 0; y < h && ok2; y++) {
        for (size_t x = 0; x < w; x++) {
            uint8_t *src = rgb + y * rgb_bpr + x * 3;
            uint8_t *dst = out2 + y * (w * 4) + x * 4;
            if (dst[0] != src[0] || dst[1] != src[1] || dst[2] != src[2] || dst[3] != 255) {
                fprintf(stderr, "RGB888 mismatch at (%zu,%zu): got (%u,%u,%u,%u) expected (%u,%u,%u,255)\n",
                        x, y, dst[0], dst[1], dst[2], dst[3], src[0], src[1], src[2]);
                ok2 = 0;
                break;
            }
        }
    }
    CHECK(ok2, "RGB888 bpp=24 NoneSkipLast decodes exact RGB pixels with alpha=255");

    CGContextRelease(ctx2);
    CGImageRelease(img2);
    CGDataProviderRelease(prov2);
    free(out2);
    free(rgb);
    CGColorSpaceRelease(cs);

    if (g_fails != 0) {
        fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
        return 1;
    }
    printf("ALL O2IMAGE RGBX CHECKS PASSED\n");
    return 0;
}
