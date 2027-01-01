// PNG files are generated in the test directory by image_fixtures.py.
#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static const UInt8 rgba[] = {255,0,0,255, 15,26,100,128, 0,0,0,0, 0,0,255,255};

static int check_file(const char *path, CGImageAlphaInfo alpha, const UInt8 expected[16])
{
    CGDataProviderRef source = CGDataProviderCreateWithFilename(path);
    REQUIRE(source);
    CGImageRef image = CGImageCreateWithPNGDataProvider(source, NULL, true, kCGRenderingIntentPerceptual);
    CGDataProviderRelease(source);
    REQUIRE(image && CGImageGetWidth(image) == 2 && CGImageGetHeight(image) == 2);
    REQUIRE(CGImageGetBitsPerPixel(image) == 32 && CGImageGetBitsPerComponent(image) == 8);
    REQUIRE(CGImageGetBytesPerRow(image) == 8 && CGImageGetShouldInterpolate(image));
    REQUIRE(CGImageGetRenderingIntent(image) == kCGRenderingIntentPerceptual && !CGImageGetDecode(image));
    REQUIRE(CGColorSpaceGetModel(CGImageGetColorSpace(image)) == kCGColorSpaceModelRGB);
    REQUIRE(CGImageGetBitmapInfo(image) == (kCGBitmapByteOrder32Big | alpha));
    CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(image));
    CGImageRef column = CGImageCreateWithImageInRect(image, CGRectMake(1, 0, 1, 2));
    CGImageRelease(image);
    REQUIRE(data && CFDataGetLength(data) == 16 && !memcmp(CFDataGetBytePtr(data), expected, 16));
    CFRelease(data);
    REQUIRE(column);
    UInt8 pixels[8];
    vImage_Buffer output = {pixels, 0, 0, 4};
    vImage_CGImageFormat format = {0};
    REQUIRE(!vImageBuffer_InitWithCGImage(&output, &format, NULL, column, kvImageNoAllocate));
    CGColorSpaceRelease(format.colorSpace);
    CGImageRelease(column);
    REQUIRE(output.width == 1 && output.height == 2);
    REQUIRE(!memcmp(pixels, expected + 4, 4) && !memcmp(pixels + 4, expected + 12, 4));
    return 0;
}

static void released(void *info, const void *bytes, size_t size)
{
    if (bytes && size)
        ++*(int *)info;
}

static int test_memory(void)
{
    CGDataProviderRef file = CGDataProviderCreateWithFilename("图像 #2.png");
    CFDataRef data = CGDataProviderCopyData(file);
    CGDataProviderRelease(file);
    REQUIRE(data && CFDataGetLength(data) > 8);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    size_t size = CFDataGetLength(data);
    for (size_t n = 0; n < size; ++n) {
        CGDataProviderRef truncated = CGDataProviderCreateWithData(NULL, bytes, n, NULL);
        REQUIRE(truncated && !CGImageCreateWithPNGDataProvider(truncated, NULL, false, 0));
        CGDataProviderRelease(truncated);
    }
    int calls = 0;
    CGDataProviderRef source = CGDataProviderCreateWithData(&calls, bytes, size, released);
    REQUIRE(source && !CGImageCreateWithPNGDataProvider(source, (CGFloat[6]){0}, false, 0));
    REQUIRE(!CGImageCreateWithPNGDataProvider(source, NULL, false, -1));
    REQUIRE(!CGImageCreateWithPNGDataProvider(source, NULL, false, 5));
    REQUIRE(!CGImageCreateWithPNGDataProvider((CGDataProviderRef)data, NULL, false, 0));
    REQUIRE(!CGImageCreateWithPNGDataProvider(NULL, NULL, false, 0));
    CGImageRef image = CGImageCreateWithPNGDataProvider(source, NULL, false, 0);
    CGDataProviderRelease(source);
    REQUIRE(image && calls == 1 && !CGImageGetShouldInterpolate(image));
    CGDataProviderRef cf = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    CGImageRef other = CGImageCreateWithPNGDataProvider(cf, NULL, false, 0);
    CGDataProviderRelease(cf);
    REQUIRE(other);
    CGImageRelease(other);

    CGContextRef c = CGBitmapContextCreate(NULL, 2, 2, 8, 8, CGImageGetColorSpace(image),
                                           kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    CGContextDrawImage(c, CGRectMake(0, 0, 2, 2), image);
    CGImageRelease(image);
    REQUIRE(!memcmp(CGBitmapContextGetData(c), rgba, sizeof(rgba)) && calls == 1);
    CGContextRelease(c);
    return 0;
}

int main(void)
{
    const CGImageAlphaInfo a = kCGImageAlphaPremultipliedLast, x = kCGImageAlphaNoneSkipLast;
    REQUIRE(!check_file("图像 #2.png", a, rgba) && !check_file("adam7.png", a, rgba));
    REQUIRE(!check_file("rgb.png", x, (UInt8[]){0,1,2,255, 3,4,5,255, 6,7,8,255, 9,10,11,255}));
    REQUIRE(!check_file("gray.png", x, (UInt8[]){0,0,0,255, 255,255,255,255, 255,255,255,255, 0,0,0,255}));
    REQUIRE(!check_file("gray16.png", x, (UInt8[]){0,0,0,255, 1,1,1,255, 128,128,128,255, 255,255,255,255}));
    REQUIRE(!check_file("gray-alpha.png", a, (UInt8[]){127,127,127,127, 0,0,0,255, 0,0,0,0, 20,20,20,64}));
    REQUIRE(!check_file("palette.png", a, (UInt8[]){0,0,0,0, 0,127,0,127, 0,127,0,127, 0,0,0,0}));
    const char *bad[] = {"empty", "图像 #1.rgba", "bad-crc.png", "wide.png"};
    for (size_t i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
        CGDataProviderRef p = CGDataProviderCreateWithFilename(bad[i]);
        REQUIRE(p && !CGImageCreateWithPNGDataProvider(p, NULL, false, 0));
        CGDataProviderRelease(p);
    }
    REQUIRE(!test_memory());
    printf("CGPNG_OK\n");
    return 0;
}
