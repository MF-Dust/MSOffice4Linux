// Reusable Quartz paths. Coordinates are stored after each operation's transform.
#include "cgcontext_internal.h"
#include "cgpath_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.141592653589793238462643383279502884
#endif

static size_t point_count(CGPathElementType type)
{
    switch (type) {
    case kCGPathElementMoveToPoint:
    case kCGPathElementAddLineToPoint:
        return 1;
    case kCGPathElementAddQuadCurveToPoint:
        return 2;
    case kCGPathElementAddCurveToPoint:
        return 3;
    case kCGPathElementCloseSubpath:
        return 0;
    }
    return 0;
}

static bool finite_point(CGPoint p)
{
    return isfinite(p.x) && isfinite(p.y);
}

static bool finite_transform(const CGAffineTransform *t)
{
    return !t || cg_transform_finite(*t);
}

static bool transform_point(const CGAffineTransform *t, CGPoint in, CGPoint *out)
{
    if (!finite_point(in) || !finite_transform(t))
        return false;
    *out = t ? CGPointApplyAffineTransform(in, *t) : in;
    return finite_point(*out);
}

static CGMutablePathRef mutable_path(CGMutablePathRef path)
{
    struct CGPath *p = cf_lookup(path, CG_PATH, false);
    return p && p->mutable_path ? path : NULL;
}

static bool reserve_entries(struct CGPath *path, size_t extra)
{
    if (extra > SIZE_MAX - path->count)
        return false;
    size_t needed = path->count + extra;
    if (needed <= path->capacity)
        return true;
    if (path->fixed_capacity)
        return false;
    size_t capacity = path->capacity ? path->capacity : 8;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2 / sizeof(*path->entries)) {
            capacity = needed;
            break;
        }
        capacity *= 2;
    }
    if (capacity > SIZE_MAX / sizeof(*path->entries))
        return false;
    struct path_entry *entries = realloc(path->entries, capacity * sizeof(*entries));
    if (!entries)
        return false;
    path->entries = entries;
    path->capacity = capacity;
    return true;
}

static bool append_entry(struct CGPath *path, CGPathElementType type, const CGPoint *points)
{
    if (!reserve_entries(path, 1))
        return false;
    struct path_entry *entry = &path->entries[path->count++];
    entry->type = type;
    size_t n = point_count(type);
    if (n) {
        memcpy(entry->points, points, n * sizeof(*points));
        path->current = points[n-1];
        if (type == kCGPathElementMoveToPoint)
            path->subpath_start = path->current;
    } else {
        path->current = path->subpath_start;
    }
    return true;
}

bool cg_path_emit(CGMutablePathRef path, CGPathElementType type,
                  const CGPoint *points, const CGAffineTransform *transform)
{
    CGPoint out[3];
    for (size_t i = 0; i < point_count(type); ++i)
        if (!transform_point(transform, points[i], &out[i]))
            return false;
    return append_entry(path, type, out);
}

static void finalize_path(void *obj)
{
    struct CGPath *path = obj;
    free(path->entries);
}

CGMutablePathRef CGPathCreateMutable(void)
{
    struct CGPath *path = calloc(1, sizeof(*path));
    if (!path)
        return NULL;
    path->mutable_path = true;
    cf_publish(&path->base, CG_PATH, finalize_path);
    return path;
}

static CGMutablePathRef create_path_copy(CGPathRef source, const CGAffineTransform *transform,
                                         bool mutable)
{
    struct CGPath *src = cf_lookup(source, CG_PATH, false);
    if (!src || !finite_transform(transform))
        return NULL;
    CGMutablePathRef result = CGPathCreateMutable();
    if (!result)
        return NULL;
    CGPathAddPath(result, transform, source);
    if (result->count != src->count) {
        CGPathRelease(result);
        return NULL;
    }
    result->mutable_path = mutable;
    return result;
}

