// Geometry for reusable dashed centerlines and fillable stroke outlines.
// Work in the original user space. Apply the optional transform on output.
#include "cgpath_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct pen {
    CGMutablePathRef out;
    const CGAffineTransform *transform;
    const CGFloat *lengths;
    size_t count;
    double phase, period, radius, limit;
    CGLineCap cap;
    CGLineJoin join;
};

struct polyline {
    CGPoint *points;
    size_t count, capacity;
    bool has_segment;
};

static CGPoint offset(CGPoint p, CGPoint v, double scale)
{
    return CGPointMake(p.x + scale*v.x, p.y + scale*v.y);
}

static CGPoint difference(CGPoint a, CGPoint b)
{
    return CGPointMake(a.x-b.x, a.y-b.y);
}

static bool same(CGPoint a, CGPoint b)
{
    return a.x == b.x && a.y == b.y;
}

static bool push(struct polyline *line, CGPoint p)
{
    if (line->count && same(line->points[line->count-1], p))
        return true;
    if (line->count == line->capacity) {
        if (line->capacity > SIZE_MAX/2/sizeof(p))
            return false;
        size_t n = line->capacity ? 2*line->capacity : 16;
        CGPoint *points = realloc(line->points, n*sizeof(p));
        if (!points)
            return false;
        line->points = points;
        line->capacity = n;
    }
    line->points[line->count++] = p;
    return true;
}

static CGPoint midpoint(CGPoint a, CGPoint b)
{
    return CGPointMake(a.x/2+b.x/2, a.y/2+b.y/2);
}

// Subdivide until the controls are close to their positions on a straight
// cubic. This also splits a collinear curve which doubles back on itself.
static bool flatten(struct polyline *line, CGPoint a, CGPoint b, CGPoint c, CGPoint d, int depth)
{
    CGPoint u = difference(b, offset(a, difference(d, a), 1./3));
    CGPoint v = difference(c, offset(d, difference(a, d), 1./3));
    if (hypot(u.x, u.y) <= 1./64 && hypot(v.x, v.y) <= 1./64)
        return push(line, d);
    if (!depth)
        return false;
    CGPoint ab = midpoint(a, b), bc = midpoint(b, c), cd = midpoint(c, d);
    CGPoint left = midpoint(ab, bc), right = midpoint(bc, cd), mid = midpoint(left, right);
    return flatten(line, a, ab, left, mid, depth-1) && flatten(line, mid, right, cd, d, depth-1);
}

static bool emit(const struct pen *pen, CGPathElementType type, CGPoint point)
{
    return cg_path_emit(pen->out, type, &point, pen->transform);
}

// If a painted dash crosses a closed contour's seam, it needs a join there
// instead of two end caps. Move the initial run to the end of the last one.
static bool join_seam(CGMutablePathRef out, size_t begin)
{
    size_t end = begin+1, count = out->count;
    while (end < count && out->entries[end].type == kCGPathElementAddLineToPoint)
        ++end;
    if (end == count) {
        out->entries[count-1].type = kCGPathElementCloseSubpath;
        return true;
    }
    for (size_t i = begin+1; i < end; ++i) {
        CGPoint p = out->entries[i].points[0];
        if (!cg_path_emit(out, kCGPathElementAddLineToPoint, &p, NULL))
            return false;
    }
    memmove(out->entries+begin, out->entries+end, (out->count-end)*sizeof(*out->entries));
    out->count -= end-begin;
    return true;
}

static bool dash_line(const struct pen *pen, const CGPoint *p, size_t n, bool closed)
{
    size_t begin = pen->out->count, index = 0;
    bool paint = true, drawing = false;
    double phase = pen->phase;
    while (phase > 0 && phase >= pen->lengths[index]) {
        phase -= pen->lengths[index];
        index = (index+1)%pen->count;
        paint = !paint;
    }
    bool starts_on = paint;
    double left = pen->lengths[index]-phase;
    for (size_t i = 1; i < n + closed; ++i) {
        CGPoint a = p[i-1], b = p[i%n], v = difference(b, a);
        double length = hypot(v.x, v.y);
        if (!isfinite(length) || length/pen->period >= (double)(SIZE_MAX/sizeof(struct path_entry)))
            return false;
        double at = 0;
        while (at < length) {
            double step = fmin(left, length-at);
            double next = step == length-at ? length : at+step;
            if (step > 0 && next == at)
                return false;
            if (paint) {
                if (!drawing && !emit(pen, kCGPathElementMoveToPoint, offset(a, v, at/length)))
                    return false;
                if (!emit(pen, kCGPathElementAddLineToPoint, next == length ? b : offset(a, v, next/length)))
                    return false;
            }
            drawing = paint;
            at = next;
            left -= step;
            if (!left) {
                index = (index+1)%pen->count;
                left = pen->lengths[index];
                paint = !paint;
            }
        }
    }
    if (!closed && paint && !left && !drawing) {
        // Include a zero-length mark exactly at the open path's endpoint.
        return emit(pen, kCGPathElementMoveToPoint, p[n-1]) &&
               emit(pen, kCGPathElementAddLineToPoint, p[n-1]);
    }
    return !closed || !starts_on || !drawing || join_seam(pen->out, begin);
}

