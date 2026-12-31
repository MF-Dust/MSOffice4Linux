#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed: %s\n", #expr); return 1; } } while (0)

static int test_permute(void)
{
    // A four-cycle distinguishes destination-to-source indexing from its inverse.
    const uint8_t to_rgba[] = {1, 2, 3, 0}, to_argb[] = {3, 0, 1, 2};
    uint8_t input[] = {1, 2, 3, 4, 5, 6, 7, 8, 91, 9, 10, 11, 12, 13, 14, 15, 16, 92};
    uint8_t output[20];
    memset(output, 99, sizeof(output));
    vImage_Buffer src = {input, 2, 2, 9}, dst = {output, 2, 2, 10};
    REQUIRE(!vImagePermuteChannels_ARGB8888(&src, &dst, to_rgba, kvImageDoNotTile));
    REQUIRE(!memcmp(output, (uint8_t[]){2, 3, 4, 1, 6, 7, 8, 5, 99, 99,
                                       10, 11, 12, 9, 14, 15, 16, 13, 99, 99}, sizeof(output)));
    REQUIRE(!vImagePermuteChannels_ARGB8888(&dst, &dst, to_argb, kvImageNoFlags));
    REQUIRE(!memcmp(output, input, 8) && !memcmp(output + 10, input + 9, 8));
    REQUIRE(output[8] == 99 && output[9] == 99 && output[18] == 99 && output[19] == 99);

    // The first write would clobber the second source pixel without a snapshot.
    vImage_Buffer left = {output, 1, 2, 8}, right = {output + 4, 1, 2, 8};
    REQUIRE(!vImagePermuteChannels_ARGB8888(&left, &right, to_rgba, 0));
    REQUIRE(!memcmp(output + 4, (uint8_t[]){2, 3, 4, 1, 6, 7, 8, 5}, 8));

    uint8_t saved[sizeof(output)];
    memcpy(saved, output, sizeof(output));
    const uint8_t invalid[] = {0, 1, 2, 4}, repeated[] = {0, 1, 2, 2};
    REQUIRE(vImagePermuteChannels_ARGB8888(NULL, &dst, to_rgba, 0) == kvImageNullPointerArgument);
    REQUIRE(vImagePermuteChannels_ARGB8888(&src, &dst, NULL, 0) == kvImageNullPointerArgument);
    REQUIRE(vImagePermuteChannels_ARGB8888(&src, &dst, invalid, 0) == kvImageInvalidParameter);
    REQUIRE(vImagePermuteChannels_ARGB8888(&src, &dst, repeated, 0) == kvImageInvalidParameter);
    REQUIRE(vImagePermuteChannels_ARGB8888(&src, &dst, to_rgba, 0x80000000) == kvImageUnknownFlagsBit);
    REQUIRE(!vImagePermuteChannels_ARGB8888(&src, &dst, to_rgba, kvImageGetTempBufferSize));
    REQUIRE(vImagePermuteChannels_ARGB8888(&left, &dst, to_rgba, 0) == kvImageRoiLargerThanInputBuffer);
    dst.rowBytes = 7;
    REQUIRE(vImagePermuteChannels_ARGB8888(&src, &dst, to_rgba, 0) == kvImageInvalidRowBytes);
    REQUIRE(!memcmp(saved, output, sizeof(output)));
    return 0;
}

