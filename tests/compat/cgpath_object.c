// Reusable CGPath ABI and CGContextAddPath coverage.
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CGPathElement) == 16 && offsetof(CGPathElement, points) == 8, "path ABI");
_Static_assert(sizeof(CGPathElementType) == 4 && kCGPathElementCloseSubpath == 4, "path types");

static bool near_point(CGPoint p, double x, double y)
{
    return __builtin_fabs(p.x-x) < 1e-9 && __builtin_fabs(p.y-y) < 1e-9;
}

static bool near_rect(CGRect r, double x, double y, double width, double height)
{
    return near_point(r.origin, x, y) && __builtin_fabs(r.size.width-width) < 1e-9 &&
           __builtin_fabs(r.size.height-height) < 1e-9;
}

struct walk {
    CGPathRef path;
    int count;
    CGPathElementType types[32];
    CGPoint points[32];
};

static void apply(void *info, const CGPathElement *element)
{
    struct walk *walk = info;
    if (!element || walk->count >= 32)
        return;
    walk->types[walk->count] = element->type;
    if (element->type == kCGPathElementMoveToPoint || element->type == kCGPathElementAddLineToPoint)
        walk->points[walk->count] = element->points[0];
    if (element->type == kCGPathElementAddQuadCurveToPoint)
        walk->points[walk->count] = element->points[1];
    if (element->type == kCGPathElementAddCurveToPoint)
        walk->points[walk->count] = element->points[2];
    if (!walk->count)
        CGPathRelease(CGPathRetain(walk->path));
    ++walk->count;
}

static int test_object(void)
{
    CGMutablePathRef path = CGPathCreateMutable();
    REQUIRE(path && CGPathIsEmpty(path));
    REQUIRE(CGPathGetTypeID() && CFGetTypeID(path) == CGPathGetTypeID());
    REQUIRE(CGRectIsNull(CGPathGetBoundingBox(path)) && CGRectIsNull(CGPathGetPathBoundingBox(path)));
    REQUIRE(CGPathGetNumberOfElements(path) == 0 && CGPathGetNumberOfPoints(path) == 0);
    REQUIRE(CGPathGetCurrentPoint(path).x == 0 && CGPathGetCurrentPoint(path).y == 0);

    CGPathMoveToPoint(path, NULL, 1, 2);
    CGPathAddLineToPoint(path, &(CGAffineTransform){1, 0, 0, 1, 10, 20}, 3, 4);
    CGPathAddQuadCurveToPoint(path, NULL, 20, 50, 30, 4);
    CGPathAddCurveToPoint(path, NULL, 32, -20, 44, 60, 50, 5);
    CGPathCloseSubpath(path);
    REQUIRE(!CGPathIsEmpty(path));
    REQUIRE(CGPathGetNumberOfElements(path) == 5 && CGPathGetNumberOfPoints(path) == 7);
    REQUIRE(CGPathGetCurrentPoint(path).x == 1 && CGPathGetCurrentPoint(path).y == 2);

    CGRect control = CGPathGetBoundingBox(path);
    CGRect tight = CGPathGetPathBoundingBox(path);
    REQUIRE(control.origin.x <= tight.origin.x && control.origin.y <= tight.origin.y);
    REQUIRE(control.origin.x + control.size.width >= tight.origin.x + tight.size.width);
    CGPathRef contains = CGPathCreateWithRect(CGRectMake(2, 3, 8, 6), NULL);
    REQUIRE(contains && CGPathContainsPoint(contains, NULL, CGPointMake(4, 5), false));
    CGPathRelease(contains);

    struct walk walk = {.path = path};
    CGPathApply(path, &walk, apply);
    REQUIRE(walk.count == 5 && walk.types[0] == kCGPathElementMoveToPoint &&
            walk.types[4] == kCGPathElementCloseSubpath && walk.points[1].x == 13 && walk.points[1].y == 24);

    CGPathRef copy = CGPathCreateCopy(path);
    CGMutablePathRef mutable = CGPathCreateMutableCopy(copy);
    REQUIRE(copy && mutable && CGPathEqualToPath(path, copy));
    CGPathAddLineToPoint((CGMutablePathRef)copy, NULL, 99, 99);
    REQUIRE(CGPathGetNumberOfElements(copy) == 5);
    CGPathAddPath(mutable, &(CGAffineTransform){1, 0, 0, 1, 1, 1}, copy);
    REQUIRE(CGPathGetNumberOfElements(mutable) == 10 && !CGPathEqualToPath(path, mutable));
    CGPathRef transformed = CGPathCreateCopyByTransformingPath(copy,
        &(CGAffineTransform){2, 0, 0, 2, 1, -1});
    REQUIRE(transformed && CGPathGetCurrentPoint(transformed).x == 3 &&
            CGPathGetCurrentPoint(transformed).y == 3);

    CGPathRef rect = CGPathCreateWithRect(CGRectMake(2, 3, 8, 6), NULL);
    CGRect is_rect = CGRectNull;
    REQUIRE(rect && CGPathIsRect(rect, &is_rect) && CGRectEqualToRect(is_rect, CGRectMake(2,3,8,6)));
    CGPathRef ellipse = CGPathCreateWithEllipseInRect(CGRectMake(0, 0, 10, 8), NULL);
    CGPathRef rounded = CGPathCreateWithRoundedRect(CGRectMake(0, 0, 10, 8), 2, 3, NULL);
    REQUIRE(ellipse && rounded && !CGPathIsEmpty(ellipse) && !CGPathIsEmpty(rounded));

    CGPathRelease(rounded);
    CGPathRelease(ellipse);
    CGPathRelease(rect);
    CGPathRelease(transformed);
    CGPathRelease(mutable);
    CGPathRelease(copy);
    CGPathRelease(path);
    return 0;
}

