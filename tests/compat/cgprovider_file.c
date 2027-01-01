// The test driver supplies an absolute path and runs us in the fixture directory.
#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_file(const char *path)
{
    CGDataProviderRef p = CGDataProviderCreateWithFilename(path);
    REQUIRE(p && CFGetRetainCount(p) == 1 && CGDataProviderRetain(p) == p);
    CFRelease(p);
    CFDataRef copy = CGDataProviderCopyData(p);
    REQUIRE(copy && CFGetTypeID(copy) == CFDataGetTypeID());

    // The first two rows have 8 pixel bytes and a 2-byte gap between them.
    // The rest of the file must survive CopyData, but not the crop.
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = CGImageCreate(2, 2, 8, 32, 10, rgb, kCGImageAlphaLast, p, NULL, false, 0);
    CGColorSpaceRelease(rgb);
    CGDataProviderRelease(p);
    REQUIRE(image);
    CGImageRef column = CGImageCreateWithImageInRect(image, CGRectMake(1, 0, 1, 2));
    CGImageRelease(image);
    REQUIRE(column && CGImageGetBytesPerRow(column) == 4);
    UInt8 pixels[8];
    vImage_Buffer out = {pixels, 0, 0, 4};
    vImage_CGImageFormat format = {0};
    REQUIRE(!vImageBuffer_InitWithCGImage(&out, &format, NULL, column, kvImageNoAllocate));
    CGColorSpaceRelease(format.colorSpace);
    CGImageRelease(column);
    REQUIRE(out.width == 1 && out.height == 2);
    REQUIRE(!memcmp(pixels, (UInt8[]){4,5,6,7, 14,15,16,17}, 8));

    REQUIRE(CFDataGetLength(copy) == 65539);
    const UInt8 *bytes = CFDataGetBytePtr(copy);
    for (size_t i = 0; i < 65539; ++i)
        REQUIRE(bytes[i] == (UInt8)i);
    CFRelease(copy);
    return 0;
}

int main(int argc, char **argv)
{
    REQUIRE(argc == 2 && argv[1][0] == '/');
    REQUIRE(!test_file(argv[1]) && !test_file("图像 #1.rgba"));
    CGDataProviderRef empty = CGDataProviderCreateWithFilename("empty");
    REQUIRE(empty);
    CFDataRef data = CGDataProviderCopyData(empty);
    CGDataProviderRelease(empty);
    REQUIRE(data && !CFDataGetLength(data));
    CFRelease(data);
    REQUIRE(!CGDataProviderCreateWithFilename(NULL));
    REQUIRE(!CGDataProviderCreateWithFilename(""));
    REQUIRE(!CGDataProviderCreateWithFilename("missing.rgba"));
    REQUIRE(!CGDataProviderCreateWithFilename("."));
    REQUIRE(!CGDataProviderCreateWithFilename("fifo"));
    printf("CGPROVIDER_FILE_OK\n");
    return 0;
}