static int test_box(void)
{
    // Two nonzero pixels, at the upper left and the center. The padding
    // at the end of each row must never contribute to a window.
    uint8_t input[3][13] = {{36,18,9,0, 0,0,0,0,    0,0,0,0, 91},
                            { 0, 0,0,0, 90,45,18,9, 0,0,0,0, 92},
                            { 0, 0,0,0, 0,0,0,0,    0,0,0,0, 93}};
    uint8_t output[18];
    memset(output, 99, sizeof(output));
    vImage_Buffer src = {input, 3, 3, 13}, dst = {output, 1, 1, 9};
    const uint8_t bg[] = {9, 18, 27, 36};
    const struct {
        vImage_Flags mode;
        uint8_t corner[4];
    } cases[] = {
        {kvImageCopyInPlace,         {36, 18,  9,  0}},
        {kvImageTruncateKernel,      {32, 16,  7,  2}}, // four samples
        {kvImageEdgeExtend,          {26, 13,  6,  1}}, // four copies of the corner
        {kvImageBackgroundColorFill, {19, 17, 18, 21}}, // five background pixels
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        REQUIRE(!vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 3, 3, bg, cases[i].mode));
        REQUIRE(!memcmp(output, cases[i].corner, 4));
        // The kernel can read outside the ROI while still inside the image.
        REQUIRE(!vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 1, 1, 3, 3, bg, cases[i].mode));
        REQUIRE(!memcmp(output, (uint8_t[]){14, 7, 3, 1}, 4));
    }
    REQUIRE(!vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 3, 3, NULL, kvImageBackgroundColorFill));
    REQUIRE(!memcmp(output, (uint8_t[]){14, 7, 3, 1}, 4));
    // Different offsets and radii catch swapped X/Y or height/width.
    REQUIRE(!vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 1, 0, 3, 1, NULL, kvImageTruncateKernel));
    REQUIRE(!memcmp(output, (uint8_t[]){45, 23, 9, 5}, 4));

    dst.width = dst.height = 2;
    vImage_Flags flags = kvImageTruncateKernel | kvImageLeaveAlphaUnchanged | kvImageDoNotTile;
    uint8_t saved[sizeof(output)];
    memcpy(saved, output, sizeof(output));
    vImage_Error bytes = vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 1, 1, 3, 3, NULL,
                                                   flags | kvImageGetTempBufferSize);
    REQUIRE(bytes > 0 && !memcmp(saved, output, sizeof(output)));
    uint8_t *scratch = malloc(bytes + 2);
    REQUIRE(scratch);
    memset(scratch, 77, bytes + 2);
    for (int i = 0; i < 2; ++i) {
        memset(output, 99, sizeof(output));
        REQUIRE(!vImageBoxConvolve_ARGB8888(&src, &dst, scratch + 1, 1, 1, 3, 3, NULL, flags));
        REQUIRE(!memcmp(output, (uint8_t[]){90,7,3,1, 0,8,3,2, 99,
                                             0,8,3,2, 0,11,5,2, 99}, sizeof(output)));
        REQUIRE(scratch[0] == 77 && scratch[bytes + 1] == 77);
    }
    free(scratch);

    // A one-byte shift would corrupt later channels without a snapshot.
    uint8_t line[] = {12,30,0,3, 0,0,30,6, 0,0,0,0, 0};
    vImage_Buffer a = {line, 1, 3, 12}, b = {line + 1, 1, 3, 12};
    REQUIRE(!vImageBoxConvolve_ARGB8888(&a, &b, NULL, 0, 0, 1, 3, NULL, kvImageEdgeExtend));
    REQUIRE(!memcmp(line + 1, (uint8_t[]){8,20,10,4, 4,10,10,3, 0,0,10,2}, 12));
    b.height = 3;
    b.width = 1;
    b.rowBytes = 4;
    line[5] = 60; // change the middle alpha so copying the whole column would fail
    REQUIRE(!vImageBoxConvolve_ARGB8888(&b, &b, NULL, 0, 0, 3, 1, NULL, kvImageCopyInPlace));
    REQUIRE(!memcmp(line + 1, (uint8_t[]){8,20,10,4, 23,10,10,3, 0,0,10,2}, 12));

    // Even a one-pixel image can overflow a 64-bit sum with a huge kernel.
    vImage_Buffer single = {input, 1, 1, 4};
    dst.width = dst.height = 1;
    REQUIRE(!vImageBoxConvolve_ARGB8888(&single, &dst, NULL, 0, 0, UINT32_MAX, UINT32_MAX,
                                       NULL, kvImageEdgeExtend));
    REQUIRE(!memcmp(output, input, 4));
    return 0;
}