static void edit_during_walk(void *info, const CGPathElement *element)
{
    struct walk *w = info;
    apply(info, element);
    if (w->count == 1) {
        CGPathAddPath((CGMutablePathRef)w->path, NULL, w->path);
        CGPathRelease(w->path); // The walk holds the last reference.
    }
}

static int test_shapes(void)
{
    CGMutablePathRef p = CGPathCreateMutable();
    CGRect box = CGRectMake(1, 2, 10, 6);
    const CGAffineTransform shift = {1, 0, 0, 1, 20, 0};
    CGPathAddRects(p, NULL, (CGRect[]){box, CGRectMake(3, 4, 6, 2)}, 2);
    REQUIRE(CGPathContainsPoint(p, &shift, CGPointMake(-16, 5), false));
    REQUIRE(!CGPathContainsPoint(p, &shift, CGPointMake(24, 5), false));
    REQUIRE(!CGPathContainsPoint(p, NULL, CGPointMake(4, 5), true));
    CGMutablePathRef copy = CGPathCreateMutableCopyByTransformingPath(p, &shift);
    REQUIRE(copy && near_rect(CGPathGetBoundingBox(copy), 21, 2, 10, 6));
    CGPathAddPath(copy, NULL, copy);
    REQUIRE(CGPathGetNumberOfElements(copy) == 20);
    CGPathRelease(copy);
    struct walk w = {.path = p};
    CGPathApply(p, &w, edit_during_walk);
    REQUIRE(w.count == 10 && w.types[9] == kCGPathElementCloseSubpath);

    p = CGPathCreateMutable();
    CGPathAddEllipseInRect(p, NULL, box);
    CGPathAddRoundedRect(p, &shift, box, 2, 1);
    w = (struct walk){.path = p};
    CGPathApply(p, &w, apply);
    REQUIRE(w.count == 16 && near_point(w.points[0], 11, 5) && near_point(w.points[1], 6, 2));
    REQUIRE(CGPathContainsPoint(p, NULL, CGPointMake(26, 5), false));
    REQUIRE(!CGPathContainsPoint(p, NULL, CGPointMake(21.1, 2.1), false));
    CGPathRelease(p);

    CGAffineTransform swap = {0, 1, 1, 0, 0, 0};
    CGPathRef rect = CGPathCreateWithRect(CGRectMake(11, 8, -10, -6), &swap);
    CGRect r;
    REQUIRE(CGPathIsRect(rect, &r) && near_rect(r, 2, 1, 6, 10));
    CGPathRelease(rect);
    return 0;
}

