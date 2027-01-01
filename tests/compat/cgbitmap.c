// Exercise drawing and ownership through the public Darwin x86_64 ABI.
#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static const CGBitmapInfo bgra = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;

struct owner {
    void *data;
    CGContextRef context;
    int calls;
};

static void release_pixels(void *info, void *data)
{
    struct owner *owner = info;
    if (!owner || data != owner->data || CFGetTypeID(owner->context) || CGContextRetain(owner->context))
        return;
    ++owner->calls;
    free(data);
}

static void observe_pixels(void *info, void *data)
{
    struct owner *owner = info;
    if (owner && owner->data == data && ((uint8_t *)data)[0] == 57)
        ++owner->calls;
}

static int test_release(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    struct owner owner = {0};
    CGContextRef c = CGBitmapContextCreateWithData(NULL, 2, 2, 8, 0, space, bgra, observe_pixels, &owner);
    REQUIRE(c && !owner.calls);
    owner.data = CGBitmapContextGetData(c);
    REQUIRE(owner.data);
    ((uint8_t *)owner.data)[0] = 57;
    CGContextRelease(c);
    REQUIRE(owner.calls == 1);

    // On failure, the original non-NULL buffer goes back to the callback.
    uint8_t bytes[16] = {57};
    owner.data = bytes;
    REQUIRE(!CGBitmapContextCreateWithData(bytes, 2, 2, 8, 7, space, bgra, observe_pixels, &owner));
    REQUIRE(owner.calls == 2 && CFGetRetainCount(space) == 1);
    REQUIRE(!CGBitmapContextCreateWithData(bytes, 2, 2, 8, 8, space, kCGImageAlphaLast,
                                            observe_pixels, &owner));
    REQUIRE(owner.calls == 3 && CFGetRetainCount(space) == 1);
    CGColorSpaceRelease(space);
    return 0;
}

