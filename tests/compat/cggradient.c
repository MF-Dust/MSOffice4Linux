// Real Darwin x86_64 calls, including the interleaved point/radius arguments.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static const CGGradientDrawingOptions both =
    kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation;

static CGGradientRef red_blue(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGFloat colors[] = {1,0,0,1, 0,0,1,1};
    CGGradientRef g = CGGradientCreateWithColorComponents(space, colors, NULL, 2);
    CGColorSpaceRelease(space);
    return g;
}

static int near_byte(int got, double expected)
{
    double delta = got - 255 * expected;
    return delta >= -1 && delta <= 1;
}

static int test_stops(void)
{
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CGFloat colors[] = {-1,1, 2,1, 0.5,1, 0,1};
    CGFloat locations[] = {0.25, 0.5, 0.5, 0.75};
    CGGradientRef g = CGGradientCreateWithColorComponents(gray, colors, locations, 4);
    REQUIRE(g && CFGetTypeID(g) == CGGradientGetTypeID() && CGGradientGetTypeID() != CGColorGetTypeID());
    REQUIRE(CGGradientRetain(g) == g && CFRetain(g) == g && CFGetRetainCount(g) == 3);
    REQUIRE(CFGetRetainCount(gray) == 2);
    CFRelease(g);
    CGGradientRelease(g);
    memset(colors, 0, sizeof(colors));
    memset(locations, 0, sizeof(locations));

    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    UInt8 pixels[33] = {0};
    pixels[32] = 91;
    CGContextRef c = CGBitmapContextCreate(pixels, 8, 1, 8, 33, rgb, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    REQUIRE(c);
    CGContextDrawLinearGradient(c, g, CGPointZero, CGPointMake(8, 0), 0);
    REQUIRE(CFGetRetainCount(g) == 1);
    const double values[] = {0, 0, 0.25, 0.75, 0.375, 0.125, 0, 0};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(pixels[4*i+3] == 255 && near_byte(pixels[4*i], values[i]));
        REQUIRE(pixels[4*i] == pixels[4*i+1] && pixels[4*i] == pixels[4*i+2]);
    }
    // Missing endpoint colors must not bleed into the unpainted inner disk.
    CGPoint center = CGPointMake(0, 0.5);
    for (int reverse = 0; reverse < 2; ++reverse) {
        memset(pixels, 0, 32);
        CGContextDrawRadialGradient(c, g, center, reverse ? 10 : 2, center, reverse ? 2 : 10,
                                    reverse ? kCGGradientDrawsBeforeStartLocation : kCGGradientDrawsAfterEndLocation);
        for (int i = 0; i < 8; ++i) {
            REQUIRE(pixels[4*i+3] == (i < 2 ? 0 : 255));
            if (i >= 2)
                REQUIRE(near_byte(pixels[4*i], values[reverse ? 9-i : i-2]));
        }
    }
    CGGradientRelease(g);
    REQUIRE(CFGetRetainCount(gray) == 1 && pixels[32] == 91);
    CGColorSpaceRelease(gray);
    CGContextRelease(c);
    return 0;
}

static int test_extensions(void)
{
    CGGradientRef g = red_blue();
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 12, 1, 8, 0, rgb,
                                           kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGColorSpaceRelease(rgb);
    REQUIRE(c && g);
    const UInt8 *p = CGBitmapContextGetData(c);
    CGPoint center = CGPointMake(0, 0.5);
    for (int mode = 0; mode < 4; ++mode) {
        for (unsigned flags = 0; flags <= both; ++flags) {
            CGContextClearRect(c, CGRectMake(0, 0, 12, 1));
            bool reverse = mode & 1;
            int a = reverse ? 10 : 2, b = reverse ? 2 : 10;
            if (mode < 2)
                CGContextDrawLinearGradient(c, g, CGPointMake(a, 0), CGPointMake(b, 0), flags);
            else
                CGContextDrawRadialGradient(c, g, center, a, center, b, flags);
            for (int x = 0; x < 12; ++x) {
                double t = (x + 0.5 - a) / (b - a);
                bool drawn = (t >= 0 || (flags & kCGGradientDrawsBeforeStartLocation)) &&
                             (t <= 1 || (flags & kCGGradientDrawsAfterEndLocation));
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                REQUIRE(p[4*x+3] == (drawn ? 255 : 0) && !p[4*x+1]);
                REQUIRE(near_byte(p[4*x], drawn * t) && near_byte(p[4*x+2], drawn * (1-t)));
            }
        }
    }
    CGContextRelease(c);
    CGGradientRelease(g);
    return 0;
}

static CGGradientRef fade(void)
{
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    const CGFloat colors[] = {1,0,0,1, 0,1,0,0.5, 0,0,1,0};
    CGGradientRef g = CGGradientCreateWithColorComponents(rgb, colors, NULL, 3);
    CGColorSpaceRelease(rgb);
    return g;
}

