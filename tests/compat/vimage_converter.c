#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(vImage_CGImageFormat) == 40, "x86_64 vImage_CGImageFormat size");
_Static_assert(offsetof(vImage_CGImageFormat, bitmapInfo) == 16, "bitmapInfo offset");
_Static_assert(offsetof(vImage_CGImageFormat, decode) == 24, "decode offset");
_Static_assert(offsetof(vImage_CGImageFormat, renderingIntent) == 32, "renderingIntent offset");

static vImage_CGImageFormat format(CGBitmapInfo info)
{
    return (vImage_CGImageFormat){8, 32, NULL, info, 0, NULL, kCGRenderingIntentDefault};
}

enum alpha { STRAIGHT, PREMULTIPLIED, SKIP };
struct layout {
    CGBitmapInfo info;
    enum alpha alpha;
    uint8_t order[4]; // RGBA indices in memory order
};

static const struct layout layouts[] = {
    {kCGImageAlphaLast,                        STRAIGHT,      {0,1,2,3}},
    {kCGImageAlphaFirst,                       STRAIGHT,      {3,0,1,2}},
    {kCGImageAlphaPremultipliedLast,           PREMULTIPLIED, {0,1,2,3}},
    {kCGImageAlphaPremultipliedFirst,          PREMULTIPLIED, {3,0,1,2}},
    {kCGImageAlphaNoneSkipLast,                SKIP,          {0,1,2,3}},
    {kCGImageAlphaNoneSkipFirst,               SKIP,          {3,0,1,2}},
    // Check the raw Darwin byte order bits independently of the header.
    {kCGImageAlphaLast | 0x4000,               STRAIGHT,      {0,1,2,3}},
    {kCGImageAlphaFirst | 0x4000,              STRAIGHT,      {3,0,1,2}},
    {kCGImageAlphaPremultipliedLast | 0x4000,  PREMULTIPLIED, {0,1,2,3}},
    {kCGImageAlphaPremultipliedFirst | 0x4000, PREMULTIPLIED, {3,0,1,2}},
    {kCGImageAlphaNoneSkipLast | 0x4000,       SKIP,          {0,1,2,3}},
    {kCGImageAlphaNoneSkipFirst | 0x4000,      SKIP,          {3,0,1,2}},
    {kCGImageAlphaLast | 0x2000,               STRAIGHT,      {3,2,1,0}},
    {kCGImageAlphaFirst | 0x2000,              STRAIGHT,      {2,1,0,3}},
    {kCGImageAlphaPremultipliedLast | 0x2000,  PREMULTIPLIED, {3,2,1,0}},
    {kCGImageAlphaPremultipliedFirst | 0x2000, PREMULTIPLIED, {2,1,0,3}},
    {kCGImageAlphaNoneSkipLast | 0x2000,       SKIP,          {3,2,1,0}},
    {kCGImageAlphaNoneSkipFirst | 0x2000,      SKIP,          {2,1,0,3}},
};

static int test_layouts(void)
{
    // Alpha is 1/3. Skipped source bytes contain a non-opaque sentinel.
    const Pixel_8888 inputs[] = {{240,120,30,85}, {80,40,10,85}, {240,120,30,13}};
    const Pixel_8888 expected[] = {{240,120,30,85}, {80,40,10,85}, {114,108,146,255}};
    const Pixel_8888 opaque = {240,120,30,255};
    const CGFloat bg[] = {0.2, 0.4, 0.8};
    size_t count = sizeof(layouts) / sizeof(layouts[0]);
    for (size_t i = 0; i < count; ++i) {
        for (size_t j = 0; j < count; ++j) {
            const struct layout *s = &layouts[i], *d = &layouts[j];
            vImage_CGImageFormat src = format(s->info), dst = format(d->info);
            vImage_Error err = 1;
            vImageConverterRef cv = vImageConverter_CreateWithCGImageFormat(&src, &dst, bg, 0, &err);
            REQUIRE(cv && !err);
            const uint8_t *result = s->alpha == SKIP ? opaque : expected[d->alpha];
            Pixel_8888 pixel, want;
            for (int k = 0; k < 4; ++k) {
                pixel[k] = inputs[s->alpha][s->order[k]];
                want[k] = result[d->order[k]];
            }
            vImage_Buffer image = {pixel, 1, 1, 4};
            err = vImageConvert_AnyToAny(cv, &image, &image, NULL, kvImageDoNotTile);
            vImageConverter_Release(cv);
            if (err || memcmp(pixel, want, 4)) {
                printf("layout mismatch from %x to %x, error %ld\n", s->info, d->info, (long)err);
                return 1;
            }
        }
    }
    return 0;
}

