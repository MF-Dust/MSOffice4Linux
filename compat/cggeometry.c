// Core Graphics geometry uses user coordinates and has no pixel grid.
#include "include/CoreGraphics/CoreGraphics.h"
#include <float.h>
#include <math.h>

const CGPoint CGPointZero = {0, 0};
const CGSize CGSizeZero = {0, 0};
const CGRect CGRectZero = {{0, 0}, {0, 0}};
const CGRect CGRectNull = {{INFINITY, INFINITY}, {0, 0}};
// The infinite extent has a finite representation centered at the origin.
const CGRect CGRectInfinite = {{-DBL_MAX / 2, -DBL_MAX / 2}, {DBL_MAX, DBL_MAX}};

CGFloat CGRectGetMinX(CGRect r)
{
    return r.size.width < 0 ? r.origin.x + r.size.width : r.origin.x;
}

CGFloat CGRectGetMinY(CGRect r)
{
    return r.size.height < 0 ? r.origin.y + r.size.height : r.origin.y;
}

CGFloat CGRectGetMaxX(CGRect r)
{
    return r.size.width < 0 ? r.origin.x : r.origin.x + r.size.width;
}

CGFloat CGRectGetMaxY(CGRect r)
{
    return r.size.height < 0 ? r.origin.y : r.origin.y + r.size.height;
}

CGFloat CGRectGetMidX(CGRect r)
{
    return r.origin.x + r.size.width / 2;
}

CGFloat CGRectGetMidY(CGRect r)
{
    return r.origin.y + r.size.height / 2;
}

CGFloat CGRectGetWidth(CGRect r)
{
    return fabs(r.size.width);
}

CGFloat CGRectGetHeight(CGRect r)
{
    return fabs(r.size.height);
}

bool CGRectIsNull(CGRect r)
{
    return r.origin.x == INFINITY || r.origin.y == INFINITY;
}

bool CGRectIsEmpty(CGRect r)
{
    return CGRectIsNull(r) || r.size.width == 0 || r.size.height == 0;
}

CGRect CGRectStandardize(CGRect r)
{
    if (CGRectIsNull(r))
        return CGRectNull;
    return CGRectMake(CGRectGetMinX(r), CGRectGetMinY(r), CGRectGetWidth(r), CGRectGetHeight(r));
}

bool CGRectEqualToRect(CGRect a, CGRect b)
{
    a = CGRectStandardize(a);
    b = CGRectStandardize(b);
    return a.origin.x == b.origin.x && a.origin.y == b.origin.y &&
           a.size.width == b.size.width && a.size.height == b.size.height;
}

bool CGRectIsInfinite(CGRect r)
{
    return CGRectGetWidth(r) == DBL_MAX && CGRectGetHeight(r) == DBL_MAX &&
           CGRectGetMinX(r) == -DBL_MAX / 2 && CGRectGetMinY(r) == -DBL_MAX / 2;
}

CGRect CGRectOffset(CGRect r, CGFloat dx, CGFloat dy)
{
    if (CGRectIsNull(r) || CGRectIsInfinite(r))
        return r;
    r = CGRectStandardize(r);
    r.origin.x += dx;
    r.origin.y += dy;
    return r;
}

CGRect CGRectInset(CGRect r, CGFloat dx, CGFloat dy)
{
    r = CGRectOffset(r, dx, dy);
    if (CGRectIsNull(r) || CGRectIsInfinite(r))
        return r;
    r.size.width -= 2 * dx;
    r.size.height -= 2 * dy;
    return r.size.width < 0 || r.size.height < 0 ? CGRectNull : r;
}

CGRect CGRectIntegral(CGRect r)
{
    if (CGRectIsNull(r))
        return r;
    double left = CGRectGetMinX(r), bottom = CGRectGetMinY(r);
    double x = floor(left), y = floor(bottom);
    // At an integral origin, round the length directly to avoid losing it
    // to a much larger coordinate. Otherwise round the opposite edge.
    double w = x == left ? ceil(CGRectGetWidth(r)) : ceil(CGRectGetMaxX(r)) - x;
    double h = y == bottom ? ceil(CGRectGetHeight(r)) : ceil(CGRectGetMaxY(r)) - y;
    return CGRectMake(x, y, w, h);
}

static bool finite_rect(CGRect r)
{
    return isfinite(r.origin.x) && isfinite(r.origin.y) &&
           isfinite(r.size.width) && isfinite(r.size.height);
}

bool CGRectContainsPoint(CGRect r, CGPoint p)
{
    if (!finite_rect(r) || CGRectIsEmpty(r) || !isfinite(p.x) || !isfinite(p.y))
        return false;
    if (CGRectIsInfinite(r))
        return true;
    // The minimum edge belongs to a nonempty span even if adding its
    // width rounds the far edge back to the same coordinate.
    double x = CGRectGetMinX(r), y = CGRectGetMinY(r);
    return (p.x == x || (p.x > x && p.x < CGRectGetMaxX(r))) &&
           (p.y == y || (p.y > y && p.y < CGRectGetMaxY(r)));
}

// Keep a whole input span verbatim. Subtracting rounded endpoints can
// change fractional lengths or lose small widths far from the origin.
static double combined_length(double x1, double w1, double x2, double w2, bool intersect)
{
    if (x1 == x2)
        return intersect ? fmin(w1, w2) : fmax(w1, w2);
    if (x1 > x2)
        return combined_length(x2, w2, x1, w1, intersect);

    // The first interval starts earlier. Compare far edges before
    // subtracting so e.g. [2.2, 3] retains its original width of 0.8.
    double end1 = x1 + w1, end2 = x2 + w2;
    if (end1 >= end2)
        return intersect ? w2 : w1;
    return intersect ? end1 - x2 : end2 - x1;
}

static CGRect combine(CGRect a, CGRect b, bool intersect)
{
    // Union with the null rectangle returns the other operand unchanged.
    if (CGRectIsNull(a))
        return intersect ? CGRectNull : b;
    if (CGRectIsNull(b))
        return intersect ? CGRectNull : a;
    a = CGRectStandardize(a);
    b = CGRectStandardize(b);
    if (!finite_rect(a) || !finite_rect(b))
        return CGRectNull;
    if (CGRectIsInfinite(b))
        return intersect ? a : b;
    if (CGRectIsInfinite(a))
        return intersect ? b : a;

    double w = combined_length(a.origin.x, a.size.width, b.origin.x, b.size.width, intersect);
    double h = combined_length(a.origin.y, a.size.height, b.origin.y, b.size.height, intersect);
    // An edge or a corner has a position even though it has no drawable area.
    if (w < 0 || h < 0)
        return CGRectNull;
    double x = intersect ? fmax(a.origin.x, b.origin.x) : fmin(a.origin.x, b.origin.x);
    double y = intersect ? fmax(a.origin.y, b.origin.y) : fmin(a.origin.y, b.origin.y);
    return CGRectMake(x, y, w, h);
}

CGRect CGRectIntersection(CGRect a, CGRect b)
{
    return combine(a, b, true);
}

CGRect CGRectUnion(CGRect a, CGRect b)
{
    return combine(a, b, false);
}

bool CGRectContainsRect(CGRect a, CGRect b)
{
    return CGRectEqualToRect(CGRectUnion(a, b), a);
}

bool CGRectIntersectsRect(CGRect a, CGRect b)
{
    return !CGRectIsNull(CGRectIntersection(a, b));
}
