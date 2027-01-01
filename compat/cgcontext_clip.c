// Keep the geometry in Quartz coordinates, independent of the backend page flip.
#include "cgcontext_internal.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct quad { CGPoint p[4]; };

struct cg_clip {
    cairo_path_t *path; // A snapshot of the current path, or a rectangle union.
    cairo_path_t *flat; // Approximate curved boundaries only for bounds queries.
    struct quad *rects;
    size_t count;
    cairo_antialias_t antialias;
    bool even_odd;
};

static void release_clip(struct cg_clip *clip)
{
    if (clip->path)
        cairo_path_destroy(clip->path);
    if (clip->flat)
        cairo_path_destroy(clip->flat);
    free(clip->rects);
}

void cg_dispose_clips(CGContextRef c)
{
    while (c->state.clip_count)
        release_clip(&c->clips[--c->state.clip_count]);
    free(c->clips);
}

// Clips only intersect. Each saved state needs just a prefix length, and
// each applied clip has one matching Cairo save, even across page changes.
void cg_restore_clips(CGContextRef c, size_t count)
{
    while (c->state.clip_count > count) {
        cairo_restore(c->drawing);
        release_clip(&c->clips[--c->state.clip_count]);
    }
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

struct bounds;
static bool scan_clips(CGContextRef c, size_t count, struct bounds *out);
static bool single_box(const struct cg_clip *clip);

static bool merge_regions(CGContextRef c, size_t count)
{
    // Cairo 1.18.6 can extend a column across a gap when intersecting
    // two multi-rectangle clips (test_nested_regions). For rectilinear
    // clips with compatible sampling, submit their intersection in one go.
    if (count < 2 || single_box(&c->clips[count-1]))
        return false;
    for (size_t i = 0; i+1 < count; ++i) {
        if (!single_box(&c->clips[i]))
            return scan_clips(c, count, NULL);
    }
    return false;
}

static void apply_clip(CGContextRef c, size_t count)
{
    const struct cg_clip *clip = &c->clips[count-1];
    cairo_t *cr = c->drawing;
    cairo_save(cr);
    cairo_new_path(cr);
    bool merged = merge_regions(c, count);
    if (!merged) {
        if (clip->path)
            cairo_append_path(cr, clip->path);
        else
            for (size_t i = 0; i < clip->count; ++i)
                cg_append_quad(cr, clip->rects[i].p);
    }
    cairo_set_antialias(cr, clip->antialias);
    if (!merged && clip->even_odd)
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_clip(cr);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

void cg_set_page_size(CGContextRef c, CGSize size)
{
    // The pending path is detached by BeginPage. Cairo freezes clips in
    // device space, so rebuild them with the new page's Y origin.
    for (size_t i = 0; i < c->state.clip_count; ++i)
        cairo_restore(c->drawing);
    c->size = size;
    cairo_matrix_t matrix = {1, 0, 0, -1, 0, size.height};
    cairo_set_matrix(c->drawing, &matrix);
    for (size_t i = 0; i < c->state.clip_count; ++i)
        apply_clip(c, i+1);
}

static void intersect_clip(CGContextRef c, struct cg_clip clip)
{
    if (c->state.clip_count == c->clip_capacity) {
        if (c->clip_capacity > SIZE_MAX / 2 / sizeof(clip))
            goto fail;
        size_t capacity = c->clip_capacity ? 2*c->clip_capacity : 4;
        struct cg_clip *clips = realloc(c->clips, capacity * sizeof(clip));
        if (!clips)
            goto fail;
        c->clips = clips;
        c->clip_capacity = capacity;
    }
    cg_set_antialias(c);
    clip.antialias = cairo_get_antialias(c->drawing);
    c->clips[c->state.clip_count++] = clip;
    apply_clip(c, c->state.clip_count);
    return;
fail:
    release_clip(&clip);
    c->failed = true;
}

static void clip_path(CGContextRef c, bool even_odd)
{
    // Quartz leaves the existing clip alone when there is no current path.
    if (CGContextIsPathEmpty(c))
        return;
    cairo_path_t *path = cairo_copy_path(c->drawing);
    if (path->status != CAIRO_STATUS_SUCCESS) {
        cairo_path_destroy(path);
        c->failed = true;
        return;
    }
    cairo_path_t *flat = NULL;
    for (int i = 0; i < path->num_data; i += path->data[i].header.length) {
        if (path->data[i].header.type == CAIRO_PATH_CURVE_TO) {
            flat = cairo_copy_path_flat(c->drawing);
            if (flat->status != CAIRO_STATUS_SUCCESS) {
                cairo_path_destroy(flat);
                cairo_path_destroy(path);
                c->failed = true;
                return;
            }
            break;
        }
    }
    intersect_clip(c, (struct cg_clip){.path = path, .flat = flat, .even_odd = even_odd});
}

void CGContextClip(CGContextRef c)
{
    clip_path(c, false);
}

void CGContextEOClip(CGContextRef c)
{
    clip_path(c, true);
}

void CGContextClipToRects(CGContextRef c, const CGRect *rects, size_t count)
{
    // Reserve room for Cairo's move, lines, close and trailing move.
    if (!cg_active(c) || (count && !rects) || count > (INT_MAX - 2) / 9 ||
        count > (UINTPTR_MAX - (uintptr_t)rects) / sizeof(*rects))
        return;
    struct quad *quads = count ? malloc(count * sizeof(*quads)) : NULL;
    if (count && !quads) {
        c->failed = true;
        return;
    }
    size_t used = 0;
    bool unbounded = false;
    bool singular = cg_determinant(c->state.ctm) == 0;
    for (size_t i = 0; i < count; ++i) {
        CGRect r = rects[i];
        if (CGRectIsNull(r))
            continue;
        if (CGRectIsInfinite(r)) {
            unbounded = !singular;
            continue;
        }
        CGPoint *p = quads[used].p;
        cg_transform_corners(r, c->state.ctm, p);
        for (int j = 0; j < 4; ++j) {
            if (!isfinite(p[j].x) || !isfinite(p[j].y)) {
                free(quads);
                return;
            }
        }
        if (CGRectIsEmpty(r) || singular)
            continue;
        // Wind every rectangle the same way, even with negative dimensions.
        // The nonzero rule then covers overlaps exactly once.
        if ((r.size.width < 0) != (r.size.height < 0)) {
            CGPoint tmp = p[1];
            p[1] = p[3];
            p[3] = tmp;
        }
        ++used;
    }
    if (unbounded) {
        // The union covers every page. Only the pending path is consumed.
        free(quads);
        cairo_new_path(c->drawing);
        return;
    }
    intersect_clip(c, (struct cg_clip){.rects = quads, .count = used});
}

void CGContextClipToRect(CGContextRef c, CGRect rect)
{
    CGContextClipToRects(c, &rect, 1);
}

// cairo_clip_extents can round to pixels and enclose holes. Transforming
// its four corners back through a shear would overestimate even one quad.
// Instead, bound the actual intersection of the filled polygons.
struct bounds {
    long double left, bottom, right, top;
};

static void include_point(struct bounds *b, CGAffineTransform t, long double x, long double y)
{
    long double det = cg_determinant(t);
    x -= t.tx;
    y -= t.ty;
    long double u = (x*t.d - y*t.c) / det, v = (y*t.a - x*t.b) / det;
    b->left = fminl(b->left, u);
    b->right = fmaxl(b->right, u);
    b->bottom = fminl(b->bottom, v);
    b->top = fmaxl(b->top, v);
}

static bool single_box(const struct cg_clip *clip)
{
    if (clip->count != 1)
        return false;
    const CGPoint *p = clip->rects[0].p;
    return (p[0].x == p[1].x && p[1].y == p[2].y) ||
           (p[0].y == p[1].y && p[1].x == p[2].x);
}

struct edge {
    CGPoint low, high;
    size_t shape;
    int direction;
    long double x, start, end;
};

static void add_edge(struct edge *edges, size_t *n, size_t shape, CGPoint a, CGPoint b)
{
    if (a.y < b.y)
        edges[(*n)++] = (struct edge){.low = a, .high = b, .shape = shape, .direction = 1};
    else if (a.y > b.y)
        edges[(*n)++] = (struct edge){.low = b, .high = a, .shape = shape, .direction = -1};
}

static void add_path_edges(struct edge *edges, size_t *n, size_t shape, const cairo_path_t *path)
{
    CGPoint start = {0}, last = start;
    // The current path consists of line segments. Implicitly close every
    // open contour, including the last one.
    for (int i = 0; i < path->num_data; i += path->data[i].header.length) {
        const cairo_path_data_t *d = &path->data[i];
        if (d->header.type == CAIRO_PATH_MOVE_TO) {
            add_edge(edges, n, shape, last, start);
            start = last = (CGPoint){d[1].point.x, d[1].point.y};
        } else {
            CGPoint next = d->header.type == CAIRO_PATH_CLOSE_PATH ?
                start : (CGPoint){d[1].point.x, d[1].point.y};
            add_edge(edges, n, shape, last, next);
            last = next;
        }
    }
    add_edge(edges, n, shape, last, start);
}

static long double edge_x(const struct edge *e, long double y)
{
    if (e->low.x == e->high.x || y == e->high.y)
        return e->high.x;
    long double t = (y - e->low.y) / ((long double)e->high.y - e->low.y);
    return e->low.x + t*((long double)e->high.x - e->low.x);
}

static int compare_x(const void *a, const void *b)
{
    const struct edge *l = a, *r = b;
    return (l->x > r->x) - (l->x < r->x);
}

// Evaluate crossings in fractions of a vertex band. Reconstructing X
// from an absolute Y can lose several pixels on almost horizontal edges.
static long double interpolate(long double a, long double b, long double u)
{
    return a + (b - a)*u;
}

static long double next_crossing(const struct edge *edges, size_t active, long double from)
{
    long double to = 1;
    for (size_t i = 0; i < active; ++i) {
        for (size_t j = 0; j < i; ++j) {
            long double dx0 = edges[i].start - edges[j].start;
            long double dx1 = edges[i].end - edges[j].end;
            if (dx0 * dx1 >= 0)
                continue;
            long double u = dx0 / (dx0 - dx1);
            if (u > from && u < to)
                to = u;
        }
    }
    return to;
}

// Split at vertices and at crossings. In each open band the left-to-right
// edge order is constant. The intervals inside every clip are trapezoids,
// whose extreme points in any user space must be among their four corners.
static void scan_band(CGContextRef c, struct edge *edges, size_t active, size_t shapes,
                      int *winding, struct bounds *out, long double y, long double top,
                      long double from, long double to)
{
    for (size_t i = 0; i < active; ++i)
        edges[i].x = interpolate(edges[i].start, edges[i].end, (from+to)/2);
    qsort(edges, active, sizeof(*edges), compare_x);
    size_t inside = 0;
    memset(winding, 0, shapes * sizeof(*winding));
    for (size_t i = 0; i+1 < active; ++i) {
        const struct edge *e = edges+i;
        size_t k = e->shape;
        bool parity = k && c->clips[k-1].even_odd;
        int before = winding[k];
        winding[k] = parity ? !before : before + e->direction;
        if (!before && winding[k])
            ++inside;
        if (before && !winding[k])
            --inside;
        if (inside != shapes || e->x >= e[1].x)
            continue;
        if (!out) {
            cairo_rectangle(c->drawing, e->x, y, e[1].x-e->x, top-y);
            continue;
        }
        for (int j = 0; j < 2; ++j) {
            include_point(out, c->state.ctm, interpolate(e[j].start, e[j].end, from),
                          interpolate(y, top, from));
            include_point(out, c->state.ctm, interpolate(e[j].start, e[j].end, to),
                          interpolate(y, top, to));
        }
    }
}

static void sweep(CGContextRef c, struct edge *edges, size_t n, size_t shapes,
                  int *winding, struct bounds *out)
{
    long double y = 0;
    while (y < c->size.height) {
        long double top = c->size.height;
        size_t active = 0;
        bool sloped = false;
        for (size_t i = 0; i < n; ++i) {
            struct edge e = edges[i];
            if (e.low.y > y) {
                top = fminl(top, e.low.y);
            } else if (e.high.y > y) {
                top = fminl(top, e.high.y);
                sloped |= e.low.x != e.high.x;
                edges[i] = edges[active];
                edges[active++] = e;
            }
        }
        for (size_t i = 0; i < active; ++i) {
            edges[i].start = edge_x(edges+i, y);
            edges[i].end = edge_x(edges+i, top);
        }
        long double from = 0;
        while (from < 1) {
            long double to = sloped ? next_crossing(edges, active, from) : 1;
            scan_band(c, edges, active, shapes, winding, out, y, top, from, to);
            from = to;
        }
        y = top;
    }
}

// A bounds query handles any line segments. With no output box, emit
// a single compound Cairo path only if all edges are axis-aligned.
static bool scan_clips(CGContextRef c, size_t count, struct bounds *out)
{
    size_t capacity = 2;
    for (size_t i = 0; i < count; ++i) {
        const struct cg_clip *clip = &c->clips[i];
        if (!out && clip->flat)
            return false; // Always submit original curves to the drawing backend.
        const cairo_path_t *path = clip->flat ? clip->flat : clip->path;
        size_t extra = path ? (size_t)path->num_data : 4*clip->count;
        if (extra > SIZE_MAX/sizeof(struct edge) - capacity) {
            if (!out)
                c->failed = true;
            return false;
        }
        capacity += extra;
    }
    struct edge *edges = malloc(capacity * sizeof(*edges));
    int *winding = malloc((count+1) * sizeof(*winding));
    if (!edges || !winding) {
        free(edges);
        free(winding);
        if (!out)
            c->failed = true;
        return false;
    }
    size_t n = 0;
    double w = c->size.width, h = c->size.height;
    add_edge(edges, &n, 0, (CGPoint){0,0}, (CGPoint){0,h});
    add_edge(edges, &n, 0, (CGPoint){w,h}, (CGPoint){w,0});
    for (size_t i = 0; i < count; ++i) {
        const struct cg_clip *clip = &c->clips[i];
        if (clip->path)
            add_path_edges(edges, &n, i+1, clip->flat ? clip->flat : clip->path);
        for (size_t j = 0; j < clip->count; ++j) {
            const CGPoint *p = clip->rects[j].p;
            for (int k = 0; k < 4; ++k)
                add_edge(edges, &n, i+1, p[k], p[(k+1)%4]);
        }
    }
    bool supported = true;
    if (!out) {
        bool mixed = false;
        for (size_t i = 1; i < count; ++i)
            mixed |= c->clips[i].antialias != c->clips[0].antialias;
        for (size_t i = 0; i < n; ++i) {
            CGPoint a = edges[i].low, b = edges[i].high;
            // At integer boundaries the two antialias settings agree.
            // Keep fractional clips with distinct sampling separate.
            if (a.x != b.x || (mixed && (a.x != floor(a.x) || a.y != floor(a.y) || b.y != floor(b.y)))) {
                supported = false;
                break;
            }
        }
        if (supported)
            cairo_reset_clip(c->drawing);
    }
    if (supported)
        sweep(c, edges, n, count+1, winding, out);
    free(edges);
    free(winding);
    return supported;
}

CGRect CGContextGetClipBoundingBox(CGContextRef c)
{
    if (!cg_active(c))
        return CGRectZero;
    if (!cg_determinant(c->state.ctm))
        return CGRectNull;
    struct bounds out = {INFINITY, INFINITY, -INFINITY, -INFINITY};
    double x0 = 0, y0 = 0, x1 = c->size.width, y1 = c->size.height;
    size_t i = 0;
    // A stack of ordinary rectangular clips needs no workspace.
    for (; i < c->state.clip_count && single_box(&c->clips[i]); ++i) {
        const CGPoint *p = c->clips[i].rects[0].p;
        x0 = fmax(x0, fmin(p[0].x, p[2].x));
        x1 = fmin(x1, fmax(p[0].x, p[2].x));
        y0 = fmax(y0, fmin(p[0].y, p[2].y));
        y1 = fmin(y1, fmax(p[0].y, p[2].y));
    }
    if (x0 >= x1 || y0 >= y1)
        return CGRectNull;
    if (i == c->state.clip_count) {
        include_point(&out, c->state.ctm, x0, y0);
        include_point(&out, c->state.ctm, x1, y0);
        include_point(&out, c->state.ctm, x1, y1);
        include_point(&out, c->state.ctm, x0, y1);
    } else if (!scan_clips(c, c->state.clip_count, &out) || out.left >= out.right || out.bottom >= out.top) {
        return CGRectNull;
    }
    CGRect r = CGRectMake(out.left, out.bottom, out.right-out.left, out.top-out.bottom);
    return isfinite(r.origin.x) && isfinite(r.origin.y) &&
           isfinite(r.size.width) && isfinite(r.size.height) ? r : CGRectNull;
}
