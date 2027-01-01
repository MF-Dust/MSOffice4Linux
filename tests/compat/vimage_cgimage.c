#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static vImage_CGImageFormat format(CGBitmapInfo info)
{
    return (vImage_CGImageFormat){8, 32, NULL, info, 0, NULL, kCGRenderingIntentDefault};
}

static CGImageRef create_image(const void *data, size_t size, size_t width, size_t height,
                               size_t stride, CGBitmapInfo info)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, data, size, NULL);
    CGImageRef image = CGImageCreate(width, height, 8, 32, stride, space, info, provider,
                                     NULL, false, kCGRenderingIntentRelativeColorimetric);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(space);
    return image;
}

static int test_passthrough(void)
{
    // Missing final padding must never be read. The unused byte in each
    // RGBX pixel must survive a native copy even when it isn't 255.
    const uint8_t bytes[] = {12,34,56,7, 91,92, 78,90,12,13};
    CGImageRef image = create_image(bytes, sizeof(bytes), 1, 2, 6, kCGImageAlphaNoneSkipLast);
    REQUIRE(image);
    vImage_CGImageFormat native = {0};
    vImage_Buffer b;
    REQUIRE(!vImageBuffer_InitWithCGImage(&b, &native, NULL, image, kvImageNoFlags));
    REQUIRE(b.width == 1 && b.height == 2 && b.rowBytes == 6 && b.data && b.data != bytes);
    REQUIRE(!memcmp(b.data, bytes, 4) && !memcmp((uint8_t *)b.data + 6, bytes + 6, 4));
    REQUIRE(native.colorSpace == CGImageGetColorSpace(image));
    REQUIRE(native.bitsPerComponent == 8 && native.bitsPerPixel == 32);
    REQUIRE(native.bitmapInfo == kCGImageAlphaNoneSkipLast && !native.version && !native.decode);
    REQUIRE(native.renderingIntent == kCGRenderingIntentRelativeColorimetric);
    uint8_t storage[10];
    memset(storage, 99, sizeof(storage));
    vImage_Buffer reuse = {storage, 9, 9, 5};
    REQUIRE(!vImageBuffer_InitWithCGImage(&reuse, &native, NULL, image, kvImageNoAllocate));
    REQUIRE(reuse.width == 1 && reuse.height == 2 && reuse.data == storage && reuse.rowBytes == 5);
    REQUIRE(!memcmp(storage, (uint8_t[]){12,34,56,7,99,78,90,12,13,99}, sizeof(storage)));
    CGImageRelease(image);
    REQUIRE(CGColorSpaceGetModel(native.colorSpace) == kCGColorSpaceModelRGB);
    CGColorSpaceRelease(native.colorSpace);
    REQUIRE(!memcmp((uint8_t *)b.data + 6, bytes + 6, 4));
    free(b.data);
    return 0;
}

