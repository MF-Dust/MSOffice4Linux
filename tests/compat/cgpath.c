// Public x86_64 ABI. Use the same paths for a bitmap and a vector PDF.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static const CGBitmapInfo bgra = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;

static void line(CGContextRef c, double x, double y, double x2, double y2)
{
    CGContextMoveToPoint(c, x, y);
    CGContextAddLineToPoint(c, x2, y2);
}

static int draw_scene(CGContextRef c)
{
    REQUIRE(CGContextIsPathEmpty(c));
    CGContextAddRect(c, CGRectMake(0, 0, 40, 32));
    CGContextBeginPath(c);
    REQUIRE(CGContextIsPathEmpty(c));
    CGContextSetLineWidth(c, 2);
    CGContextSetRGBStrokeColor(c, 1, 0, 0, 1);
    CGFloat lengths[] = {4, 2};
    CGContextSetLineDash(c, 1, lengths, 2);
    lengths[0] = 1;

    // Each point uses the CTM at insertion. Restoring the state restores
    // the dashed red pen but must neither discard nor move the new points.
    CGContextMoveToPoint(c, 2, 3);
    REQUIRE(!CGContextIsPathEmpty(c));
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 4, 1);
    CGContextScaleCTM(c, 2, 2);
    CGContextAddLineToPoint(c, 10, 1);
    CGContextSetGrayStrokeColor(c, 0, 0.5);
    CGContextSetLineWidth(c, 3);
    CGContextSetLineDash(c, 0, NULL, 0);
    CGContextSetLineCap(c, kCGLineCapRound);
    CGContextRestoreGState(c);
    CGContextStrokePath(c);
    REQUIRE(CGContextIsPathEmpty(c));

    CGContextSetLineDash(c, 0, NULL, 0);
    CGContextSetGrayStrokeColor(c, 0, 1);
    CGContextAddLines(c, (CGPoint[]){{2, 7}, {12, 7}, {12, 13}, {2, 13}}, 4);
    CGContextClosePath(c);
    CGContextSetRGBFillColor(c, 0, 1, 0, 1);
    CGContextDrawPath(c, kCGPathFillStroke);
    REQUIRE(CGContextIsPathEmpty(c));

    // Fill the open outer contour. An inner contour in the same direction
    // creates a hole only under the even-odd rule.
    for (int i = 0; i < 2; ++i) {
        int x = 16 + 12*i;
        CGContextAddLines(c, (CGPoint[]){{x,6}, {x+10,6}, {x+10,14}, {x,14}}, 4);
        CGContextAddRect(c, CGRectMake(x+2, 8, 6, 4));
        if (i)
            CGContextEOFillPath(c);
        else
            CGContextFillPath(c);
        REQUIRE(CGContextIsPathEmpty(c));
    }

    CGContextSetRGBStrokeColor(c, 0, 0, 1, 0.5);
    CGContextSaveGState(c);
    CGContextSetAlpha(c, 0.5);
    CGContextSetLineCap(c, kCGLineCapSquare);
    line(c, 3, 19, 11, 19);
    CGContextScaleCTM(c, 2, 3); // Scale the pen, keeping the existing line in place.
    CGContextStrokePath(c);
    CGContextRestoreGState(c);
    CGContextAddRect(c, CGRectMake(0, 0, 40, 32));
    CGContextStrokeRectWithWidth(c, CGRectMake(18, 18, 10, 10), 4);
    REQUIRE(CGContextIsPathEmpty(c));
    CGContextSetGrayStrokeColor(c, 0, 1);
    CGContextStrokeRect(c, CGRectMake(33, 17, 6, 8)); // Width back to 2.
    line(c, 0, 0, 39, 31);
    CGContextStrokeLineSegments(c, (CGPoint[]){{-3,26}, {6,26}, {8,30}, {15,30}}, 4);
    REQUIRE(CGContextIsPathEmpty(c));
    return 0;
}

static bool inside(int x, int y, int l, int b, int r, int t)
{
    return x >= l && x < r && y >= b && y < t;
}