static int test_curves(void)
{
    const double pi = 3.141592653589793;
    CGMutablePathRef p = CGPathCreateMutable();
    CGPathMoveToPoint(p, NULL, 0, 0);
    CGPathAddQuadCurveToPoint(p, NULL, 4, 12, 8, 0);
    CGPathAddCurveToPoint(p, NULL, 8, -12, 16, -12, 16, 0);
    REQUIRE(near_rect(CGPathGetBoundingBox(p), 0, -12, 16, 24));
    REQUIRE(near_rect(CGPathGetPathBoundingBox(p), 0, -9, 16, 15));
    CGPathRelease(p);

    for (int s = -1; s <= 1; s += 2) {
        p = CGPathCreateMutable();
        CGAffineTransform t = {2, 0, 0, 3, 1, 4};
        CGPathMoveToPoint(p, &t, 0, 0);
        CGPathAddArcToPoint(p, &t, 8, 0, 8, 8*s, 2);
        REQUIRE(near_point(CGPathGetCurrentPoint(p), 17, 4+6*s));
        REQUIRE(near_rect(CGPathGetPathBoundingBox(p), 1, s > 0 ? 4 : -2, 16, 6));
        struct walk w = {.path = p};
        CGPathApply(p, &w, apply);
        REQUIRE(w.count == 3 && near_point(w.points[1], 13, 4) && w.types[2] == kCGPathElementAddCurveToPoint);
        CGPathRelease(p);

        p = CGPathCreateMutable();
        CGPathAddArc(p, NULL, 5, 6, 2, 0, s*pi/2, s < 0);
        REQUIRE(near_rect(CGPathGetPathBoundingBox(p), 5, s > 0 ? 6 : 4, 2, 2));
        CGPathAddRelativeArc(p, NULL, 5, 6, 2, s*pi/2, s*5*pi/2);
        REQUIRE(near_point(CGPathGetCurrentPoint(p), 3, 6));
        REQUIRE(near_rect(CGPathGetPathBoundingBox(p), 3, 4, 4, 4));
        CGPathRelease(p);
    }
    return 0;
}

