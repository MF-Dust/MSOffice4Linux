// Compare raw fields as well as predicates through the public Darwin ABI.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CGPoint) == 16 && sizeof(CGSize) == 16 &&
               sizeof(CGRect) == 32 && offsetof(CGRect, size) == 16, "Darwin x86_64 CGRect");

static bool fields(CGRect r, double x, double y, double width, double height)
{
    return r.origin.x == x && r.origin.y == y && r.size.width == width && r.size.height == height;
}

static int test_dimensions(void)
{
    REQUIRE(CGPointZero.x == 0 && CGPointZero.y == 0);
    REQUIRE(CGSizeZero.width == 0 && CGSizeZero.height == 0);
    REQUIRE(fields(CGRectZero, 0, 0, 0, 0));
    CGRect box = CGRectMake(-3.5, 2, 8, 5);
    for (int i = 0; i < 4; ++i) {
        CGRect r = CGRectMake(i & 1 ? 4.5 : -3.5, i & 2 ? 7 : 2,
                              i & 1 ? -8 : 8, i & 2 ? -5 : 5);
        REQUIRE(CGRectGetMinX(r) == -3.5 && CGRectGetMaxX(r) == 4.5 && CGRectGetMidX(r) == 0.5);
        REQUIRE(CGRectGetMinY(r) == 2 && CGRectGetMaxY(r) == 7 && CGRectGetMidY(r) == 4.5);
        REQUIRE(CGRectGetWidth(r) == 8 && CGRectGetHeight(r) == 5);
        REQUIRE(!CGRectIsEmpty(r) && !CGRectIsInfinite(r) && !CGRectIsNull(r));
        REQUIRE(fields(CGRectStandardize(r), -3.5, 2, 8, 5));
        REQUIRE(CGRectEqualToRect(box, r) && CGRectContainsRect(r, box));
        REQUIRE(!CGRectEqualToRect(r, CGRectOffset(box, 0, 1e-10)));
        REQUIRE(CGRectContainsPoint(r, CGPointMake(-3.5, 2)));
        REQUIRE(CGRectContainsPoint(r, CGPointMake(4.25, 6.75)));
        REQUIRE(!CGRectContainsPoint(r, CGPointMake(4.5, 2)));
        REQUIRE(!CGRectContainsPoint(r, CGPointMake(-3.5, 7)));
        REQUIRE(!CGRectContainsPoint(r, CGPointMake(-4, 2)));
        REQUIRE(fields(CGRectOffset(r, 1.25, -6), -2.25, -4, 8, 5));
        REQUIRE(fields(CGRectInset(r, 1.5, -1), -2, 1, 5, 7));
        REQUIRE(fields(CGRectInset(r, 4, 2.5), 0.5, 4.5, 0, 0));
        REQUIRE(CGRectIsNull(CGRectInset(r, 4.25, 0)));
        REQUIRE(CGRectIsNull(CGRectInset(r, -2, 3)));
        REQUIRE(fields(CGRectIntegral(r), -4, 2, 9, 5));
    }
    CGRect line = {CGPointMake(-0.25, 2.75), CGSizeMake(-2, -0.0)};
    REQUIRE(CGRectIsEmpty(line) && !CGRectIsNull(line));
    REQUIRE(!__builtin_signbit(CGRectStandardize(line).size.height));
    REQUIRE(fields(CGRectIntegral(line), -3, 2, 3, 1));
    REQUIRE(CGRectGetMidX(CGRectMake(1e308, 0, 4e307, 1)) == 1.2e308);
    return 0;
}