static const uint8_t *expected(int x, int y)
{
    static const uint8_t red[] = {255,0,0,255}, green[] = {0,255,0,255}, black[] = {0,0,0,255};
    static const uint8_t white[] = {255,255,255,255}, blue[] = {127,127,255,255}, light[] = {191,191,255,255};
    if (inside(x,y,2,2,24,4) && (x-1)%6 < 4)
        return red;
    if (inside(x,y,3,8,11,12) || inside(x,y,16,6,26,14) ||
        (inside(x,y,28,6,38,14) && !inside(x,y,30,8,36,12)))
        return green;
    if (inside(x,y,1,6,13,14) || (inside(x,y,32,16,40,26) && !inside(x,y,34,18,38,24)) ||
        inside(x,y,0,25,6,27) || inside(x,y,8,29,15,31))
        return black;
    if (inside(x,y,1,16,13,22))
        return light;
    if (inside(x,y,16,16,30,30) && !inside(x,y,20,20,26,26))
        return blue;
    return white;
}

static int test_pixels(CGColorSpaceRef space)
{
    enum { stride = 40*4 + 3 };
    static uint8_t buffer[1 + 32*stride + 1];
    for (int native = 0; native < 2; ++native) {
        memset(buffer, 42, sizeof(buffer));
        CGContextRef c = CGBitmapContextCreate(native ? NULL : buffer+1, 40, 32, 8, native ? 0 : stride,
                                               space, native ? bgra : kCGImageAlphaPremultipliedLast);
        REQUIRE(c);
        uint8_t *bytes = CGBitmapContextGetData(c);
        size_t row = CGBitmapContextGetBytesPerRow(c);
        // Direct guest writes after painting must be visible under translucent strokes.
        CGContextFillRect(c, CGRectMake(0, 0, 40, 32));
        for (int y = 0; y < 32; ++y)
            memset(bytes + y*row, 255, 160);
        REQUIRE(!draw_scene(c));
        for (int y = 0; y < 32; ++y) {
            const uint8_t *p = bytes + (31-y)*row;
            for (int x = 0; x < 40; ++x, p += 4) {
                const uint8_t *e = expected(x,y);
                if (p[native ? 2 : 0] != e[0] || p[1] != e[1] || p[native ? 0 : 2] != e[2] || p[3] != e[3]) {
                    fprintf(stderr, "layout %d pixel (%d,%d): %d %d %d %d\n", native, x,y,p[0],p[1],p[2],p[3]);
                    return 1;
                }
            }
            if (!native)
                REQUIRE(p[0] == 42 && p[1] == 42 && p[2] == 42);
        }
        CGContextRelease(c);
        REQUIRE(buffer[0] == 42 && buffer[sizeof(buffer)-1] == 42);
    }
    return 0;
}

static int test_path(CGColorSpaceRef space)
{
    CGContextRef c = CGBitmapContextCreate(NULL, 12, 12, 8, 0, space, bgra);
    REQUIRE(c);
    uint8_t *bytes = CGBitmapContextGetData(c);
    CGRect all = CGRectMake(0, 0, 12, 12);
    CGContextAddRect(c, all);
    CGContextFillRect(c, CGRectMake(1, 1, 2, 2));
    REQUIRE(CGContextIsPathEmpty(c));
    CGImageRef image = CGBitmapContextCreateImage(c);
    REQUIRE(image);
    line(c, 0, 8, 12, 8);
    CGContextClearRect(c, all);
    REQUIRE(CGContextIsPathEmpty(c));
    line(c, 1, 0.5, 11, 0.5);
    CGContextDrawImage(c, all, image);
    CGImageRelease(image);
    REQUIRE(!CGContextIsPathEmpty(c));
    CGContextStrokePath(c);
    for (int i = 0; i < 144; ++i) {
        int x = i%12, y = 11-i/12;
        bool on = inside(x,y,1,1,3,3) || inside(x,y,1,0,11,1);
        REQUIRE(bytes[i*4+3] == (on ? 255 : 0));
    }
    CGContextClearRect(c, all);
    CGContextSetAlpha(c, 0);
    CGContextAddRect(c, all);
    CGContextDrawPath(c, kCGPathEOFillStroke);
    REQUIRE(CGContextIsPathEmpty(c));
    CGContextSetAlpha(c, 1);
    CGContextFillPath(c);
    for (int i = 0; i < 144; ++i)
        REQUIRE(!bytes[i*4+3]);

    // Default AA, disabled via state, then disabled across a restore.
    for (int mode = 0; mode < 4; ++mode) {
        CGContextClearRect(c, all);
        CGContextSaveGState(c);
        if (mode == 1)
            CGContextSetShouldAntialias(c, false);
        if (mode == 2) {
            CGContextSaveGState(c);
            CGContextSetAllowsAntialiasing(c, false);
            CGContextRestoreGState(c);
        }
        if (mode == 3)
            CGContextSetAllowsAntialiasing(c, true);
        line(c, 1, 1, 10, 8);
        CGContextStrokePath(c);
        int partial = 0, painted = 0;
        for (int i = 0; i < 144; ++i) {
            int a = bytes[4*i+3];
            partial += a && a < 255;
            painted += !!a;
        }
        REQUIRE(painted && (!!partial == (mode == 0 || mode == 3)));
        CGContextRestoreGState(c);
    }
    CGContextRelease(c);
    return 0;
}

