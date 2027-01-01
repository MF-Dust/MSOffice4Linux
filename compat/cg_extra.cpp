// D19 CoreGraphics supplements: JPEG images, masks, layers, blend modes,
// stroked-path replacement, transparency layers and file-URL PDF contexts.
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
#include "cg_extra.h"
#include "coregraphics_internal.h"
#include "cgcontext_internal.h"
#include "cf_internal.h"
}

struct CG_LAYER {
    struct cf_object base;
    CGContextRef context;
    CGSize size;
};

namespace {

constexpr size_t kMaskTagSize = 16;
const uint8_t kMaskTag[kMaskTagSize] = {
    'C', 'G', 'M', 'a', 's', 'k', 'D', '1', '9', 'K', 'x', '7', '3', 'q', '!', '\n'
};

const CGBitmapInfo kRgb32PremultLast = kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedLast;
const CGBitmapInfo kRgb32Opaque = kCGBitmapByteOrder32Big | kCGImageAlphaNoneSkipLast;

// Copies the pixel bytes into an immutable CFData snapshot so the resulting
// image never aliases a mutable decode or caller buffer.
CGImageRef image_from_pixels(size_t width, size_t height, size_t stride, CGColorSpaceRef space,
                             CGBitmapInfo info, const uint8_t *pixels, size_t byte_count,
                             bool interpolate, CGColorRenderingIntent intent)
{
    CFDataRef data = CFDataCreate(NULL, pixels, (CFIndex)byte_count);
    if (!data)
        return NULL;
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    if (!provider)
        return NULL;
    CGImageRef image = CGImageCreate(width, height, 8, 32, stride, space, info, provider,
                                    NULL, interpolate, intent);
    CGDataProviderRelease(provider);
    return image;
}

// Returns a stable borrowed byte pointer after validating provider size.
const uint8_t *bitmap_pixels(const struct cg_bitmap *b)
{
    if (!b || !b->provider || !b->width || !b->height || b->row_bytes < b->width * 4)
        return nullptr;
    if ((b->height - 1) > (SIZE_MAX - b->width * 4) / b->row_bytes)
        return nullptr;
    size_t required = (b->height - 1) * b->row_bytes + b->width * 4;
    size_t size = 0;
    const uint8_t *bytes = cg_provider_bytes(b->provider, &size);
    return bytes && size >= required ? bytes : nullptr;
}

bool blend_to_operator(int mode, cairo_operator_t *op)
{
    switch (mode) {
    case kCGBlendModeNormal: *op = CAIRO_OPERATOR_OVER; return true;
    case kCGBlendModeMultiply: *op = CAIRO_OPERATOR_MULTIPLY; return true;
    case kCGBlendModeScreen: *op = CAIRO_OPERATOR_SCREEN; return true;
    case kCGBlendModeOverlay: *op = CAIRO_OPERATOR_OVERLAY; return true;
    case kCGBlendModeDarken: *op = CAIRO_OPERATOR_DARKEN; return true;
    case kCGBlendModeLighten: *op = CAIRO_OPERATOR_LIGHTEN; return true;
    case kCGBlendModeColorDodge: *op = CAIRO_OPERATOR_COLOR_DODGE; return true;
    case kCGBlendModeColorBurn: *op = CAIRO_OPERATOR_COLOR_BURN; return true;
    case kCGBlendModeSoftLight: *op = CAIRO_OPERATOR_SOFT_LIGHT; return true;
    case kCGBlendModeHardLight: *op = CAIRO_OPERATOR_HARD_LIGHT; return true;
    case kCGBlendModeDifference: *op = CAIRO_OPERATOR_DIFFERENCE; return true;
    case kCGBlendModeExclusion: *op = CAIRO_OPERATOR_EXCLUSION; return true;
    case kCGBlendModeHue: *op = CAIRO_OPERATOR_HSL_HUE; return true;
    case kCGBlendModeSaturation: *op = CAIRO_OPERATOR_HSL_SATURATION; return true;
    case kCGBlendModeColor: *op = CAIRO_OPERATOR_HSL_COLOR; return true;
    case kCGBlendModeLuminosity: *op = CAIRO_OPERATOR_HSL_LUMINOSITY; return true;
    case kCGBlendModeClear: *op = CAIRO_OPERATOR_CLEAR; return true;
    case kCGBlendModeCopy: *op = CAIRO_OPERATOR_SOURCE; return true;
    case kCGBlendModeSourceIn: *op = CAIRO_OPERATOR_IN; return true;
    case kCGBlendModeSourceOut: *op = CAIRO_OPERATOR_OUT; return true;
    case kCGBlendModeSourceAtop: *op = CAIRO_OPERATOR_ATOP; return true;
    case kCGBlendModeDestinationOver: *op = CAIRO_OPERATOR_DEST_OVER; return true;
    case kCGBlendModeDestinationIn: *op = CAIRO_OPERATOR_DEST_IN; return true;
    case kCGBlendModeDestinationOut: *op = CAIRO_OPERATOR_DEST_OUT; return true;
    case kCGBlendModeDestinationAtop: *op = CAIRO_OPERATOR_DEST_ATOP; return true;
    case kCGBlendModeXOR: *op = CAIRO_OPERATOR_XOR; return true;
    // PlusDarker (26) has no exact Cairo operator and is intentionally unsupported.
    case kCGBlendModePlusLighter: *op = CAIRO_OPERATOR_ADD; return true;
    default: return false;
    }
}

// Per-cairo-context transparency layer nesting depth, released by Cairo's own
// user-data destructor when c->drawing is destroyed. No global pointer table.
const cairo_user_data_key_t *layer_depth_key(void)
{
    static const char key = 0;
    return reinterpret_cast<const cairo_user_data_key_t *>(&key);
}

size_t *layer_depth_slot(cairo_t *cr, bool create)
{
    void *slot = cairo_get_user_data(cr, layer_depth_key());
    if (slot)
        return static_cast<size_t *>(slot);
    if (!create)
        return nullptr;
    size_t *fresh = static_cast<size_t *>(calloc(1, sizeof(size_t)));
    if (!fresh)
        return nullptr;
    cairo_status_t st = cairo_set_user_data(cr, layer_depth_key(), fresh,
                                            [](void *p) { free(p); });
    if (st != CAIRO_STATUS_SUCCESS) {
        free(fresh);
        return nullptr;
    }
    return fresh;
}

void begin_layer_common(CGContextRef c, const CGRect *rect)
{
    if (!cg_drawable(c) || c->failed)
        return;
    if (rect && (!std::isfinite(rect->origin.x) || !std::isfinite(rect->origin.y) ||
                 !std::isfinite(rect->size.width) || !std::isfinite(rect->size.height) ||
                 rect->size.width < 0 || rect->size.height < 0))
        return;
    size_t *depth = layer_depth_slot(c->drawing, true);
    if (!depth) {
        c->failed = true;
        return;
    }
    size_t state_depth = c->depth;
    CGContextSaveGState(c);
    if (c->depth != state_depth + 1 || !cg_active(c))
        return;
    cairo_push_group(c->drawing);
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS) {
        c->failed = true;
        CGContextRestoreGState(c);
        return;
    }
    if (rect)
        CGContextClipToRect(c, *rect);
    ++*depth;
}

