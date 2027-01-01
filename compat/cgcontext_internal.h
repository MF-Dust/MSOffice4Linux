// Host-side drawing state. Never included by the Darwin guest.
#pragma once
#include "coregraphics_internal.h"
#include "cf_internal.h"
#include <cairo.h>

struct bitmap_target {
    uint8_t *data;
    size_t width, height, stride;
    CGColorSpaceRef space;
    CGBitmapInfo info;
    struct cg_pixel_layout layout;
    CGBitmapContextReleaseDataCallback release;
    void *release_info;
    bool direct, owns_pixels;
};

struct cg_color {
    CGFloat red, green, blue, alpha;
    CGColorSpaceRef space;
    CGColorRef color; // When present, owns the space on behalf of this paint.
};

// Immutable after creation. References belong only to this context's stack.
struct line_dash {
    size_t refs;
    int count;
    CGFloat phase;
    CGFloat lengths[];
};

struct graphics_state {
    CGAffineTransform ctm;
    struct cg_color fill, stroke;
    CGFloat alpha, width, miter_limit;
    CGInterpolationQuality interpolation;
    CGLineCap cap;
    CGLineJoin join;
    struct line_dash *dash;
    size_t clip_count;
    bool antialias;
    int blend_mode; // 0 = kCGBlendModeNormal; used by cg_extra module
};

struct CGContext {
    struct cf_object base;
    struct bitmap_target bitmap;
    CGDataConsumerRef consumer;
    CFMutableDataRef output;
    cairo_surface_t *surface;
    cairo_t *drawing;
    CGSize default_size, size;
    struct graphics_state state, *saved;
    struct cg_clip *clips;
    size_t clip_capacity;
    size_t depth, capacity;
    bool has_page, in_page, failed, allows_antialias;
};

static inline bool cg_active(CGContextRef c)
{
    return cf_lookup(c, CG_CONTEXT, false) && c->surface && !c->failed;
}

static inline bool cg_drawable(CGContextRef c)
{
    return cg_active(c) && (c->bitmap.data || c->in_page);
}

void cg_release_dash(struct line_dash *);
void cg_dispose_clips(CGContextRef);
void cg_restore_clips(CGContextRef, size_t count);
void cg_set_page_size(CGContextRef, CGSize);
void cg_append_quad(cairo_t *, const CGPoint corners[4]);
void cg_dispose_states(CGContextRef);
void cg_set_antialias(CGContextRef);
void cg_finish_draw(CGContextRef, const cairo_rectangle_int_t *);
bool cg_bitmap_area(const struct bitmap_target *, double x0, double y0, double x1, double y1,
                    cairo_rectangle_int_t *);
void cg_publish_context(CGContextRef, void (*finalize)(void *));
void cg_bitmap_transfer(CGContextRef, const cairo_rectangle_int_t *area, bool to_surface);
cairo_surface_t *cg_image_surface(const struct cg_bitmap *);