CGMutablePathRef CGPathCreateMutableCopy(CGPathRef path)
{
    return create_path_copy(path, NULL, true);
}

CGPathRef CGPathCreateCopy(CGPathRef path)
{
    return create_path_copy(path, NULL, false);
}

CGPathRef CGPathCreateCopyByTransformingPath(CGPathRef path, const CGAffineTransform *transform)
{
    return create_path_copy(path, transform, false);
}

CGMutablePathRef CGPathCreateMutableCopyByTransformingPath(CGPathRef path,
                                                            const CGAffineTransform *transform)
{
    return create_path_copy(path, transform, true);
}

CGPathRef CGPathRetain(CGPathRef path)
{
    return cf_lookup(path, CG_PATH, true);
}

void CGPathRelease(CGPathRef path)
{
    cf_release(path, CG_PATH);
}

CFTypeID CGPathGetTypeID(void)
{
    return CG_PATH;
}

bool CGPathIsEmpty(CGPathRef path)
{
    const struct CGPath *p = cf_lookup(path, CG_PATH, false);
    return !p || !p->count;
}

CGPoint CGPathGetCurrentPoint(CGPathRef path)
{
    const struct CGPath *p = cf_lookup(path, CG_PATH, false);
    return p && p->count ? p->current : CGPointZero;
}

struct interval { double lo, hi; };

static void include(struct interval *b, double v)
{
    b->lo = fmin(b->lo, v);
    b->hi = fmax(b->hi, v);
}

static void quad_extrema(struct interval *b, long double p0, long double p1, long double p2)
{
    long double d = p0 - 2*p1 + p2;
    if (d != 0) {
        long double t = (p0-p1)/d, u = 1-t;
        if (t > 0 && t < 1)
            include(b, u*u*p0 + 2*u*t*p1 + t*t*p2);
    }
}

static void cubic_extrema(struct interval *bounds, long double p0, long double p1,
                          long double p2, long double p3)
{
    // Solve the derivative in extended range. Recover the second root
    // from the product of the roots to avoid subtracting near-equals.
    long double a = -p0 + 3*p1 - 3*p2 + p3;
    long double b = p0 - 2*p1 + p2, c = p1-p0;
    long double disc = b*b - a*c;
    if (disc < 0)
        return;
    long double q = -b - copysignl(sqrtl(disc), b);
    long double roots[] = {a ? q/a : 0, q ? c/q : 0};
    for (int i = 0; i < 2; ++i) {
        long double t = roots[i], u = 1-t;
        if (t > 0 && t < 1)
            include(bounds, u*u*u*p0 + 3*u*u*t*p1 + 3*u*t*t*p2 + t*t*t*p3);
    }
}

static CGRect path_bounds(CGPathRef path, bool tight)
{
    if (CGPathIsEmpty(path))
        return CGRectNull;
    struct interval x = {INFINITY, -INFINITY}, y = x;
    CGPoint current = {0}, start = {0};
    for (size_t i = 0; i < path->count; ++i) {
        const struct path_entry *entry = &path->entries[i];
        const CGPoint *p = entry->points;
        size_t n = point_count(entry->type);
        if (!n) {
            current = start;
            continue;
        }
        if (entry->type == kCGPathElementMoveToPoint)
            start = p[0];
        if (tight && n == 2) {
            quad_extrema(&x, current.x, p[0].x, p[1].x);
            quad_extrema(&y, current.y, p[0].y, p[1].y);
        } else if (tight && n == 3) {
            cubic_extrema(&x, current.x, p[0].x, p[1].x, p[2].x);
            cubic_extrema(&y, current.y, p[0].y, p[1].y, p[2].y);
        }
        for (size_t j = tight ? n-1 : 0; j < n; ++j) {
            include(&x, p[j].x);
            include(&y, p[j].y);
        }
        current = p[n-1];
    }
    return CGRectMake(x.lo, y.lo, x.hi-x.lo, y.hi-y.lo);
}

