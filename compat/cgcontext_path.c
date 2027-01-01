// Quartz current paths and pens for standalone bitmap and PDF contexts.
#include "cgcontext_internal.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

void CGContextSetLineWidth(CGContextRef c, CGFloat width)
{
    if (cg_active(c) && isfinite(width) && width > 0)
        c->state.width = width;
}

void CGContextSetLineCap(CGContextRef c, CGLineCap cap)
{
    if (cg_active(c) && cap >= kCGLineCapButt && cap <= kCGLineCapSquare)
        c->state.cap = cap;
}

void CGContextSetLineJoin(CGContextRef c, CGLineJoin join)
{
    if (cg_active(c) && join >= kCGLineJoinMiter && join <= kCGLineJoinBevel)
        c->state.join = join;
}

void CGContextSetMiterLimit(CGContextRef c, CGFloat limit)
{
    if (cg_active(c) && isfinite(limit) && limit > 0)
        c->state.miter_limit = limit;
}

void CGContextSetLineDash(CGContextRef c, CGFloat phase, const CGFloat *lengths, size_t count)
{
    if (!cg_active(c) || !isfinite(phase) || count > INT_MAX ||
        count > (UINTPTR_MAX - (uintptr_t)lengths) / sizeof(*lengths))
        return;
    struct line_dash *dash = NULL;
    if (count) {
        if (!lengths)
            return;
        double period = 0;
        for (size_t i = 0; i < count; ++i) {
            if (!isfinite(lengths[i]) || lengths[i] < 0)
                return;
            period += lengths[i];
        }
        if (count % 2)
            period *= 2;
        // An invalid dash would permanently poison the Cairo context.
        if (!isfinite(period) || period == 0)
            return;
        dash = malloc(sizeof(*dash) + count * sizeof(*lengths));
        if (!dash) {
            c->failed = true;
            return;
        }
        dash->refs = 1;
        dash->phase = fmod(phase, period);
        dash->count = (int)count;
        memcpy(dash->lengths, lengths, count * sizeof(*lengths));
    }
    cg_release_dash(c->state.dash);
    c->state.dash = dash;
}

void CGContextBeginPath(CGContextRef c)
{
    if (cg_active(c))
        cairo_new_path(c->drawing);
}

bool CGContextIsPathEmpty(CGContextRef c)
{
    return !cg_active(c) || !cairo_has_current_point(c->drawing);
}

// Cairo keeps the path outside the graphics-state stack. Build under the
// page flip only, applying the user CTM as each point enters the path.
static bool valid_point(CGPoint p)
{
    return isfinite(p.x) && isfinite(p.y);
}

static void append_point(CGContextRef c, CGPoint point, bool move)
{
    CGPoint p = CGPointApplyAffineTransform(point, c->state.ctm);
    if (!valid_point(p))
        return;
    if (move)
        cairo_move_to(c->drawing, p.x, p.y);
    else
        cairo_line_to(c->drawing, p.x, p.y);
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

void CGContextMoveToPoint(CGContextRef c, CGFloat x, CGFloat y)
{
    if (cg_active(c))
        append_point(c, (CGPoint){x, y}, true);
}

void CGContextAddLineToPoint(CGContextRef c, CGFloat x, CGFloat y)
{
    if (!CGContextIsPathEmpty(c))
        append_point(c, (CGPoint){x, y}, false);
}

static bool valid_points(CGContextRef c, const CGPoint *points, size_t count)
{
    if (!cg_active(c) || !points || !count || count > (UINTPTR_MAX - (uintptr_t)points) / sizeof(*points))
        return false;
    // Reject a malformed batch before joining its tail to another subpath.
    for (size_t i = 0; i < count; ++i)
        if (!valid_point(CGPointApplyAffineTransform(points[i], c->state.ctm)))
            return false;
    return true;
}

void CGContextAddLines(CGContextRef c, const CGPoint *points, size_t count)
{
    if (valid_points(c, points, count))
        for (size_t i = 0; i < count; ++i)
            append_point(c, points[i], i == 0);
}

void CGContextClosePath(CGContextRef c)
{
    if (!CGContextIsPathEmpty(c)) {
        cairo_close_path(c->drawing);
        if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS)
            c->failed = true;
    }
}

void cg_append_quad(cairo_t *cr, const CGPoint corners[4])
{
    cairo_move_to(cr, corners[0].x, corners[0].y);
    for (int i = 1; i < 4; ++i)
        cairo_line_to(cr, corners[i].x, corners[i].y);
    cairo_close_path(cr);
}

