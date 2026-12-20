/* M4 guest test: the vImage operations Office needs (premultiply, unpremultiply,
   vertical reflect, histogram, dilate). */
#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const vImagePixelCount w = 4, h = 3;
    size_t rowBytes = w * 4;

    uint8_t *src = calloc(h, rowBytes);
    uint8_t *dst = calloc(h, rowBytes);

    /* Premultiply/unpremultiply work on RGBA8888: byte 3 is alpha. */
    uint8_t *rgba = calloc(h, rowBytes);
    uint8_t *pre = calloc(h, rowBytes);
    uint8_t *back = calloc(h, rowBytes);
    for (vImagePixelCount y = 0; y < h; y++) {
        for (vImagePixelCount x = 0; x < w; x++) {
            uint8_t *p = rgba + y * rowBytes + x * 4;
            p[0] = (uint8_t)(40 + x * 20);
            p[1] = (uint8_t)(100 + y * 30);
            p[2] = 200;
            p[3] = (uint8_t)(x == 0 ? 0 : (x == 1 ? 64 : 255));
        }
    }
    vImage_Buffer rs = { rgba, h, w, rowBytes };
    vImage_Buffer rp = { pre, h, w, rowBytes };
    vImage_Buffer rb = { back, h, w, rowBytes };

    CHECK(vImagePremultiplyData_RGBA8888(&rs, &rp, kvImageNoFlags) == kvImageNoError,
          "vImagePremultiplyData_RGBA8888 returns kvImageNoError");
    CHECK(pre[3] == 0 && pre[0] == 0 && pre[1] == 0 && pre[2] == 0,
          "premultiply of a transparent pixel is zero");
    CHECK(pre[2 * 4 + 0] == rgba[2 * 4 + 0] && pre[2 * 4 + 3] == 255,
          "premultiply with alpha 255 keeps the colour");
    {
        unsigned expected = ((unsigned)rgba[1 * 4 + 0] * 64u + 127u) / 255u;
        CHECK(pre[1 * 4 + 0] == (uint8_t)expected, "premultiply with alpha 64 scales the colour");
    }
    CHECK(vImageUnpremultiplyData_RGBA8888(&rp, &rb, kvImageNoFlags) == kvImageNoError,
          "vImageUnpremultiplyData_RGBA8888 returns kvImageNoError");
    CHECK(back[3] == 0 && back[2 * 4 + 3] == 255, "unpremultiply keeps the alpha channel");
    {
        int close = 1;
        for (vImagePixelCount y = 0; y < h; y++) {
            for (vImagePixelCount x = 0; x < w; x++) {
                const uint8_t *sp = rgba + y * rowBytes + x * 4;
                const uint8_t *bp = back + y * rowBytes + x * 4;
                if (sp[3] == 0) continue;
                for (int c = 0; c < 3; c++) {
                    int diff = (int)bp[c] - (int)sp[c];
                    if (diff < -2 || diff > 2) close = 0;
                }
            }
        }
        CHECK(close, "premultiply+unpremultiply round trip is within rounding error");
    }
    free(rgba); free(pre); free(back);

    /* The remaining operations use ARGB8888: byte 0 is alpha. */
    for (vImagePixelCount y = 0; y < h; y++)
        for (vImagePixelCount x = 0; x < w; x++) {
            uint8_t *p = src + y * rowBytes + x * 4;
            p[0] = (uint8_t)(x * 64);
            p[1] = (uint8_t)(100 + y * 30);
            p[2] = 200;
            p[3] = (uint8_t)(40 + x * 20);
        }
    vImage_Buffer s = { src, h, w, rowBytes };
    vImage_Buffer d = { dst, h, w, rowBytes };

    /* vertical reflect: row 0 and row h-1 swap */
    memset(dst, 0, h * rowBytes);
    CHECK(vImageVerticalReflect_ARGB8888(&s, &d, kvImageNoFlags) == kvImageNoError,
          "vImageVerticalReflect_ARGB8888 returns kvImageNoError");
    CHECK(memcmp(dst, src + (h - 1) * rowBytes, rowBytes) == 0,
          "vertical reflect puts the last source row first");
    CHECK(memcmp(dst + (h - 1) * rowBytes, src, rowBytes) == 0,
          "vertical reflect puts the first source row last");

    /* vertical reflect in place */
    uint8_t *inplace = calloc(h, rowBytes);
    memcpy(inplace, src, h * rowBytes);
    vImage_Buffer bi = { inplace, h, w, rowBytes };
    CHECK(vImageVerticalReflect_ARGB8888(&bi, &bi, kvImageNoFlags) == kvImageNoError,
          "vertical reflect works in place");
    CHECK(memcmp(inplace, dst, h * rowBytes) == 0, "in-place vertical reflect matches the out-of-place result");
    free(inplace);

    /* histogram */
    vImagePixelCount histA[256] = {0}, histR[256] = {0}, histG[256] = {0}, histB[256] = {0};
    vImagePixelCount *hist[4] = { histA, histR, histG, histB };
    CHECK(vImageHistogramCalculation_ARGB8888(&s, hist, kvImageNoFlags) == kvImageNoError,
          "vImageHistogramCalculation_ARGB8888 returns kvImageNoError");
    {
        vImagePixelCount total = 0, sumR = 0;
        for (int i = 0; i < 256; i++) { total += histA[i]; sumR += histR[i]; }
        CHECK(total == w * h, "histogram counts every alpha sample");
        CHECK(sumR == w * h, "histogram counts every red sample");
        /* ARGB8888 memory order is A,R,G,B: the alpha samples are p[0], which the
           loop below sets to 0/64/128/192 across the row. */
        CHECK(histA[0] == 3 && histA[64] == 3 && histA[128] == 3 && histA[192] == 3,
              "histogram bins the alpha values correctly");
    }

    /* dilate on 32-bit float pixels: a bright pixel grows by one */
    {
        const vImagePixelCount fw = 5, fh = 5;
        size_t frow = fw * 4 * sizeof(float);
        float *fsrc = calloc(fh, frow), *fdst = calloc(fh, frow);
        for (vImagePixelCount y = 0; y < fh; y++)
            for (vImagePixelCount x = 0; x < fw; x++)
                for (int c = 0; c < 4; c++)
                    fsrc[(y * fw + x) * 4 + c] = 0.0f;
        for (int c = 0; c < 4; c++) fsrc[(2 * fw + 2) * 4 + c] = 1.0f;
        float kernel[9];
        for (int i = 0; i < 9; i++) kernel[i] = 0.0f;
        vImage_Buffer fsrcBuf = { fsrc, fh, fw, frow };
        vImage_Buffer fdstBuf = { fdst, fh, fw, frow };
        CHECK(vImageDilate_ARGBFFFF(&fsrcBuf, &fdstBuf, 0, 0, kernel, 3, 3, kvImageNoFlags) == kvImageNoError,
              "vImageDilate_ARGBFFFF returns kvImageNoError");
        int grown = 1;
        for (vImagePixelCount y = 1; y <= 3; y++)
            for (vImagePixelCount x = 1; x <= 3; x++)
                if (fdst[(y * fw + x) * 4 + 0] != 1.0f) grown = 0;
        CHECK(grown, "dilate spreads the bright pixel over the 3x3 neighbourhood");
        CHECK(fdst[0] == 0.0f, "dilate leaves the far corner dark");
        free(fsrc); free(fdst);
    }

    /* error paths */
    CHECK(vImagePremultiplyData_RGBA8888(NULL, &d, 0) == kvImageNullPointerArgument,
          "premultiply rejects a NULL source");
    CHECK(vImageVerticalReflect_ARGB8888(&s, &d, 0x40000000) == kvImageUnknownFlagsBit,
          "vertical reflect rejects unknown flags");
    CHECK(vImageDilate_ARGBFFFF(&s, &d, 0, 0, NULL, 3, 3, 0) == kvImageInvalidKernelSize,
          "dilate rejects a NULL kernel");

    free(src); free(dst);
    printf("VIMAGE_OPS_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