CGRect CGPathGetBoundingBox(CGPathRef path)
{
    return path_bounds(path, false);
}

CGRect CGPathGetPathBoundingBox(CGPathRef path)
{
    return path_bounds(path, true);
}

bool CGPathEqualToPath(CGPathRef a, CGPathRef b)
{
    const struct CGPath *left = cf_lookup(a, CG_PATH, false);
    const struct CGPath *right = cf_lookup(b, CG_PATH, false);
    if (!left || !right || left->count != right->count)
        return false;
    for (size_t i = 0; i < left->count; ++i) {
        const struct path_entry *x = &left->entries[i], *y = &right->entries[i];
        size_t n = point_count(x->type);
        if (x->type != y->type)
            return false;
        for (size_t j = 0; j < n; ++j)
            if (x->points[j].x != y->points[j].x || x->points[j].y != y->points[j].y)
                return false;
    }
    return true;
}

bool CGPathIsRect(CGPathRef path, CGRect *rect)
{
    const struct CGPath *p = cf_lookup(path, CG_PATH, false);
    if (!p || p->count != 5 || p->entries[0].type != kCGPathElementMoveToPoint ||
        p->entries[1].type != kCGPathElementAddLineToPoint ||
        p->entries[2].type != kCGPathElementAddLineToPoint ||
        p->entries[3].type != kCGPathElementAddLineToPoint ||
        p->entries[4].type != kCGPathElementCloseSubpath)
        return false;
    CGPoint a = p->entries[0].points[0], b = p->entries[1].points[0],
            c = p->entries[2].points[0], d = p->entries[3].points[0];
    bool ok = a.x != c.x && a.y != c.y &&
              ((a.y == b.y && b.x == c.x && c.y == d.y && d.x == a.x) ||
               (a.x == b.x && b.y == c.y && c.x == d.x && d.y == a.y));
    if (ok && rect)
        *rect = CGRectMake(fmin(a.x, c.x), fmin(a.y, c.y), fabs(c.x-a.x), fabs(c.y-a.y));
    return ok;
}

void CGPathApply(CGPathRef path, void *info, CGPathApplierFunction function)
{
    if (!function || !CGPathRetain(path))
        return;
    // The callback may release its own reference or grow the same path.
    size_t count = path->count;
    struct path_entry *entries = count ? malloc(count * sizeof(*entries)) : NULL;
    if (entries) {
        memcpy(entries, path->entries, count * sizeof(*entries));
        for (size_t i = 0; i < count; ++i) {
            CGPathElement element = {entries[i].type, entries[i].points};
            function(info, &element);
        }
        free(entries);
    }
    CGPathRelease(path);
}

void CGPathMoveToPoint(CGMutablePathRef path, const CGAffineTransform *transform, CGFloat x, CGFloat y)
{
    if (mutable_path(path))
        cg_path_emit(path, kCGPathElementMoveToPoint, &(CGPoint){x, y}, transform);
}

void CGPathAddLineToPoint(CGMutablePathRef path, const CGAffineTransform *transform, CGFloat x, CGFloat y)
{
    if (mutable_path(path) && path->count)
        cg_path_emit(path, kCGPathElementAddLineToPoint, &(CGPoint){x, y}, transform);
}

void CGPathAddQuadCurveToPoint(CGMutablePathRef path, const CGAffineTransform *transform,
                               CGFloat cpx, CGFloat cpy, CGFloat x, CGFloat y)
{
    if (mutable_path(path) && path->count)
        cg_path_emit(path, kCGPathElementAddQuadCurveToPoint, (CGPoint[]){{cpx, cpy}, {x, y}}, transform);
}

