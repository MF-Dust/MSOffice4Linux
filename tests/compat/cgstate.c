// Exercise the x86_64 struct ABI and a PDF context through public symbols only.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CGAffineTransform) == 48 && offsetof(CGAffineTransform, tx) == 32,
               "Darwin x86_64 CGAffineTransform");

static const double quarter_turn = 1.5707963267948966;

static bool close_to(CGAffineTransform t, CGAffineTransform u)
{
    return __builtin_fabs(t.a - u.a) < 1e-12 && __builtin_fabs(t.b - u.b) < 1e-12 &&
           __builtin_fabs(t.c - u.c) < 1e-12 && __builtin_fabs(t.d - u.d) < 1e-12 &&
           __builtin_fabs(t.tx - u.tx) < 1e-12 && __builtin_fabs(t.ty - u.ty) < 1e-12;
}

static int test_affine(void)
{
    CGAffineTransform id = CGAffineTransformIdentity;
    REQUIRE(close_to(id, CGAffineTransformMake(1, 0, 0, 1, 0, 0)));
    REQUIRE(CGAffineTransformEqualToTransform(id, CGAffineTransformMake(1, -0., 0, 1, 0, 0)));
    REQUIRE(!CGAffineTransformEqualToTransform(id, CGAffineTransformMakeTranslation(0, 1e-15)));

    CGAffineTransform move = CGAffineTransformMakeTranslation(7, -4);
    CGAffineTransform scale = CGAffineTransformMakeScale(2, -3);
    CGAffineTransform turn = CGAffineTransformMakeRotation(quarter_turn);
    REQUIRE(close_to(turn, CGAffineTransformMake(0, 1, -1, 0, 0, 0)));
    REQUIRE(close_to(CGAffineTransformConcat(move, scale), CGAffineTransformMake(2, 0, 0, -3, 14, 12)));
    REQUIRE(close_to(CGAffineTransformConcat(scale, move), CGAffineTransformMake(2, 0, 0, -3, 7, -4)));
    REQUIRE(close_to(CGAffineTransformScale(move, 2, -3), CGAffineTransformMake(2, 0, 0, -3, 7, -4)));
    REQUIRE(close_to(CGAffineTransformTranslate(scale, 7, -4), CGAffineTransformMake(2, 0, 0, -3, 14, 12)));
    REQUIRE(close_to(CGAffineTransformRotate(scale, quarter_turn), CGAffineTransformMake(0, -3, -2, 0, 0, 0)));

    CGAffineTransform t = CGAffineTransformMake(2, 1, -1, 3, 9, 7);
    CGAffineTransform inverse = CGAffineTransformInvert(t);
    REQUIRE(close_to(CGAffineTransformConcat(inverse, t), id));
    REQUIRE(close_to(CGAffineTransformConcat(t, inverse), id));
    CGAffineTransform singular = CGAffineTransformMake(1, 2, 3, 6, 7, 9);
    REQUIRE(CGAffineTransformEqualToTransform(CGAffineTransformInvert(singular), singular));

    CGPoint p = CGPointApplyAffineTransform((CGPoint){1, 2}, t);
    CGSize s = CGSizeApplyAffineTransform((CGSize){1, 2}, t);
    REQUIRE(p.x == 9 && p.y == 14 && s.width == 0 && s.height == 7);
    // All four corners contribute: (9,14), (17,18), (6,23), (14,27).
    CGRect r = CGRectApplyAffineTransform(CGRectMake(1, 2, 4, 3), t);
    REQUIRE(r.origin.x == 6 && r.origin.y == 14 && r.size.width == 11 && r.size.height == 13);
    r = CGRectApplyAffineTransform(CGRectMake(5, 5, -4, -3), scale);
    REQUIRE(r.origin.x == 2 && r.origin.y == -15 && r.size.width == 8 && r.size.height == 9);
    return 0;
}