static int test_snapshot(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    REQUIRE(space);
    struct owner owner = {.data = calloc(3, 15)};
    if (!owner.data)
        CGColorSpaceRelease(space);
    REQUIRE(owner.data);
    CGContextRef c = CGBitmapContextCreateWithData(owner.data, 3, 3, 8, 15, space, bgra,
                                                   release_pixels, &owner);
    owner.context = c;
    REQUIRE(c && CFGetTypeID(c) == CGContextGetTypeID());
    CGColorSpaceRelease(space);
    REQUIRE(CGBitmapContextGetColorSpace(c) == space);
    REQUIRE(CGBitmapContextGetWidth(c) == 3 && CGBitmapContextGetHeight(c) == 3);
    REQUIRE(CGBitmapContextGetBitsPerComponent(c) == 8 && CGBitmapContextGetBitsPerPixel(c) == 32);
    REQUIRE(CGBitmapContextGetBytesPerRow(c) == 15 && CGBitmapContextGetBitmapInfo(c) == bgra);
    REQUIRE(CGBitmapContextGetAlphaInfo(c) == kCGImageAlphaPremultipliedFirst);
    REQUIRE(CGAffineTransformEqualToTransform(CGContextGetCTM(c), CGAffineTransformIdentity));
    uint8_t *bytes = CGBitmapContextGetData(c);
    REQUIRE(bytes == owner.data);
    for (int i = 0; i < 3; ++i)
        memset(bytes + 15*i + 12, 99, 3);
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(-2, 0, 5, 2));
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 1, 0);
    CGContextScaleCTM(c, 2, 1);
    CGContextSetRGBFillColor(c, 0, 0, 1, 0.5);
    CGContextSetAlpha(c, 0.5);
    CGContextFillRect(c, CGRectMake(0, 1, 1, 2));
    CGContextSetAlpha(c, 0);
    CGContextClearRect(c, CGRectMake(0, 0, 1, 1));
    CGContextRestoreGState(c);
    CGContextFlush(c);
    CGContextSynchronize(c);
    const uint8_t raw[] = {
        0,0,0,0,     64,0,0,64,    64,0,0,64,    99,99,99,
        0,0,255,255, 64,0,191,255, 64,0,191,255, 99,99,99,
        0,0,255,255, 0,0,0,0,      0,0,0,0,      99,99,99,
    };
    REQUIRE(!memcmp(bytes, raw, sizeof(raw)));
    CGImageRef image = CGBitmapContextCreateImage(c);
    REQUIRE(image && CGImageGetColorSpace(image) == space && CGImageGetBytesPerRow(image) == 15);
    REQUIRE(CGImageGetBitmapInfo(image) == bgra && CGImageGetWidth(image) == 3 && CGImageGetHeight(image) == 3);
    CGContextFillRect(c, CGRectMake(0, 2, 1, 1));
    REQUIRE(!memcmp(bytes, raw + 15, 4)); // Restored opaque red.
    memset(bytes, 42, sizeof(raw));
    CGContextSaveGState(c); // Unbalanced saves must be reclaimed before the callback.
    REQUIRE(CFRetain(c) == c);
    CGContextRelease(c);
    REQUIRE(!owner.calls);
    CFRelease(c);
    REQUIRE(owner.calls == 1);

    CFDataRef copy = CGDataProviderCopyData(CGImageGetDataProvider(image));
    REQUIRE(copy && CFDataGetLength(copy) == sizeof(raw) && !memcmp(CFDataGetBytePtr(copy), raw, sizeof(raw)));
    CFRelease(copy);
    uint8_t output[36];
    vImage_Buffer out = {output, 0, 0, 12};
    vImage_CGImageFormat rgba = {8, 32, NULL, kCGImageAlphaLast, 0, NULL, kCGRenderingIntentDefault};
    REQUIRE(!vImageBuffer_InitWithCGImage(&out, &rgba, NULL, image, kvImageNoAllocate));
    CGImageRelease(image);
    REQUIRE(owner.calls == 1 && out.width == 3 && out.height == 3 && out.rowBytes == 12);
    const uint8_t straight[] = {
        0,0,0,0,     0,0,255,64,   0,0,255,64,
        255,0,0,255, 191,0,64,255, 191,0,64,255,
        255,0,0,255, 0,0,0,0,      0,0,0,0,
    };
    REQUIRE(!memcmp(output, straight, sizeof(output)));
    return 0;
}

static int test_layouts(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    const CGBitmapInfo orders[] = {0, kCGBitmapByteOrder32Big, kCGBitmapByteOrder32Little};
    const CGBitmapInfo alphas[] = {kCGImageAlphaPremultipliedLast, kCGImageAlphaPremultipliedFirst,
                                   kCGImageAlphaNoneSkipLast, kCGImageAlphaNoneSkipFirst};
    // Memory order for an opaque yellow pixel. X bytes belong to the caller.
    const Pixel_8888 expected[][2] = {
        {{255,255,0,255}, {255,0,255,255}}, {{255,255,255,0}, {0,255,255,255}},
        {{255,255,0,37},  {37,0,255,255}},  {{37,255,255,0},  {0,255,255,37}},
    };
    for (int a = 0; a < 4; ++a) {
        for (int o = 0; o < 3; ++o) {
            uint8_t buffer[23];
            memset(buffer, 37, sizeof(buffer));
            CGContextRef c = CGBitmapContextCreate(buffer + 1, 2, 2, 8, 11, space, orders[o] | alphas[a]);
            REQUIRE(c && CGBitmapContextGetData(c) == buffer + 1);
            CGContextSetRGBFillColor(c, 1, 1, 0, 1);
            CGContextFillRect(c, CGRectMake(1, 0, 1, 1));
            REQUIRE(!memcmp(buffer + 16, expected[a][o == 2], 4));
            CGContextRelease(c);
            for (int i = 0; i < 23; ++i)
                REQUIRE((i >= 16 && i < 20) || buffer[i] == 37);
        }
    }
    CGColorSpaceRelease(space);
    return 0;
}