void CGPathAddCurveToPoint(CGMutablePathRef path, const CGAffineTransform *transform,
                           CGFloat cp1x, CGFloat cp1y, CGFloat cp2x, CGFloat cp2y,
                           CGFloat x, CGFloat y)
{
    if (mutable_path(path) && path->count)
        cg_path_emit(path, kCGPathElementAddCurveToPoint,
                     (CGPoint[]){{cp1x, cp1y}, {cp2x, cp2y}, {x, y}}, transform);
}

void CGPathCloseSubpath(CGMutablePathRef path)
{
    if (mutable_path(path) && path->count && path->entries[path->count-1].type != kCGPathElementCloseSubpath)
        append_entry(path, kCGPathElementCloseSubpath, NULL);
}

void CGPathAddLines(CGMutablePathRef path, const CGAffineTransform *transform,
                    const CGPoint *points, size_t count)
{
    if (!mutable_path(path) || !points || count > (UINTPTR_MAX-(uintptr_t)points)/sizeof(*points) ||
        !reserve_entries(path, count))
        return;
    CGPoint out;
    for (size_t i = 0; i < count; ++i)
        if (!transform_point(transform, points[i], &out))
            return;
    for (size_t i = 0; i < count; ++i)
        cg_path_emit(path, i ? kCGPathElementAddLineToPoint : kCGPathElementMoveToPoint, points+i, transform);
}

void CGPathAddRect(CGMutablePathRef path, const CGAffineTransform *transform, CGRect rect)
{
    CGPathAddRects(path, transform, &rect, 1);
}

void CGPathAddRects(CGMutablePathRef path, const CGAffineTransform *transform,
                    const CGRect *rects, size_t count)
{
    if (!mutable_path(path) || !rects || count > (UINTPTR_MAX-(uintptr_t)rects)/sizeof(*rects) ||
        !finite_transform(transform) || count > SIZE_MAX/5 || !reserve_entries(path, count*5))
        return;
    CGAffineTransform t = transform ? *transform : CGAffineTransformIdentity;
    for (size_t i = 0; i < count; ++i) {
        CGPoint corners[4];
        cg_transform_corners(CGRectStandardize(rects[i]), t, corners);
        for (int j = 0; j < 4; ++j)
            if (!finite_point(corners[j]))
                return;
    }
    for (size_t i = 0; i < count; ++i) {
        CGPoint corners[4];
        cg_transform_corners(CGRectStandardize(rects[i]), t, corners);
        append_entry(path, kCGPathElementMoveToPoint, corners);
        for (int j = 1; j < 4; ++j)
            append_entry(path, kCGPathElementAddLineToPoint, corners+j);
        append_entry(path, kCGPathElementCloseSubpath, NULL);
    }
}

// Build in user space, then transform the controls as well as the endpoints.
// Each cubic spans at most a quarter turn. No angle-normalization loops.
static void append_arc(CGMutablePathRef p, const CGAffineTransform *t, CGPoint center,
                       double radius, double start, double delta)
{
    if (!p || !finite_point(center) || !isfinite(radius) || radius <= 0 ||
        !isfinite(start) || !isfinite(delta) || !delta || !finite_transform(t))
        return;
    double n = ceil(fabs(delta)/(M_PI/2));
    if (n < 1 || n >= (double)(SIZE_MAX/sizeof(struct path_entry)) || !reserve_entries(p, 1+(size_t)n))
        return;
    double step = delta/n, k = 4.0/3 * tan(step/4);
    double x = center.x, y = center.y, c = cos(start), s = sin(start);
    start = atan2(s, c);
    CGPoint first;
    if (!transform_point(t, (CGPoint){x+radius*c, y+radius*s}, &first))
        return;
    size_t count = p->count;
    CGPoint current = p->current, subpath = p->subpath_start;
    if (!count)
        append_entry(p, kCGPathElementMoveToPoint, &first);
    else if (current.x != first.x || current.y != first.y)
        append_entry(p, kCGPathElementAddLineToPoint, &first);
    for (size_t i = 1; i <= (size_t)n; ++i) {
        double a = start + step*i;
        double c1 = cos(a), s1 = sin(a);
        CGPoint points[] = {
            {x+radius*(c-k*s), y+radius*(s+k*c)},
            {x+radius*(c1+k*s1), y+radius*(s1-k*c1)},
            {x+radius*c1, y+radius*s1},
        };
        if (!cg_path_emit(p, kCGPathElementAddCurveToPoint, points, t)) {
            // A transformed control can overflow even with a valid start.
            p->count = count;
            p->current = current;
            p->subpath_start = subpath;
            return;
        }
        c = c1;
        s = s1;
    }
}

