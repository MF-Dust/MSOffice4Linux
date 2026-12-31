#include <Accelerate/Accelerate.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_image(void)
{
    // Include both inter-row padding and extra provider data past the last pixel.
    const UInt8 bytes[] = {12, 34, 56, 255, 91, 92, 78, 90, 12, 255, 93, 94, 95};
    UInt8 *storage = malloc(sizeof(bytes));
    REQUIRE(storage);
    memcpy(storage, bytes, sizeof(bytes));
    CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, storage, sizeof(bytes), kCFAllocatorMalloc);
    REQUIRE(data);
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    REQUIRE(provider && rgb);
    CGImageRef image = CGImageCreate(1, 2, 8, 32, 6, rgb, kCGImageAlphaPremultipliedLast,
                                    provider, NULL, false, kCGRenderingIntentDefault);
    CFRelease(provider);
    CFRelease(rgb);
    REQUIRE(image && CFRetain(image) == image);
    CGImageRelease(image);
    CFDataRef copy = CGDataProviderCopyData(CGImageGetDataProvider(image));
    vImage_CGImageFormat format = {8, 32, CGImageGetColorSpace(image), kCGImageAlphaPremultipliedFirst,
                                   0, NULL, kCGRenderingIntentDefault};
    UInt8 out[10];
    memset(out, 33, sizeof(out));
    vImage_Buffer b = {out, 2, 1, 5};
    REQUIRE(!vImageBuffer_InitWithCGImage(&b, &format, NULL, image, kvImageNoAllocate));
    CFRelease(image);
    REQUIRE(!memcmp(out, (UInt8[]){255, 12, 34, 56, 33, 255, 78, 90, 12, 33}, 10));
    REQUIRE(copy && CFDataGetLength(copy) == sizeof(bytes));
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), bytes, sizeof(bytes)));
    CFRelease(copy);
    return 0;
}

struct observation {
    int count;
    CFDataRef snapshot;
};

static void released(void *info, const void *data, size_t size)
{
    struct observation *state = info;
    ++state->count;
    // Re-enter the shared object registry and overwrite the external storage.
    state->snapshot = CFDataCreate(NULL, data, size);
    memset((void *)data, 0, size);
}

static int test_snapshot(void)
{
    UInt8 bytes[] = {1, 2, 0, 4, 5};
    struct observation state = {0};
    CGDataProviderRef provider = CGDataProviderCreateWithData(&state, bytes, sizeof(bytes), released);
    REQUIRE(provider && CFRetain(provider) == provider);
    CFDataRef copy = CGDataProviderCopyData(provider);
    CGDataProviderRelease(provider);
    REQUIRE(copy && !state.count);
    CFRelease(provider);
    REQUIRE(state.count == 1 && !bytes[0] && state.snapshot);
    REQUIRE(CFDataGetLength(copy) == 5 && CFGetTypeID(copy) == CFDataGetTypeID());
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), (UInt8[]){1, 2, 0, 4, 5}, 5));
    REQUIRE(!memcmp(CFDataGetBytePtr(state.snapshot), CFDataGetBytePtr(copy), 5));
    CFRelease(state.snapshot);
    CFRelease(copy);
    return 0;
}

static int test_backing(void)
{
    UInt8 bytes[] = {8, 0, 5};
    CFDataRef data = CFDataCreate(NULL, bytes, sizeof(bytes));
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    REQUIRE(data && provider);
    CFRelease(data);
    bytes[0] = 12;
    CFDataRef copy = CGDataProviderCopyData(provider);
    CGDataProviderRelease(provider);
    REQUIRE(copy && CFDataGetLength(copy) == 3 && CFDataGetBytePtr(copy)[0] == 8);
    CFRelease(copy);

    data = CFDataCreateWithBytesNoCopy(NULL, bytes, sizeof(bytes), kCFAllocatorNull);
    provider = CGDataProviderCreateWithCFData(data);
    REQUIRE(data && provider);
    copy = CGDataProviderCopyData(provider);
    CFRelease(data);
    CGDataProviderRelease(provider);
    // The snapshot must outlive even the caller-managed storage.
    memset(bytes, 0, sizeof(bytes));
    REQUIRE(copy && CFDataGetLength(copy) == 3);
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), (UInt8[]){12, 0, 5}, 3));
    CFRelease(copy);
    return 0;
}

