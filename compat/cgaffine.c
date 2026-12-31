// Quartz row vectors: p' = (x, y, 1) * t. No backend coordinates here.
#include "coregraphics_internal.h"
#include <math.h>

const CGAffineTransform CGAffineTransformIdentity = {1, 0, 0, 1, 0, 0};
const CGRect CGRectZero = {{0, 0}, {0, 0}};
const CGRect CGRectNull = {{INFINITY, INFINITY}, {0, 0}};

bool CGRectIsNull(CGRect r)
{
    return r.origin.x == INFINITY && r.origin.y == INFINITY &&
           r.size.width == 0 && r.size.height == 0;
}

bool CGRectIsEmpty(CGRect r)
{
    return r.size.width == 0 || r.size.height == 0;
}

CGAffineTransform CGAffineTransformMakeTranslation(CGFloat tx, CGFloat ty)
{
    return CGAffineTransformMake(1, 0, 0, 1, tx, ty);
}

CGAffineTransform CGAffineTransformMakeScale(CGFloat sx, CGFloat sy)
{
    return CGAffineTransformMake(sx, 0, 0, sy, 0, 0);
}

CGAffineTransform CGAffineTransformMakeRotation(CGFloat angle)
{
    double c = cos(angle), s = sin(angle);
    return CGAffineTransformMake(c, s, -s, c, 0, 0);
}

CGAffineTransform CGAffineTransformConcat(CGAffineTransform first, CGAffineTransform second)
{
    return CGAffineTransformMake(first.a * second.a + first.b * second.c,
                                 first.a * second.b + first.b * second.d,
                                 first.c * second.a + first.d * second.c,
                                 first.c * second.b + first.d * second.d,
                                 first.tx * second.a + first.ty * second.c + second.tx,
                                 first.tx * second.b + first.ty * second.d + second.ty);
}

// The convenience operations prepend a transform in the local coordinate space.
CGAffineTransform CGAffineTransformTranslate(CGAffineTransform t, CGFloat tx, CGFloat ty)
{
    return CGAffineTransformConcat(CGAffineTransformMakeTranslation(tx, ty), t);
}

CGAffineTransform CGAffineTransformScale(CGAffineTransform t, CGFloat sx, CGFloat sy)
{
    return CGAffineTransformConcat(CGAffineTransformMakeScale(sx, sy), t);
}

CGAffineTransform CGAffineTransformRotate(CGAffineTransform t, CGFloat angle)
{
    return CGAffineTransformConcat(CGAffineTransformMakeRotation(angle), t);
}

bool cg_transform_finite(CGAffineTransform t)
{
    return isfinite(t.a) && isfinite(t.b) && isfinite(t.c) && isfinite(t.d) &&
           isfinite(t.tx) && isfinite(t.ty);
}

long double cg_determinant(CGAffineTransform t)
{
    // Extended range keeps products of large or small doubles representable.
    return (long double)t.a * t.d - (long double)t.b * t.c;
}

CGAffineTransform CGAffineTransformInvert(CGAffineTransform t)
{
    long double det = cg_determinant(t);
    if (!cg_transform_finite(t) || det == 0)
        return t;
    long double a = t.a, b = t.b, c = t.c, d = t.d;
    CGAffineTransform inverse = CGAffineTransformMake(d / det, -b / det, -c / det, a / det,
                                                      (c * t.ty - d * t.tx) / det,
                                                      (b * t.tx - a * t.ty) / det);
    return cg_transform_finite(inverse) ? inverse : t;
}

bool CGAffineTransformEqualToTransform(CGAffineTransform t, CGAffineTransform u)
{
    return t.a == u.a && t.b == u.b && t.c == u.c && t.d == u.d && t.tx == u.tx && t.ty == u.ty;
}

void cg_transform_corners(CGRect rect, CGAffineTransform t, CGPoint corners[4])
{
    double x = rect.origin.x, y = rect.origin.y;
    double right = x + rect.size.width, top = y + rect.size.height;
    corners[0] = CGPointApplyAffineTransform((CGPoint){x, y}, t);
    corners[1] = CGPointApplyAffineTransform((CGPoint){right, y}, t);
    corners[2] = CGPointApplyAffineTransform((CGPoint){right, top}, t);
    corners[3] = CGPointApplyAffineTransform((CGPoint){x, top}, t);
}

CGRect CGRectApplyAffineTransform(CGRect rect, CGAffineTransform t)
{
    if (CGRectIsNull(rect))
        return CGRectNull;
    CGPoint corners[4];
    cg_transform_corners(rect, t, corners);
    CGPoint min = corners[0], max = min;
    for (size_t i = 1; i < 4; ++i) {
        CGPoint p = corners[i];
        min.x = fmin(min.x, p.x);
        min.y = fmin(min.y, p.y);
        max.x = fmax(max.x, p.x);
        max.y = fmax(max.y, p.y);
    }
    return CGRectMake(min.x, min.y, max.x - min.x, max.y - min.y);
}
