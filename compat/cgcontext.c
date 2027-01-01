// Bitmap and PDF drawing for the standalone runner. Cairo stays on the host side.
#include "cgcontext_internal.h"
#include <cairo-pdf.h>
#include <math.h>
#include <stdlib.h>

void cg_publish_context(CGContextRef context, void (*finalize)(void *))
{
    context->state = (struct graphics_state){
        .ctm = CGAffineTransformIdentity,
        .fill = {.alpha = 1, .space = cg_device_gray},
        .stroke = {.alpha = 1, .space = cg_device_gray},
        .alpha = 1, .width = 1, .miter_limit = 10,
        .interpolation = kCGInterpolationDefault, .antialias = context->bitmap.data != NULL,
    };
    context->allows_antialias = true;
    context->size = context->bitmap.data ?
        (CGSize){context->bitmap.width, context->bitmap.height} : context->default_size;
    cf_publish(&context->base, CG_CONTEXT, finalize);
}

CGContextRef CGContextRetain(CGContextRef context)
{
    return cf_lookup(context, CG_CONTEXT, true);
}

void cg_release_dash(struct line_dash *dash)
{
    if (dash && --dash->refs == 0)
        free(dash);
}

// Each paint owns either the supplied color or its current space directly.
static CFTypeRef paint_owner(const struct cg_color *paint)
{
    return paint->color ? (CFTypeRef)paint->color : paint->space;
}

static void release_state(struct graphics_state *state)
{
    CFRelease(paint_owner(&state->fill));
    CFRelease(paint_owner(&state->stroke));
    cg_release_dash(state->dash);
}

void cg_dispose_states(CGContextRef c)
{
    cg_dispose_clips(c);
    release_state(&c->state);
    while (c->depth)
        release_state(&c->saved[--c->depth]);
    free(c->saved);
}

void CGContextRelease(CGContextRef context)
{
    cf_release(context, CG_CONTEXT);
}

CFTypeID CGContextGetTypeID(void)
{
    return CG_CONTEXT;
}

// Cairo uses zero-origin media boxes. Very small positive dimensions can
// round to zero in the PDF and make the reader substitute a letter page.
static bool valid_box(const CGRect *box)
{
    return box->origin.x == 0 && box->origin.y == 0 &&
           box->size.width >= 1 && box->size.width <= 14400 &&
           box->size.height >= 1 && box->size.height <= 14400;
}

static cairo_status_t append_pdf(void *info, const unsigned char *bytes, unsigned int count)
{
    CGContextRef context = info;
    // Once staging fails the document will never be submitted. Discard the
    // remaining stream so Cairo can finish normally. In Cairo 1.18.6 a write
    // error partway through show_page can leave PDF allocations behind.
    if (!context->failed && !cf_data_append(context->output, bytes, count))
        context->failed = true;
    return CAIRO_STATUS_SUCCESS;
}

static void end_page(CGContextRef context)
{
    if (!context->in_page)
        return;
    cairo_show_page(context->drawing);
    if (cairo_status(context->drawing) != CAIRO_STATUS_SUCCESS)
        context->failed = true;
    context->in_page = false;
}

static void finish_pdf(CGContextRef context)
{
    if (!context->consumer || !context->surface)
        return;
    end_page(context);
    // Cairo emits a blank page on finish even if no page was ever begun.
    // In that case discard all bytes, including the automatically added page.
    if (!context->has_page || cairo_status(context->drawing) != CAIRO_STATUS_SUCCESS)
        context->failed = true;
    cairo_destroy(context->drawing);
    context->drawing = NULL;
    cairo_surface_finish(context->surface);
    if (cairo_surface_status(context->surface) != CAIRO_STATUS_SUCCESS)
        context->failed = true;
    cairo_surface_destroy(context->surface);
    context->surface = NULL; // Mark closed before calling any guest code.
    cg_dispose_states(context);

    // Commit a finished document in one write. A fixed-capacity target can
    // reject it intact, and a short callback write is terminal.
    if (!context->failed) {
        size_t length = CFDataGetLength(context->output);
        const UInt8 *bytes = CFDataGetBytePtr(context->output);
        if (cg_consumer_write(context->consumer, bytes, length) != length)
            context->failed = true;
    }
    CFRelease(context->output);
    context->output = NULL;
}