static void add_arc(CGMutablePathRef path, const CGAffineTransform *transform, CGFloat x, CGFloat y,
                    CGFloat radius, CGFloat start, CGFloat end, bool clockwise)
{
    if (!isfinite(start) || !isfinite(end) || start == end)
        return;
    double delta = fmodl((long double)end-start, 2*M_PI);
    if (clockwise && delta >= 0)
        delta -= 2*M_PI;
    else if (!clockwise && delta <= 0)
        delta += 2*M_PI;
    append_arc(path, transform, (CGPoint){x, y}, radius, start, delta);
}

void CGPathAddArc(CGMutablePathRef path, const CGAffineTransform *transform, CGFloat x, CGFloat y,
                  CGFloat radius, CGFloat start, CGFloat end, bool clockwise)
{
    add_arc(mutable_path(path), transform, x, y, radius, start, end, clockwise);
}

void CGPathAddRelativeArc(CGMutablePathRef path, const CGAffineTransform *transform, CGFloat x, CGFloat y,
                          CGFloat radius, CGFloat start, CGFloat delta)
{
    append_arc(mutable_path(path), transform, (CGPoint){x, y}, radius, start, delta);
}

static void add_tangent_arc(CGMutablePathRef path, const CGAffineTransform *transform,
                            CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat radius)
{
    if (!path || !path->count || !isfinite(radius) || radius < 0 ||
        !finite_transform(transform) || !finite_point((CGPoint){x1, y1}) || !finite_point((CGPoint){x2, y2}))
        return;
    CGPoint current = path->current;
    if (transform) {
        if (!cg_determinant(*transform))
            return;
        current = CGPointApplyAffineTransform(current, CGAffineTransformInvert(*transform));
    }
    double ux = current.x-x1, uy = current.y-y1, vx = x2-x1, vy = y2-y1;
    double un = hypot(ux, uy), vn = hypot(vx, vy);
    if (!isfinite(un) || !isfinite(vn) || !un)
        return;
    if (!vn || !radius || (long double)ux*vy == (long double)uy*vx) {
        cg_path_emit(path, kCGPathElementAddLineToPoint, &(CGPoint){x1,y1}, transform);
        return;
    }
    ux /= un;
    uy /= un;
    vx /= vn;
    vy /= vn;
    double sweep = atan2(uy*vx-ux*vy, -ux*vx-uy*vy);
    double distance = radius*tan(fabs(sweep)/2);
    double side = copysign(1, sweep);
    CGPoint center = {x1 + ux*distance + side*uy*radius, y1 + uy*distance - side*ux*radius};
    append_arc(path, transform, center, radius, atan2(side*ux, -side*uy), sweep);
}

void CGPathAddArcToPoint(CGMutablePathRef path, const CGAffineTransform *transform,
                         CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat radius)
{
    add_tangent_arc(mutable_path(path), transform, x1, y1, x2, y2, radius);
}