static int test_stack(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGContextRef c = CGPDFContextCreate(sink, NULL, NULL);
    CGContextRef other = CGPDFContextCreate(sink, NULL, NULL);
    REQUIRE(c && other);
    CGDataConsumerRelease(sink);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationDefault);
    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationHigh);
    CGContextSaveGState(c);
    CGContextSetInterpolationQuality(c, kCGInterpolationNone);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationNone);
    CGContextRestoreGState(c);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationHigh);
    CGContextSetInterpolationQuality(c, kCGInterpolationMedium);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationMedium);
    CGContextBeginPage(c, NULL);
    CGContextBeginPage(other, NULL);
    CGContextSaveGState(other);
    CGContextTranslateCTM(other, 23, 42);
    for (int i = 0; i < 513; ++i) {
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, 1, -2);
    }
    for (int i = 512; i >= 0; --i) {
        CGContextRestoreGState(c);
        REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMakeTranslation(i, -2 * i)));
    }
    REQUIRE(close_to(CGContextGetCTM(other), CGAffineTransformMakeTranslation(23, 42)));
    CGContextRelease(other); // Unbalanced save, implicit close.
    CGContextSaveGState(c);
    CGPDFContextClose(c);
    CFIndex length = CFDataGetLength(data);
    REQUIRE(length > 0);
    CGContextRef invalid[] = {NULL, (CGContextRef)data, c};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        CGContextSaveGState(invalid[i]);
        CGContextTranslateCTM(invalid[i], 4, 5);
        CGContextSetAlpha(invalid[i], 0);
        CGContextSetGrayFillColor(invalid[i], 0, 1);
        REQUIRE(close_to(CGContextGetCTM(invalid[i]), CGAffineTransformIdentity));
        CGContextRestoreGState(invalid[i]);
    }
    CGContextRelease(c);
    REQUIRE(CFDataGetLength(data) == length && CFGetRetainCount(data) == 1);
    REQUIRE(CGContextGetInterpolationQuality(c) == kCGInterpolationDefault);
    CFRelease(data);
    return 0;
}

static int draw_pages(CGContextRef c)
{
    CGPDFContextBeginPage(c, NULL);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformIdentity));
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 8, 6);
    CGContextScaleCTM(c, 2, 3);
    CGAffineTransform first = CGAffineTransformMake(2, 0, 0, 3, 8, 6);
    REQUIRE(close_to(CGContextGetCTM(c), first));
    CGContextSetRGBFillColor(c, 1, 0, 0, 0.5);
    CGContextSetAlpha(c, 0.5);
    CGContextFillRect(c, CGRectMake(1, 2, 7, 4));
    CGContextSaveGState(c);
    CGContextConcatCTM(c, CGAffineTransformMake(-1, 0, 0, 1, 24, 4));
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(-2, 0, 0, 3, 56, 18)));
    CGContextSetAlpha(c, 1);
    CGContextSetGrayFillColor(c, 0, 1);
    CGContextFillRect(c, CGRectMake(1, 1, 5, 3));
    CGContextSaveGState(c);
    CGContextRotateCTM(c, quarter_turn);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(0, 3, 2, 0, 56, 18)));
    CGContextSetAlpha(c, 0.5);
    CGContextSetRGBFillColor(c, 0, 0, 1, 1);
    CGContextFillRect(c, CGRectMake(1, 2, 5, 4));
    CGContextRestoreGState(c);
    CGContextFillRect(c, CGRectMake(7, 6, 3, 2));
    CGContextRestoreGState(c);
    REQUIRE(close_to(CGContextGetCTM(c), first));
    CGContextFillRect(c, CGRectMake(1, 8, 7, 3));
    CGContextSetAlpha(c, 1);
    CGContextFillRect(c, CGRectMake(1, 13, 7, 3));
    CGContextRestoreGState(c);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformIdentity));
    CGContextFillRect(c, CGRectMake(80, 5, 9, 5));
    // The bounding box crosses the upper left of this page, the diamond does not.
    CGContextSaveGState(c);
    CGContextConcatCTM(c, CGAffineTransformMake(1, 1, -1, 1, -10, 62));
    CGContextFillRect(c, CGRectMake(0, 0, 14, 14));
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 40, 12);
    CGContextScaleCTM(c, 0, 2);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(0, 0, 0, 2, 40, 12)));
    CGContextFillRect(c, CGRectMake(2, 3, 4, 5));
    CGContextRestoreGState(c);
    CGPDFContextEndPage(c);

    CGRect box = CGRectMake(0, 0, 45, 79);
    CGContextSetGrayFillColor(c, 0.5, 1);
    CGContextScaleCTM(c, 3, 2);
    CGContextBeginPage(c, &box);
    CGContextTranslateCTM(c, 2, 5);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(3, 0, 0, 2, 6, 10)));
    CGContextFillRect(c, CGRectMake(1, 1, 6, 8));
    CGContextSaveGState(c);
    CGContextSetRGBFillColor(c, 0, 1, 1, 1);
    CGContextSetAlpha(c, 0.5);
    CGContextTranslateCTM(c, 5, 18);
    CGContextFillRect(c, CGRectMake(0, 0, 10, 5));
    CGContextEndPage(c);

    // The page height changes. Neither the user CTM nor the saved CTM includes it.
    CGContextBeginPage(c, NULL);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(3, 0, 0, 2, 21, 46)));
    CGContextFillRect(c, CGRectMake(0, 0, 10, 5));
    CGContextRestoreGState(c);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(3, 0, 0, 2, 6, 10)));
    CGContextFillRect(c, CGRectMake(1, 1, 6, 8));
    CGContextEndPage(c);
    return 0;
}

