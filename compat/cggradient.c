// Immutable Quartz color stops. Geometry and global alpha belong to each draw.
#include "cgcontext_internal.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>

struct stop {
    CGFloat location, red, green, blue, alpha;
};

struct CGGradient {
    struct cf_object base;
    CGColorSpaceRef space;
    size_t count;
    struct stop stops[];
};

static void finalize_gradient(void *obj)
{
    CGGradientRef gradient = obj;
    CGColorSpaceRelease(gradient->space);
}

CGGradientRef CGGradientCreateWithColorComponents(CGColorSpaceRef space, const CGFloat *components,
                                                  const CGFloat *locations, size_t count)
{
    size_t n = CGColorSpaceGetNumberOfComponents(space);
    // Cairo counts stops with an int. Leave room for implicit endpoints
    // and the extra stops used by one-sided extensions.
    if ((n != 1 && n != 3) || !components || count < 2 || count > INT_MAX - 4 ||
        count > (UINTPTR_MAX - (uintptr_t)components) / sizeof(*components) / (n + 1) ||
        (locations && count > (UINTPTR_MAX - (uintptr_t)locations) / sizeof(*locations)))
        return NULL;

    CGGradientRef g = malloc(sizeof(*g) + (count + 2) * sizeof(struct stop));
    if (!g)
        return NULL;
    // Reserve one slot at either end for a missing endpoint color. This
    // keeps the input order at repeated locations (hard color transitions).
    size_t offset = locations && locations[0] > 0;
    struct stop *stops = g->stops + offset;
    for (size_t i = 0; i < count; ++i) {
        CGFloat t = locations ? locations[i] : (CGFloat)i / (count - 1);
        CGFloat values[4];
        if (!isfinite(t) || t < 0 || t > 1 || (i && t < stops[i - 1].location) ||
            !cg_read_components(space, components + i * (n + 1), values)) {
            free(g);
            return NULL;
        }
        stops[i] = (struct stop){t, values[0], n == 1 ? values[0] : values[1],
                                n == 1 ? values[0] : values[2], values[n]};
    }
    g->space = CGColorSpaceRetain(space);
    if (!g->space) {
        free(g);
        return NULL;
    }
    if (offset) {
        g->stops[0] = stops[0];
        g->stops[0].location = 0;
    }
    if (stops[count - 1].location < 1) {
        stops[count] = stops[count - 1];
        stops[count].location = 1;
        ++count;
    }
    g->count = offset + count;
    cf_publish(&g->base, CG_GRADIENT, finalize_gradient);
    return g;
}

CGGradientRef CGGradientRetain(CGGradientRef g)
{
    return cf_lookup(g, CG_GRADIENT, true);
}

void CGGradientRelease(CGGradientRef g)
{
    cf_release(g, CG_GRADIENT);
}

CFTypeID CGGradientGetTypeID(void)
{
    return CG_GRADIENT;
}

struct endpoint {
    CGPoint center;
    CGFloat radius;
};

static bool valid_endpoint(struct endpoint p)
{
    return isfinite(p.center.x) && isfinite(p.center.y) && isfinite(p.radius) && p.radius >= 0;
}

// Geometry spans the parameter interval [-left, 1+right]. Extra space
// repeats an endpoint color with EXTEND_NONE or masks one end of EXTEND_PAD.
struct gradient_span {
    double left, right;
    bool pad;
};

static void add_stop(cairo_pattern_t *pattern, double offset, const struct stop *s, double alpha)
{
    cairo_pattern_add_color_stop_rgba(pattern, offset, s->red, s->green, s->blue, s->alpha * alpha);
}

// Cairo can extend both ends or neither. For a single extension move just
// that end beyond the visible range and repeat its color up to the new end.
// Keep the original direction: when two moving circles pass through a
// pixel, the last eligible circle supplies its color.
static struct gradient_span gradient_span(struct endpoint a, struct endpoint b,
                                          const cairo_matrix_t *inverse, CGSize size,
                                          CGGradientDrawingOptions options)
{
    bool before = options & kCGGradientDrawsBeforeStartLocation;
    bool after = options & kCGGradientDrawsAfterEndLocation;
    if (before == after)
        return (struct gradient_span){.pad = before};

    struct endpoint p = before ? a : b, other = before ? b : a;
    double dx = p.center.x - other.center.x, dy = p.center.y - other.center.y;
    double speed = hypot(dx, dy), dr = p.radius - other.radius;
    if (dr >= speed) {
        // An expanding, enclosing circle can be tangent to the smaller
        // one. There need not be a finite last visible circle. Pad outwards
        // and make the inward extension transparent instead.
        double mask = fmin(1, other.radius / dr);
        return (struct gradient_span){after ? mask : 0, before ? mask : 0, true};
    }
    double distance = 0;
    for (int i = 0; i < 4; ++i) {
        double x = (i & 1) ? size.width : 0, y = (i & 2) ? size.height : 0;
        cairo_matrix_transform_point(inverse, &x, &y);
        distance = fmax(distance, hypot(x - p.center.x, y - p.center.y));
    }
    // At parameter u beyond p the nearest point is at least
    // u*(speed-dr) - radius away. For an axial gradient both radii are 0.
    double limit = (distance + p.radius) / (speed - dr) + 1;
    // A shrinking circle stops at radius zero. For nearly equal radii the
    // apex can be far beyond the visible area, losing precision in the stops.
    if (dr < 0)
        limit = fmin(limit, p.radius / -dr);
    return (struct gradient_span){before ? limit : 0, after ? limit : 0, false};
}