void finalize_layer(void *obj)
{
    struct CG_LAYER *layer = static_cast<struct CG_LAYER *>(obj);
    CGContextRelease(layer->context);
}

// Borrowed CGLayerRef lookup helper; never dereferences unknown handles.
struct CG_LAYER *layer_lookup(CGLayerRef layer)
{
    return static_cast<struct CG_LAYER *>(cf_lookup(layer, CG_LAYER, false));
}

CGImageRef layer_snapshot(struct CG_LAYER *layer)
{
    CGContextRef lc = layer->context;
    if (!cg_active(lc) || lc->failed || !lc->surface)
        return nullptr;
    cairo_surface_flush(lc->surface);
    return CGBitmapContextCreateImage(lc);
}

// File-backed PDF consumer. The descriptor and target struct are freed by
// release_consumer when the CGDataConsumer is finally released.
struct pdf_fd_target {
    int fd;
};

size_t pdf_fd_write(void *info, const void *bytes, size_t count)
{
    struct pdf_fd_target *target = static_cast<struct pdf_fd_target *>(info);
    if (!target || target->fd < 0 || (!bytes && count))
        return 0;
    const uint8_t *p = static_cast<const uint8_t *>(bytes);
    size_t written = 0;
    while (written < count) {
        ssize_t n = write(target->fd, p + written, count - written);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        written += static_cast<size_t>(n);
    }
    return written;
}