static int draw_invalid(CGContextRef c)
{
    CGContextTranslateCTM(c, 6, 8);
    CGContextSetRGBFillColor(c, 0, 1, 0, 1);
    CGContextBeginPage(c, NULL);
    CGContextRestoreGState(c); // Empty stack.
    CGContextSetGrayFillColor(c, __builtin_nan(""), 1);
    CGContextSetAlpha(c, __builtin_inf());
    CGContextRotateCTM(c, __builtin_inf());
    CGContextTranslateCTM(c, __builtin_nan(""), 0);
    CGContextConcatCTM(c, CGAffineTransformMake(1, 0, 0, 1, 2, __builtin_inf()));
    CGContextSaveGState(c);
    CGContextConcatCTM(c, CGAffineTransformMake(1, 2, 3, 6, 5, 4));
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMake(1, 2, 3, 6, 11, 12)));
    CGContextFillRect(c, CGRectMake(0, 0, 20, 20));
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGAffineTransform large = CGAffineTransformMakeScale(1e200, 1e200);
    REQUIRE(close_to(CGAffineTransformConcat(large, CGAffineTransformInvert(large)),
                     CGAffineTransformIdentity));
    CGContextConcatCTM(c, large);
    CGContextConcatCTM(c, large); // Overflow leaves the first scale in effect.
    REQUIRE(CGContextGetCTM(c).a == 1e200);
    CGContextFillRect(c, CGRectMake(0, 0, 1e200, 1e200)); // Overflow at draw time.
    CGContextRestoreGState(c);
    REQUIRE(close_to(CGContextGetCTM(c), CGAffineTransformMakeTranslation(6, 8)));
    CGContextFillRect(c, CGRectMake(1, 1, 10, 8));
    CGContextSetAlpha(c, 0);
    CGContextFillRect(c, CGRectMake(0, 0, 96, 68));
    CGContextEndPage(c);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 1) {
        if (test_affine() || test_stack())
            return 1;
        printf("CGSTATE_OK\n");
        return 0;
    }
    if (argc != 2)
        return 1;
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGRect box = CGRectMake(0, 0, 96, 68);
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    REQUIRE(c);
    CGDataConsumerRelease(sink);
    if (!strcmp(argv[1], "state"))
        REQUIRE(!draw_pages(c));
    else if (!strcmp(argv[1], "invalid"))
        REQUIRE(!draw_invalid(c));
    else
        return 1;
    CGPDFContextClose(c);
    CGContextRelease(c);
    REQUIRE(CFDataGetLength(data) > 10);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    for (CFIndex i = 0, n = CFDataGetLength(data); i < n; ++i)
        REQUIRE(printf("%c", bytes[i]) == 1);
    CFRelease(data);
    return 0;
}
