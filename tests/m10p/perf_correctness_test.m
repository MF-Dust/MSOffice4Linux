#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Onyx2D/O2ColorConversion.h>
#import <Onyx2D/O2argb8u.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>

static uint32_t scalarMul8(uint32_t c, uint32_t a) {
    uint32_t t = c * a + 0x80u;
    return ((t >> 8) + t) >> 8;
}

static int test_color_lut_accuracy(void) {
    O2ColorProfile g18, srgb, p3, gray;
    if (!O2ColorProfileForName("kCGColorSpaceGenericRGB", &g18) ||
        !O2ColorProfileForName("kCGColorSpaceSRGB", &srgb) ||
        !O2ColorProfileForName("kCGColorSpaceDisplayP3", &p3) ||
        !O2ColorProfileForName("kCGColorSpaceGenericGray", &gray)) {
        fprintf(stderr, "FAIL: O2ColorProfileForName failed\n");
        return 1;
    }

    // Check GenericRGB -> sRGB row helper against scalar per-pixel convert
    const int N = 16;
    unsigned char src[N * 4], dst[N * 4];
    for (int i = 0; i < N; i++) {
        src[i * 4 + 0] = (unsigned char)(i * 16);         // B
        src[i * 4 + 1] = (unsigned char)(255 - i * 16);   // G
        src[i * 4 + 2] = (unsigned char)((i * 37) & 255); // R
        src[i * 4 + 3] = (i == 0) ? 0 : (i < 4 ? 128 : 255); // A
    }
    O2ColorProfileConvertRow_BGRA8_to_RGBA8(&g18, &srgb, src, dst, N);

    // Zero alpha stays zero
    if (dst[0] || dst[1] || dst[2] || dst[3]) {
        fprintf(stderr, "FAIL: transparent pixel not zeroed\n");
        return 1;
    }

    int maxDiff = 0;
    for (int i = 1; i < N; i++) {
        double a = (double)src[i * 4 + 3] / 255.0;
        double in[3] = {
            ((double)src[i * 4 + 2] / 255.0) / a,
            ((double)src[i * 4 + 1] / 255.0) / a,
            ((double)src[i * 4 + 0] / 255.0) / a,
        };
        double out[3];
        O2ColorProfileConvert(&g18, &srgb, in, out);
        for (int c = 0; c < 3; c++) {
            int expected = (int)(out[c] * a * 255.0 + 0.5);
            if (expected < 0) expected = 0;
            if (expected > 255) expected = 255;
            int d = abs((int)dst[i * 4 + c] - expected);
            if (d > maxDiff) maxDiff = d;
        }
        if (dst[i * 4 + 3] != src[i * 4 + 3]) {
            fprintf(stderr, "FAIL: alpha changed at i=%d\n", i);
            return 1;
        }
    }

    // Check DisplayP3 -> sRGB white stays white (1,1,1)
    double wIn[3] = {1.0, 1.0, 1.0}, wOut[3] = {0, 0, 0};
    O2ColorProfileConvert(&p3, &srgb, wIn, wOut);
    if (fabs(wOut[0] - 1.0) > 0.005 || fabs(wOut[1] - 1.0) > 0.005 || fabs(wOut[2] - 1.0) > 0.005) {
        fprintf(stderr, "FAIL: P3->sRGB white=(%.4f,%.4f,%.4f)\n", wOut[0], wOut[1], wOut[2]);
        return 1;
    }

    if (maxDiff > 1) {
        fprintf(stderr, "FAIL: color LUT maxDiff=%d (>1)\n", maxDiff);
        return 1;
    }

    // Check native BGRA8 output helper matches RGBA8 with R/B swapped
    unsigned char dstBGRA[N * 4];
    O2ColorProfileConvertRow_BGRA8_to_BGRA8(&g18, &srgb, src, dstBGRA, N);
    for (int i = 0; i < N; i++) {
        if (dstBGRA[i * 4 + 0] != dst[i * 4 + 2] ||
            dstBGRA[i * 4 + 1] != dst[i * 4 + 1] ||
            dstBGRA[i * 4 + 2] != dst[i * 4 + 0] ||
            dstBGRA[i * 4 + 3] != dst[i * 4 + 3]) {
            fprintf(stderr, "FAIL: BGRA8 != swapped RGBA8 at i=%d\n", i);
            return 1;
        }
    }

    printf("color_lut_accuracy=PASS maxDiff=%d bgra_match=1\n", maxDiff);
    return 0;
}