void pdf_fd_close(void *info)
{
    struct pdf_fd_target *target = static_cast<struct pdf_fd_target *>(info);
    if (!target)
        return;
    if (target->fd >= 0)
        close(target->fd);
    free(target);
}

bool url_file_path(CFURLRef url, char *buf, size_t capacity)
{
    if (!url || !capacity)
        return false;
    if (CFURLHasDirectoryPath(url))
        return false;
    if (CFURLGetFileSystemRepresentation(url, false,
            reinterpret_cast<UInt8 *>(buf), static_cast<CFIndex>(capacity)))
        return buf[0] != '\0';
    return false;
}

// Converts Cairo's current path (already mapped into bottom-left device-like
// coordinates p by cgcontext_path.c) into a standalone CGPathRef with identity
// transform on points.
static CGPathRef copy_context_cgpath(CGContextRef c)
{
    cairo_path_t *cp = cairo_copy_path(c->drawing);
    if (!cp || cp->status != CAIRO_STATUS_SUCCESS) {
        if (cp)
            cairo_path_destroy(cp);
        return nullptr;
    }
    CGMutablePathRef mp = CGPathCreateMutable();
    if (!mp) {
        cairo_path_destroy(cp);
        return nullptr;
    }
    size_t expected = 0;
    bool ok = true;
    for (int i = 0; ok && i < cp->num_data; i += cp->data[i].header.length) {
        cairo_path_data_t *d = &cp->data[i];
        double x, y;
        switch (d->header.type) {
        case CAIRO_PATH_MOVE_TO:
            x = d[1].point.x;
            y = d[1].point.y;
            CGPathMoveToPoint(mp, nullptr, x, y);
            ++expected;
            break;
        case CAIRO_PATH_LINE_TO:
            x = d[1].point.x;
            y = d[1].point.y;
            CGPathAddLineToPoint(mp, nullptr, x, y);
            ++expected;
            break;
        case CAIRO_PATH_CURVE_TO:
            CGPathAddCurveToPoint(mp, nullptr, d[1].point.x, d[1].point.y,
                                  d[2].point.x, d[2].point.y,
                                  d[3].point.x, d[3].point.y);
            ++expected;
            break;
        case CAIRO_PATH_CLOSE_PATH:
            CGPathCloseSubpath(mp);
            break;
        default:
            ok = false;
            break;
        }
    }
    cairo_path_destroy(cp);
    if (!ok || CGPathGetNumberOfElements(mp) != expected) {
        CGPathRelease(mp);
        return nullptr;
    }
    return mp;
}

} // namespace