static CGPoint direction(CGPoint a, CGPoint b)
{
    CGPoint v = difference(b, a);
    double length = hypot(v.x, v.y);
    return CGPointMake(v.x/length, v.y/length);
}

static CGPoint normal(CGPoint d)
{
    return CGPointMake(d.y, -d.x);
}

// The counterclockwise turn from u to v is at most a quarter circle.
static bool round_corner(const struct pen *pen, CGPoint p, CGPoint u, CGPoint v)
{
    double dot = u.x*v.x + u.y*v.y;
    double cross = u.x*v.y - u.y*v.x;
    double k = (4./3)*tan(atan2(cross, dot)/4);
    CGPoint end = offset(p, v, pen->radius);
    CGPoint curve[] = {offset(p, offset(u, normal(u), -k), pen->radius),
                       offset(p, offset(v, normal(v), k), pen->radius), end};
    return cg_path_emit(pen->out, kCGPathElementAddCurveToPoint, curve, pen->transform);
}

static bool cap(const struct pen *pen, CGPoint p, CGPoint d)
{
    CGPoint u = normal(d), v = {-u.x, -u.y};
    if (pen->cap == kCGLineCapRound)
        return round_corner(pen, p, u, d) && round_corner(pen, p, d, v);
    if (pen->cap == kCGLineCapSquare)
        p = offset(p, d, pen->radius);
    return emit(pen, kCGPathElementAddLineToPoint, offset(p, v, pen->radius));
}

static bool join(const struct pen *pen, CGPoint p, CGPoint incoming, CGPoint outgoing)
{
    CGPoint u = normal(incoming), v = normal(outgoing);
    double cross = u.x*v.y - u.y*v.x;
    double dot = u.x*v.x + u.y*v.y;
    CGPoint a = offset(p, u, pen->radius), b = offset(p, v, pen->radius);
    // Walk the right edge. At a left turn the outer edge takes the
    // requested style. A concave join folds back through the vertex so
    // even short segments and very acute turns retain the correct winding.
    if (cross >= 0 && pen->join == kCGLineJoinMiter && 1+dot > 0 &&
        sqrt(2/(1+dot)) <= pen->limit) {
        CGPoint miter = offset(p, (CGPoint){u.x+v.x, u.y+v.y}, pen->radius/(1+dot));
        return emit(pen, kCGPathElementAddLineToPoint, miter);
    }
    if (!emit(pen, kCGPathElementAddLineToPoint, a))
        return false;
    if (cross < 0) {
        if (!emit(pen, kCGPathElementAddLineToPoint, p))
            return false;
    } else if (pen->join == kCGLineJoinRound) {
        if (dot >= 0)
            return round_corner(pen, p, u, v);
        CGPoint mid = cross == 0 ? incoming : direction(CGPointZero, (CGPoint){u.x+v.x, u.y+v.y});
        return round_corner(pen, p, u, mid) && round_corner(pen, p, mid, v);
    }
    return emit(pen, kCGPathElementAddLineToPoint, b);
}

static bool stroke_line(const struct pen *pen, const CGPoint *p, size_t n, bool closed)
{
    // Open paths form one closed outline. A closed path has two contours
    // with opposite winding, leaving the center unpainted.
    for (int reverse = 0; reverse < 2; ++reverse) {
        size_t i = reverse ? n-1 : 0;
        CGPoint d = direction(p[i], p[reverse ? n-2 : 1]);
        if (closed || !reverse) {
            CGPoint start = p[i];
            if (!closed && pen->cap == kCGLineCapSquare)
                start = offset(start, d, -pen->radius);
            if (!emit(pen, kCGPathElementMoveToPoint, offset(start, normal(d), pen->radius)))
                return false;
        }
        for (size_t j = 1; j < n + closed; ++j) {
            i = reverse ? (i+n-1)%n : (i+1)%n;
            if (!closed && j == n-1) {
                CGPoint end = p[i];
                if (pen->cap == kCGLineCapSquare)
                    end = offset(end, d, pen->radius);
                if (!emit(pen, kCGPathElementAddLineToPoint, offset(end, normal(d), pen->radius)) ||
                    !cap(pen, p[i], d))
                    return false;
            } else {
                CGPoint next = direction(p[i], p[reverse ? (i+n-1)%n : (i+1)%n]);
                if (!join(pen, p[i], d, next))
                    return false;
                d = next;
            }
        }
        if ((closed || reverse) && !emit(pen, kCGPathElementCloseSubpath, CGPointZero))
            return false;
    }
    return true;
}