static int test_conversion(void)
{
    const uint8_t pixels[] = {10,40,80,85, 0,0,0,0, 71,72,73, 9,8,7,255, 3,64,117,128};
    CGImageRef image = create_image(pixels, sizeof(pixels), 2, 2, 11,
                                    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    REQUIRE(image);
    vImage_CGImageFormat rgba = format(kCGImageAlphaLast);
    vImage_Buffer b = {0};
    REQUIRE(!vImageBuffer_InitWithCGImage(&b, &rgba, NULL, image, kvImagePrintDiagnosticsToConsole));
    REQUIRE(b.data && b.rowBytes == 16 && b.width == 2 && b.height == 2);
    REQUIRE(!rgba.colorSpace);
    REQUIRE(!memcmp(b.data, (uint8_t[]){240,120,30,85, 0,0,0,0}, 8));
    REQUIRE(!memcmp((uint8_t *)b.data + b.rowBytes, (uint8_t[]){7,8,9,255, 233,128,6,128}, 8));
    free(b.data);

    vImage_CGImageFormat opaque = format(kCGImageAlphaNoneSkipFirst);
    opaque.colorSpace = CGColorSpaceCreateDeviceRGB();
    REQUIRE(opaque.colorSpace);
    const CGFloat background[] = {0.2, 0.4, 0.8};
    uint8_t out[18];
    memset(out, 44, sizeof(out));
    b = (vImage_Buffer){out, 0, 0, 9};
    REQUIRE(!vImageBuffer_InitWithCGImage(&b, &opaque, background, image, kvImageNoAllocate));
    REQUIRE(b.data == out && b.rowBytes == 9 && b.width == 2 && b.height == 2);
    REQUIRE(!memcmp(out, (uint8_t[]){255,114,108,146, 255,51,102,204, 44,
                                    255,7,8,9, 255,142,115,105, 44}, sizeof(out)));
    // Explicit color spaces are retained for the converter's lifetime.
    rgba.colorSpace = CGImageGetColorSpace(image);
    vImageConverterRef cv = vImageConverter_CreateWithCGImageFormat(&rgba, &opaque, NULL, 0, NULL);
    CGColorSpaceRelease(opaque.colorSpace);
    CGImageRelease(image);
    REQUIRE(cv && CGColorSpaceGetNumberOfComponents(rgba.colorSpace) == 3);
    REQUIRE(CGColorSpaceGetNumberOfComponents(opaque.colorSpace) == 3);
    Pixel_8888 p = {240,120,30,85};
    b = (vImage_Buffer){p,1,1,4};
    REQUIRE(!vImageConvert_AnyToAny(cv, &b, &b, NULL, 0));
    REQUIRE(!memcmp(p, (uint8_t[]){255,80,40,10}, 4));
    vImageConverter_Release(cv);
    return 0;
}

static int test_stride(void)
{
    // A different color space may require an aligned destination even
    // when the channel order is unchanged. Use distinct space instances.
    const uint8_t pixels[68] = {1,2,3,255};
    CGColorSpaceRef named = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGColorSpaceRef generic = CGColorSpaceCreateWithName(kCGColorSpaceGenericRGB);
    CGColorSpaceRef device = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef p = CGDataProviderCreateWithData(NULL, pixels, sizeof(pixels), NULL);
    REQUIRE(named && device && generic && p);
    CGColorSpaceRef targets[] = {NULL, named, device, generic};
    const size_t strides[3][4] = {{16,12,16,16}, {12,16,12,16}, {16,16,16,12}};
    for (int i = 0; i < 3; ++i) {
        CGColorSpaceRef src = i == 1 ? CGColorSpaceCreateDeviceRGB() :
            CGColorSpaceCreateWithName(i == 0 ? kCGColorSpaceSRGB : kCGColorSpaceGenericRGB);
        CGImageRef image = CGImageCreate(3, 1, 8, 32, 12, src, kCGImageAlphaLast, p, NULL, false, 0);
        CGColorSpaceRelease(src);
        REQUIRE(image);
        for (int j = 0; j < 4; ++j) {
            vImage_CGImageFormat f = format(kCGImageAlphaLast);
            f.colorSpace = targets[j];
            vImage_Buffer b;
            REQUIRE(!vImageBuffer_InitWithCGImage(&b, &f, NULL, image, 0));
            REQUIRE(b.rowBytes == strides[i][j] && !memcmp(b.data, pixels, 12));
            free(b.data);
        }
        CGImageRelease(image);
    }
    const size_t widths[] = {4, 5, 7, 8, 16, 17};
    const size_t aligned[] = {16, 32, 32, 64, 64, 128};
    for (size_t i = 0; i < sizeof(widths) / sizeof(widths[0]); ++i) {
        CGImageRef image = CGImageCreate(widths[i], 1, 8, 32, 4 * widths[i], named,
                                         kCGImageAlphaLast, p, NULL, false, 0);
        vImage_CGImageFormat f = format(kCGImageAlphaFirst);
        vImage_Buffer b;
        REQUIRE(image && !vImageBuffer_InitWithCGImage(&b, &f, NULL, image, 0));
        REQUIRE(b.rowBytes == aligned[i] && !memcmp(b.data, (uint8_t[]){255,1,2,3}, 4));
        REQUIRE((uintptr_t)b.data % (aligned[i] >= 64 ? 64 : 16) == 0);
        CGImageRelease(image);
        free(b.data);
    }
    CGDataProviderRelease(p);
    CGColorSpaceRelease(device);
    CGColorSpaceRelease(generic);
    CGColorSpaceRelease(named);
    return 0;
}

static int test_errors(void)
{
    const uint8_t pixels[16] = {0};
    CGImageRef image = create_image(pixels, sizeof(pixels), 2, 2, 8, kCGImageAlphaLast);
    REQUIRE(image);
    vImage_CGImageFormat f = format(kCGImageAlphaFirst);
    vImage_Buffer b = {0};
    REQUIRE(vImageBuffer_InitWithCGImage(NULL, &f, NULL, image, 0) == kvImageNullPointerArgument);
    REQUIRE(vImageBuffer_InitWithCGImage(&b, NULL, NULL, image, 0) == kvImageNullPointerArgument);
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, NULL, 0) == kvImageNullPointerArgument);
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, (CGImageRef)pixels, 0) == kvImageInvalidImageObject);
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, (CGImageRef)(uintptr_t)1, 0) == kvImageInvalidImageObject);
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageNullPointerArgument);
    b = (vImage_Buffer){(void *)pixels, 0, 0, 8};
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageOutOfPlaceOperationRequired);
    uint8_t out[16], guard[16];
    memset(out, 123, sizeof(out));
    memcpy(guard, out, sizeof(out));
    const vImage_Flags invalid[] = {kvImageDoNotTile, kvImageGetTempBufferSize,
                                    kvImageHighQualityResampling, 0x10000};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        b.data = out;
        REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, invalid[i]) == kvImageUnknownFlagsBit);
        REQUIRE(!b.data);
    }
    b = (vImage_Buffer){out, 0, 0, 7};
    vImage_CGImageFormat empty = {0};
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &empty, NULL, image, kvImageNoAllocate) == kvImageInvalidRowBytes);
    REQUIRE(!empty.colorSpace && !empty.bitsPerPixel && b.data == out && !b.width && !b.height);
    b.rowBytes = SIZE_MAX;
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageInvalidRowBytes);
    b.rowBytes = 8;
    f.colorSpace = (CGColorSpaceRef)image;
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageUnsupportedConversion);
    f.colorSpace = CGColorSpaceCreateDeviceGray();
    REQUIRE(f.colorSpace);
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageUnsupportedConversion);
    CGColorSpaceRelease(f.colorSpace);
    f = format(kCGImageAlphaNoneSkipFirst);
    const CGFloat bad[] = {0.25, -0.1, 1};
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, bad, image, kvImageNoAllocate) == kvImageInvalidParameter);
    f.bitmapInfo = 15;
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageInvalidParameter);
    f = format(kCGImageAlphaLast);
    f.version = 2;
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageInvalidImageFormat);
    f.version = 0;
    f.bitsPerComponent = 3;
    REQUIRE(vImageBuffer_InitWithCGImage(&b, &f, NULL, image, kvImageNoAllocate) == kvImageInvalidParameter);
    REQUIRE(b.data == out && !b.width && !b.height && b.rowBytes == 8 && !memcmp(out, guard, sizeof(out)));
    CGImageRelease(image);
    return 0;
}

int main(void)
{
    if (test_passthrough() || test_conversion() || test_stride() || test_errors())
        return 1;
    printf("VIMAGE_CGIMAGE_OK\n");
    return 0;
}