extern "C" {

bool cg_extra_is_mask(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    if (!b || b->info != kRgb32PremultLast || b->row_bytes != b->width * 4 || !b->height ||
        b->height > (SIZE_MAX - kMaskTagSize) / b->row_bytes)
        return false;
    size_t pixel_bytes = b->row_bytes * b->height;
    size_t size = 0;
    const uint8_t *bytes = cg_provider_bytes(b->provider, &size);
    return bytes && size == pixel_bytes + kMaskTagSize &&
           memcmp(bytes + pixel_bytes, kMaskTag, kMaskTagSize) == 0;
}

void cg_extra_restore_operator(CGContextRef context)
{
    if (!cg_active(context))
        return;
    cairo_operator_t op = CAIRO_OPERATOR_OVER;
    if (!blend_to_operator(context->state.blend_mode, &op))
        op = CAIRO_OPERATOR_OVER;
    cairo_set_operator(context->drawing, op);
}

CGImageRef CGImageCreateWithJPEGDataProvider(CGDataProviderRef source, const CGFloat *decode,
                                             bool shouldInterpolate, CGColorRenderingIntent intent)
{
    if (decode || intent < kCGRenderingIntentDefault || intent > kCGRenderingIntentSaturation)
        return NULL;
    CFDataRef data = CGDataProviderCopyData(source);
    if (!data)
        return NULL;
    const uint8_t *bytes = CFDataGetBytePtr(data);
    size_t size = (size_t)CFDataGetLength(data);

    uint32_t width = 0, height = 0;
    size_t stride = 0;
    uint8_t *rgba = nullptr;
    int ok = cg_decode_jpeg_rgba(bytes, size, &width, &height, &rgba, &stride);
    CFRelease(data);
    if (!ok || !rgba)
        return NULL;

    CGImageRef image = image_from_pixels(width, height, stride, cg_device_rgb, kRgb32Opaque,
                                        rgba, stride * (size_t)height,
                                        shouldInterpolate, intent);
    free(rgba);
    return image;
}

CGImageRef CGImageMaskCreate(size_t width, size_t height, size_t bitsPerComponent,
                             size_t bitsPerPixel, size_t bytesPerRow, CGDataProviderRef provider,
                             const CGFloat decode[], bool shouldInterpolate)
{
    if (bitsPerComponent != 8 || bitsPerPixel != 8 || decode ||
        !cg_supported_bitmap_size(width, height) ||
        bytesPerRow < width || height > SIZE_MAX / bytesPerRow ||
        (height - 1) > (SIZE_MAX - width) / bytesPerRow)
        return NULL;
    size_t input_needed = (height - 1) * bytesPerRow + width;
    size_t input_size = 0;
    const uint8_t *input = cg_provider_bytes(provider, &input_size);
    if (!input || input_size < input_needed)
        return NULL;

    size_t stride = width * 4;
    size_t pixel_bytes = stride * height;
    if (pixel_bytes > SIZE_MAX - kMaskTagSize)
        return NULL;
    uint8_t *buf = static_cast<uint8_t *>(malloc(pixel_bytes + kMaskTagSize));
    if (!buf)
        return NULL;
    for (size_t y = 0; y < height; ++y) {
        const uint8_t *src_row = input + y * bytesPerRow;
        uint8_t *dst_row = buf + y * stride;
        for (size_t x = 0; x < width; ++x) {
            uint8_t m = src_row[x];
            dst_row[4 * x] = m;
            dst_row[4 * x + 1] = m;
            dst_row[4 * x + 2] = m;
            dst_row[4 * x + 3] = m;
        }
    }
    memcpy(buf + pixel_bytes, kMaskTag, kMaskTagSize);
    CGImageRef mask = image_from_pixels(width, height, stride, cg_device_rgb, kRgb32PremultLast,
                                       buf, pixel_bytes + kMaskTagSize, shouldInterpolate,
                                       kCGRenderingIntentDefault);
    free(buf);
    return mask;
}

CGImageRef CGImageCreateWithMask(CGImageRef image, CGImageRef mask)
{
    const struct cg_bitmap *src = cg_image_bitmap(image);
    const struct cg_bitmap *mb = cg_image_bitmap(mask);
    if (!src || !mb || src->width != mb->width || src->height != mb->height ||
        !cg_supported_bitmap_size(src->width, src->height) ||
        cg_extra_is_mask(image) || !cg_extra_is_mask(mask))
        return NULL;
    const uint8_t *sp = bitmap_pixels(src);
    const uint8_t *mp = bitmap_pixels(mb);
    if (!sp || !mp)
        return NULL;

    size_t width = src->width, height = src->height, stride = width * 4;
    uint8_t *out = static_cast<uint8_t *>(malloc(stride * height));
    if (!out)
        return NULL;
    struct cg_pixel_layout layout = cg_layout(src->info);
    for (size_t y = 0; y < height; ++y) {
        const uint8_t *srow = sp + y * src->row_bytes;
        const uint8_t *mrow = mp + y * mb->row_bytes;
        uint8_t *orow = out + y * stride;
        for (size_t x = 0; x < width; ++x) {
            unsigned a_src = layout.alpha == CG_PIXEL_SKIP ?
                255 : srow[4 * x + layout.index[3]];
            unsigned m = mrow[4 * x + 3];
            unsigned a_out = (a_src * m + 127) / 255;
            for (int c = 0; c < 3; ++c) {
                unsigned raw = srow[4 * x + layout.index[c]];
                // Premultiplied inputs scale premultiplied channels by m/255
                // without an unpremultiply round trip; straight inputs
                // premultiply by the new alpha.
                unsigned premult = layout.alpha == CG_PIXEL_STRAIGHT ?
                    (raw * a_out + 127) / 255 : (raw * m + 127) / 255;
                orow[4 * x + c] = static_cast<uint8_t>(premult);
            }
            orow[4 * x + 3] = static_cast<uint8_t>(a_out);
        }
    }
    CGImageRef result = image_from_pixels(width, height, stride, src->space, kRgb32PremultLast,
                                         out, stride * height, src->interpolate, src->intent);
    free(out);
    return result;
}

CGImageRef CGImageCreateWithMaskingColors(CGImageRef image, const CGFloat components[])
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    if (!b || !components || !cg_supported_bitmap_size(b->width, b->height) ||
        cg_extra_is_mask(image) || CGColorSpaceGetModel(b->space) != kCGColorSpaceModelRGB)
        return NULL;
    double lo[3], hi[3];
    for (int c = 0; c < 3; ++c) {
        CGFloat low = components[2 * c], high = components[2 * c + 1];
        if (!std::isfinite(low) || !std::isfinite(high) || low > high)
            return NULL;
        lo[c] = cg_unit(low) * 255.0;
        hi[c] = cg_unit(high) * 255.0;
    }

    const uint8_t *pixels = bitmap_pixels(b);
    if (!pixels)
        return NULL;
    size_t width = b->width, height = b->height, stride = width * 4;
    uint8_t *out = static_cast<uint8_t *>(malloc(stride * height));
    if (!out)
        return NULL;
    struct cg_pixel_layout layout = cg_layout(b->info);
    for (size_t y = 0; y < height; ++y) {
        const uint8_t *srow = pixels + y * b->row_bytes;
        uint8_t *orow = out + y * stride;
        for (size_t x = 0; x < width; ++x) {
            unsigned a_src = layout.alpha == CG_PIXEL_SKIP ?
                255 : srow[4 * x + layout.index[3]];
            unsigned straight[3], premult[3];
            for (int c = 0; c < 3; ++c) {
                unsigned raw = srow[4 * x + layout.index[c]];
                if (layout.alpha == CG_PIXEL_STRAIGHT) {
                    straight[c] = raw;
                    premult[c] = (raw * a_src + 127) / 255;
                } else {
                    straight[c] = a_src ? (raw * 255 + a_src / 2) / a_src : 0;
                    if (straight[c] > 255)
                        straight[c] = 255;
                    premult[c] = raw;
                }
            }
            bool masked = true;
            for (int c = 0; c < 3; ++c)
                if (straight[c] < lo[c] || straight[c] > hi[c])
                    masked = false;
            for (int c = 0; c < 3; ++c)
                orow[4 * x + c] = masked ? 0 : static_cast<uint8_t>(premult[c]);
            orow[4 * x + 3] = masked ? 0 : static_cast<uint8_t>(a_src);
        }
    }
    CGImageRef result = image_from_pixels(width, height, stride, b->space, kRgb32PremultLast,
                                         out, stride * height, b->interpolate, b->intent);
    free(out);
    return result;
}