static int test_styles(CGColorSpaceRef space)
{
    CGContextRef c = CGBitmapContextCreate(NULL, 20, 20, 8, 81, space, kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    uint8_t *p = CGBitmapContextGetData(c);
    CGContextSetLineWidth(c, 10);
    CGContextSetShouldAntialias(c, false);
    for (int style = 0; style < 4; ++style) {
        CGContextSaveGState(c);
        CGContextClearRect(c, CGRectMake(0, 0, 20, 20));
        CGContextSetLineJoin(c, style < 3 ? style : kCGLineJoinMiter);
        if (style == 3)
            CGContextSetMiterLimit(c, 1);
        CGContextAddLines(c, (CGPoint[]){{0,10},{10,10},{10,0}}, 3);
        CGContextStrokePath(c);
        // Outer corner at (15,15). Samples distinguish miter, round and bevel.
        REQUIRE(p[5*81 + 14*4 + 3] == (style == 0 ? 255 : 0));
        REQUIRE(p[6*81 + 12*4 + 3] == (style <= 1 ? 255 : 0));
        REQUIRE(p[9*81 + 11*4 + 3] == 255);
        CGContextRestoreGState(c);
    }
    CGContextClearRect(c, CGRectMake(0, 0, 20, 20));
    CGContextSetLineCap(c, kCGLineCapRound);
    line(c, 6, 10, 14, 10);
    CGContextStrokePath(c);
    REQUIRE(p[9*81 + 2*4 + 3] == 255 && !p[5*81 + 2*4 + 3]);
    CGContextRelease(c);
    return 0;
}

// Invert a reflected shear at each pixel center. The square cap reaches
// outside the endpoint bounds and the last rows touch the bitmap edges.
static int test_shear(CGColorSpaceRef space)
{
    CGContextRef c = CGBitmapContextCreate(NULL, 41, 24, 8, 165, space, kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    const uint8_t *p = CGBitmapContextGetData(c);
    CGContextSetShouldAntialias(c, false);
    CGContextSetLineCap(c, kCGLineCapSquare);
    CGContextSetLineJoin(c, kCGLineJoinBevel);
    CGContextSetLineWidth(c, 4);
    CGContextConcatCTM(c, CGAffineTransformMake(-2, 0, 4, 2, 20, 12));
    line(c, 0, -4, 0, 4);
    CGContextStrokePath(c);
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 41; ++x) {
            double v = (y + 0.5 - 12) / 2;
            double u = (20 + 4*v - x - 0.5) / 2;
            bool painted = __builtin_fabs(u) < 2 && __builtin_fabs(v) < 6;
            REQUIRE(p[(23-y)*165 + x*4 + 3] == (painted ? 255 : 0));
        }
    }
    CGContextRelease(c);
    return 0;
}