static int test_mutable(void)
{
    const UInt8 bytes[] = {12, 34, 56, 255, 99};
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    CGDataProviderRef empty = CGDataProviderCreateWithCFData(data);
    CFDataAppendBytes(data, bytes, sizeof(bytes));
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    REQUIRE(empty && provider && rgb);
    CGImageRef image = CGImageCreate(1, 1, 8, 32, 4, rgb, kCGImageAlphaPremultipliedLast,
                                    provider, NULL, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(rgb);
    CGDataProviderRelease(provider);
    REQUIRE(image);
    // Neither direct writes nor relocation may change the provider's view.
    CFDataGetMutableBytePtr(data)[0] = 77;
    CFDataSetLength(data, 65536);
    REQUIRE(CFDataGetLength(data) == 65536);
    CFDataSetLength(data, 0);
    CFRelease(data);

    CFDataRef copy = CGDataProviderCopyData(empty);
    CGDataProviderRelease(empty);
    REQUIRE(copy && CFDataGetLength(copy) == 0);
    CFRelease(copy);
    copy = CGDataProviderCopyData(CGImageGetDataProvider(image));
    vImage_CGImageFormat format = {0};
    UInt8 pixel[4];
    vImage_Buffer out = {pixel, 1, 1, 4};
    REQUIRE(!vImageBuffer_InitWithCGImage(&out, &format, NULL, image, kvImageNoAllocate));
    CGColorSpaceRelease(format.colorSpace);
    CGImageRelease(image);
    REQUIRE(!memcmp(pixel, bytes, 4));
    REQUIRE(copy && CFDataGetLength(copy) == sizeof(bytes));
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), bytes, sizeof(bytes)));
    CFRelease(copy);
    return 0;
}

static int test_edges(void)
{
    CFDataRef empty = CFDataCreateWithBytesNoCopy(NULL, NULL, 0, kCFAllocatorNull);
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(empty);
    REQUIRE(empty && provider && CFGetRetainCount(empty) == 2);
    REQUIRE(CFGetTypeID(provider) && CFGetTypeID(provider) != CFDataGetTypeID());
    REQUIRE(!CGDataProviderCreateWithCFData(NULL) && !CGDataProviderCopyData(NULL));
    REQUIRE(!CGDataProviderCreateWithCFData((CFDataRef)(uintptr_t)1));
    REQUIRE(!CGDataProviderCreateWithCFData((CFDataRef)kCGColorSpaceSRGB));
    REQUIRE(CFRetain(kCGColorSpaceSRGB) == kCGColorSpaceSRGB);
    CFRelease(kCGColorSpaceSRGB);
    REQUIRE(!CGDataProviderCreateWithCFData((CFDataRef)provider));
    REQUIRE(!CGDataProviderCopyData((CGDataProviderRef)empty));
    REQUIRE(!CFDataGetBytePtr((CFDataRef)provider));
    CGDataProviderRelease((CGDataProviderRef)empty);
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    REQUIRE(rgb && !CGImageCreate(1, 1, 8, 32, 4, rgb, kCGImageAlphaLast, provider, NULL, false, 0));
    CGColorSpaceRelease(rgb);
    CFDataRef copy = CGDataProviderCopyData(provider);
    CGDataProviderRelease(provider);
    REQUIRE(CFGetRetainCount(empty) == 1 && copy && !CFDataGetLength(copy));
    CFRelease(empty);
    CFRelease(copy);

    const UInt8 byte = 0;
    provider = CGDataProviderCreateWithData(NULL, &byte, (size_t)INTPTR_MAX + 1, NULL);
    REQUIRE(!CGDataProviderCopyData(provider));
    CGDataProviderRelease(provider);
    return 0;
}

int main(void)
{
    if (test_image() || test_snapshot() || test_backing() || test_mutable() || test_edges())
        return 1;
    printf("CFDATA_PROVIDER_OK\n");
    return 0;
}