static CGImageRef source_image(CGColorSpaceRef space, bool interpolate)
{
    // A straight-alpha source with a short last row and distinct corners.
    static const uint8_t bytes[] = {255,0,0,255, 0,255,0,128, 7,
                                    0,0,255,255, 1,2,3,0};
    CGDataProviderRef p = CGDataProviderCreateWithData(NULL, bytes, sizeof(bytes), NULL);
    CGImageRef image = CGImageCreate(2, 2, 8, 32, 9, space, kCGImageAlphaLast, p,
                                     NULL, interpolate, kCGRenderingIntentDefault);
    CGDataProviderRelease(p);
    return image;
}

static int test_interpolation(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGImageRef sharp = source_image(space, false);
    CGImageRef smooth = source_image(space, true);
    uint8_t default_sharp[36], high_sharp[36], high_smooth[36], none_smooth[36];
    CGContextRef c = CGBitmapContextCreate(NULL, 3, 3, 8, 0, space, bgra);
    REQUIRE(space && sharp && smooth && c);

    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationDefault);
    CGContextDrawImage(c, CGRectMake(0, 0, 3, 3), sharp);
    memcpy(default_sharp, CGBitmapContextGetData(c), sizeof(default_sharp));

    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationHigh);
    CGContextClearRect(c, CGRectMake(0, 0, 3, 3));
    CGContextDrawImage(c, CGRectMake(0, 0, 3, 3), sharp);
    memcpy(high_sharp, CGBitmapContextGetData(c), sizeof(high_sharp));
    REQUIRE(!memcmp(default_sharp, high_sharp, sizeof(default_sharp)));

    CGContextClearRect(c, CGRectMake(0, 0, 3, 3));
    CGContextDrawImage(c, CGRectMake(0, 0, 3, 3), smooth);
    memcpy(high_smooth, CGBitmapContextGetData(c), sizeof(high_smooth));
    CGContextSetInterpolationQuality(c, kCGInterpolationNone);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationNone);
    CGContextClearRect(c, CGRectMake(0, 0, 3, 3));
    CGContextDrawImage(c, CGRectMake(0, 0, 3, 3), smooth);
    memcpy(none_smooth, CGBitmapContextGetData(c), sizeof(none_smooth));
    REQUIRE(memcmp(high_smooth, none_smooth, sizeof(high_smooth)) != 0);
    for (size_t i = 0; i < sizeof(none_smooth); i += 4) {
        const uint8_t *p = none_smooth + i;
        bool known = !memcmp(p, (uint8_t[]){0, 0, 255, 255}, 4) ||
                     !memcmp(p, (uint8_t[]){0, 128, 0, 128}, 4) ||
                     !memcmp(p, (uint8_t[]){255, 0, 0, 255}, 4) ||
                     !memcmp(p, (uint8_t[]){0, 0, 0, 0}, 4);
        REQUIRE(known);
    }

    CGContextRelease(c);
    CGImageRelease(smooth);
    CGImageRelease(sharp);
    CGColorSpaceRelease(space);
    return 0;
}