static void add_ellipse(CGMutablePathRef p, const CGAffineTransform *transform, CGRect rect)
{
    rect = CGRectStandardize(rect);
    if (!p || !finite_transform(transform) || !isfinite(rect.origin.x) || !isfinite(rect.origin.y) ||
        !isfinite(rect.size.width) || !isfinite(rect.size.height))
        return;
    double cx = rect.origin.x + rect.size.width/2, cy = rect.origin.y + rect.size.height/2;
    double rx = rect.size.width/2, ry = rect.size.height/2;
    if (!reserve_entries(p, 6))
        return;
    const double k = 0.5522847498307936;
    CGPoint raw[13] = {
        {cx+rx,cy}, {cx+rx,cy+k*ry}, {cx+k*rx,cy+ry}, {cx,cy+ry},
        {cx-k*rx,cy+ry}, {cx-rx,cy+k*ry}, {cx-rx,cy},
        {cx-rx,cy-k*ry}, {cx-k*rx,cy-ry}, {cx,cy-ry},
        {cx+k*rx,cy-ry}, {cx+rx,cy-k*ry}, {cx+rx,cy},
    };
    CGPoint out[13];
    for (int i = 0; i < 13; ++i)
        if (!transform_point(transform, raw[12-i], &out[i]))
            return;
    append_entry(p, kCGPathElementMoveToPoint, &out[0]);
    for (int i = 0; i < 4; ++i)
        append_entry(p, kCGPathElementAddCurveToPoint, &out[1+3*i]);
    append_entry(p, kCGPathElementCloseSubpath, NULL);
}

void CGPathAddEllipseInRect(CGMutablePathRef path, const CGAffineTransform *transform, CGRect rect)
{
    add_ellipse(mutable_path(path), transform, rect);
}

void CGPathAddRoundedRect(CGMutablePathRef path, const CGAffineTransform *transform, CGRect rect,
                          CGFloat cornerWidth, CGFloat cornerHeight)
{
    struct CGPath *p = mutable_path(path);
    if (!p || !isfinite(cornerWidth) || !isfinite(cornerHeight) || cornerWidth < 0 || cornerHeight < 0)
        return;
    CGRect r = CGRectStandardize(rect);
    if (CGRectIsNull(r) || !isfinite(r.size.width) || !isfinite(r.size.height))
        return;
    cornerWidth = fmin(cornerWidth, r.size.width/2);
    cornerHeight = fmin(cornerHeight, r.size.height/2);
    if (cornerWidth == 0 || cornerHeight == 0) {
        CGPathAddRect(path, transform, r);
        return;
    }
    double k = 0.5522847498307936, x0 = r.origin.x, y0 = r.origin.y;
    double x1 = x0+r.size.width, y1 = y0+r.size.height, rx = cornerWidth, ry = cornerHeight;
    CGPoint raw[17] = {
        {x0+rx,y0}, {x1-rx,y0}, {x1-rx+k*rx,y0}, {x1,y0+ry-k*ry}, {x1,y0+ry},
        {x1,y1-ry}, {x1,y1-ry+k*ry}, {x1-rx+k*rx,y1}, {x1-rx,y1},
        {x0+rx,y1}, {x0+rx-k*rx,y1}, {x0,y1-ry+k*ry}, {x0,y1-ry},
        {x0,y0+ry}, {x0,y0+ry-k*ry}, {x0+rx-k*rx,y0}, {x0+rx,y0},
    };
    if (!reserve_entries(p, 10))
        return;
    CGPoint out[17];
    for (int i = 0; i < 17; ++i)
        if (!transform_point(transform, raw[i], &out[i]))
            return;
    append_entry(p, kCGPathElementMoveToPoint, &out[16]);
    for (int i = 16; i > 0; i -= 4) {
        CGPoint curve[] = {out[i-1], out[i-2], out[i-3]};
        append_entry(p, kCGPathElementAddCurveToPoint, curve);
        append_entry(p, kCGPathElementAddLineToPoint, &out[i-4]);
    }
    append_entry(p, kCGPathElementCloseSubpath, NULL);
}

static CGPathRef finish_shape(CGMutablePathRef path)
{
    if (!path->count) {
        CGPathRelease(path);
        return NULL;
    }
    path->mutable_path = false;
    return path;
}