static int test_transform(void)
{
    CGGradientRef g = fade();
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 6, 8, 8, 0, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    REQUIRE(c && g);
    CGContextSetRGBFillColor(c, 0, 0, 1, 1);
    CGContextSaveGState(c);
    CGContextAddRect(c, CGRectMake(1, 0, 4, 8));
    CGContextAddRect(c, CGRectMake(2, 2, 2, 3));
    CGContextEOClip(c);
    CGContextAddRect(c, CGRectMake(5, 1, 1, 2));
    CGContextSetAlpha(c, 0.5);
    CGContextSetGrayFillColor(c, 1, 0);
    CGAffineTransform t = CGAffineTransformMake(0, 2, -1, 0, 6, 0);
    CGContextConcatCTM(c, t);
    CGContextDrawLinearGradient(c, g, CGPointZero, CGPointMake(4, 0), 0);
    CGGradientRelease(g);
    REQUIRE(!CGContextIsPathEmpty(c) && CGAffineTransformEqualToTransform(CGContextGetCTM(c), t));
    REQUIRE(CGRectEqualToRect(CGContextGetClipBoundingBox(c), CGRectMake(0, 1, 4, 4)));
    CGContextRestoreGState(c);
    CGContextFillPath(c);
    const UInt8 *pixels = CGBitmapContextGetData(c);
    for (int y = 0; y < 8; ++y) {
        double u = (y+0.5)/8, a = 0.5*(1-u);
        double r = u < 0.5 ? 1-2*u : 0, b = u > 0.5 ? 2*u-1 : 0;
        for (int x = 0; x < 6; ++x) {
            const UInt8 *p = pixels + 4*((7-y)*6+x);
            if (x == 5 && (y == 1 || y == 2))
                REQUIRE(!memcmp(p, (UInt8[]){0,0,255,255}, 4));
            else if (x < 1 || x >= 5 || (x >= 2 && x < 4 && y >= 2 && y < 5))
                REQUIRE(!memcmp(p, (UInt8[4]){0}, 4));
            else {
                REQUIRE(near_byte(p[0], r*a) && near_byte(p[1], (1-r-b)*a));
                REQUIRE(near_byte(p[2], b*a) && near_byte(p[3], a));
            }
        }
    }
    CGContextRelease(c);
    return 0;
}

static int test_circles(void)
{
    CGGradientRef g = red_blue();
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    UInt8 pixels[16*4] = {0};
    CGContextRef c = CGBitmapContextCreate(pixels, 16, 1, 8, sizeof(pixels), rgb, kCGImageAlphaNoneSkipLast);
    CGColorSpaceRelease(rgb);
    REQUIRE(c && g);
    // On the rightmost ray x = (1 + t) + 3t. Horizontal scaling doubles x.
    CGContextScaleCTM(c, 2, 1);
    CGContextDrawRadialGradient(c, g, CGPointMake(1,0.5), 0, CGPointMake(2,0.5), 3, both);
    REQUIRE(CGContextIsPathEmpty(c));
    for (int x = 0; x < 16; ++x) {
        double t = x < 2 ? (1.5-x)/4 : x < 10 ? (x-1.5)/8 : 1;
        REQUIRE(near_byte(pixels[4*x], 1-t) && near_byte(pixels[4*x+2], t));
        REQUIRE(!pixels[4*x+1] && !pixels[4*x+3]);
    }
    // Equal radii sweep a cylinder. At each point use the last visible
    // circle. A later intersection beyond the unextended end is ineligible.
    memset(pixels, 0, sizeof(pixels));
    CGContextScaleCTM(c, 0.5, 1);
    CGContextDrawRadialGradient(c, g, CGPointMake(3,0.5), 1, CGPointMake(11,0.5), 1,
                                kCGGradientDrawsBeforeStartLocation);
    REQUIRE(near_byte(pixels[0], 1) && near_byte(pixels[4*6+2], 4.5/8));
    REQUIRE(near_byte(pixels[4*11+2], 7.5/8) && !pixels[4*12+2]);
    CGContextRelease(c);
    CGGradientRelease(g);
    return 0;
}