static int test_pen(void)
{
    CGMutablePathRef p = CGPathCreateMutable();
    CGPathAddLines(p, NULL, (CGPoint[]){{1,5},{13,5}}, 2);
    const CGFloat lengths[] = {3, 2};
    const CGAffineTransform scale = {2, 0, 0, 3, 0, 0};
    CGPathRef dash = CGPathCreateCopyByDashingPath(p, &scale, 1, lengths, 2);
    struct walk w = {.path = dash};
    CGPathApply(dash, &w, apply);
    REQUIRE(w.count == 6 && near_point(w.points[0], 2, 15) && near_point(w.points[1], 6, 15));
    REQUIRE(near_point(w.points[2], 10, 15) && near_point(w.points[5], 26, 15));
    CGPathRef ink = CGPathCreateCopyByStrokingPath(dash, NULL, 2, kCGLineCapButt, kCGLineJoinBevel, 1);
    REQUIRE(ink && near_rect(CGPathGetPathBoundingBox(ink), 2, 14, 24, 2));
    for (int i = 0; i < 24; ++i)
        REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(2.5+i, 15), false) == ((i/2+1)%5 < 3));
    CGPathRelease(ink);
    CGPathRelease(dash);
    dash = CGPathCreateCopyByDashingPath(p, NULL, 0, (CGFloat[]){0, 4}, 2);
    ink = CGPathCreateCopyByStrokingPath(dash, NULL, 2, kCGLineCapRound, kCGLineJoinRound, 10);
    REQUIRE(ink && CGPathContainsPoint(ink, NULL, CGPointMake(5.5, 5), false));
    REQUIRE(!CGPathContainsPoint(ink, NULL, CGPointMake(7, 5), false));
    REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(13.5, 5), false));
    CGPathRelease(ink);
    ink = CGPathCreateCopyByStrokingPath(dash, NULL, 2, kCGLineCapSquare, kCGLineJoinRound, 10);
    REQUIRE(ink && CGPathContainsPoint(ink, NULL, CGPointMake(13.9, 5.9), false));
    CGPathRelease(ink);
    CGPathRelease(dash);
    for (int cap = 0; cap <= 2; ++cap) {
        ink = CGPathCreateCopyByStrokingPath(p, &scale, 2, cap, kCGLineJoinMiter, 10);
        REQUIRE(ink && near_rect(CGPathGetPathBoundingBox(ink), cap ? 0 : 2, 12, cap ? 28 : 24, 6));
        REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(0.2, 17.7), false) == (cap == kCGLineCapSquare));
        CGPathRelease(ink);
    }
    CGPathAddLineToPoint(p, NULL, 13, 16);
    for (int style = 0; style < 4; ++style) {
        ink = CGPathCreateCopyByStrokingPath(p, NULL, 4, 0, style%3, style == 3 ? 1 : 10);
        REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(14.8, 3.2), false) == (style == 0));
        REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(14.2, 3.8), false) == (style <= 1));
        CGPathRelease(ink);
    }
    CGPathRelease(p);

    p = CGPathCreateMutable();
    CGPathAddRect(p, NULL, CGRectMake(1, 2, 12, 8));
    ink = CGPathCreateCopyByStrokingPath(p, NULL, 2, kCGLineCapRound, kCGLineJoinMiter, 10);
    REQUIRE(near_rect(CGPathGetPathBoundingBox(ink), 0, 1, 14, 10));
    REQUIRE(!CGPathContainsPoint(ink, NULL, CGPointMake(5, 5), false));
    REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(0.5, 1.5), false));
    CGPathRelease(ink);
    dash = CGPathCreateCopyByDashingPath(p, NULL, -5, (CGFloat[]){3}, 1);
    REQUIRE(dash);
    ink = CGPathCreateCopyByStrokingPath(dash, NULL, 2, kCGLineCapButt, kCGLineJoinMiter, 10);
    REQUIRE(CGPathContainsPoint(ink, NULL, CGPointMake(1.5, 2), false));
    REQUIRE(!CGPathContainsPoint(ink, NULL, CGPointMake(4.5, 2), false));
    CGPathRelease(ink);
    CGPathRelease(dash);
    CGPathRelease(p);
    return 0;
}

static int test_invalid(void)
{
    CGPathRef bad = (CGPathRef)(uintptr_t)1;
    REQUIRE(!CGPathRetain(bad) && !CGPathCreateCopy(bad) && !CGPathEqualToPath(bad, bad));
    REQUIRE(CGPathIsEmpty(bad) && CGRectIsNull(CGPathGetPathBoundingBox(bad)));
    CGPathApply(bad, NULL, apply);
    CGPathRelease(bad);
    CGMutablePathRef p = CGPathCreateMutable();
    CGPathMoveToPoint(p, NULL, 1, 1);
    CGRect boxes[] = {{{0,0},{4,4}},{{0,0},{4,__builtin_inf()}}};
    CGPathAddRects(p, NULL, boxes, 2);
    CGPathAddRects(p, NULL, boxes, SIZE_MAX);
    CGPathAddLines(p, NULL, (CGPoint[]){{1,2},{3,__builtin_nan("")}}, 2);
    CGPathAddLineToPoint(p, &(CGAffineTransform){1e308,0,0,1,0,0}, 10, 1);
    CGPathAddPath(p, &(CGAffineTransform){1,0,0,__builtin_inf(),0,0}, p);
    CGPathAddArc(p, &(CGAffineTransform){1,0,0,1e308,0,0}, 0, 0, 10, 0, 1.5, false);
    REQUIRE(CGPathGetNumberOfElements(p) == 1);
    REQUIRE(near_point(CGPathGetCurrentPoint(p), 1, 1));
    REQUIRE(!CGPathCreateWithRect(boxes[1], NULL));
    REQUIRE(!CGPathCreateCopyByDashingPath(p, NULL, 0, (CGFloat[]){0,0}, 2));
    REQUIRE(!CGPathCreateCopyByDashingPath(p, NULL, 0, (CGFloat[]){1}, SIZE_MAX));
    REQUIRE(!CGPathCreateCopyByStrokingPath(p, NULL, 0, 0, 0, 1));
    CGPathAddArc(p, NULL, 0, 0, 1, -1e300, 1e300, true);
    CGPathAddRelativeArc(p, NULL, 0, 0, 1, 0, 1e300);
    REQUIRE(CGPathGetNumberOfElements(p) < 10);
    CGPathRelease(p);
    return 0;
}