static bool finish_line(const struct pen *pen, struct polyline *line, bool closed)
{
    size_t n = line->count;
    CGPoint *p = line->points;
    if (closed && n > 1 && same(p[0], p[n-1]))
        --n;
    // A painted zero-length dash can carry a cap. A move alone has no ink.
    if (n == 1 && line->has_segment && !pen->count && pen->cap != kCGLineCapButt) {
        double r = pen->radius;
        if (pen->cap == kCGLineCapRound) {
            return emit(pen, kCGPathElementMoveToPoint, offset(*p, (CGPoint){0,-1}, r)) &&
                   cap(pen, *p, (CGPoint){1,0}) && cap(pen, *p, (CGPoint){-1,0}) &&
                   emit(pen, kCGPathElementCloseSubpath, CGPointZero);
        }
        // A coincident point pair has no tangent. Align its square to the axes.
        return emit(pen, kCGPathElementMoveToPoint, offset(*p, (CGPoint){-1,-1}, r)) &&
               emit(pen, kCGPathElementAddLineToPoint, offset(*p, (CGPoint){1,-1}, r)) &&
               emit(pen, kCGPathElementAddLineToPoint, offset(*p, (CGPoint){1,1}, r)) &&
               emit(pen, kCGPathElementAddLineToPoint, offset(*p, (CGPoint){-1,1}, r)) &&
               emit(pen, kCGPathElementCloseSubpath, CGPointZero);
    }
    if (n < 2)
        return true;
    return pen->count ? dash_line(pen, p, n, closed) : stroke_line(pen, p, n, closed);
}

static bool convert(const struct pen *pen, CGPathRef path, struct polyline *line)
{
    for (size_t i = 0; i < path->count; ++i) {
        const struct path_entry *e = &path->entries[i];
        const CGPoint *p = e->points;
        if (e->type == kCGPathElementMoveToPoint) {
            if (!finish_line(pen, line, false))
                return false;
            line->count = 0;
            line->has_segment = false;
            if (!push(line, p[0]))
                return false;
        } else if (!line->count) {
            return false;
        } else if (e->type == kCGPathElementCloseSubpath) {
            if (!finish_line(pen, line, true))
                return false;
            line->count = 1; // Closing returns to the first point.
            line->has_segment = false;
        } else if (e->type == kCGPathElementAddLineToPoint) {
            line->has_segment = true;
            if (!push(line, p[0]))
                return false;
        } else {
            line->has_segment = true;
            CGPoint a = line->points[line->count-1], b = p[0], c = p[1], d;
            if (e->type == kCGPathElementAddQuadCurveToPoint) {
                d = p[1];
                b = offset(a, difference(p[0], a), 2./3);
                c = offset(d, difference(p[0], d), 2./3);
            } else {
                d = p[2];
            }
            if (!flatten(line, a, b, c, d, 18))
                return false;
        }
    }
    return finish_line(pen, line, false);
}

static CGPathRef pen_copy(CGPathRef path, struct pen pen)
{
    if (!cf_lookup(path, CG_PATH, false) || (pen.transform && !cg_transform_finite(*pen.transform)))
        return NULL;
    pen.out = CGPathCreateMutable();
    if (!pen.out)
        return NULL;
    struct polyline line = {0};
    bool ok = convert(&pen, path, &line);
    free(line.points);
    if (!ok) {
        CGPathRelease(pen.out);
        return NULL;
    }
    pen.out->mutable_path = false;
    return pen.out;
}

CGPathRef CGPathCreateCopyByDashingPath(CGPathRef path, const CGAffineTransform *transform,
                                        CGFloat phase, const CGFloat *lengths, size_t count)
{
    if (!isfinite(phase) || count > (UINTPTR_MAX-(uintptr_t)lengths)/sizeof(*lengths))
        return NULL;
    if (!count)
        return CGPathCreateCopyByTransformingPath(path, transform);
    if (!lengths)
        return NULL;
    double period = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!isfinite(lengths[i]) || lengths[i] < 0)
            return NULL;
        period += lengths[i];
    }
    if (count%2)
        period *= 2;
    if (!isfinite(period) || !period)
        return NULL;
    phase = fmod(phase, period);
    if (phase < 0)
        phase += period;
    return pen_copy(path, (struct pen){.transform = transform, .lengths = lengths, .count = count,
                                      .phase = phase, .period = period});
}

CGPathRef CGPathCreateCopyByStrokingPath(CGPathRef path, const CGAffineTransform *transform,
                                         CGFloat width, CGLineCap cap, CGLineJoin join, CGFloat limit)
{
    if (!isfinite(width) || width <= 0 || cap < kCGLineCapButt || cap > kCGLineCapSquare ||
        join < kCGLineJoinMiter || join > kCGLineJoinBevel || !isfinite(limit) || limit <= 0)
        return NULL;
    return pen_copy(path, (struct pen){.transform = transform, .radius = width/2,
                                      .cap = cap, .join = join, .limit = limit});
}