CGLayerRef CGLayerCreateWithContext(CGContextRef context, CGSize size, CFDictionaryRef auxiliaryInfo)
{
    if (auxiliaryInfo || !cg_active(context) || !std::isfinite(size.width) || !std::isfinite(size.height) ||
        size.width < 0.5 || size.height < 0.5)
        return NULL;
    size_t width = static_cast<size_t>(floor(size.width + 0.5));
    size_t height = static_cast<size_t>(floor(size.height + 0.5));
    if (!cg_supported_bitmap_size(width, height))
        return NULL;

    CGContextRef lc = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
                                            cg_device_rgb, kRgb32PremultLast);
    if (!lc)
        return NULL;
    struct CG_LAYER *layer = static_cast<struct CG_LAYER *>(calloc(1, sizeof(*layer)));
    if (!layer) {
        CGContextRelease(lc);
        return NULL;
    }
    layer->context = lc;
    layer->size = (CGSize){static_cast<CGFloat>(width), static_cast<CGFloat>(height)};
    cf_publish(&layer->base, CG_LAYER, finalize_layer);
    return layer;
}

CGContextRef CGLayerGetContext(CGLayerRef layer)
{
    struct CG_LAYER *l = layer_lookup(layer);
    return l ? l->context : NULL;
}

void CGLayerRelease(CGLayerRef layer)
{
    cf_release(layer, CG_LAYER);
}