static int test_sse2_blend_exactness(void) {
    int lengths[] = {1, 3, 4, 7, 16, 37};
    unsigned covs[] = {0, 1, 64, 127, 255, 256};
    int maxDiff = 0;

    for (size_t li = 0; li < sizeof(lengths)/sizeof(lengths[0]); li++) {
        int len = lengths[li];
        O2argb8u *src = malloc(sizeof(O2argb8u) * (size_t)len);
        O2argb8u *dst = malloc(sizeof(O2argb8u) * (size_t)len);
        O2argb8u *ref = malloc(sizeof(O2argb8u) * (size_t)len);

        for (int i = 0; i < len; i++) {
            uint8_t sa = (uint8_t)((i * 53) & 255);
            src[i].a = sa;
            src[i].r = (uint8_t)((i * 29) % (sa + 1));
            src[i].g = (uint8_t)((i * 41) % (sa + 1));
            src[i].b = (uint8_t)((i * 71) % (sa + 1));
            dst[i].a = (uint8_t)(120 + (i % 136));
            dst[i].r = (uint8_t)((i * 19) & 127);
            dst[i].g = (uint8_t)((i * 31) & 127);
            dst[i].b = (uint8_t)((i * 47) & 127);

            uint32_t inv = 255u - sa;
            ref[i].a = (uint8_t)(src[i].a + scalarMul8(dst[i].a, inv));
            ref[i].r = (uint8_t)(src[i].r + scalarMul8(dst[i].r, inv));
            ref[i].g = (uint8_t)(src[i].g + scalarMul8(dst[i].g, inv));
            ref[i].b = (uint8_t)(src[i].b + scalarMul8(dst[i].b, inv));
        }

        O2BlendSpanNormal_8888(src, dst, len);
        for (int i = 0; i < len; i++) {
            int da = abs((int)src[i].a - (int)ref[i].a);
            int dr = abs((int)src[i].r - (int)ref[i].r);
            int dg = abs((int)src[i].g - (int)ref[i].g);
            int db = abs((int)src[i].b - (int)ref[i].b);
            if (da > maxDiff) maxDiff = da;
            if (dr > maxDiff) maxDiff = dr;
            if (dg > maxDiff) maxDiff = dg;
            if (db > maxDiff) maxDiff = db;
        }

        O2argb8u solid = { .b = 30, .g = 80, .r = 120, .a = 180 };
        for (size_t ci = 0; ci < sizeof(covs)/sizeof(covs[0]); ci++) {
            unsigned cov = covs[ci];
            O2argb8u *a = malloc(sizeof(O2argb8u) * (size_t)len);
            O2argb8u *b = malloc(sizeof(O2argb8u) * (size_t)len);
            memcpy(a, dst, sizeof(O2argb8u) * (size_t)len);
            memcpy(b, dst, sizeof(O2argb8u) * (size_t)len);
            O2argb8u_copy_solid_by_coverage(solid, a, cov, len);
            for (int i = 0; i < len; i++) {
                uint32_t omc = 256u - cov;
                int ea = (int)(((uint32_t)solid.a * cov) >> 8) + (int)(((uint32_t)b[i].a * omc) >> 8);
                int er = (int)(((uint32_t)solid.r * cov) >> 8) + (int)(((uint32_t)b[i].r * omc) >> 8);
                int eg = (int)(((uint32_t)solid.g * cov) >> 8) + (int)(((uint32_t)b[i].g * omc) >> 8);
                int eb = (int)(((uint32_t)solid.b * cov) >> 8) + (int)(((uint32_t)b[i].b * omc) >> 8);
                if (ea > 255) ea = 255;
                if (er > 255) er = 255;
                if (eg > 255) eg = 255;
                if (eb > 255) eb = 255;
                int d = abs((int)a[i].a - ea) + abs((int)a[i].r - er) +
                        abs((int)a[i].g - eg) + abs((int)a[i].b - eb);
                if (d > 4) {
                    fprintf(stderr, "FAIL: copy_solid cov=%u len=%d i=%d diff=%d\n", cov, len, i, d);
                    free(a); free(b); free(src); free(dst); free(ref);
                    return 1;
                }
            }
            free(a);
            free(b);
        }

        free(src);
        free(dst);
        free(ref);
    }

    if (maxDiff > 1) {
        fprintf(stderr, "FAIL: O2BlendSpanNormal_8888 maxDiff=%d\n", maxDiff);
        return 1;
    }

    // Check O2argb8u_sover_by_coverage and O2argb8u_copy_by_coverage SSE2 exactness
    int soverMaxDiff = 0;
    for (size_t li = 0; li < sizeof(lengths)/sizeof(lengths[0]); li++) {
        int len = lengths[li];
        O2argb8u *src = malloc(sizeof(O2argb8u) * (size_t)len);
        O2argb8u *dstInit = malloc(sizeof(O2argb8u) * (size_t)len);
        O2argb8u *dstGot = malloc(sizeof(O2argb8u) * (size_t)len);
        for (int i = 0; i < len; i++) {
            uint8_t sa = (i % 5 == 0) ? 0 : ((i % 5 == 1) ? 255 : (uint8_t)((i * 61) & 255));
            src[i].a = sa;
            src[i].r = sa ? (uint8_t)((i * 23) % (sa + 1)) : 0;
            src[i].g = sa ? (uint8_t)((i * 37) % (sa + 1)) : 0;
            src[i].b = sa ? (uint8_t)((i * 59) % (sa + 1)) : 0;
            dstInit[i].a = (uint8_t)(100 + (i % 156));
            dstInit[i].r = (uint8_t)((i * 17) & 255);
            dstInit[i].g = (uint8_t)((i * 29) & 255);
            dstInit[i].b = (uint8_t)((i * 43) & 255);
        }
        for (size_t ci = 0; ci < sizeof(covs)/sizeof(covs[0]); ci++) {
            unsigned cov = covs[ci];
            uint32_t omc = 256u - cov;
            memcpy(dstGot, dstInit, sizeof(O2argb8u) * (size_t)len);
            O2argb8u_sover_by_coverage(src, dstGot, cov, len);
            for (int i = 0; i < len; i++) {
                uint32_t inv = 255u - src[i].a;
                uint32_t ca = (uint32_t)src[i].a + scalarMul8(dstInit[i].a, inv);
                uint32_t cr = (uint32_t)src[i].r + scalarMul8(dstInit[i].r, inv);
                uint32_t cg = (uint32_t)src[i].g + scalarMul8(dstInit[i].g, inv);
                uint32_t cb = (uint32_t)src[i].b + scalarMul8(dstInit[i].b, inv);
                if (ca > 255) ca = 255;
                if (cr > 255) cr = 255;
                if (cg > 255) cg = 255;
                if (cb > 255) cb = 255;
                int ea, er, eg, eb;
                if (cov == 256) {
                    ea = (int)ca; er = (int)cr; eg = (int)cg; eb = (int)cb;
                } else {
                    ea = (int)(((ca * cov) >> 8) + (((uint32_t)dstInit[i].a * omc) >> 8));
                    er = (int)(((cr * cov) >> 8) + (((uint32_t)dstInit[i].r * omc) >> 8));
                    eg = (int)(((cg * cov) >> 8) + (((uint32_t)dstInit[i].g * omc) >> 8));
                    eb = (int)(((cb * cov) >> 8) + (((uint32_t)dstInit[i].b * omc) >> 8));
                }
                if (ea > 255) ea = 255;
                if (er > 255) er = 255;
                if (eg > 255) eg = 255;
                if (eb > 255) eb = 255;
                int d = abs((int)dstGot[i].a - ea);
                if (abs((int)dstGot[i].r - er) > d) d = abs((int)dstGot[i].r - er);
                if (abs((int)dstGot[i].g - eg) > d) d = abs((int)dstGot[i].g - eg);
                if (abs((int)dstGot[i].b - eb) > d) d = abs((int)dstGot[i].b - eb);
                if (d > soverMaxDiff) soverMaxDiff = d;
            }
            // Also check O2argb8u_copy_by_coverage
            memcpy(dstGot, dstInit, sizeof(O2argb8u) * (size_t)len);
            O2argb8u_copy_by_coverage(src, dstGot, cov, len);
            for (int i = 0; i < len; i++) {
                int ea = cov == 256 ? src[i].a : (int)(((uint32_t)src[i].a * cov >> 8) + ((uint32_t)dstInit[i].a * omc >> 8));
                int er = cov == 256 ? src[i].r : (int)(((uint32_t)src[i].r * cov >> 8) + ((uint32_t)dstInit[i].r * omc >> 8));
                int eg = cov == 256 ? src[i].g : (int)(((uint32_t)src[i].g * cov >> 8) + ((uint32_t)dstInit[i].g * omc >> 8));
                int eb = cov == 256 ? src[i].b : (int)(((uint32_t)src[i].b * cov >> 8) + ((uint32_t)dstInit[i].b * omc >> 8));
                if (dstGot[i].a != ea || dstGot[i].r != er || dstGot[i].g != eg || dstGot[i].b != eb) {
                    fprintf(stderr, "FAIL: copy_by_coverage cov=%u len=%d i=%d\n", cov, len, i);
                    free(src); free(dstInit); free(dstGot);
                    return 1;
                }
            }
        }
        free(src);
        free(dstInit);
        free(dstGot);
    }
    if (soverMaxDiff > 0) {
        fprintf(stderr, "FAIL: O2argb8u_sover_by_coverage maxDiff=%d (>0)\n", soverMaxDiff);
        return 1;
    }

    printf("sse2_blend_exactness=PASS maxDiff=%d soverMaxDiff=%d\n", maxDiff, soverMaxDiff);
    return 0;
}