static int test_relations(void)
{
    CGRect a = CGRectMake(10, 8, -8, -6);
    CGRect b = CGRectMake(-3, 6, 7, 9);
    REQUIRE(fields(CGRectIntersection(a, b), 2, 6, 2, 2));
    REQUIRE(fields(CGRectUnion(b, a), -3, 2, 13, 13));
    REQUIRE(!CGRectContainsRect(a, b) && !CGRectContainsRect(b, a));
    REQUIRE(CGRectContainsRect(a, CGRectMake(10, 8, -1, -1)));
    REQUIRE(CGRectContainsRect(a, CGRectMake(10, 8, 0, 0)));
    REQUIRE(!CGRectContainsRect(a, CGRectMake(11, 8, 0, 0)));
    REQUIRE(fields(CGRectUnion(CGRectZero, a), 0, 0, 10, 8));
    REQUIRE(CGRectIsNull(CGRectIntersection(a, CGRectZero)));
    REQUIRE(!CGRectIntersectsRect(a, CGRectZero));
    REQUIRE(CGRectIntersectsRect(CGRectZero, CGRectZero));
    REQUIRE(!CGRectContainsPoint(CGRectZero, CGPointZero));

    // Touching edges and corners have a location, even without area.
    CGRect edge = CGRectMake(10, 3, 4, 9), corner = CGRectMake(10, 8, 3, 4);
    REQUIRE(CGRectIntersectsRect(edge, a) && CGRectIntersectsRect(a, corner));
    REQUIRE(fields(CGRectIntersection(a, edge), 10, 3, 0, 5));
    REQUIRE(fields(CGRectIntersection(corner, a), 10, 8, 0, 0));
    REQUIRE(!CGRectIntersectsRect(CGRectOffset(edge, 0.125, 0), a));
    REQUIRE(CGRectIsNull(CGRectIntersection(a, CGRectOffset(corner, 0, 0.125))));

    // A contained fractional span must survive (origin + width) - origin.
    CGRect small = CGRectMake(3.25, 4.75, 0.1, 0.3);
    REQUIRE(fields(CGRectIntersection(small, a), 3.25, 4.75, 0.1, 0.3));
    REQUIRE(fields(CGRectUnion(small, small), 3.25, 4.75, 0.1, 0.3));
    REQUIRE(fields(CGRectIntersection(a, CGRectMake(3.25, 0, 0.1, 6)), 3.25, 2, 0.1, 4));
    CGRect decimal = CGRectMake(2.2, 2, 0.8, 1);
    REQUIRE(fields(CGRectIntegral(decimal), 2, 2, 1, 1));
    REQUIRE(CGRectEqualToRect(CGRectIntersection(CGRectIntegral(decimal), decimal), decimal));

    // Both right edges round back to the same origin in a double.
    CGRect narrow = CGRectMake(0x1p54, 2, 1, 3), wide = CGRectMake(0x1p54, 2, 2, 3);
    REQUIRE(CGRectEqualToRect(CGRectIntegral(narrow), narrow));
    REQUIRE(CGRectContainsPoint(narrow, narrow.origin));
    REQUIRE(CGRectEqualToRect(CGRectIntersection(wide, narrow), narrow));
    REQUIRE(CGRectEqualToRect(CGRectIntersection(narrow, wide), narrow));
    REQUIRE(CGRectEqualToRect(CGRectUnion(narrow, wide), wide));
    REQUIRE(CGRectEqualToRect(CGRectUnion(wide, narrow), wide));
    REQUIRE(!CGRectContainsRect(narrow, wide) && CGRectContainsRect(wide, narrow));
    return 0;
}

static int test_special(void)
{
    CGRect n = CGRectNull, inf = CGRectInfinite, r = CGRectMake(3, -2, 4, 7);
    REQUIRE(fields(n, __builtin_inf(), __builtin_inf(), 0, 0));
    REQUIRE(CGRectIsNull(n) && CGRectIsEmpty(n) && !CGRectIsInfinite(n));
    REQUIRE(CGRectIsNull(CGRectMake(__builtin_inf(), 2, 3, 4)));
    REQUIRE(CGRectIsEmpty(CGRectMake(1, __builtin_inf(), 3, 4)));
    REQUIRE(CGRectEqualToRect(n, n) && !CGRectEqualToRect(n, CGRectZero));
    REQUIRE(CGRectContainsRect(n, n) && CGRectContainsRect(r, n));
    REQUIRE(!CGRectContainsRect(n, r) && !CGRectContainsRect(n, CGRectZero));
    REQUIRE(!CGRectContainsPoint(n, CGPointZero) && !CGRectIntersectsRect(n, n));
    REQUIRE(CGRectIsNull(CGRectIntersection(r, n)) && !CGRectIntersectsRect(n, inf));
    REQUIRE(CGRectEqualToRect(CGRectUnion(n, r), r) && CGRectEqualToRect(CGRectUnion(r, n), r));
    REQUIRE(fields(CGRectUnion(n, CGRectMake(1, 2, -3, -4)), 1, 2, -3, -4));
    REQUIRE(CGRectIsNull(CGRectInset(n, -3, -4)) && CGRectIsNull(CGRectOffset(n, -2, 1)));
    REQUIRE(CGRectIsNull(CGRectIntegral(n)) && CGRectIsNull(CGRectStandardize(n)));

    double max = __DBL_MAX__;
    REQUIRE(fields(inf, -max/2, -max/2, max, max));
    REQUIRE(CGRectIsInfinite(inf) && !CGRectIsEmpty(inf) && !CGRectIsNull(inf));
    REQUIRE(!CGRectIsInfinite(CGRectMake(0, 0, __builtin_inf(), 3)));
    REQUIRE(!CGRectIntersectsRect(r, CGRectMake(__builtin_nan(""), 0, 2, 3)));
    REQUIRE(!CGRectContainsPoint(CGRectMake(0, 0, __builtin_nan(""), 2), CGPointZero));
    REQUIRE(CGRectIsNull(CGRectUnion(r, CGRectMake(0, 0, 2, __builtin_inf()))));
    REQUIRE(CGRectGetMidX(inf) == 0 && CGRectGetMidY(inf) == 0);
    REQUIRE(CGRectContainsPoint(inf, CGPointZero) && CGRectContainsRect(inf, r));
    REQUIRE(!CGRectContainsRect(r, inf) && CGRectIntersectsRect(inf, inf));
    REQUIRE(CGRectIsInfinite(CGRectUnion(inf, r)) && CGRectIsInfinite(CGRectIntegral(inf)));
    REQUIRE(CGRectEqualToRect(CGRectIntersection(inf, r), r));
    REQUIRE(CGRectIsInfinite(CGRectOffset(inf, 3, 2)) && CGRectIsInfinite(CGRectInset(inf, 4, 2)));
    REQUIRE(CGRectIsInfinite(CGRectApplyAffineTransform(inf, CGAffineTransformMakeScale(-2, 3))));
    return 0;
}