void CGContextDrawLayerAtPoint(CGContextRef context, CGPoint point, CGLayerRef layer)
{
    if (!cg_drawable(context) || !std::isfinite(point.x) || !std::isfinite(point.y))
        return;
    struct CG_LAYER *l = layer_lookup(layer);
    if (!l)
        return;
    CGImageRef image = layer_snapshot(l);
    if (!image)
        return;
    CGContextDrawImage(context, CGRectMake(point.x, point.y, l->size.width, l->size.height), image);
    CGImageRelease(image);
}

void CGContextDrawLayerInRect(CGContextRef context, CGRect rect, CGLayerRef layer)
{
    if (!cg_drawable(context))
        return;
    struct CG_LAYER *l = layer_lookup(layer);
    if (!l)
        return;
    CGImageRef image = layer_snapshot(l);
    if (!image)
        return;
    CGContextDrawImage(context, rect, image);
    CGImageRelease(image);
}

void CGContextSetBlendMode(CGContextRef context, CGBlendMode blendMode)
{
    if (!cg_active(context))
        return;
    cairo_operator_t op = CAIRO_OPERATOR_OVER;
    if (!blend_to_operator(blendMode, &op))
        return; // Unsupported or out-of-range blend mode leaves state unchanged.
    context->state.blend_mode = (int)blendMode;
    cairo_set_operator(context->drawing, op);
}

void CGContextReplacePathWithStrokedPath(CGContextRef context)
{
    if (!cg_active(context) || context->failed || CGContextIsPathEmpty(context))
        return;
    const struct graphics_state *s = &context->state;
    if (!std::isfinite(s->width) || s->width <= 0 || !std::isfinite(s->miter_limit) ||
        s->miter_limit <= 0)
        return;

    CGPathRef path = copy_context_cgpath(context);
    if (!path)
        return;
    CGPathRef pen_path = path;
    if (s->dash) {
        pen_path = CGPathCreateCopyByDashingPath(path, nullptr, s->dash->phase,
                                                s->dash->lengths, s->dash->count);
        CGPathRelease(path);
        path = nullptr;
        if (!pen_path)
            return;
    }
    // Outline points are computed in the stored bottom-left coordinates p.
    // Re-adding under identity CTM avoids applying context CTM twice.
    CGPathRef outline = CGPathCreateCopyByStrokingPath(pen_path, nullptr, s->width,
                                                      s->cap, s->join, s->miter_limit);
    CGPathRelease(pen_path);
    if (!outline)
        return;

    CGAffineTransform saved_ctm = context->state.ctm;
    context->state.ctm = CGAffineTransformIdentity;
    cairo_new_path(context->drawing);
    CGContextAddPath(context, outline);
    context->state.ctm = saved_ctm;
    CGPathRelease(outline);
    if (cairo_status(context->drawing) != CAIRO_STATUS_SUCCESS)
        context->failed = true;
}

