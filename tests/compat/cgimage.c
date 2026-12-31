#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

struct observation {
    const void *data;
    size_t size;
    int releases, reentered;
};

static void released(void *info, const void *data, size_t size)
{
    struct observation *state = info;
    state->data = data;
    state->size = size;
    ++state->releases;
    // A guest callback can call Core Graphics again, even during destruction.
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    state->reentered = CGColorSpaceGetModel(rgb) == kCGColorSpaceModelRGB;
    CGColorSpaceRelease(rgb);
}

static int test_lifetime(void)
{
    struct observation state = {0};
    uint8_t bytes[17] = {0}; // 2 x 2 with one padding byte between rows
    CGDataProviderRef provider = CGDataProviderCreateWithData(&state, bytes, sizeof(bytes), released);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    REQUIRE(provider && space && kCGColorSpaceSRGB);
    REQUIRE(CGColorSpaceRetain(space) == space && CGDataProviderRetain(provider) == provider);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);

    CGBitmapInfo info = kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little;
    CGImageRef image = CGImageCreate(2, 2, 8, 32, 9, space, info, provider, NULL, true,
                                     kCGRenderingIntentPerceptual);
    REQUIRE(image && CGImageRetain(image) == image);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    CGImageRelease(image);
    REQUIRE(!state.releases);
    REQUIRE(CGImageGetWidth(image) == 2 && CGImageGetHeight(image) == 2);
    REQUIRE(CGImageGetBitsPerComponent(image) == 8 && CGImageGetBitsPerPixel(image) == 32);
    REQUIRE(CGImageGetBytesPerRow(image) == 9 && CGImageGetBitmapInfo(image) == info);
    REQUIRE(CGImageGetAlphaInfo(image) == kCGImageAlphaPremultipliedFirst);
    REQUIRE(CGImageGetShouldInterpolate(image) && !CGImageIsMask(image));
    REQUIRE(!CGImageGetDecode(image) && CGImageGetRenderingIntent(image) == kCGRenderingIntentPerceptual);
    REQUIRE(CGImageGetDataProvider(image) == provider && CGImageGetColorSpace(image) == space);
    REQUIRE(CGColorSpaceGetModel(space) == kCGColorSpaceModelRGB && CGColorSpaceGetNumberOfComponents(space) == 3);

    CGImageRef copy = CGImageCreateCopy(image);
    CGImageRelease(image);
    REQUIRE(copy && !state.releases && CGImageGetBytesPerRow(copy) == 9);
    CGDataProviderRef saved = CGDataProviderRetain(CGImageGetDataProvider(copy));
    CGImageRelease(copy);
    REQUIRE(saved && !state.releases);
    CGDataProviderRelease(saved);
    REQUIRE(state.releases == 1 && state.data == bytes && state.size == sizeof(bytes) && state.reentered);
    return 0;
}

static int test_invalid(void)
{
    struct observation state = {0};
    uint8_t bytes[16] = {0};
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef p = CGDataProviderCreateWithData(&state, bytes, sizeof(bytes), released);
    REQUIRE(rgb && p);
    REQUIRE(!CGDataProviderCreateWithData(&state, NULL, 16, released));
    REQUIRE(!CGColorSpaceCreateWithName(NULL) && !CGColorSpaceCreateWithName((CFStringRef)bytes));
    const unsigned info = kCGImageAlphaLast;
    const CGFloat decode[6] = {0,1,0,1,0,1};
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, NULL, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, rgb, info, NULL, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, (CGColorSpaceRef)p, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, rgb, info, (CGDataProviderRef)bytes, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, rgb, info, p, decode, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, rgb, info, p, NULL, false, 5));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 7, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 9, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, rgb, kCGImageAlphaOnly, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 8, rgb, info | kCGBitmapFloatComponents, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(2, 2, 8, 24, 8, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(0, 1, 8, 32, 8, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(1, 0, 8, 32, 8, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(SIZE_MAX, 1, 8, 32, 8, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(1, SIZE_MAX, 8, 32, 4, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageCreate(1, 2, 8, 32, SIZE_MAX, rgb, info, p, NULL, false, 0));
    REQUIRE(!CGImageRetain((CGImageRef)p) && !CGImageGetWidth((CGImageRef)(uintptr_t)1));
    CGImageRelease((CGImageRef)p);
    CGImageRelease(NULL);
    REQUIRE(!state.releases);
    CGDataProviderRelease(p);
    CGColorSpaceRelease(rgb);
    REQUIRE(state.releases == 1 && state.data == bytes && state.size == sizeof(bytes));
    return 0;
}

int main(void)
{
    if (test_lifetime() || test_invalid())
        return 1;
    printf("CGIMAGE_OK\n");
    return 0;
}