static int test_composite(void)
{
    vImage_CGImageFormat src = format(kCGImageAlphaLast);
    vImage_CGImageFormat dst = format(kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGFloat bg[] = {0.25, 0.5, 0.75};
    vImageConverterRef cv = vImageConverter_CreateWithCGImageFormat(&src, &dst, bg, kvImageDoNotTile, NULL);
    REQUIRE(cv);
    // Reusing the converter cannot depend on the lifetime of the descriptors or background.
    memset(bg, 0, sizeof(bg));
    src = dst = format(kCGImageAlphaOnly);
    uint8_t input[] = {233,128,5,128, 12,200,47,17, 1,2,3,4, 99,
                       123,45,67,0, 255,80,0,255, 5,6,7,8, 98};
    uint8_t output[18], scratch = 73;
    vImage_Buffer a = {input, 2, 3, 13}, b = {output, 2, 2, 9};
    const uint8_t expected[] = {98,128,149,255, 181,133,61,255, 77,
                                191,128,64,255, 0,80,255,255, 77};
    for (int pass = 0; pass < 2; ++pass) {
        memset(output, 77, sizeof(output));
        REQUIRE(!vImageConvert_AnyToAny(cv, &a, &b, NULL, kvImageGetTempBufferSize));
        for (size_t i = 0; i < sizeof(output); ++i)
            REQUIRE(output[i] == 77);
        REQUIRE(!vImageConvert_AnyToAny(cv, &a, &b, pass ? &scratch : NULL, kvImagePrintDiagnosticsToConsole));
        REQUIRE(!memcmp(output, expected, sizeof(output)) && scratch == 73);
    }
    // A shifted write reaches the next source row before it has been converted.
    b.data = input + 6;
    REQUIRE(!vImageConvert_AnyToAny(cv, &a, &b, NULL, 0));
    REQUIRE(!memcmp(input + 6, expected, 8) && !memcmp(input + 15, expected + 9, 8));
    vImageConverter_Release(cv);
    return 0;
}

static int test_alpha(void)
{
    vImage_CGImageFormat rgba = format(kCGImageAlphaLast | kCGBitmapByteOrder32Big);
    vImage_CGImageFormat bgra = format(kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    vImage_CGImageFormat rgbx = format(kCGImageAlphaNoneSkipLast);
    vImageConverterRef cv = vImageConverter_CreateWithCGImageFormat(&rgba, &bgra, NULL, 0, NULL);
    REQUIRE(cv);
    uint8_t data[] = {233,128,5,128, 13,71,2,0, 128,127,254,1};
    vImage_Buffer image = {data, 1, 3, 12};
    REQUIRE(!vImageConvert_AnyToAny(cv, &image, &image, NULL, 0));
    REQUIRE(!memcmp(data, (uint8_t[]){3,64,117,128, 0,0,0,0, 1,0,1,1}, sizeof(data)));
    vImageConverter_Release(cv);

    cv = vImageConverter_CreateWithCGImageFormat(&bgra, &rgbx, NULL, 0, NULL);
    REQUIRE(cv);
    uint8_t black[12];
    vImage_Buffer output = {black, 1, 3, 12};
    REQUIRE(!vImageConvert_AnyToAny(cv, &image, &output, NULL, 0));
    REQUIRE(!memcmp(black, (uint8_t[]){117,64,3,255, 0,0,0,255, 1,0,1,255}, sizeof(black)));
    vImageConverter_Release(cv);

    cv = vImageConverter_CreateWithCGImageFormat(&bgra, &rgba, NULL, 0, NULL);
    REQUIRE(cv);
    data[8] = 200; // out-of-range premultiplied blue must saturate
    REQUIRE(!vImageConvert_AnyToAny(cv, &image, &image, NULL, 0));
    REQUIRE(!memcmp(data, (uint8_t[]){233,128,6,128, 0,0,0,0, 255,0,255,1}, sizeof(data)));
    // 55 * 255 / 66 is exactly 212.5. Dividing normalized doubles can
    // round down here. Use the same integer rule as the RGBA operation.
    Pixel_8888 tie = {55,11,33,66};
    vImage_Buffer single = {tie, 1, 1, 4};
    REQUIRE(!vImageConvert_AnyToAny(cv, &single, &single, NULL, 0));
    REQUIRE(!memcmp(tie, (uint8_t[]){128,43,213,66}, 4));
    vImageConverter_Release(cv);
    return 0;
}

static int test_errors(void)
{
    vImage_CGImageFormat good = format(kCGImageAlphaLast);
    vImage_Error err = 0;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(NULL, &good, NULL, 0, &err));
    REQUIRE(err == kvImageNullPointerArgument);
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&good, NULL, NULL, 0, NULL));
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&good, &good, NULL, kvImageGetTempBufferSize, &err));
    REQUIRE(err == kvImageUnknownFlagsBit);
    vImage_CGImageFormat opaque = format(kCGImageAlphaNoneSkipLast);
    const CGFloat invalid_bg[] = {0, 0.5, 1.01};
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&good, &opaque, invalid_bg, 0, &err));
    REQUIRE(err == kvImageInvalidParameter);
    const CGBitmapInfo invalid[] = {kCGImageAlphaOnly, 15, kCGImageAlphaLast | kCGBitmapFloatComponents,
                                    kCGImageAlphaFirst | kCGBitmapByteOrder16Little,
                                    kCGImageAlphaFirst | 0x80000000};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        vImage_CGImageFormat bad = format(invalid[i]);
        REQUIRE(!vImageConverter_CreateWithCGImageFormat(&good, &bad, NULL, 0, &err));
        REQUIRE(err == kvImageInvalidImageFormat);
    }
    vImage_CGImageFormat bad = good;
    bad.bitsPerComponent = 0;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&bad, &good, NULL, 0, &err));
    REQUIRE(err == kvImageInvalidImageFormat);
    bad = good;
    bad.version = 1;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&bad, &good, NULL, 0, &err));
    REQUIRE(err == kvImageInvalidImageFormat);
    bad = good;
    bad.renderingIntent = 123;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&bad, &good, NULL, 0, &err));
    REQUIRE(err == kvImageInvalidImageFormat);
    bad = good;
    bad.bitsPerPixel = 24;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&good, &bad, NULL, 0, &err));
    REQUIRE(err == kvImageInvalidImageFormat);
    bad.bitmapInfo = kCGImageAlphaNone;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&bad, &good, NULL, 0, &err));
    REQUIRE(err == kvImageUnsupportedConversion);
    bad = good;
    bad.bitsPerPixel = 64;
    bad.bitsPerComponent = 16;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&bad, &good, NULL, 0, &err));
    REQUIRE(err == kvImageUnsupportedConversion);
    bad = good;
    const CGFloat decode[] = {1,0, 0,1, 0,1};
    bad.decode = decode;
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&good, &bad, NULL, 0, &err));
    REQUIRE(err == kvImageUnsupportedConversion);
    bad = good;
    bad.colorSpace = (CGColorSpaceRef)(uintptr_t)1; // opaque and never dereferenced
    REQUIRE(!vImageConverter_CreateWithCGImageFormat(&bad, &good, NULL, 0, &err));
    REQUIRE(err == kvImageUnsupportedConversion);
    vImageConverter_Release(NULL);

    vImageConverterRef cv = vImageConverter_CreateWithCGImageFormat(&good, &good, NULL,
                                                                  kvImagePrintDiagnosticsToConsole, &err);
    REQUIRE(cv && !err);
    uint8_t input[16] = {0}, output[] = {1,2,3,4};
    vImage_Buffer a = {input, 2, 2, 8}, b = {output, 1, 1, 4};
    REQUIRE(vImageConvert_AnyToAny(NULL, &a, &b, NULL, 0) == kvImageNullPointerArgument);
    REQUIRE(vImageConvert_AnyToAny(cv, NULL, &b, NULL, 0) == kvImageNullPointerArgument);
    REQUIRE(vImageConvert_AnyToAny(cv, &a, NULL, NULL, kvImageGetTempBufferSize) == kvImageNullPointerArgument);
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, kvImageNoAllocate) == kvImageUnknownFlagsBit);
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, kvImageLeaveAlphaUnchanged) == kvImageUnknownFlagsBit);
    b.width = 3;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, 0) == kvImageRoiLargerThanInputBuffer);
    b.width = 1;
    b.height = 3;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, 0) == kvImageRoiLargerThanInputBuffer);
    b.height = 1;
    b.rowBytes = 3;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, 0) == kvImageInvalidRowBytes);
    b.rowBytes = 4;
    a.rowBytes = SIZE_MAX;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, 0) == kvImageInvalidRowBytes);
    a.rowBytes = 7;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, kvImageGetTempBufferSize) == kvImageInvalidRowBytes);
    a.rowBytes = 8;
    a.data = NULL;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, 0) == kvImageInvalidParameter);
    b.data = NULL;
    REQUIRE(!vImageConvert_AnyToAny(cv, &a, &b, NULL, kvImageGetTempBufferSize));
    a.data = input;
    REQUIRE(vImageConvert_AnyToAny(cv, &a, &b, NULL, 0) == kvImageInvalidParameter);
    b.height = 0;
    REQUIRE(!vImageConvert_AnyToAny(cv, &a, &b, NULL, 0));
    REQUIRE(!memcmp(output, (uint8_t[]){1,2,3,4}, sizeof(output)));
    vImageConverter_Release(cv);
    return 0;
}

int main(void)
{
    if (test_layouts() || test_composite() || test_alpha() || test_errors())
        return 1;
    printf("VIMAGE_CONVERTER_OK\n");
    return 0;
}