static void finalize_pdf(void *obj)
{
    CGContextRef context = obj;
    finish_pdf(context);
    CGDataConsumerRelease(context->consumer);
}

CGContextRef CGPDFContextCreate(CGDataConsumerRef consumer, const CGRect *box, CFDictionaryRef options)
{
    if (options || (box && !valid_box(box)) || !CGDataConsumerRetain(consumer))
        return NULL;
    CGContextRef context = malloc(sizeof(*context));
    if (!context) {
        CGDataConsumerRelease(consumer);
        return NULL;
    }
    CGSize size = box ? box->size : (CGSize){612, 792};
    *context = (struct CGContext){
        .consumer = consumer, .default_size = size, .output = CFDataCreateMutable(NULL, 0),
    };
    if (context->output)
        context->surface = cairo_pdf_surface_create_for_stream(append_pdf, context, size.width, size.height);
    // Path construction is allowed even before the first page.
    if (context->surface)
        context->drawing = cairo_create(context->surface);
    if (!context->drawing || cairo_status(context->drawing) != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(context->drawing);
        cairo_surface_destroy(context->surface);
        CFRelease(context->output);
        CGDataConsumerRelease(consumer);
        free(context);
        return NULL;
    }
    cg_publish_context(context, finalize_pdf);
    return context;
}

void CGPDFContextClose(CGContextRef context)
{
    // A write callback may close again or drop the caller's last reference.
    if (CGContextRetain(context)) {
        finish_pdf(context);
        CGContextRelease(context);
    }
}

// Cairo stores the path in device coordinates, independently of save/restore.
// Detach in the current page's user coordinates before changing its height
// or temporarily using the path for an image clip.
static cairo_path_t *detach_path(CGContextRef c)
{
    if (!cairo_has_current_point(c->drawing))
        return NULL;
    cairo_path_t *path = cairo_copy_path(c->drawing);
    if (path->status != CAIRO_STATUS_SUCCESS) {
        cairo_path_destroy(path);
        c->failed = true;
        return NULL;
    }
    cairo_new_path(c->drawing);
    return path;
}

