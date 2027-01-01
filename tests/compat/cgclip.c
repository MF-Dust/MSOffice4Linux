// Exercise clipping and CGRect returns through the public Mach-O ABI.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static const CGBitmapInfo bgra = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
static const CGRect all = {{0, 0}, {32, 20}};

static bool bounds(CGContextRef c, double x, double y, double w, double h)
{
    CGRect r = CGContextGetClipBoundingBox(c);
    if (__builtin_fabs(r.origin.x - x) < 1e-9 && __builtin_fabs(r.origin.y - y) < 1e-9 &&
        __builtin_fabs(r.size.width - w) < 1e-9 && __builtin_fabs(r.size.height - h) < 1e-9)
        return true;
    fprintf(stderr, "clip bounds %.12g %.12g %.12g %.12g\n",
            r.origin.x, r.origin.y, r.size.width, r.size.height);
    return false;
}

static int scene(CGContextRef c)
{
    REQUIRE(bounds(c, 0, 0, 32, 20));
    CGContextSaveGState(c);
    CGContextAddRect(c, all);
    CGContextClipToRect(c, CGRectMake(2, 2, 28, 16));
    REQUIRE(CGContextIsPathEmpty(c));
    CGContextAddRect(c, all);
    // One union, including the overlap with a reversed rectangle.
    CGRect boxes[] = {{{0, 0}, {9, 20}}, {{14, 1}, {-8, 18}}, {{18, 0}, {13, 20}}};
    CGContextClipToRects(c, boxes, 3);
    boxes[0] = all;
    REQUIRE(CGContextIsPathEmpty(c) && bounds(c, 2, 2, 28, 16));
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, all);

    for (int i = 0; i < 2; ++i) {
        int x = 16*i;
        CGContextSaveGState(c);
        CGContextAddLines(c, (CGPoint[]){{x,4}, {x+16,4}, {x+16,16}, {x,16}}, 4);
        CGContextAddRect(c, CGRectMake(x+5, 7, 6, 6));
        CGContextTranslateCTM(c, x, 2);
        if (i)
            CGContextEOClip(c);
        else
            CGContextClip(c);
        REQUIRE(CGContextIsPathEmpty(c) && bounds(c, 2, 2, 12, 12));
        CGContextSaveGState(c);
        CGContextSetRGBFillColor(c, 0, 1, 0, 1);
        // EOClip must not change the fill rule of a later FillPath.
        CGContextAddRect(c, all);
        CGContextAddRect(c, all);
        CGContextFillPath(c);
        CGContextClipToRect(c, CGRectMake(5, 5, 6, 6));
        REQUIRE(i ? CGRectIsNull(CGContextGetClipBoundingBox(c)) : bounds(c, 5, 5, 6, 6));
        CGContextSetRGBFillColor(c, 0, 0, 1, 1);
        CGContextFillRect(c, all);
        CGContextRestoreGState(c);
        CGContextRestoreGState(c);
    }

    CGContextSetLineWidth(c, 2);
    CGContextMoveToPoint(c, 0, 3);
    CGContextAddLineToPoint(c, 32, 3);
    CGContextStrokePath(c);
    CGContextRestoreGState(c);
    REQUIRE(bounds(c, 0, 0, 32, 20));
    CGContextFillRect(c, CGRectMake(15, 0, 2, 20));
    return 0;
}