static int test_box_errors(void)
{
    uint8_t input[16] = {0}, output[] = {1, 2, 3, 4};
    vImage_Buffer src = {input, 2, 2, 8}, dst = {output, 1, 1, 4};
    const vImage_Flags edge = kvImageEdgeExtend;
    REQUIRE(vImageBoxConvolve_ARGB8888(NULL, &dst, NULL, 0, 0, 1, 1, NULL, edge) == kvImageNullPointerArgument);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 2, 1, NULL, edge) == kvImageInvalidKernelSize);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 0, NULL, edge) == kvImageInvalidKernelSize);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL, 0) == kvImageInvalidEdgeStyle);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL,
                                      edge | kvImageCopyInPlace) == kvImageInvalidEdgeStyle);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL,
                                      edge | 0x80000000) == kvImageUnknownFlagsBit);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, SIZE_MAX, 0, 1, 1, NULL, edge) == kvImageInvalidOffset_X);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, SIZE_MAX, 1, 1, NULL, edge) == kvImageInvalidOffset_Y);
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 1, 2, 1, 1, NULL, edge) == kvImageRoiLargerThanInputBuffer);
    src.rowBytes = SIZE_MAX;
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL, edge) == kvImageInvalidRowBytes);
    src.rowBytes = 8;
    dst.rowBytes = 3;
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL, edge) == kvImageInvalidRowBytes);
    dst.data = NULL;
    REQUIRE(vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL, edge) == kvImageNullPointerArgument);
    dst.width = 0;
    REQUIRE(!vImageBoxConvolve_ARGB8888(&src, &dst, NULL, 0, 0, 1, 1, NULL, edge));
    REQUIRE(!memcmp(output, (uint8_t[]){1, 2, 3, 4}, 4));
    return 0;
}