static void reattach_path(CGContextRef c, cairo_path_t *path)
{
    if (path) {
        cairo_append_path(c->drawing, path);
        cairo_path_destroy(path);
    }
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

void CGContextBeginPage(CGContextRef context, const CGRect *box)
{
    if (!cg_active(context) || !context->consumer || context->in_page || (box && !valid_box(box)))
        return;
    CGSize size = box ? box->size : context->default_size;
    cairo_pdf_surface_set_size(context->surface, size.width, size.height);
    // Only this backend transform depends on the page height. Never include
    // it in the user CTM or the states that can be restored on another page.
    cairo_path_t *pending = detach_path(context);
    cg_set_page_size(context, size);
    reattach_path(context, pending);
    context->has_page = context->in_page = true;
}

void CGContextEndPage(CGContextRef context)
{
    if (cf_lookup(context, CG_CONTEXT, false))
        end_page(context);
}

void CGPDFContextBeginPage(CGContextRef context, CFDictionaryRef pageInfo)
{
    if (!pageInfo)
        CGContextBeginPage(context, NULL);
}

void CGPDFContextEndPage(CGContextRef context)
{
    CGContextEndPage(context);
}

void CGContextSaveGState(CGContextRef context)
{
    if (!cg_active(context))
        return;
    if (context->depth == context->capacity) {
        if (context->capacity > SIZE_MAX / 2 / sizeof(*context->saved)) {
            context->failed = true;
            return;
        }
        size_t capacity = context->capacity ? 2 * context->capacity : 8;
        struct graphics_state *saved = realloc(context->saved, capacity * sizeof(*saved));
        if (!saved) {
            // This void API cannot report that the next restore would pop
            // the wrong state. Stop drawing and reject further snapshots.
            context->failed = true;
            return;
        }
        context->saved = saved;
        context->capacity = capacity;
    }
    CFTypeRef fill = CFRetain(paint_owner(&context->state.fill));
    if (!fill || !CFRetain(paint_owner(&context->state.stroke))) {
        CFRelease(fill);
        context->failed = true;
        return;
    }
    if (context->state.dash)
        ++context->state.dash->refs;
    context->saved[context->depth++] = context->state;
}

extern void cg_extra_restore_operator(CGContextRef) __attribute__((weak));

void CGContextRestoreGState(CGContextRef context)
{
    if (cg_active(context) && context->depth) {
        cg_restore_clips(context, context->saved[context->depth-1].clip_count);
        release_state(&context->state);
        context->state = context->saved[--context->depth];
        if (cg_extra_restore_operator)
            cg_extra_restore_operator(context);
    }
}

CGAffineTransform CGContextGetCTM(CGContextRef context)
{
    return cg_active(context) ? context->state.ctm : CGAffineTransformIdentity;
}

void CGContextConcatCTM(CGContextRef context, CGAffineTransform t)
{
    if (!cg_active(context) || !cg_transform_finite(t))
        return;
    CGAffineTransform next = CGAffineTransformConcat(t, context->state.ctm);
    if (cg_transform_finite(next))
        context->state.ctm = next;
}

void CGContextTranslateCTM(CGContextRef context, CGFloat tx, CGFloat ty)
{
    CGContextConcatCTM(context, CGAffineTransformMakeTranslation(tx, ty));
}

void CGContextScaleCTM(CGContextRef context, CGFloat sx, CGFloat sy)
{
    CGContextConcatCTM(context, CGAffineTransformMakeScale(sx, sy));
}

void CGContextRotateCTM(CGContextRef context, CGFloat angle)
{
    if (isfinite(angle))
        CGContextConcatCTM(context, CGAffineTransformMakeRotation(angle));
}

void CGContextSetAlpha(CGContextRef context, CGFloat alpha)
{
    if (cg_active(context) && isfinite(alpha))
        context->state.alpha = cg_unit(alpha);
}

CGInterpolationQuality CGContextGetInterpolationQuality(CGContextRef context)
{
    return cg_active(context) ? context->state.interpolation : kCGInterpolationDefault;
}

void CGContextSetInterpolationQuality(CGContextRef context, CGInterpolationQuality quality)
{
    if (cg_active(context))
        context->state.interpolation = quality;
}

static void set_paint(struct cg_color *paint, CGColorSpaceRef space, CGColorRef color,
                      const CGFloat *components)
{
    CGFloat values[4];
    size_t n = cg_read_components(space, components, values);
    if (!n)
        return;
    // Cairo takes unpremultiplied RGBA even for gray. Keep the original
    // space to know how many values to read on the next component update.
    struct cg_color next = {
        .red = values[0], .green = n == 1 ? values[0] : values[1],
        .blue = n == 1 ? values[0] : values[2], .alpha = values[n],
        .space = space, .color = color,
    };
    // The old color may own both the input components and the new space.
    if (CFRetain(paint_owner(&next))) {
        CFRelease(paint_owner(paint));
        *paint = next;
    }
}

static void set_space(struct cg_color *paint, CGColorSpaceRef space)
{
    if (CGColorSpaceRetain(space)) {
        CFRelease(paint_owner(paint));
        *paint = (struct cg_color){.alpha = 1, .space = space};
    }
}

void CGContextSetFillColorSpace(CGContextRef c, CGColorSpaceRef space)
{
    if (cg_active(c))
        set_space(&c->state.fill, space);
}

void CGContextSetStrokeColorSpace(CGContextRef c, CGColorSpaceRef space)
{
    if (cg_active(c))
        set_space(&c->state.stroke, space);
}

void CGContextSetFillColor(CGContextRef c, const CGFloat *components)
{
    if (cg_active(c))
        set_paint(&c->state.fill, c->state.fill.space, NULL, components);
}

void CGContextSetStrokeColor(CGContextRef c, const CGFloat *components)
{
    if (cg_active(c))
        set_paint(&c->state.stroke, c->state.stroke.space, NULL, components);
}

void CGContextSetFillColorWithColor(CGContextRef c, CGColorRef color)
{
    if (cg_active(c))
        set_paint(&c->state.fill, CGColorGetColorSpace(color), color, CGColorGetComponents(color));
}

void CGContextSetStrokeColorWithColor(CGContextRef c, CGColorRef color)
{
    if (cg_active(c))
        set_paint(&c->state.stroke, CGColorGetColorSpace(color), color, CGColorGetComponents(color));
}

void CGContextSetGrayFillColor(CGContextRef c, CGFloat gray, CGFloat alpha)
{
    if (cg_active(c))
        set_paint(&c->state.fill, cg_device_gray, NULL, (CGFloat[]){gray, alpha});
}

void CGContextSetRGBFillColor(CGContextRef c, CGFloat r, CGFloat g, CGFloat b, CGFloat alpha)
{
    if (cg_active(c))
        set_paint(&c->state.fill, cg_device_rgb, NULL, (CGFloat[]){r, g, b, alpha});
}

void CGContextSetGrayStrokeColor(CGContextRef c, CGFloat gray, CGFloat alpha)
{
    if (cg_active(c))
        set_paint(&c->state.stroke, cg_device_gray, NULL, (CGFloat[]){gray, alpha});
}

void CGContextSetRGBStrokeColor(CGContextRef c, CGFloat r, CGFloat g, CGFloat b, CGFloat alpha)
{
    if (cg_active(c))
        set_paint(&c->state.stroke, cg_device_rgb, NULL, (CGFloat[]){r, g, b, alpha});
}

void CGContextSetShouldAntialias(CGContextRef c, bool enabled)
{
    if (cg_active(c))
        c->state.antialias = enabled;
}

void CGContextSetAllowsAntialiasing(CGContextRef c, bool enabled)
{
    if (cg_active(c))
        c->allows_antialias = enabled;
}

void cg_set_antialias(CGContextRef c)
{
    cairo_set_antialias(c->drawing, c->allows_antialias && c->state.antialias ?
                         CAIRO_ANTIALIAS_DEFAULT : CAIRO_ANTIALIAS_NONE);
}

// Only window contexts have pending display updates. Bitmap operations are
// synchronous, and a PDF must not be submitted before close.
void CGContextFlush(CGContextRef context)
{
    (void)context;
}

void CGContextSynchronize(CGContextRef context)
{
    (void)context;
}

void cg_finish_draw(CGContextRef c, const cairo_rectangle_int_t *area)
{
    if (c->bitmap.data)
        cg_bitmap_transfer(c, area, false);
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS ||
        cairo_surface_status(c->surface) != CAIRO_STATUS_SUCCESS)
        c->failed = true;
}