static int test_pixels(CGColorSpaceRef space)
{
    enum { stride = 32*4+3 };
    static uint8_t storage[20*stride + 2];
    for (int native = 0; native < 2; ++native) {
        memset(storage, 42, sizeof(storage));
        CGContextRef c = CGBitmapContextCreate(native ? NULL : storage+1, 32, 20, 8,
                                               native ? 0 : stride, space,
                                               native ? bgra : kCGImageAlphaPremultipliedLast);
        REQUIRE(c);
        uint8_t *bytes = CGBitmapContextGetData(c);
        size_t row = CGBitmapContextGetBytesPerRow(c);
        for (int y = 0; y < 20; ++y)
            memset(bytes+y*row, 255, 128);
        REQUIRE(!scene(c));
        for (int y = 0; y < 20; ++y) {
            const uint8_t *p = bytes+(19-y)*row;
            for (int x = 0; x < 32; ++x, p += 4) {
                int u = x % 16;
                bool band = u >= 2 && u < 14 && y >= 2 && y < 18;
                bool inner = u >= 5 && u < 11 && y >= 7 && y < 13;
                bool black = x == 15 || x == 16 || (band && y < 4);
                bool green = band && y >= 4 && y < 16 && !inner;
                bool blue = x < 16 && inner;
                bool red = band && !black && !green && !blue;
                bool white = !band && !black;
                REQUIRE(p[native ? 2 : 0] == 255*(red || white));
                REQUIRE(p[1] == 255*(green || white));
                REQUIRE(p[native ? 0 : 2] == 255*(blue || white) && p[3] == 255);
            }
            if (!native)
                REQUIRE(p[0] == 42 && p[1] == 42 && p[2] == 42);
        }
        REQUIRE(storage[0] == 42 && storage[sizeof(storage)-1] == 42);
        CGContextRelease(c);
    }
    return 0;
}

static int test_geometry(CGColorSpaceRef space)
{
    REQUIRE(CGRectIsEmpty(CGRectZero) && !CGRectIsNull(CGRectZero));
    REQUIRE(CGRectIsEmpty(CGRectNull) && CGRectIsNull(CGRectNull));
    REQUIRE(CGRectIsNull(CGRectApplyAffineTransform(CGRectNull, CGAffineTransformIdentity)));
    REQUIRE(!CGRectIsEmpty(CGRectMake(2, 3, -1, 1)));
    REQUIRE(CGRectIsEmpty(CGRectMake(1, 2, -4, 0)));
    CGContextRef c = CGBitmapContextCreate(NULL, 32, 20, 8, 0, space, bgra);
    REQUIRE(c);
    CGContextClip(c);
    CGContextEOClip(c);
    REQUIRE(bounds(c, 0, 0, 32, 20));
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 20, 4);
    CGContextScaleCTM(c, -2, 2);
    CGContextClipToRect(c, CGRectMake(1.2, -3, 4.3, 10));
    REQUIRE(bounds(c, 1.2, -2, 4.3, 9));
    CGContextSaveGState(c);
    CGContextRotateCTM(c, 1.5707963267948966);
    REQUIRE(bounds(c, -2, -5.5, 9, 4.3));
    CGContextRestoreGState(c);
    CGContextRestoreGState(c);

    CGContextSaveGState(c);
    CGContextSetShouldAntialias(c, false);
    CGContextConcatCTM(c, CGAffineTransformMake(1, 0, 2, 1, 1, 2));
    CGContextClipToRect(c, CGRectMake(1, 1, 5, 6));
    REQUIRE(bounds(c, 1, 1, 5, 6)); // Inverting the device bounding box is too loose.
    CGContextConcatCTM(c, CGAffineTransformMake(1, 0, -2, 1, 3, -2));
    REQUIRE(bounds(c, 4, 3, 17, 6));
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(0, 0, 8, 20));
    REQUIRE(bounds(c, 4, 3, 4, 2));
    CGContextRestoreGState(c);
    CGContextFillRect(c, all);
    const uint8_t *p = CGBitmapContextGetData(c);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 32; ++x) {
            bool hit = y >= 3 && y < 9 && x >= 2*y-1 && x < 2*y+4;
            REQUIRE(p[((19-y)*32+x)*4+3] == 255*hit);
        }
    CGContextRestoreGState(c);

    // Intersections between sloping edges create new extreme points.
    CGContextSaveGState(c);
    CGContextAddLines(c, (CGPoint[]){{0,0}, {20,0}, {10,20}}, 3);
    CGContextClip(c);
    CGContextAddLines(c, (CGPoint[]){{0,20}, {20,20}, {10,0}}, 3);
    CGContextClip(c);
    REQUIRE(bounds(c, 5, 0, 10, 20));
    CGContextRestoreGState(c);

    // Nearly horizontal sides cross the vertical clip edges within a
    // few ulps of y=16. The width must still be exactly 11 user units.
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(7, 0, 11, 20));
    CGContextConcatCTM(c, CGAffineTransformMake(1, 1e-16, 0, 1, 0, 16));
    CGContextClipToRect(c, CGRectMake(0, 0, 31, 3));
    REQUIRE(bounds(c, 7, 0, 11, 3));
    CGContextRestoreGState(c);

    CGContextSaveGState(c);
    CGContextAddRect(c, all);
    CGContextAddRect(c, all);
    CGContextEOClip(c);
    REQUIRE(CGRectIsNull(CGContextGetClipBoundingBox(c)));
    CGContextRestoreGState(c);
    CGContextClearRect(c, all);
    for (int mode = 0; mode < 6; ++mode) {
        CGContextSaveGState(c);
        if (mode == 0)
            CGContextClipToRects(c, NULL, 0);
        if (mode == 1)
            CGContextClipToRect(c, CGRectMake(1, 1, 0, 10));
        if (mode == 2)
            CGContextClipToRect(c, CGRectMake(-2, -8, 2, 11));
        if (mode == 3) {
            CGContextMoveToPoint(c, 3, 4);
            CGContextClip(c);
        }
        if (mode == 4) {
            CGContextScaleCTM(c, 0, 1);
            REQUIRE(CGRectIsNull(CGContextGetClipBoundingBox(c)));
            CGContextClipToRect(c, all);
        }
        if (mode == 5)
            CGContextClipToRect(c, CGRectNull);
        REQUIRE(CGContextIsPathEmpty(c) && CGRectIsNull(CGContextGetClipBoundingBox(c)));
        CGContextFillRect(c, all);
        CGContextRestoreGState(c);
    }
    for (int i = 0; i < 32*20*4; ++i)
        REQUIRE(!p[i]);
    CGContextRelease(c);
    return 0;
}