static int test_draw(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 4, 4, 8, 0, space, bgra);
    CGImageRef image = source_image(space, false);
    REQUIRE(c && image && CGBitmapContextGetBytesPerRow(c) == 16);
    uint8_t *bytes = CGBitmapContextGetData(c);
    REQUIRE(bytes && !memcmp(bytes, (uint8_t[64]){0}, 64));
    // Page-based calls and close must leave this destination usable.
    CGContextBeginPage(c, NULL);
    CGPDFContextEndPage(c);
    CGPDFContextClose(c);
    CGContextSetGrayFillColor(c, 1, 0);
    CGContextDrawImage(c, CGRectMake(0, 0, 4, 4), image);
    const Pixel_8888 corners[] = {{0,0,255,255}, {0,128,0,128}, {255,0,0,255}, {0,0,0,0}};
    for (int i = 0; i < 16; ++i)
        REQUIRE(!memcmp(bytes + 4*i, corners[2*(i / 8) + (i % 4) / 2], 4));

    CGContextClearRect(c, CGRectMake(4, 4, -4, -4));
    REQUIRE(!memcmp(bytes, (uint8_t[64]){0}, 64));
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 3, 1);
    CGContextRotateCTM(c, 1.5707963267948966);
    CGContextDrawImage(c, CGRectMake(0, 0, 2, 2), image);
    CGContextRestoreGState(c);
    REQUIRE(!memcmp(bytes + 20, corners[1], 4) && !memcmp(bytes + 24, corners[3], 4));
    REQUIRE(!memcmp(bytes + 36, corners[0], 4) && !memcmp(bytes + 40, corners[2], 4));
    // Hold the pointer across draws and change the background directly.
    memset(bytes, 255, 64);
    CGContextSetAlpha(c, 0.5);
    CGContextDrawImage(c, CGRectMake(-1, 0, 2, 2), image);
    REQUIRE(!memcmp(bytes + 32, (uint8_t[]){191,255,191,255}, 4));
    REQUIRE(!memcmp(bytes + 48, (uint8_t[]){255,255,255,255}, 4));
    CGImageRelease(image);
    image = source_image(space, true);
    CGContextSetAlpha(c, 1);
    CGContextClearRect(c, CGRectMake(0, 0, 4, 4));
    CGContextDrawImage(c, CGRectMake(0, 0, 3, 3), image);
    CGImageRelease(image);
    REQUIRE(!memcmp(bytes + 16, corners[0], 4));
    REQUIRE(bytes[32] >= 126 && bytes[32] <= 129 && bytes[34] >= 126 && bytes[34] <= 129);
    REQUIRE(bytes[33] == 0 && bytes[35] == 255);
    CGImageRef copy = CGBitmapContextCreateImage(c);
    REQUIRE(copy);
    CGContextRelease(c);
    CGContextRef other = CGBitmapContextCreate(NULL, 4, 4, 8, 17, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    REQUIRE(other);
    CGContextDrawImage(other, CGRectMake(0, 0, 4, 4), copy);
    CGImageRelease(copy);
    bytes = CGBitmapContextGetData(other);
    REQUIRE(!memcmp(bytes + 17, (uint8_t[]){255,0,0,255}, 4));
    // Staging must pick up external writes too, even with an odd stride.
    memset(bytes, 255, 4);
    CGContextSetGrayFillColor(other, 0, 0.5);
    CGContextFillRect(other, CGRectMake(0, 3, 1, 1));
    REQUIRE(!memcmp(bytes, (uint8_t[]){127,127,127,255}, 4));
    CGContextRelease(other);
    return 0;
}