CGPathRef CGPathCreateWithRect(CGRect rect, const CGAffineTransform *transform)
{
    CGMutablePathRef path = CGPathCreateMutable();
    if (!path)
        return NULL;
    CGPathAddRect(path, transform, rect);
    return finish_shape(path);
}

CGPathRef CGPathCreateWithEllipseInRect(CGRect rect, const CGAffineTransform *transform)
{
    CGMutablePathRef path = CGPathCreateMutable();
    if (!path)
        return NULL;
    CGPathAddEllipseInRect(path, transform, rect);
    return finish_shape(path);
}

CGPathRef CGPathCreateWithRoundedRect(CGRect rect, CGFloat cornerWidth, CGFloat cornerHeight,
                                      const CGAffineTransform *transform)
{
    CGMutablePathRef path = CGPathCreateMutable();
    if (!path)
        return NULL;
    CGPathAddRoundedRect(path, transform, rect, cornerWidth, cornerHeight);
    return finish_shape(path);
}

void CGPathAddPath(CGMutablePathRef path, const CGAffineTransform *transform, CGPathRef other)
{
    struct CGPath *dst = mutable_path(path), *src = cf_lookup(other, CG_PATH, false);
    if (!dst || !src || !finite_transform(transform))
        return;
    // Reserve first and fix the source count so appending to self needs
    // neither a temporary copy nor a pointer into a reallocated array.
    size_t count = src->count;
    if (!reserve_entries(dst, count))
        return;
    for (size_t i = 0; i < count; ++i) {
        const struct path_entry *entry = &src->entries[i];
        CGPoint out;
        for (size_t j = 0; j < point_count(entry->type); ++j)
            if (!transform_point(transform, entry->points[j], &out))
                return;
    }
    for (size_t i = 0; i < count; ++i)
        cg_path_emit(dst, src->entries[i].type, src->entries[i].points, transform);
}

// Cairo stores the current path under the page flip alone. Validate an
// entire batch before appending its first segment. The same replay works
// for a whole path and for a curve continuing the context's current point.
static bool replay(cairo_t *cr, const struct path_entry *entries, size_t count,
                   const CGAffineTransform *transform)
{
    for (size_t i = 0; i < count; ++i) {
        CGPoint out;
        for (size_t j = 0; j < point_count(entries[i].type); ++j)
            if (!transform_point(transform, entries[i].points[j], &out))
                return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const struct path_entry *e = &entries[i];
        CGPoint p[3] = {0};
        for (size_t j = 0; j < point_count(e->type); ++j)
            transform_point(transform, e->points[j], &p[j]);
        switch (e->type) {
        case kCGPathElementMoveToPoint:
            cairo_move_to(cr, p[0].x, p[0].y);
            break;
        case kCGPathElementAddLineToPoint:
            cairo_line_to(cr, p[0].x, p[0].y);
            break;
        case kCGPathElementAddQuadCurveToPoint: {
            double x, y;
            cairo_get_current_point(cr, &x, &y);
            cairo_curve_to(cr, x/3 + 2*(p[0].x/3), y/3 + 2*(p[0].y/3),
                           p[1].x/3 + 2*(p[0].x/3), p[1].y/3 + 2*(p[0].y/3), p[1].x, p[1].y);
            break;
        }
        case kCGPathElementAddCurveToPoint:
            cairo_curve_to(cr, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y);
            break;
        case kCGPathElementCloseSubpath:
            cairo_close_path(cr);
            break;
        }
    }
    return cairo_status(cr) == CAIRO_STATUS_SUCCESS;
}