static int test_image(CGColorSpaceRef space)
{
    CGContextRef c = CGBitmapContextCreate(NULL, 32, 20, 8, 129, space, kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    CGContextSetRGBFillColor(c, 0, 1, 0, 1);
    CGContextFillRect(c, all);
    CGImageRef image = CGBitmapContextCreateImage(c);
    REQUIRE(image);
    CGContextClipToRect(c, CGRectMake(5, 1, 13, 16));
    CGContextClearRect(c, all);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(0, 5, 20, 3));
    CGContextAddRect(c, CGRectMake(7, 0, 2, 20));
    CGContextDrawImage(c, CGRectMake(0, 0, 13, 20), image);
    CGImageRelease(image);
    REQUIRE(!CGContextIsPathEmpty(c) && bounds(c, 5, 5, 13, 3));
    CGContextRestoreGState(c);
    CGContextClip(c);
    REQUIRE(bounds(c, 7, 1, 2, 16));
    CGContextSetGrayFillColor(c, 0, 1);
    CGContextFillRect(c, all);
    const uint8_t *p = CGBitmapContextGetData(c);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 32; ++x) {
            bool in = x >= 5 && x < 18 && y >= 1 && y < 17;
            bool black = in && x >= 7 && x < 9;
            bool green = !in || (!black && x < 13 && y >= 5 && y < 8);
            const uint8_t *q = p + (19-y)*129 + 4*x;
            REQUIRE(!q[0] && q[1] == 255*green && !q[2] && q[3] == 255*(black || green));
        }
    CGContextRelease(c);
    return 0;
}