bool cg_bitmap_area(const struct bitmap_target *b, double x0, double y0, double x1, double y1,
                    cairo_rectangle_int_t *area)
{
    if (x0 >= b->width || y0 >= b->height || x1 <= 0 || y1 <= 0)
        return false;
    int left = floor(fmax(0, x0)), bottom = floor(fmax(0, y0));
    int right = ceil(fmin(b->width, x1)), top = ceil(fmin(b->height, y1));
    *area = (cairo_rectangle_int_t){left, (int)b->height - top, right - left, top - bottom};
    return right > left && top > bottom;
}

static cairo_pattern_t *image_pattern(CGContextRef c, const struct cg_bitmap *image,
                                      CGSize size, CGPoint top_left)
{
    // Images start at the top left. Project both image axes through the
    // user CTM, then invert: a Cairo pattern maps user points to samples.
    CGAffineTransform t = c->state.ctm;
    double sx = size.width / image->width, sy = -size.height / image->height;
    cairo_matrix_t m = {t.a * sx, t.b * sx, t.c * sy, t.d * sy, top_left.x, top_left.y};
    if (cairo_matrix_invert(&m) != CAIRO_STATUS_SUCCESS ||
        !isfinite(m.xx) || !isfinite(m.xy) || !isfinite(m.yx) || !isfinite(m.yy) ||
        !isfinite(m.x0) || !isfinite(m.y0))
        return NULL;
    cairo_surface_t *surface = cg_image_surface(image);
    if (!surface) {
        // A supported image could not be staged. Do not commit a partial
        // PDF or let a later snapshot report a successful drawing.
        c->failed = true;
        return NULL;
    }
    cairo_pattern_t *pattern = cairo_pattern_create_for_surface(surface);
    cairo_surface_destroy(surface);
    cairo_pattern_set_matrix(pattern, &m);
    bool interpolate = image->interpolate && c->state.interpolation != kCGInterpolationNone;
    cairo_pattern_set_filter(pattern, interpolate ? CAIRO_FILTER_BILINEAR : CAIRO_FILTER_NEAREST);
    if (c->bitmap.data)
        cairo_pattern_set_extend(pattern, CAIRO_EXTEND_PAD);
    if (cairo_pattern_status(pattern) != CAIRO_STATUS_SUCCESS) {
        if (cairo_pattern_status(pattern) == CAIRO_STATUS_NO_MEMORY)
            c->failed = true;
        cairo_pattern_destroy(pattern);
        return NULL;
    }
    return pattern;
}