static int test_context(CGColorSpaceRef space)
{
    enum { width = 32, height = 24, stride = width * 4 };
    unsigned char pixels[height * stride];
    memset(pixels, 0, sizeof(pixels));
    CGContextRef c = CGBitmapContextCreate(pixels, width, height, 8, stride, space,
                                           kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    CGPathRef rect = CGPathCreateWithRect(CGRectMake(3, 4, 12, 8), NULL);
    REQUIRE(rect);
    CGContextTranslateCTM(c, 2, 1);
    CGContextAddPath(c, rect);
    REQUIRE(!CGContextIsPathEmpty(c));
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillPath(c);
    REQUIRE(CGContextIsPathEmpty(c));
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            int red = 255*(x >= 5 && x < 17 && y >= 5 && y < 13);
            REQUIRE(!memcmp(pixels + (height-1-y)*stride + 4*x, (UInt8[]){red,0,0,red}, 4));
        }

    unsigned char expected[sizeof(pixels)];
    memcpy(expected, pixels, sizeof(pixels));
    memset(pixels, 0, sizeof(pixels));
    CGContextSaveGState(c);
    CGContextAddPath(c, rect);
    CGPathRelease(rect);
    CGContextClip(c);
    CGContextFillRect(c, CGRectMake(0, 0, width, height));
    REQUIRE(!memcmp(pixels, expected, sizeof(pixels)));
    CGContextRestoreGState(c);

    CGMutablePathRef curves = CGPathCreateMutable();
    REQUIRE(curves);
    CGPathMoveToPoint(curves, NULL, 2, 2);
    CGPathAddCurveToPoint(curves, NULL, 2, 20, 20, 20, 20, 2);
    CGPathAddLineToPoint(curves, NULL, 2, 2);
    CGPathCloseSubpath(curves);
    CGContextBeginPath(c);
    CGContextAddPath(c, curves);
    REQUIRE(!CGContextIsPathEmpty(c));
    REQUIRE(near_rect(CGPathGetPathBoundingBox(curves), 2, 2, 18, 13.5));
    CGContextClip(c);
    REQUIRE(near_rect(CGContextGetClipBoundingBox(c), 2, 2, 18, 13.5));
    CGContextAddRect(c, CGRectMake(10, 0, 2, 20));
    CGContextClip(c);
    REQUIRE(near_rect(CGContextGetClipBoundingBox(c), 10, 2, 2, 13.5));
    memset(pixels, 0, sizeof(pixels));
    CGContextAddPath(c, curves);
    CGContextSetGrayFillColor(c, 1, 1);
    CGContextEOFillPath(c);
    REQUIRE(CGContextIsPathEmpty(c));
    REQUIRE(pixels[10*stride+12*4+3] == 255 && !pixels[10*stride+11*4+3] && !pixels[4*stride+12*4+3]);

    CGPathRelease(curves);
    CGContextRelease(c);
    return 0;
}