static int test_invalid(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    uint8_t bytes[16] = {0};
    const unsigned bad[] = {0, kCGImageAlphaFirst, kCGImageAlphaLast, kCGImageAlphaOnly,
                            bgra | kCGBitmapFloatComponents, bgra | 0x80, 0x1001, 0x3001, 0x7002};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        REQUIRE(!CGBitmapContextCreate(bytes, 2, 2, 8, 8, space, bad[i]));
    REQUIRE(!CGBitmapContextCreate(bytes, 2, 2, 8, 7, space, bgra));
    REQUIRE(!CGBitmapContextCreate(bytes, 2, 2, 8, 0, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 0, 1, 8, 0, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 1, 0, 8, 0, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 1, 1, 16, 0, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, SIZE_MAX, 1, 8, 0, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 1, SIZE_MAX, 8, 0, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 1, 2, 8, SIZE_MAX, space, bgra));
    REQUIRE(!CGBitmapContextCreate((void *)(UINTPTR_MAX - 4), 2, 1, 8, 8, space, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 1, 1, 8, 0, NULL, bgra));
    REQUIRE(!CGBitmapContextCreate(NULL, 1, 1, 8, 0, (CGColorSpaceRef)bytes, bgra));
    CGContextRef wrong = (CGContextRef)space;
    REQUIRE(!CGBitmapContextGetData(wrong) && !CGBitmapContextGetWidth(NULL));
    REQUIRE(!CGBitmapContextGetHeight((CGContextRef)(uintptr_t)1) && !CGBitmapContextGetAlphaInfo(wrong));
    REQUIRE(!CGBitmapContextCreateImage(wrong) && !CGBitmapContextGetColorSpace(wrong));
    CGContextClearRect(wrong, CGRectMake(0, 0, 2, 2));
    CGContextRef c = CGBitmapContextCreate(bytes, 2, 2, 8, 8, space, bgra);
    CGImageRef image = source_image(space, false);
    REQUIRE(c && image);
    CGRect all = CGRectMake(0, 0, 2, 2);
    CGContextDrawImage(c, all, (CGImageRef)space);
    CGContextDrawImage(c, all, NULL);
    CGContextDrawImage(c, CGRectMake(0, 0, __builtin_inf(), 2), image);
    CGContextDrawImage(c, CGRectMake(0, 0, 0, 1), image);
    CGContextSaveGState(c);
    CGContextScaleCTM(c, 0, 1);
    CGContextDrawImage(c, all, image);
    CGContextRestoreGState(c);
    REQUIRE(!memcmp(bytes, (uint8_t[16]){0}, 16));
    CGContextFillRect(c, all);
    REQUIRE(bytes[3] == 255 && bytes[15] == 255);
    CGImageRelease(image);
    CGContextRelease(c);
    CGColorSpaceRelease(space);
    return 0;
}

static int draw_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGRect box = CGRectMake(0, 0, 32, 24);
    CGContextRef pdf = CGPDFContextCreate(sink, &box, NULL);
    CGDataConsumerRelease(sink);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 8, 6, 8, 0, space, bgra);
    CGColorSpaceRelease(space);
    REQUIRE(pdf && c && !CGBitmapContextGetData(pdf) && !CGBitmapContextCreateImage(pdf));
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 3, 8, 3));
    CGContextSetRGBFillColor(c, 0, 0, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 4, 3));
    CGImageRef image = CGBitmapContextCreateImage(c);
    REQUIRE(image);
    CGContextRelease(c);
    CGContextDrawImage(pdf, box, image);
    CGContextBeginPage(pdf, NULL);
    CGContextTranslateCTM(pdf, 3, 2);
    CGContextDrawImage(pdf, CGRectMake(1, 2, 8, 6), image);
    CGContextSetAlpha(pdf, 0.5);
    CGContextDrawImage(pdf, CGRectMake(17, 8, 8, 6), image);
    CGImageRef crop = CGImageCreateWithImageInRect(image, CGRectMake(2, 2, 5, 4));
    CGImageRelease(image);
    REQUIRE(crop);
    CGContextFlush(pdf);
    CGContextSynchronize(pdf);
    REQUIRE(!CFDataGetLength(data));
    CGContextSetAlpha(pdf, 1);
    CGContextFillRect(pdf, CGRectMake(10, 1, 4, 5)); // Must be outside both image clips.
    CGContextEndPage(pdf);
    CGContextBeginPage(pdf, NULL);
    // One red row above three rows of blue and transparent pixels.
    // The translation survives the page change. Release before PDF output.
    CGContextDrawImage(pdf, CGRectMake(1, 2, 5, 4), crop);
    CGImageRelease(crop);
    CGContextRelease(pdf);
    REQUIRE(CFDataGetLength(data) > 10);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    for (CFIndex i = 0, n = CFDataGetLength(data); i < n; ++i)
        REQUIRE(printf("%c", bytes[i]) == 1);
    CFRelease(data);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "images"))
        return draw_pdf();
    if (argc != 1 || test_snapshot() || test_release() || test_layouts() || test_interpolation() ||
        test_draw() || test_invalid())
        return 1;
    printf("CGBITMAP_OK\n");
    return 0;
}
