// Crop in image row order, then consume the result through the public ABI.
#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

// Three distinct rows, each with three padding bytes except the last.
static const UInt8 pixels[] = {
    1,2,3,255,    4,5,6,255,    7,8,9,255,    10,11,12,255, 91,92,93,
    13,14,15,255, 16,17,18,255, 19,20,21,255, 22,23,24,255, 94,95,96,
    25,26,27,255, 28,29,30,255, 31,32,33,255, 34,35,36,255,
};

static CGImageRef source(CGDataProviderReleaseDataCallback release, void *info, CGBitmapInfo layout)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef p = CGDataProviderCreateWithData(info, pixels, sizeof(pixels), release);
    CGImageRef image = CGImageCreate(4, 3, 8, 32, 19, space, layout, p, NULL, true,
                                     kCGRenderingIntentPerceptual);
    CGDataProviderRelease(p);
    CGColorSpaceRelease(space);
    return image;
}

static int check_region(CGImageRef image, CGRect r, size_t x, size_t y, size_t w, size_t h)
{
    CGImageRef crop = CGImageCreateWithImageInRect(image, r);
    REQUIRE(crop && CGImageGetWidth(crop) == w && CGImageGetHeight(crop) == h);
    REQUIRE(CGImageGetBytesPerRow(crop) == 4*w && CGImageGetBitsPerPixel(crop) == 32);
    REQUIRE(CGImageGetBitsPerComponent(crop) == 8 && !CGImageIsMask(crop) && !CGImageGetDecode(crop));
    REQUIRE(CGImageGetColorSpace(crop) == CGImageGetColorSpace(image));
    REQUIRE(CGImageGetBitmapInfo(crop) == CGImageGetBitmapInfo(image));
    REQUIRE(CGImageGetAlphaInfo(crop) == CGImageGetAlphaInfo(image));
    REQUIRE(CGImageGetShouldInterpolate(crop) && CGImageGetRenderingIntent(crop) == kCGRenderingIntentPerceptual);
    CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(crop));
    vImage_CGImageFormat format = {0};
    vImage_Buffer b;
    REQUIRE(!vImageBuffer_InitWithCGImage(&b, &format, NULL, crop, 0));
    CGImageRelease(crop);
    REQUIRE(data && CFDataGetLength(data) == (CFIndex)(4*w*h));
    REQUIRE(b.width == w && b.height == h && b.rowBytes == 4*w);
    REQUIRE(format.bitmapInfo == CGImageGetBitmapInfo(image) && format.colorSpace == CGImageGetColorSpace(image));
    for (size_t row = 0; row < h; ++row) {
        const UInt8 *expected = pixels + (y+row)*19 + x*4;
        REQUIRE(!memcmp(CFDataGetBytePtr(data) + row*4*w, expected, 4*w));
        REQUIRE(!memcmp((UInt8 *)b.data + row*b.rowBytes, expected, 4*w));
    }
    free(b.data);
    CGColorSpaceRelease(format.colorSpace);
    CFRelease(data);
    return 0;
}

static int test_regions(void)
{
    CGImageRef image = source(NULL, NULL, kCGImageAlphaLast);
    REQUIRE(image);
    CFDictionaryRef saved = CGRectCreateDictionaryRepresentation(CGRectMake(1.75, 0.25, 1.5, 1));
    CGRect restored;
    REQUIRE(saved && CGRectMakeWithDictionaryRepresentation(saved, &restored));
    CFRelease(saved);
    REQUIRE(!check_region(image, restored, 1, 0, 3, 2));
    REQUIRE(!check_region(image, CGRectMake(-2.5, -3, 3.6, 3.2), 0, 0, 2, 1));
    REQUIRE(!check_region(image, CGRectMake(3.9, 2.9, 12, 6), 3, 2, 1, 1));
    REQUIRE(!check_region(image, CGRectMake(4, 3, -2.5, -1.5), 1, 1, 3, 2));
    REQUIRE(!check_region(image, CGRectInfinite, 0, 0, 4, 3));
    REQUIRE(!check_region(image, CGRectMake(2, 1, __DBL_MAX__, __DBL_MAX__), 2, 1, 2, 2));
    const CGFloat inf = __builtin_inf(), nan = __builtin_nan("");
    const CGRect invalid[] = {
        CGRectZero, CGRectNull, {{4,0},{3,1}}, {{0,3},{1,4}}, {{-2,-1},{2,1}},
        {{1,1},{0,2}}, {{1,2},{2,0}}, {{nan,0},{1,1}}, {{0,-inf},{1,1}},
        {{0,0},{inf,1}}, {{0,0},{1,nan}}, {{1e300,0},{1e300,1}},
    };
    for (size_t i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i)
        REQUIRE(!CGImageCreateWithImageInRect(image, invalid[i]));
    REQUIRE(!CGImageCreateWithImageInRect(NULL, CGRectInfinite));
    REQUIRE(!CGImageCreateWithImageInRect((CGImageRef)(uintptr_t)1, CGRectInfinite));
    REQUIRE(!CGImageCreateWithImageInRect((CGImageRef)CGImageGetDataProvider(image), CGRectInfinite));
    CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(image));
    REQUIRE(CFGetRetainCount(image) == 1 && data && CFDataGetLength(data) == sizeof(pixels));
    REQUIRE(!memcmp(CFDataGetBytePtr(data), pixels, sizeof(pixels)));
    CFRelease(data);
    CGImageRelease(image);
    return 0;
}

static void released(void *info, const void *data, size_t size)
{
    int *count = info;
    *count += data == pixels && size == sizeof(pixels) ? 1 : 100;
}