static int test_invalid(void)
{
    CGColorSpaceRef gray = CGColorSpaceCreateWithName(kCGColorSpaceGenericGray);
    const CGFloat values[] = {0, 1, 1, 1};
    const CGFloat nan = __builtin_nan(""), inf = __builtin_inf();
    const CGFloat *bad = (const CGFloat *)(UINTPTR_MAX-7);
    REQUIRE(gray && !CGGradientCreateWithColorComponents(NULL, values, NULL, 2));
    REQUIRE(!CGGradientCreateWithColorComponents((CGColorSpaceRef)kCGColorBlack, values, NULL, 2));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, NULL, NULL, 2));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, bad, NULL, 2));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, values, bad, 2));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, values, NULL, 0));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, values, NULL, 1));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, values, NULL, SIZE_MAX));
    REQUIRE(!CGGradientCreateWithColorComponents(gray, (CGFloat[]){1,0,1,inf}, NULL, 2));
    CGFloat invalid[][2] = {{nan,1}, {0,inf}, {-1,0}, {0,2}, {0.5,0.25}};
    for (size_t i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i)
        REQUIRE(!CGGradientCreateWithColorComponents(gray, values, invalid[i], 2));
    REQUIRE(CFGetRetainCount(gray) == 1);
    CGGradientRef g = CGGradientCreateWithColorComponents(gray, values, NULL, 2);
    CGColorSpaceRelease(gray);

    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    UInt8 p[4] = {0};
    CGContextRef c = CGBitmapContextCreate(p, 1, 1, 8, 4, rgb, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    REQUIRE(g && c);
    CGPoint a = CGPointZero, b = CGPointMake(1,0);
    CGContextAddRect(c, CGRectMake(0, 0, 1, 1));
    CGGradientRef wrong[] = {NULL, (CGGradientRef)c, (CGGradientRef)(uintptr_t)1};
    for (int i = 0; i < 3; ++i) {
        REQUIRE(!CGGradientRetain(wrong[i]));
        CGGradientRelease(wrong[i]);
        CGContextDrawLinearGradient(c, wrong[i], a, b, both);
        CGContextDrawRadialGradient(c, wrong[i], a, 0, b, 1, both);
    }
    CGContextDrawLinearGradient((CGContextRef)g, g, a, b, both);
    CGContextDrawLinearGradient(c, g, a, a, both);
    CGContextDrawLinearGradient(c, g, a, b, 4);
    CGContextDrawLinearGradient(c, g, a, CGPointMake(nan,1), 0);
    CGContextDrawLinearGradient(c, g, CGPointMake(-__DBL_MAX__,0), CGPointMake(__DBL_MAX__,0), both);
    CGContextDrawRadialGradient(c, g, a, -1, b, 1, both);
    CGContextDrawRadialGradient(c, g, a, 0, b, inf, both);
    CGContextDrawRadialGradient(c, g, a, 1, a, 1, both);
    CGContextDrawRadialGradient(c, g, a, 0, b, 0, both);
    CGContextSaveGState(c);
    CGContextScaleCTM(c, 0, 1);
    CGContextDrawLinearGradient(c, g, a, b, both);
    CGContextRestoreGState(c);
    CGContextSetAlpha(c, 0);
    CGContextDrawRadialGradient(c, g, a, 0, a, 1, both);
    CGContextSetAlpha(c, 1);
    REQUIRE(!memcmp(p, (UInt8[4]){0}, 4) && !CGContextIsPathEmpty(c));
    CGContextDrawLinearGradient(c, g, a, b, 0);
    REQUIRE(near_byte(p[0], 0.5) && p[3] == 255);
    CGGradientRelease(g);
    CGContextRelease(c);
    return 0;
}

static int draw_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGRect box = CGRectMake(0, 0, 12, 8);
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    CGDataConsumerRelease(sink);
    CGGradientRef g = red_blue();
    REQUIRE(c && g);
    CGContextDrawLinearGradient(c, g, CGPointZero, CGPointMake(12,0), both);
    CGContextBeginPage(c, NULL);
    for (unsigned flags = 0; flags <= both; ++flags) {
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, 0, 2*flags);
        CGContextClipToRect(c, CGRectMake(0,0,12,2));
        CGContextDrawLinearGradient(c, g, CGPointMake(2,0), CGPointMake(10,0), flags);
        CGContextRestoreGState(c);
    }
    CGContextEndPage(c);
    CGRect second = CGRectMake(0, 0, 12, 4);
    CGContextBeginPage(c, &second);
    for (unsigned flags = 0; flags <= both; ++flags) {
        CGContextSaveGState(c);
        CGContextClipToRect(c, CGRectMake(0,flags,12,1));
        CGPoint center = CGPointMake(0,flags+0.5);
        CGContextDrawRadialGradient(c, g, center, 2, center, 10, flags);
        CGContextRestoreGState(c);
    }
    CGGradientRelease(g);
    CGContextEndPage(c);
    g = fade();
    REQUIRE(g);
    CGContextBeginPage(c, NULL);
    CGContextAddRect(c, CGRectMake(0,0,2,8));
    CGContextSetAlpha(c, 0.5);
    CGContextTranslateCTM(c, 2, 0);
    CGContextScaleCTM(c, 2, 1);
    CGContextDrawLinearGradient(c, g, CGPointZero, CGPointMake(4,0), 0);
    CGGradientRelease(g);
    CGContextSetAlpha(c, 1);
    CGContextFillPath(c);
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
    if (argc == 2 && !strcmp(argv[1], "gradients"))
        return draw_pdf();
    if (argc != 1 || test_stops() || test_extensions() || test_transform() ||
        test_circles() || test_invalid())
        return 1;
    printf("CGGRADIENT_OK\n");
    return 0;
}