static CFDictionaryRef external;

static CFHashCode release_on_lookup(const void *key)
{
    if (external) {
        CFRelease(external);
        external = NULL;
    }
    return CFHash(key);
}

static int test_dictionary_errors(void)
{
    CGRect original = CGRectMake(7, 8, 9, 10), out = original;
    CFDictionaryRef dict = CGRectCreateDictionaryRepresentation(CGRectMake(1, 2, 3, 4));
    REQUIRE(dict && !CGRectMakeWithDictionaryRepresentation(dict, NULL));
    REQUIRE(!CGRectMakeWithDictionaryRepresentation(dict, (CGRect *)(UINTPTR_MAX - 1)));
    REQUIRE(!CGRectMakeWithDictionaryRepresentation(NULL, &out) && CGRectEqualToRect(out, original));
    REQUIRE(!CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)kCFBooleanTrue, &out));
    REQUIRE(CGRectEqualToRect(out, original));
    CFMutableDictionaryRef copy = CFDictionaryCreateMutableCopy(NULL, 0, dict);
    const void *keys[4], *values[4];
    CFDictionaryGetKeysAndValues(dict, keys, values);
    CFDictionaryKeyCallBacks callbacks = kCFTypeDictionaryKeyCallBacks;
    callbacks.hash = release_on_lookup;
    external = CFDictionaryCreate(NULL, keys, values, 4, &callbacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(dict);
    CFStringRef key = CFStringCreateWithCharacters(NULL, u"Height", 6);
    CFNumberRef lossy = CFNumberCreate(NULL, kCFNumberSInt64Type, &(SInt64){9007199254740993LL});
    REQUIRE(copy && key && lossy);
    CFDictionarySetValue(copy, key, lossy);
    CFRelease(lossy);
    REQUIRE(!CGRectMakeWithDictionaryRepresentation(copy, &out) && CGRectEqualToRect(out, original));
    CFDictionarySetValue(copy, key, kCFBooleanFalse);
    REQUIRE(!CGRectMakeWithDictionaryRepresentation(copy, &out) && CGRectEqualToRect(out, original));
    CFDictionaryRemoveValue(copy, key);
    REQUIRE(!CGRectMakeWithDictionaryRepresentation(copy, &out) && CGRectEqualToRect(out, original));
    CFRelease(key);
    CFRelease(copy);
    // Drop the last external reference on the first of four lookups.
    REQUIRE(external && CGRectMakeWithDictionaryRepresentation(external, &out));
    REQUIRE(!external && CGRectEqualToRect(out, CGRectMake(1, 2, 3, 4)));
    return 0;
}

static int test_clip(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 20, 12, 8, 80, space,
                                           kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGColorSpaceRelease(space);
    REQUIRE(c);
    CGRect canvas = CGContextGetClipBoundingBox(c);
    CGRect a = CGRectMake(14, 2, -12, 9), b = CGRectMake(8, -4, 16, 12);
    CGRect both = CGRectIntersection(a, b);
    REQUIRE(fields(both, 8, 2, 6, 6));
    CGContextClipToRect(c, a);
    CGContextClipToRect(c, b);
    REQUIRE(CGRectEqualToRect(CGContextGetClipBoundingBox(c), both));
    CGContextSaveGState(c);
    CGRect adjacent = CGRectOffset(both, 6, 0);
    REQUIRE(CGRectIntersectsRect(both, adjacent) && CGRectIsEmpty(CGRectIntersection(both, adjacent)));
    CGContextClipToRect(c, adjacent);
    REQUIRE(CGRectIsNull(CGContextGetClipBoundingBox(c)));
    CGContextRestoreGState(c);
    CGContextAddRect(c, canvas);
    CGContextClipToRects(c, (CGRect[]){CGRectZero, CGRectInfinite, CGRectNull}, 3);
    REQUIRE(CGContextIsPathEmpty(c) && CGRectEqualToRect(CGContextGetClipBoundingBox(c), both));
    CGContextScaleCTM(c, 4, -3);
    CGContextClipToRect(c, CGRectInfinite);
    REQUIRE(fields(CGContextGetClipBoundingBox(c), 2, -8.0/3, 1.5, 2));
    CGContextFillRect(c, CGRectInfinite);
    const uint8_t *pixels = CGBitmapContextGetData(c);
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 20; ++x)
            REQUIRE(pixels[4*((11-y)*20+x)+3] == 255*CGRectContainsPoint(both, CGPointMake(x+0.5, y+0.5)));
    CGContextClearRect(c, CGRectInfinite);
    for (int i = 0; i < 20*12*4; ++i)
        REQUIRE(!pixels[i]);
    CGContextRelease(c);
    return 0;
}

int main(void)
{
    if (test_dimensions() || test_relations() || test_special() || test_dictionary_errors() || test_clip())
        return 1;
    printf("CGGEOMETRY_OK\n");
    return 0;
}