static int test_lifetime(void)
{
    int releases = 0;
    CGImageRef image = source(released, &releases, kCGImageAlphaLast);
    CGImageRef first = CGImageCreateWithImageInRect(image, CGRectMake(1, 1, 3, 2));
    REQUIRE(first && CFGetRetainCount(image) == 2);
    CGImageRelease(image);
    CGImageRef last = CGImageCreateWithImageInRect(first, CGRectMake(1, 1, 4, 4));
    REQUIRE(last && !releases && CFGetRetainCount(first) == 2);
    CFRelease(first);
    CGImageRef copy = CGImageCreateCopy(last);
    CGImageRelease(last);
    REQUIRE(copy && !releases && CGImageGetWidth(copy) == 2 && CGImageGetHeight(copy) == 1);
    CGDataProviderRef saved = CGDataProviderRetain(CGImageGetDataProvider(copy));
    CGImageRelease(copy);
    REQUIRE(saved && !releases);
    CFDataRef data = CGDataProviderCopyData(saved);
    CGDataProviderRelease(saved);
    REQUIRE(releases == 1 && data && CFDataGetLength(data) == 8);
    REQUIRE(!memcmp(CFDataGetBytePtr(data), pixels + sizeof(pixels) - 8, 8));
    CFRelease(data);
    return 0;
}

static int test_layouts(void)
{
    const CGBitmapInfo orders[] = {0, kCGBitmapByteOrder32Little, kCGBitmapByteOrder32Big};
    for (int order = 0; order < 3; ++order) {
        for (unsigned alpha = kCGImageAlphaPremultipliedLast; alpha <= kCGImageAlphaNoneSkipFirst; ++alpha) {
            CGImageRef image = source(NULL, NULL, orders[order] | alpha);
            REQUIRE(image && !check_region(image, CGRectMake(2, 1, 2, 2), 2, 1, 2, 2));
            CGImageRelease(image);
        }
    }
    return 0;
}

static int test_contiguous(void)
{
    const UInt8 input[] = {1,2,3,4, 5,6,7,8, 9,10,11,12, 13,14,15,16, 17,18,19,20, 21,22,23,24, 99};
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    for (int extra = 0; extra <= 1; ++extra) {
        CGDataProviderRef p = CGDataProviderCreateWithData(NULL, input, 24 + extra, NULL);
        CGImageRef image = CGImageCreate(2, 3, 8, 32, 8, space, kCGImageAlphaLast, p, NULL, false, 0);
        CGDataProviderRelease(p);
        CGImageRef full = CGImageCreateWithImageInRect(image, CGRectInfinite);
        CGImageRelease(image);
        REQUIRE(full);
        CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(full));
        REQUIRE(data && CFDataGetLength(data) == 24 && !memcmp(CFDataGetBytePtr(data), input, 24));
        CFRelease(data);
        CGImageRef rows = CGImageCreateWithImageInRect(full, CGRectMake(0, 1, 2, 2));
        CGImageRelease(full);
        REQUIRE(rows && CGImageGetBytesPerRow(rows) == 8);
        data = CGDataProviderCopyData(CGImageGetDataProvider(rows));
        CGImageRelease(rows);
        REQUIRE(data && CFDataGetLength(data) == 16 && !memcmp(CFDataGetBytePtr(data), input + 8, 16));
        CFRelease(data);
    }
    CGColorSpaceRelease(space);
    return 0;
}

static int test_draw(void)
{
    // Straight RGBA with two padding bytes, cropped to the rightmost column.
    const UInt8 input[] = {1,2,3,255, 255,0,0,128, 90,91, 4,5,6,255, 0,0,255,255};
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef p = CGDataProviderCreateWithData(NULL, input, sizeof(input), NULL);
    CGImageRef image = CGImageCreate(2, 2, 8, 32, 10, space, kCGImageAlphaLast, p, NULL, false, 0);
    CGDataProviderRelease(p);
    CGImageRef crop = CGImageCreateWithImageInRect(image, CGRectMake(1, 0, 1, 2));
    CGImageRelease(image);
    REQUIRE(crop && !CGImageGetShouldInterpolate(crop));
    CGBitmapInfo bgra = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
    vImage_CGImageFormat format = {8, 32, space, bgra, 0, NULL, 0};
    UInt8 out[10];
    memset(out, 77, sizeof(out));
    vImage_Buffer b = {out, 0, 0, 5};
    REQUIRE(!vImageBuffer_InitWithCGImage(&b, &format, NULL, crop, kvImageNoAllocate));
    REQUIRE(b.width == 1 && b.height == 2 && b.rowBytes == 5);
    REQUIRE(!memcmp(out, (UInt8[]){0,0,128,128,77, 255,0,0,255,77}, 10));
    CGContextRef c = CGBitmapContextCreate(NULL, 2, 4, 8, 0, space, bgra);
    CGColorSpaceRelease(space);
    REQUIRE(c);
    CGContextDrawImage(c, CGRectMake(0, 0, 2, 4), crop);
    CGImageRelease(crop);
    const UInt8 *result = CGBitmapContextGetData(c);
    for (int i = 0; i < 8; ++i)
        REQUIRE(!memcmp(result + i*4, out + (i < 4 ? 0 : 5), 4));
    CGContextRelease(c);
    return 0;
}

int main(void)
{
    if (test_regions() || test_lifetime() || test_layouts() || test_contiguous() || test_draw())
        return 1;
    printf("CGIMAGE_CROP_OK\n");
    return 0;
}