static int test_scale(void)
{
    // The scale API ignores LeaveAlphaUnchanged, even on the 1:1 path.
    uint8_t input[] = {5,20,40,60, 30,40,50,60, 187,170,130,60, 91,
                       38,222,110,60, 100,120,140,60, 240,33,2,60, 92};
    uint8_t output[30];
    memset(output, 99, sizeof(output));
    vImage_Buffer src = {input, 2, 3, 13}, dst = {output, 2, 3, 15};
    REQUIRE(!vImageScale_ARGB8888(&src, &dst, NULL, kvImageLeaveAlphaUnchanged));
    for (int i = 0; i < 2; ++i) {
        REQUIRE(!memcmp(output + i * 15, input + i * 13, 12));
        REQUIRE(!memcmp(output + i * 15 + 12, (uint8_t[]){99,99,99}, 3));
    }

    // Direct 2-D product of normalized, edge-extended Lanczos kernels.
    // Shrink X while enlarging Y. Clipping between passes changes the result.
    dst = (vImage_Buffer){output, 3, 2, 10};
    const uint8_t expected[][30] = {
        {0,1,29,60, 133,136,109,60, 99,99, 23,106,84,60, 169,91,77,60, 99,99,
         50,211,139,60, 205,47,45,60, 99,99},
        {0,0,27,60, 133,136,110,60, 99,99, 22,106,84,60, 169,91,77,60, 99,99,
         49,213,141,60, 206,45,45,60, 99,99}
    };
    for (int quality = 0; quality < 2; ++quality) {
        vImage_Flags flags = quality ? kvImageHighQualityResampling : kvImageNoFlags;
        memset(output, 99, sizeof(output));
        uint8_t saved[sizeof(output)];
        memcpy(saved, output, sizeof(output));
        vImage_Error bytes = vImageScale_ARGB8888(&src, &dst, NULL, flags | kvImageGetTempBufferSize);
        REQUIRE(bytes > 0 && !memcmp(saved, output, sizeof(output)));
        uint8_t *scratch = malloc(bytes + 2);
        REQUIRE(scratch);
        memset(scratch, 77, bytes + 2);
        for (int pass = 0; pass < 2; ++pass) {
            memset(output, 99, sizeof(output));
            REQUIRE(!vImageScale_ARGB8888(&src, &dst, scratch + 1, flags | kvImageDoNotTile));
            REQUIRE(!memcmp(output, expected[quality], sizeof(output)));
            REQUIRE(scratch[0] == 77 && scratch[bytes + 1] == 77);
        }
        free(scratch);
        // A destination shifted by one byte overlaps both input rows.
        uint8_t shared[31];
        memcpy(shared, input, sizeof(input));
        vImage_Buffer a = {shared, 2, 3, 13}, b = {shared + 1, 3, 2, 10};
        REQUIRE(!vImageScale_ARGB8888(&a, &b, NULL, flags | kvImageLeaveAlphaUnchanged));
        for (int y = 0; y < 3; ++y)
            REQUIRE(!memcmp(shared + 1 + 10 * y, expected[quality] + 10 * y, 8));
    }

    // A step tests signed lobes, saturation, alpha and both axis directions.
    uint8_t step[] = {0,255,20,17, 255,0,240,17};
    const uint8_t wide[] = {0,255,0,17, 54,201,66,17, 201,54,194,17, 255,0,255,17};
    src = (vImage_Buffer){step, 1, 2, 8};
    dst = (vImage_Buffer){output, 1, 4, 16};
    REQUIRE(!vImageScale_ARGB8888(&src, &dst, NULL, kvImageLeaveAlphaUnchanged));
    REQUIRE(!memcmp(output, wide, 16));
    src = (vImage_Buffer){step, 2, 1, 4};
    dst = (vImage_Buffer){output, 4, 1, 4};
    REQUIRE(!vImageScale_ARGB8888(&src, &dst, NULL, 0));
    REQUIRE(!memcmp(output, wide, 16));

    // Shrinking to one pixel must include more than the centre sample.
    uint8_t pulse[] = {0,0,0,0, 255,200,100,40, 0,0,0,0};
    src = (vImage_Buffer){pulse, 1, 3, 12};
    dst = (vImage_Buffer){output, 1, 1, 4};
    REQUIRE(!vImageScale_ARGB8888(&src, &dst, NULL, 0));
    REQUIRE(!memcmp(output, (uint8_t[]){85,67,33,13}, 4));
    src = dst;
    dst = (vImage_Buffer){output + 4, 2, 3, 12};
    REQUIRE(!vImageScale_ARGB8888(&src, &dst, NULL, kvImageHighQualityResampling));
    for (int i = 1; i <= 6; ++i)
        REQUIRE(!memcmp(output + i * 4, output, 4));
    return 0;
}

static int test_scale_errors(void)
{
    uint8_t input[16] = {0}, output[] = {1,2,3,4};
    vImage_Buffer src = {input, 2, 2, 8}, dst = {output, 1, 1, 4};
    REQUIRE(vImageScale_ARGB8888(NULL, &dst, NULL, 0) == kvImageNullPointerArgument);
    REQUIRE(vImageScale_ARGB8888(&src, NULL, NULL, kvImageGetTempBufferSize) == kvImageNullPointerArgument);
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, 0x80000000) == kvImageUnknownFlagsBit);
    src.height = 0;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, 0) == kvImageInvalidParameter);
    src.height = SIZE_MAX;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, kvImageGetTempBufferSize) == kvImageInvalidParameter);
    src.height = 2;
    src.rowBytes = SIZE_MAX;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, 0) == kvImageInvalidRowBytes);
    src.rowBytes = 8;
    dst.rowBytes = 3;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, 0) == kvImageInvalidRowBytes);
    dst.rowBytes = 4;
    dst.width = 0;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, 0) == kvImageInvalidParameter);
    dst.width = 1;
    src.data = NULL;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, 0) == kvImageNullPointerArgument);
    dst.data = NULL;
    REQUIRE(vImageScale_ARGB8888(&src, &dst, NULL, kvImageGetTempBufferSize) > 0);
    REQUIRE(!memcmp(output, (uint8_t[]){1,2,3,4}, 4));
    return 0;
}