void CGContextAddRect(CGContextRef c, CGRect rect)
{
    if (!cg_active(c))
        return;
    CGPoint corners[4];
    cg_transform_corners(rect, c->state.ctm, corners);
    for (int i = 0; i < 4; ++i)
        if (!valid_point(corners[i]))
            return;
    cg_append_quad(c->drawing, corners);
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

// The ink can extend past every vertex. Bound the transformed pen and its
// longest possible join in each device axis, allowing for raster rounding.
// This works for zero-area centerlines, rotation, shear and reflections.
static bool path_area(CGContextRef c, double width, cairo_rectangle_int_t *area)
{
    double x0, y0, x1, y1;
    cairo_path_extents(c->drawing, &x0, &y0, &x1, &y1);
    if (width > 0) {
        const struct graphics_state *s = &c->state;
        double factor = s->cap == kCGLineCapSquare ? sqrt(2) : 1;
        if (s->join == kCGLineJoinMiter)
            factor = fmax(factor, s->miter_limit);
        double radius = width * 0.5 * factor;
        double dx = 1 + radius * hypot(s->ctm.a, s->ctm.c);
        double dy = 1 + radius * hypot(s->ctm.b, s->ctm.d);
        x0 -= dx;
        x1 += dx;
        y0 -= dy;
        y1 += dy;
    }
    return cg_bitmap_area(&c->bitmap, x0, y0, x1, y1, area);
}

static bool stroke_matrix(CGAffineTransform t, cairo_matrix_t *matrix)
{
    // Only the linear part transforms the pen. The origin has already
    // been applied to the points. Never install a singular Cairo matrix.
    *matrix = (cairo_matrix_t){t.a, t.b, t.c, t.d, 0, 0};
    cairo_matrix_t inverse = *matrix;
    // Cairo can invert a diagonal matrix by component even when the
    // double-precision determinant used by cairo_transform underflows.
    double det = t.a * t.d - t.b * t.c;
    return isfinite(det) && det != 0 && cg_determinant(t) != 0 &&
           cairo_matrix_invert(&inverse) == CAIRO_STATUS_SUCCESS &&
           isfinite(inverse.xx) && isfinite(inverse.xy) && isfinite(inverse.yx) && isfinite(inverse.yy);
}

static void draw_path(CGContextRef c, CGPathDrawingMode mode, CGFloat width)
{
    const struct graphics_state *s = &c->state;
    cairo_t *cr = c->drawing;
    bool fill = mode != kCGPathStroke && s->fill.alpha * s->alpha > 0;
    cairo_matrix_t matrix;
    bool stroke = mode >= kCGPathStroke && s->stroke.alpha * s->alpha > 0 &&
                  stroke_matrix(s->ctm, &matrix);
    cairo_rectangle_int_t area;
    if ((!fill && !stroke) || (c->bitmap.data && !path_area(c, stroke ? width : 0, &area))) {
        cairo_new_path(cr);
        return;
    }
    if (c->bitmap.data)
        cg_bitmap_transfer(c, &area, true);
    cairo_save(cr);
    cg_set_antialias(c);
    if (fill) {
        if (mode == kCGPathEOFill || mode == kCGPathEOFillStroke)
            cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_set_source_rgba(cr, s->fill.red, s->fill.green, s->fill.blue, s->fill.alpha * s->alpha);
        if (stroke)
            cairo_fill_preserve(cr);
        else
            cairo_fill(cr);
    }
    if (stroke) {
        static const cairo_line_cap_t caps[] = {CAIRO_LINE_CAP_BUTT, CAIRO_LINE_CAP_ROUND, CAIRO_LINE_CAP_SQUARE};
        static const cairo_line_join_t joins[] = {CAIRO_LINE_JOIN_MITER, CAIRO_LINE_JOIN_ROUND, CAIRO_LINE_JOIN_BEVEL};
        cairo_transform(cr, &matrix);
        cairo_set_line_width(cr, width);
        cairo_set_line_cap(cr, caps[s->cap]);
        cairo_set_line_join(cr, joins[s->join]);
        cairo_set_miter_limit(cr, s->miter_limit);
        if (s->dash)
            cairo_set_dash(cr, s->dash->lengths, s->dash->count, s->dash->phase);
        cairo_set_source_rgba(cr, s->stroke.red, s->stroke.green, s->stroke.blue, s->stroke.alpha * s->alpha);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
    cg_finish_draw(c, &area);
}

void CGContextDrawPath(CGContextRef c, CGPathDrawingMode mode)
{
    if (mode >= kCGPathFill && mode <= kCGPathEOFillStroke && cg_drawable(c) &&
        cairo_has_current_point(c->drawing))
        draw_path(c, mode, c->state.width);
}

void CGContextFillPath(CGContextRef c)
{
    CGContextDrawPath(c, kCGPathFill);
}

void CGContextEOFillPath(CGContextRef c)
{
    CGContextDrawPath(c, kCGPathEOFill);
}

void CGContextStrokePath(CGContextRef c)
{
    CGContextDrawPath(c, kCGPathStroke);
}

static void draw_ellipse(CGContextRef c, CGRect rect, CGPathDrawingMode mode)
{
    if (cg_drawable(c)) {
        CGContextBeginPath(c);
        CGContextAddEllipseInRect(c, rect);
        CGContextDrawPath(c, mode);
    }
}

void CGContextFillEllipseInRect(CGContextRef c, CGRect rect)
{
    draw_ellipse(c, rect, kCGPathFill);
}

void CGContextStrokeEllipseInRect(CGContextRef c, CGRect rect)
{
    draw_ellipse(c, rect, kCGPathStroke);
}

void CGContextStrokeRectWithWidth(CGContextRef c, CGRect rect, CGFloat width)
{
    if (!cg_drawable(c) || !isfinite(width) || width <= 0)
        return;
    cairo_new_path(c->drawing);
    CGContextAddRect(c, rect);
    if (!CGContextIsPathEmpty(c))
        draw_path(c, kCGPathStroke, width);
}

void CGContextStrokeRect(CGContextRef c, CGRect rect)
{
    if (cg_drawable(c))
        CGContextStrokeRectWithWidth(c, rect, c->state.width);
}

void CGContextStrokeLineSegments(CGContextRef c, const CGPoint *points, size_t count)
{
    if (count % 2 || !cg_drawable(c) || !valid_points(c, points, count))
        return;
    cairo_new_path(c->drawing);
    for (size_t i = 0; i < count; ++i)
        append_point(c, points[i], i % 2 == 0);
    CGContextStrokePath(c);
}