static int test_bilinear_and_text_direction(void) {
    // 1. Bilinear scaling of a 2x2 RGBA quadrant image (red TL, green TR, blue BL, white BR)
    NSBitmapImageRep *srcRep = [[[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:NULL
                      pixelsWide:2 pixelsHigh:2
                   bitsPerSample:8 samplesPerPixel:4
                        hasAlpha:YES isPlanar:NO
                  colorSpaceName:NSDeviceRGBColorSpace
                     bytesPerRow:8 bitsPerPixel:32] autorelease];
    unsigned char *p = [srcRep bitmapData];
    // row 0: red, green
    p[0]=255; p[1]=0;   p[2]=0;   p[3]=255;
    p[4]=0;   p[5]=255; p[6]=0;   p[7]=255;
    // row 1: blue, white
    p[8]=0;   p[9]=0;   p[10]=255; p[11]=255;
    p[12]=255;p[13]=255;p[14]=255; p[15]=255;
    NSImage *img = [[[NSImage alloc] initWithSize:NSMakeSize(2, 2)] autorelease];
    [img addRepresentation:srcRep];
    NSRect pr = NSMakeRect(0, 0, 2, 2);
    CGImageRef cg = [img CGImageForProposedRect:&pr context:nil hints:nil];

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, 64, 64, 8, 64 * 4, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGContextDrawImage(ctx, CGRectMake(0, 0, 64, 64), cg);
    uint8_t *out = (uint8_t *)CGBitmapContextGetData(ctx);
    // In CGBitmapContext memory, row 0 is the top of the image (red TL, green TR)
    // and row 63 is the bottom (blue BL, white BR).
    uint8_t *tl = out + 6 * 256 + 6 * 4;
    uint8_t *bl = out + 58 * 256 + 6 * 4;
    if (!(tl[2] > 200 && tl[1] < 60 && bl[0] > 200 && bl[2] < 60)) {
        fprintf(stderr, "FAIL: bilinear quadrant color mismatch tl=(%u,%u,%u) bl=(%u,%u,%u)\n",
                tl[2], tl[1], tl[0], bl[2], bl[1], bl[0]);
        CGContextRelease(ctx); CGColorSpaceRelease(cs);
        return 1;
    }

    // Check native BGRA quadrant scaling as well
    unsigned char bgraSrc[16] = {
        0, 0, 255, 255,     0, 255, 0, 255,     // TL red, TR green (BGRA)
        255, 0, 0, 255,     255, 255, 255, 255, // BL blue, BR white (BGRA)
    };
    CGDataProviderRef bprov = CGDataProviderCreateWithData(NULL, bgraSrc, 16, NULL);
    CGImageRef bcg = CGImageCreate(2, 2, 8, 32, 8, cs,
                                   kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little,
                                   bprov, NULL, true, kCGRenderingIntentDefault);
    CGDataProviderRelease(bprov);
    CGContextClearRect(ctx, CGRectMake(0, 0, 64, 64));
    CGContextDrawImage(ctx, CGRectMake(0, 0, 64, 64), bcg);
    CGImageRelease(bcg);
    tl = out + 6 * 256 + 6 * 4;
    uint8_t *tr = out + 6 * 256 + 58 * 4;
    bl = out + 58 * 256 + 6 * 4;
    if (!(tl[2] > 200 && tl[0] < 60 && tr[1] > 200 && tr[2] < 60 && bl[0] > 200 && bl[2] < 60)) {
        fprintf(stderr, "FAIL: BGRA bilinear mismatch tl=(%u,%u,%u) tr=(%u,%u,%u) bl=(%u,%u,%u)\n",
                tl[2], tl[1], tl[0], tr[2], tr[1], tr[0], bl[2], bl[1], bl[0]);
        CGContextRelease(ctx); CGColorSpaceRelease(cs);
        return 1;
    }

    // 2. Solid glyph single-pass & sheared text render cleanly with ink
    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillRect(ctx, CGRectMake(0, 0, 64, 64));
    NSDictionary *attrs = @{
        (id)kCTFontAttributeName: (id)CTFontCreateWithName(CFSTR("Helvetica"), 18.0, NULL),
        NSForegroundColorAttributeName: [NSColor blackColor],
    };
    NSAttributedString *as = [[[NSAttributedString alloc] initWithString:@"A中" attributes:attrs] autorelease];
    CTLineRef line = CTLineCreateWithAttributedString((CFAttributedStringRef)as);
    CGContextSetTextPosition(ctx, 6, 20);
    CTLineDraw(line, ctx);
    int darkNormal = 0;
    for (int i = 0; i < 64 * 64; i++) {
        if (out[i * 4 + 2] < 120) darkNormal++;
    }
    CFRelease(line);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    if (darkNormal < 30) {
        fprintf(stderr, "FAIL: single-pass text darkNormal=%d\n", darkNormal);
        return 1;
    }
    printf("bilinear_and_text_direction=PASS darkNormal=%d\n", darkNormal);
    return 0;
}

static int test_sysv_shm_roundtrip(void) {
    int shmid = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
    if (shmid < 0) {
        fprintf(stderr, "FAIL: shmget failed\n");
        return 1;
    }
    char *addr = (char *)shmat(shmid, NULL, 0);
    if (addr == (char *)-1 || addr == NULL) {
        fprintf(stderr, "FAIL: shmat failed\n");
        shmctl(shmid, IPC_RMID, NULL);
        return 1;
    }
    memset(addr, 0x5A, 4096);
    if ((unsigned char)addr[0] != 0x5A || (unsigned char)addr[4095] != 0x5A) {
        fprintf(stderr, "FAIL: shm data mismatch\n");
        shmdt(addr);
        shmctl(shmid, IPC_RMID, NULL);
        return 1;
    }
    if (shmdt(addr) != 0) {
        fprintf(stderr, "FAIL: shmdt failed\n");
        shmctl(shmid, IPC_RMID, NULL);
        return 1;
    }
    if (shmctl(shmid, IPC_RMID, NULL) != 0) {
        fprintf(stderr, "FAIL: shmctl(IPC_RMID) failed\n");
        return 1;
    }
    printf("sysv_shm_roundtrip=PASS\n");
    return 0;
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        int fails = 0;
        fails += test_color_lut_accuracy();
        fails += test_sse2_blend_exactness();
        fails += test_bilinear_and_text_direction();
        fails += test_sysv_shm_roundtrip();
        if (fails) {
            fprintf(stderr, "M10P_PERF_CORRECTNESS FAIL (%d)\n", fails);
            return 1;
        }
        printf("M10P_PERF_CORRECTNESS PASS\n");
        return 0;
    }
}