static int test_invalid(CGColorSpaceRef space)
{
    CGContextRef invalid[] = {NULL, (CGContextRef)space, (CGContextRef)(uintptr_t)1};
    for (size_t i = 0; i < 3; ++i) {
        CGContextRef c = invalid[i];
        CGContextSetLineDash(c, 0, (CGFloat[]){1, 2}, 2);
        CGContextSetGrayStrokeColor(c, 0, 1);
        CGContextBeginPath(c);
        line(c, 1, 2, 3, 4);
        CGContextClosePath(c);
        CGContextFillPath(c);
        CGContextStrokeRect(c, CGRectMake(1, 2, 3, 4));
        REQUIRE(CGContextIsPathEmpty(c));
    }
    CGContextRef c = CGBitmapContextCreate(NULL, 12, 1, 8, 49, space, kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    uint8_t *bytes = CGBitmapContextGetData(c);
    const CGFloat nan = __builtin_nan(""), inf = __builtin_inf();
    CGFloat d = 2;
    CGContextSetLineDash(c, -1, &d, 1);
    CGContextSetLineDash(c, 0, NULL, 2);
    CGContextSetLineDash(c, inf, &d, 1);
    CGContextSetLineDash(c, 0, &d, SIZE_MAX);
    CGContextSetLineDash(c, 0, (CGFloat[]){1, -1}, 2);
    CGContextSetLineDash(c, 0, (CGFloat[]){0, 0}, 2);
    CGContextSetLineDash(c, 0, (CGFloat[]){nan}, 1);
    CGContextSetRGBStrokeColor(c, 1, 0, 0, 1);
    CGContextSetGrayStrokeColor(c, nan, 0);
    CGContextSetLineWidth(c, 0);
    CGContextSetLineWidth(c, inf);
    CGContextSetLineJoin(c, -1);
    CGContextSetLineCap(c, 5);
    CGContextSetMiterLimit(c, nan);
    CGContextClosePath(c);
    CGContextAddLines(c, NULL, 8);
    CGContextAddLineToPoint(c, 2, 3);
    CGContextMoveToPoint(c, nan, 1);
    CGContextAddRect(c, CGRectMake(0, 1, 2, inf));
    REQUIRE(CGContextIsPathEmpty(c));
    const double scales[] = {0, 1e-280, 1e200};
    for (int i = 0; i < 3; ++i) {
        CGContextSaveGState(c);
        line(c, 0, 0.5, 12, 0.5);
        CGContextScaleCTM(c, scales[i], scales[i]);
        CGContextStrokePath(c);
        CGContextRestoreGState(c);
        REQUIRE(CGContextIsPathEmpty(c));
    }
    line(c, 0, 0.5, 12, 0.5);
    CGContextAddLineToPoint(c, 2, nan);
    CGContextStrokePath(c);
    for (int x = 0; x < 12; ++x) {
        uint8_t v = (x%4 == 1 || x%4 == 2) ? 255 : 0;
        REQUIRE(!memcmp(bytes + 4*x, (uint8_t[]){v,0,0,v}, 4));
    }
    for (int i = 0; i < 129; ++i) {
        CGContextSaveGState(c);
        if (i%4 == 0)
            CGContextSetLineDash(c, i, (CGFloat[]){1, 3, 4}, 3);
    }
    CGContextRelease(c);
    return 0;
}

static int draw_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGRect box = CGRectMake(0, 0, 40, 32);
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    CGDataConsumerRelease(sink);
    REQUIRE(c);
    line(c, 0, 0, 40, 32);
    REQUIRE(!CGContextIsPathEmpty(c));
    CGContextBeginPage(c, NULL);
    REQUIRE(!CGContextIsPathEmpty(c));
    CGContextBeginPath(c);
    REQUIRE(!draw_scene(c));
    CGContextSetLineDash(c, 0, (CGFloat[]){3, 2}, 2);
    CGContextSaveGState(c);
    CGContextSetLineDash(c, 0, NULL, 0);
    // Carry a pending line across a change of paper height. The saved pen
    // and the three subpaths have independent lifetimes.
    line(c, 1, 4, 20, 4);
    CGContextEndPage(c);
    line(c, 1, 1, 20, 1);
    box = CGRectMake(0, 0, 21, 8);
    CGContextBeginPage(c, &box);
    REQUIRE(!CGContextIsPathEmpty(c));
    CGContextRestoreGState(c);
    line(c, 1, 7, 20, 7);
    CGContextStrokePath(c);
    CGContextEndPage(c);
    CGPDFContextClose(c);
    REQUIRE(CGContextIsPathEmpty(c));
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
    if (argc == 2 && !strcmp(argv[1], "paths"))
        return draw_pdf();
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    REQUIRE(space);
    int failed = argc != 1 || test_pixels(space) || test_path(space) ||
                 test_styles(space) || test_shear(space) || test_invalid(space);
    CGColorSpaceRelease(space);
    if (failed)
        return 1;
    printf("CGPATH_OK\n");
    return 0;
}