// The overlap is a single column from y=23 through y=28. The lower
// component of the first clip must not extend that column down to y=19.
static int test_nested_regions(CGColorSpaceRef space, bool antialias)
{
    CGContextRef c = CGBitmapContextCreate(NULL, 47, 31, 8, 0, space, bgra);
    REQUIRE(c);
    CGContextAddRect(c, CGRectMake(3, 23, 31, 6));
    CGContextAddRect(c, CGRectMake(15, 12, 22, 7));
    CGContextEOClip(c);
    CGContextSaveGState(c);
    CGContextSetShouldAntialias(c, antialias);
    CGContextAddRect(c, CGRectMake(3, 13, 1, 20));
    CGContextAddRect(c, CGRectMake(2, 23, 3, 6));
    CGContextAddRect(c, CGRectMake(8, 30, 2, 1));
    CGContextEOClip(c);
    REQUIRE(bounds(c, 4, 23, 1, 6));
    CGContextFillRect(c, CGRectMake(0, 0, 47, 31));
    const uint8_t *pixels = CGBitmapContextGetData(c);
    for (int y = 0; y < 31; ++y)
        for (int x = 0; x < 47; ++x)
            REQUIRE(pixels[4*((30-y)*47+x)+3] == 255*(x == 4 && y >= 23 && y < 29));
    CGContextRestoreGState(c);
    REQUIRE(bounds(c, 3, 12, 34, 17));
    CGContextRelease(c);
    return 0;
}

static int test_sampling(CGColorSpaceRef space)
{
    for (int i = 0; i < 4; ++i) {
        CGContextRef c = CGBitmapContextCreate(NULL, 8, 1, 8, 32, space, bgra);
        REQUIRE(c);
        CGContextSetShouldAntialias(c, i & 1);
        CGContextClipToRect(c, CGRectMake(1.25, 0, 3.5, 1));
        CGContextSetShouldAntialias(c, i & 2);
        CGContextFillRect(c, all);
        const uint8_t *p = CGBitmapContextGetData(c);
        REQUIRE(!p[3] && p[11] == 255 && p[15] == 255 && !p[23]);
        REQUIRE(p[7] == p[19] && p[7] > 0 && (p[7] < 255) == (i & 1));
        CGContextRelease(c);
    }
    return 0;
}

static int test_invalid(CGColorSpaceRef space)
{
    CGContextRef bad[] = {NULL, (CGContextRef)space, (CGContextRef)(uintptr_t)1};
    for (int i = 0; i < 3; ++i) {
        CGContextClip(bad[i]);
        CGContextEOClip(bad[i]);
        CGContextClipToRect(bad[i], all);
        CGContextClipToRects(bad[i], &all, 1);
        REQUIRE(bounds(bad[i], 0, 0, 0, 0));
    }
    CGContextRef c = CGBitmapContextCreate(NULL, 32, 20, 8, 0, space, bgra);
    REQUIRE(c);
    CGContextAddRect(c, all);
    CGContextClipToRect(c, CGRectMake(1, 2, __builtin_inf(), 4));
    CGContextClipToRects(c, NULL, 3);
    CGContextClipToRects(c, &all, SIZE_MAX);
    CGRect rects[] = {{{1, 1}, {2, 3}}, {{0, __builtin_nan("")}, {2, 1}}};
    CGContextClipToRects(c, rects, 2);
    REQUIRE(!CGContextIsPathEmpty(c) && bounds(c, 0, 0, 32, 20));
    for (int i = 0; i < 129; ++i) {
        CGContextSaveGState(c);
        CGContextClipToRect(c, CGRectMake(i/8., 0, 32, 20));
    }
    for (int i = 128; i >= 0; --i) {
        REQUIRE(bounds(c, i/8., 0, 32-i/8., 20));
        CGContextRestoreGState(c);
    }
    CGContextRestoreGState(c);
    REQUIRE(bounds(c, 0, 0, 32, 20));
    CGContextSaveGState(c);
    CGContextAddRect(c, all);
    CGContextClip(c);
    CGContextRelease(c);
    return 0;
}