static void add_entries(CGContextRef c, const struct path_entry *entries, size_t count,
                        const CGAffineTransform *transform)
{
    replay(c->drawing, entries, count, transform);
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

void CGContextAddPath(CGContextRef c, CGPathRef path)
{
    if (cg_active(c) && cf_lookup(path, CG_PATH, false))
        add_entries(c, path->entries, path->count, &c->state.ctm);
}

void CGContextAddCurveToPoint(CGContextRef c, CGFloat cp1x, CGFloat cp1y, CGFloat cp2x, CGFloat cp2y,
                              CGFloat x, CGFloat y)
{
    struct path_entry curve = {kCGPathElementAddCurveToPoint, {{cp1x, cp1y}, {cp2x, cp2y}, {x, y}}};
    if (!CGContextIsPathEmpty(c))
        add_entries(c, &curve, 1, &c->state.ctm);
}

void CGContextAddQuadCurveToPoint(CGContextRef c, CGFloat cpx, CGFloat cpy, CGFloat x, CGFloat y)
{
    struct path_entry curve = {kCGPathElementAddQuadCurveToPoint, {{cpx, cpy}, {x, y}}};
    if (!CGContextIsPathEmpty(c))
        add_entries(c, &curve, 1, &c->state.ctm);
}

// One existing point, one connecting line and at most four cubics, or
// a move, four cubics and a close. No temporary CF object is necessary.
enum { segment_capacity = 6 };

static struct CGPath segment(struct path_entry *buffer, cairo_t *cr)
{
    struct CGPath path = {.entries = buffer, .capacity = segment_capacity, .fixed_capacity = true};
    if (cr && cairo_has_current_point(cr)) {
        CGPoint p;
        cairo_get_current_point(cr, &p.x, &p.y);
        append_entry(&path, kCGPathElementMoveToPoint, &p);
    }
    return path;
}

void CGContextAddArc(CGContextRef c, CGFloat x, CGFloat y, CGFloat radius, CGFloat start, CGFloat end, int clockwise)
{
    if (!cg_active(c))
        return;
    struct path_entry buffer[segment_capacity];
    struct CGPath path = segment(buffer, c->drawing);
    size_t skip = path.count;
    add_arc(&path, &c->state.ctm, x, y, radius, start, end, clockwise);
    add_entries(c, buffer+skip, path.count-skip, NULL);
}

void CGContextAddArcToPoint(CGContextRef c, CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat radius)
{
    if (CGContextIsPathEmpty(c))
        return;
    struct path_entry buffer[segment_capacity];
    struct CGPath path = segment(buffer, c->drawing);
    add_tangent_arc(&path, &c->state.ctm, x1, y1, x2, y2, radius);
    add_entries(c, buffer+1, path.count-1, NULL);
}

void CGContextAddEllipseInRect(CGContextRef c, CGRect rect)
{
    if (!cg_active(c))
        return;
    struct path_entry buffer[segment_capacity];
    struct CGPath path = segment(buffer, NULL);
    add_ellipse(&path, &c->state.ctm, rect);
    add_entries(c, buffer, path.count, NULL);
}

bool CGPathContainsPoint(CGPathRef path, const CGAffineTransform *transform, CGPoint point, bool evenOdd)
{
    const struct CGPath *p = cf_lookup(path, CG_PATH, false);
    if (!p || !transform_point(transform, point, &point))
        return false;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t *cr = cairo_create(surface);
    bool result = false;
    if (cairo_status(cr) == CAIRO_STATUS_SUCCESS && replay(cr, p->entries, p->count, NULL)) {
        cairo_set_fill_rule(cr, evenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
        result = cairo_in_fill(cr, point.x, point.y);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return result;
}

size_t CGPathGetNumberOfElements(CGPathRef path)
{
    const struct CGPath *p = cf_lookup(path, CG_PATH, false);
    return p ? p->count : 0;
}

size_t CGPathGetNumberOfPoints(CGPathRef path)
{
    const struct CGPath *p = cf_lookup(path, CG_PATH, false);
    if (!p)
        return 0;
    size_t total = 0;
    for (size_t i = 0; i < p->count; ++i)
        total += point_count(p->entries[i].type);
    return total;
}