static int test_direct(CGColorSpaceRef space)
{
    const CGRect box = {{3, 2}, {8, 12}};
    const double pi = 3.141592653589793;
    UInt8 pixels[2][32*24*4];
    for (int mode = 0; mode < 4; ++mode) {
        memset(pixels, 0, sizeof(pixels));
        for (int direct = 0; direct < 2; ++direct) {
            CGContextRef c = CGBitmapContextCreate(pixels[direct], 32, 24, 8, 128, space,
                                                   kCGImageAlphaPremultipliedLast);
            REQUIRE(c);
            CGContextSaveGState(c);
            CGContextTranslateCTM(c, 1, 2);
            CGContextScaleCTM(c, 2, 1);
            CGContextAddRect(c, CGRectMake(0, 0, 1, 1));
            if (!direct) {
                CGMutablePathRef p = CGPathCreateMutable();
                if (mode == 0) {
                    CGPathMoveToPoint(p, NULL, 1, 3);
                    CGPathAddArcToPoint(p, NULL, 10, 3, 10, 8, 3);
                    CGPathAddCurveToPoint(p, NULL, 12, 6, 14, 18, 9, 18);
                    CGPathAddQuadCurveToPoint(p, NULL, 4, 20, 3, 13);
                    CGPathAddArc(p, NULL, 3, 10, 2, pi/2, -pi/2, 0);
                    CGPathCloseSubpath(p);
                } else {
                    if (mode > 1)
                        CGContextBeginPath(c);
                    CGPathAddEllipseInRect(p, NULL, box);
                }
                CGContextAddPath(c, p);
                CGPathRelease(p);
            } else if (mode == 0) {
                CGContextMoveToPoint(c, 1, 3);
                CGContextAddArcToPoint(c, 10, 3, 10, 8, 3);
                CGContextAddCurveToPoint(c, 12, 6, 14, 18, 9, 18);
                CGContextAddQuadCurveToPoint(c, 4, 20, 3, 13);
                CGContextAddArc(c, 3, 10, 2, pi/2, -pi/2, 0);
                CGContextClosePath(c);
            } else if (mode == 1) {
                CGContextAddEllipseInRect(c, box);
            }
            if (mode < 2)
                CGContextRestoreGState(c);
            if (mode == 3) {
                if (direct)
                    CGContextStrokeEllipseInRect(c, box);
                else
                    CGContextStrokePath(c);
            } else if (direct && mode == 2) {
                CGContextFillEllipseInRect(c, box);
            } else {
                CGContextFillPath(c);
            }
            REQUIRE(CGContextIsPathEmpty(c));
            CGContextRelease(c);
        }
        REQUIRE(!memcmp(pixels[0], pixels[1], sizeof(pixels[0])));
        REQUIRE(pixels[0][(21*32+1)*4+3] == (mode < 2 ? 255 : 0));
        REQUIRE(pixels[0][(13*32+15)*4+3] == (mode == 3 ? 0 : 255));
    }
    return 0;
}

static int draw_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGRect box = CGRectMake(0, 0, 24, 16);
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    CGDataConsumerRelease(sink);
    REQUIRE(c);
    CGMutablePathRef line = CGPathCreateMutable();
    CGPathAddLines(line, NULL, (CGPoint[]){{1,3},{23,3}}, 2);
    CGPathRef dash = CGPathCreateCopyByDashingPath(line, NULL, 0, (CGFloat[]){4,2}, 2);
    CGPathRef ink = CGPathCreateCopyByStrokingPath(dash, NULL, 2, kCGLineCapButt, kCGLineJoinMiter, 10);
    CGPathRelease(line);
    CGPathRelease(dash);
    REQUIRE(ink);
    CGContextBeginPage(c, NULL);
    CGContextAddPath(c, ink);
    CGContextFillPath(c);
    // Reuse the outline as a pending path across a change of page size.
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, 0, 6);
    CGContextAddPath(c, ink);
    CGPathRelease(ink);
    CGContextRestoreGState(c);
    CGContextEndPage(c);

    box.size.height = 20;
    CGContextBeginPage(c, &box);
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillPath(c);
    // Only the two middle dashes fall within the ellipse. The paint stays
    // clear of its antialiased edge so the check is exact across renderers.
    CGContextAddEllipseInRect(c, CGRectMake(5, 12, 14, 8));
    CGContextClip(c);
    REQUIRE(near_rect(CGContextGetClipBoundingBox(c), 5, 12, 14, 8));
    CGContextSetRGBFillColor(c, 0, 0, 1, 1);
    for (int x = 1; x < 24; x += 6)
        CGContextFillRect(c, CGRectMake(x, 15, 4, 2));
    CGContextEndPage(c);
    CGPDFContextClose(c);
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
    if (argc == 2 && !strcmp(argv[1], "reusable"))
        return draw_pdf();
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    int result = space && !test_object() && !test_shapes() && !test_curves() && !test_pen() &&
                 !test_invalid() && !test_context(space) && !test_direct(space);
    CGColorSpaceRelease(space);
    if (result)
        printf("CGPATH_OBJECT_OK\n");
    return result ? 0 : 1;
}