static int draw_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGContextRef c = CGPDFContextCreate(sink, &all, NULL);
    CGDataConsumerRelease(sink);
    REQUIRE(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, all);
    CGContextBeginPage(c, NULL);
    REQUIRE(!scene(c));
    CGContextRestoreGState(c);

    // Reapply the explicit clip on a larger page, without retaining the old
    // media box. Restore both a saved clip and the unclipped state there.
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectInfinite); // Must not freeze the old media box.
    CGContextAddRect(c, CGRectMake(1, 3, 12, 22));
    CGContextAddRect(c, CGRectMake(4, 8, 6, 9));
    CGContextEOClip(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(2, 0, 10, 28));
    CGContextAddRect(c, CGRectMake(0, 20, 20, 4));
    CGContextEndPage(c);
    CGRect large = CGRectMake(0, 0, 20, 28);
    CGContextBeginPage(c, &large);
    REQUIRE(bounds(c, 2, 3, 10, 22) && !CGContextIsPathEmpty(c));
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    REQUIRE(bounds(c, 1, 3, 12, 22));
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 20, 19));
    CGContextRestoreGState(c);
    REQUIRE(bounds(c, 0, 0, 20, 28));
    CGContextFillRect(c, CGRectMake(15, 0, 3, 28));
    CGContextEndPage(c);
    CGContextClipToRects(c, (CGRect[]){{{0,1},{6,5}}, {{11,0},{8,10}}}, 2);
    CGRect small = CGRectMake(0, 0, 14, 7);
    CGContextBeginPage(c, &small);
    REQUIRE(bounds(c, 0, 0, 14, 7));
    CGContextFillRect(c, CGRectInfinite);
    CGContextEndPage(c);

    // Keep the union from the smaller page, including its off-page part.
    // The image clip is temporary, and the pending path survives it.
    CGRect last = CGRectMake(0, 0, 20, 12);
    CGContextBeginPage(c, &last);
    REQUIRE(bounds(c, 0, 0, 19, 10));
    CGContextAddRect(c, CGRectMake(1, 2, 18, 6));
    CGContextAddRect(c, CGRectMake(13, 4, 3, 2));
    CGContextEOClip(c);
    REQUIRE(bounds(c, 1, 2, 18, 6));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef bitmap = CGBitmapContextCreate(NULL, 18, 12, 8, 0, space, bgra);
    CGColorSpaceRelease(space);
    REQUIRE(bitmap);
    CGContextSetRGBFillColor(bitmap, 0, 1, 0, 1);
    CGContextFillRect(bitmap, all);
    CGImageRef image = CGBitmapContextCreateImage(bitmap);
    CGContextRelease(bitmap);
    REQUIRE(image);
    CGContextAddRect(c, CGRectMake(17, 0, 3, 12));
    CGContextDrawImage(c, CGRectMake(0, 0, 18, 12), image);
    CGImageRelease(image);
    CGContextFillPath(c);
    CGContextEndPage(c);
    CGPDFContextClose(c);
    REQUIRE(bounds(c, 0, 0, 0, 0));
    CGContextRelease(c);
    REQUIRE(CFDataGetLength(data) > 10);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    for (CFIndex i = 0, n = CFDataGetLength(data); i < n; ++i)
        REQUIRE(printf("%c", bytes[i]) == 1);
    CFRelease(data);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "clips"))
        return draw_pdf();
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    REQUIRE(space);
    int failed = argc != 1 || test_pixels(space) || test_geometry(space) ||
                 test_image(space) || test_nested_regions(space, true) ||
                 test_nested_regions(space, false) || test_sampling(space) || test_invalid(space);
    CGColorSpaceRelease(space);
    if (failed)
        return 1;
    printf("CGCLIP_OK\n");
    return 0;
}