static struct endpoint extrapolate(struct endpoint p, struct endpoint other, double amount)
{
    if (!amount)
        return p;
    return (struct endpoint){
        {p.center.x + amount * (p.center.x - other.center.x),
         p.center.y + amount * (p.center.y - other.center.y)},
        fmax(0, p.radius + amount * (p.radius - other.radius))
    };
}

static void set_stops(cairo_pattern_t *pattern, CGGradientRef g, double alpha, struct gradient_span span)
{
    double length = span.left + 1 + span.right;
    const struct stop *first = g->stops, *last = &g->stops[g->count - 1];
    // A transparent stop exactly on an outer endpoint gets lost in some
    // PDF readers. Put the step inside a nonempty transparent interval.
    cairo_pattern_set_extend(pattern, span.pad ? CAIRO_EXTEND_PAD : CAIRO_EXTEND_NONE);
    if (span.left) {
        add_stop(pattern, 0, first, span.pad ? 0 : alpha);
        if (span.pad)
            add_stop(pattern, span.left / length, first, 0);
    }
    for (size_t i = 0; i < g->count; ++i)
        add_stop(pattern, (span.left + g->stops[i].location) / length, &g->stops[i], alpha);
    if (span.right) {
        if (span.pad)
            add_stop(pattern, (span.left + 1) / length, last, 0);
        add_stop(pattern, 1, last, span.pad ? 0 : alpha);
    }
}

static void draw_gradient(CGContextRef c, CGGradientRef g, struct endpoint a, struct endpoint b,
                          bool radial, CGGradientDrawingOptions options)
{
    const unsigned before = kCGGradientDrawsBeforeStartLocation, after = kCGGradientDrawsAfterEndLocation;
    if (!cg_drawable(c) || !cf_lookup(g, CG_GRADIENT, false) || !c->state.alpha ||
        (options & ~(before | after)) || !valid_endpoint(a) || !valid_endpoint(b) ||
        (a.center.x == b.center.x && a.center.y == b.center.y && a.radius == b.radius) ||
        (radial && !a.radius && !b.radius))
        return;

    // The drawing context already flips the page. Sample in the gradient's
    // user space so that nonuniform scaling also transforms circles and normals.
    CGAffineTransform t = c->state.ctm;
    cairo_matrix_t inverse = {t.a, t.b, t.c, t.d, t.tx, t.ty};
    if (!cg_determinant(t) || cairo_matrix_invert(&inverse) != CAIRO_STATUS_SUCCESS ||
        !isfinite(inverse.xx) || !isfinite(inverse.xy) || !isfinite(inverse.yx) ||
        !isfinite(inverse.yy) || !isfinite(inverse.x0) || !isfinite(inverse.y0))
        return;

    cairo_t *cr = c->drawing;
    cairo_rectangle_int_t area;
    if (c->bitmap.data) {
        double x0, y0, x1, y1;
        cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
        if (!cg_bitmap_area(&c->bitmap, x0, y0, x1, y1, &area))
            return;
    }

    struct gradient_span span = gradient_span(a, b, &inverse, c->size, options);
    struct endpoint start = extrapolate(a, b, span.left), end = extrapolate(b, a, span.right);
    if (!valid_endpoint(start) || !valid_endpoint(end) || !isfinite(span.left + span.right) ||
        !isfinite(end.center.x - start.center.x) || !isfinite(end.center.y - start.center.y))
        return;
    cairo_pattern_t *pattern = radial ?
        cairo_pattern_create_radial(start.center.x, start.center.y, start.radius,
                                    end.center.x, end.center.y, end.radius) :
        cairo_pattern_create_linear(start.center.x, start.center.y, end.center.x, end.center.y);
    cairo_pattern_set_matrix(pattern, &inverse);
    set_stops(pattern, g, c->state.alpha, span);
    if (cairo_pattern_status(pattern) != CAIRO_STATUS_SUCCESS) {
        if (cairo_pattern_status(pattern) == CAIRO_STATUS_NO_MEMORY)
            c->failed = true;
    } else {
        if (c->bitmap.data)
            cg_bitmap_transfer(c, &area, true);
        cairo_save(cr);
        cairo_set_source(cr, pattern);
        cairo_paint(cr); // Uses the existing clip without consuming the path.
        cairo_restore(cr);
        cg_finish_draw(c, &area);
    }
    cairo_pattern_destroy(pattern);
}

void CGContextDrawLinearGradient(CGContextRef c, CGGradientRef g, CGPoint start, CGPoint end,
                                 CGGradientDrawingOptions options)
{
    draw_gradient(c, g, (struct endpoint){start, 0}, (struct endpoint){end, 0}, false, options);
}

void CGContextDrawRadialGradient(CGContextRef c, CGGradientRef g, CGPoint start, CGFloat r0,
                                 CGPoint end, CGFloat r1, CGGradientDrawingOptions options)
{
    draw_gradient(c, g, (struct endpoint){start, r0}, (struct endpoint){end, r1}, true, options);
}