enum rect_operation { FILL, CLEAR, DRAW_IMAGE };

static void draw_rect(CGContextRef c, CGRect rect, enum rect_operation op, CGImageRef source)
{
    if (!cg_drawable(c))
        return;
    if (op != DRAW_IMAGE)
        cairo_new_path(c->drawing);
    if ((!c->bitmap.data && op == CLEAR) || rect.size.width == 0 || rect.size.height == 0)
        return;
    const struct graphics_state *s = &c->state;
    // A clear ignores both alpha values. Images ignore the fill color.
    if (cg_determinant(s->ctm) == 0 || (op != CLEAR && s->alpha == 0) ||
        (op == FILL && s->fill.alpha == 0))
        return;

    CGPoint corners[4];
    if (op != DRAW_IMAGE && CGRectIsInfinite(rect)) {
        // Limit an unbounded fill/clear to this surface before Cairo converts
        // the corners to fixed point. The existing clip still applies.
        cg_transform_corners((CGRect){CGPointZero, c->size}, CGAffineTransformIdentity, corners);
    } else {
        cg_transform_corners(rect, s->ctm, corners);
    }
    double x0 = corners[0].x, x1 = x0, y0 = corners[0].y, y1 = y0;
    for (size_t i = 0; i < 4; ++i) {
        if (!isfinite(corners[i].x) || !isfinite(corners[i].y))
            return;
        x0 = fmin(x0, corners[i].x);
        x1 = fmax(x1, corners[i].x);
        y0 = fmin(y0, corners[i].y);
        y1 = fmax(y1, corners[i].y);
    }
    cairo_rectangle_int_t area;
    if (c->bitmap.data && !cg_bitmap_area(&c->bitmap, x0, y0, x1, y1, &area))
        return;
    cairo_pattern_t *pattern = NULL;
    if (op == DRAW_IMAGE) {
        const struct cg_bitmap *image = cg_image_bitmap(source);
        if (!image || !cg_supported_bitmap_size(image->width, image->height))
            return;
        pattern = image_pattern(c, image, rect.size, corners[3]);
        if (!pattern)
            return;
    }

    cairo_t *cr = c->drawing;
    cairo_path_t *pending = detach_path(c);
    if (c->failed) {
        cairo_pattern_destroy(pattern);
        return;
    }
    if (c->bitmap.data)
        cg_bitmap_transfer(c, &area, true);
    cairo_save(cr);
    cg_set_antialias(c);
    cg_append_quad(cr, corners);
    if (op == DRAW_IMAGE) {
        cairo_clip(cr);
        cairo_set_source(cr, pattern);
        cairo_paint_with_alpha(cr, s->alpha);
        cairo_pattern_destroy(pattern);
    } else {
        if (op == CLEAR)
            cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        else
            cairo_set_source_rgba(cr, s->fill.red, s->fill.green, s->fill.blue, s->fill.alpha * s->alpha);
        cairo_fill(cr);
    }
    cairo_restore(cr);
    reattach_path(c, pending);
    cg_finish_draw(c, &area);
}

void CGContextFillRect(CGContextRef c, CGRect rect)
{
    draw_rect(c, rect, FILL, NULL);
}

void CGContextClearRect(CGContextRef c, CGRect rect)
{
    draw_rect(c, rect, CLEAR, NULL);
}

void CGContextDrawImage(CGContextRef c, CGRect rect, CGImageRef image)
{
    draw_rect(c, rect, DRAW_IMAGE, image);
}