void CGContextBeginTransparencyLayer(CGContextRef context, CFDictionaryRef auxiliaryInfo)
{
    (void)auxiliaryInfo; // Layer auxiliary keys are not interpreted; alpha is 1.
    begin_layer_common(context, nullptr);
}

void CGContextBeginTransparencyLayerWithRect(CGContextRef context, CGRect rect,
                                             CFDictionaryRef auxiliaryInfo)
{
    (void)auxiliaryInfo;
    begin_layer_common(context, &rect);
}

void CGContextEndTransparencyLayer(CGContextRef context)
{
    if (!cg_active(context))
        return;
    size_t *depth = layer_depth_slot(context->drawing, false);
    if (!depth || *depth == 0)
        return; // Unpaired End is ignored without poisoning the context.

    --*depth;
    // Pops inner clip saves (above the group) and restores state.blend_mode via
    // cg_extra_restore_operator. The group itself is then popped and painted
    // with normal OVER compositing onto the parent target.
    CGContextRestoreGState(context);
    cairo_pop_group_to_source(context->drawing);
    cairo_save(context->drawing);
    cairo_set_operator(context->drawing, CAIRO_OPERATOR_OVER);
    cairo_paint(context->drawing);
    cairo_restore(context->drawing);
    cg_extra_restore_operator(context);
    if (cairo_status(context->drawing) != CAIRO_STATUS_SUCCESS ||
        cairo_surface_status(context->surface) != CAIRO_STATUS_SUCCESS) {
        context->failed = true;
        return;
    }
    if (context->bitmap.data) {
        cairo_rectangle_int_t full = {0, 0, (int)context->bitmap.width, (int)context->bitmap.height};
        cg_finish_draw(context, &full);
    }
}

CGContextRef CGPDFContextCreateWithURL(CFURLRef url, const CGRect *mediaBox,
                                       CFDictionaryRef auxiliaryInfo)
{
    if (!url || (mediaBox && (mediaBox->origin.x != 0 || mediaBox->origin.y != 0 ||
                             !std::isfinite(mediaBox->size.width) || !std::isfinite(mediaBox->size.height) ||
                             mediaBox->size.width < 1 || mediaBox->size.width > 14400 ||
                             mediaBox->size.height < 1 || mediaBox->size.height > 14400)))
        return NULL;

    char path[4096];
    char *heap_path = nullptr;
    const char *chosen = path;
    if (!url_file_path(url, path, sizeof(path))) {
        // Distinguish invalid URL kinds (already rejected by CFURL) from long paths.
        CFStringRef fs = CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
        if (!fs || CFURLHasDirectoryPath(url)) {
            if (fs)
                CFRelease(fs);
            return NULL;
        }
        CFIndex chars = CFStringGetLength(fs);
        CFRelease(fs);
        if (chars <= 0 || chars > 1024 * 1024)
            return NULL;
        heap_path = static_cast<char *>(malloc((size_t)chars * 4 + 16));
        if (!heap_path)
            return NULL;
        if (!url_file_path(url, heap_path, (size_t)chars * 4 + 16)) {
            free(heap_path);
            return NULL;
        }
        chosen = heap_path;
    }

    int fd = open(chosen, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) {
        free(heap_path);
        return NULL;
    }

    struct pdf_fd_target *target = static_cast<struct pdf_fd_target *>(malloc(sizeof(*target)));
    if (!target) {
        close(fd);
        return NULL;
    }
    target->fd = fd;
    const CGDataConsumerCallbacks callbacks = {pdf_fd_write, pdf_fd_close};
    CGDataConsumerRef consumer = CGDataConsumerCreate(target, &callbacks);
    if (!consumer) {
        close(fd);
        free(target);
        return NULL;
    }

    // CGPDFContextCreate rejects non-NULL options and retains consumer.
    CGContextRef context = CGPDFContextCreate(consumer, mediaBox, auxiliaryInfo);
    CGDataConsumerRelease(consumer); // On success the context keeps its own +1.
    if (!context) {
        unlink(chosen);
        free(heap_path);
        return NULL;
    }
    free(heap_path);
    return context;
}

} // extern "C"