int main(void)
{
    if (test_scale() || test_scale_errors() || test_box() || test_box_errors() || test_permute())
        return 1;

    // The destination overlaps the next pixel. Ignore per-row padding.
    uint8_t pixels[] = {255, 0, 0, 64, 0, 255, 0, 128, 1, 2, 3, 4, 99};
    vImage_Buffer src = {pixels, 1, 2, 13}, dst = {pixels + 4, 1, 2, 9};
    REQUIRE(!vImagePremultiplyData_RGBA8888(&src, &dst, kvImageDoNotTile));
    REQUIRE(!memcmp(pixels + 4, (uint8_t[]){64, 0, 0, 64, 0, 128, 0, 128, 99}, 9));
    REQUIRE(!vImageUnpremultiplyData_RGBA8888(&dst, &dst, 0));
    REQUIRE(pixels[4] == 255 && pixels[9] == 255 && pixels[12] == 99);

    vImagePixelCount hist[4][256] = {{0}};
    vImagePixelCount *channels[] = {NULL, hist[1], hist[2], hist[3]};
    hist[1][10] = 42;
    REQUIRE(!vImageHistogramCalculation_ARGB8888(&dst, channels, kvImageLeaveAlphaUnchanged));
    REQUIRE(hist[1][10] == 0 && hist[1][255] == 1 && hist[3][128] == 1);
    REQUIRE(vImageHistogramCalculation_ARGB8888(&dst, channels, 0) == kvImageNullPointerArgument);

    // In-place dilation must not feed a previously expanded pixel back in.
    float data[4][4] = {{0, 1}, {1, 0}, {2, 0}, {3, 0}};
    float kernel[] = {0, 0, 0};
    vImage_Buffer f = {data, 1, 4, sizeof(data)};
    REQUIRE(!vImageDilate_ARGBFFFF(&f, &f, 0, 0, kernel, 1, 3, kvImageLeaveAlphaUnchanged));
    REQUIRE(data[1][1] == 1 && data[2][1] == 0 && data[0][0] == 0 && data[1][0] == 1);
    float out[4], weight = 0.5f;
    vImage_Buffer roi = {out, 1, 1, sizeof(out)};
    REQUIRE(!vImageDilate_ARGBFFFF(&f, &roi, 2, 0, &weight, 1, 1, 0));
    REQUIRE(out[0] == 2.5f && out[1] == 0.5f);
    REQUIRE(vImageDilate_ARGBFFFF(&f, &roi, SIZE_MAX, 0, kernel, 1, 3, 0) == kvImageInvalidOffset_X);
    REQUIRE(vImageDilate_ARGBFFFF(&f, &roi, 0, 0, kernel, 1, 2, 0) == kvImageInvalidKernelSize);

    uint8_t rows[] = {1, 2, 3, 4, 42, 5, 6, 7, 8, 43};
    vImage_Buffer image = {rows, 2, 1, 5};
    REQUIRE(!vImageVerticalReflect_ARGB8888(&image, &image, 0));
    REQUIRE(!memcmp(rows, (uint8_t[]){5, 6, 7, 8, 42, 1, 2, 3, 4, 43}, 10));
    image.rowBytes = SIZE_MAX;
    REQUIRE(vImageVerticalReflect_ARGB8888(&image, &image, 0) == kvImageInvalidRowBytes);
    image.rowBytes = 3;
    REQUIRE(vImageVerticalReflect_ARGB8888(&image, &image, 0) == kvImageInvalidRowBytes);
    printf("VIMAGE_EDGES_OK\n");
    return 0;
}
