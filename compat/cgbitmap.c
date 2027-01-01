// Standalone bitmap destinations and owned Cairo image sources.
#include "cgcontext_internal.h"
#include <limits.h>
#include <stdlib.h>

static void finalize_bitmap(void *obj)
{
    CGContextRef c = obj;
    cairo_destroy(c->drawing);
    cairo_surface_destroy(c->surface);
    cg_dispose_states(c);
    // The registry has already removed the context. No Cairo reference can
    // refer to the caller's pixels by the time the guest releases them.
    if (c->bitmap.release)
        c->bitmap.release(c->bitmap.release_info, c->bitmap.data);
    if (c->bitmap.owns_pixels)
        free(c->bitmap.data);
    CGColorSpaceRelease(c->bitmap.space);
}

bool cg_supported_bitmap_size(size_t width, size_t height)
{
    // Stay within the image backend's dimensions and signed byte offsets.
    return width && height && width <= 32767 && height <= 32767 && width * 4 <= INT_MAX / height;
}

CGContextRef CGBitmapContextCreateWithData(void *data, size_t width, size_t height, size_t bpc,
                                           size_t stride, CGColorSpaceRef space, CGBitmapInfo info,
                                           CGBitmapContextReleaseDataCallback release, void *release_info)
{
    if (!cg_supported_bitmap_size(width, height) || bpc != 8 || !cg_valid_rgb32(info) ||
        CGColorSpaceGetModel(space) != kCGColorSpaceModelRGB)
        goto reject;
    struct cg_pixel_layout layout = cg_layout(info);
    if (!data && !stride)
        stride = width * 4;
    if (layout.alpha == CG_PIXEL_STRAIGHT || stride < width * 4 || stride > INT_MAX / height ||
        stride * height > UINTPTR_MAX - (uintptr_t)data || !CGColorSpaceRetain(space))
        goto reject;

    CGContextRef c = malloc(sizeof(*c));
    uint8_t *pixels = data;
    if (c && !pixels)
        pixels = calloc(height, stride);
    if (!c || !pixels)
        goto fail;

    // Native ARGB32 in Cairo is premultiplied BGRA in x86_64 memory.
    bool direct = info == (kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst) &&
                  (uintptr_t)pixels % _Alignof(max_align_t) == 0 && stride % 4 == 0;
    *c = (struct CGContext){
        .bitmap = {
            .data = pixels, .width = width, .height = height, .stride = stride,
            .space = space, .info = info, .layout = layout,
            .release = release, .release_info = release_info,
            .direct = direct, .owns_pixels = !data,
        },
        .surface = direct ? cairo_image_surface_create_for_data(pixels, CAIRO_FORMAT_ARGB32,
                                                                width, height, stride)
                          : cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height),
    };
    c->drawing = cairo_create(c->surface);
    cairo_matrix_t matrix = {1, 0, 0, -1, 0, height};
    cairo_set_matrix(c->drawing, &matrix);
    cairo_surface_flush(c->surface);
    if (cairo_status(c->drawing) != CAIRO_STATUS_SUCCESS ||
        cairo_surface_status(c->surface) != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(c->drawing);
        cairo_surface_destroy(c->surface);
        goto fail;
    }
    cg_publish_context(c, finalize_bitmap);
    return c;

fail:
    if (!data)
        free(pixels);
    free(c);
    CGColorSpaceRelease(space);
reject:
    // Match the callback behavior observed for rejected caller buffers.
    // An allocation failure with NULL data has no guest buffer to release.
    if (data && release)
        release(release_info, data);
    return NULL;
}

CGContextRef CGBitmapContextCreate(void *data, size_t width, size_t height, size_t bpc,
                                   size_t stride, CGColorSpaceRef space, CGBitmapInfo info)
{
    return CGBitmapContextCreateWithData(data, width, height, bpc, stride, space, info, NULL, NULL);
}

static const struct bitmap_target *target(CGContextRef c)
{
    return cf_lookup(c, CG_CONTEXT, false) && c->bitmap.data ? &c->bitmap : NULL;
}

CGImageRef CGBitmapContextCreateImage(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    if (!b || c->failed)
        return NULL;
    // Caller storage may change through an outstanding pointer at any time.
    // Make an eager copy, including the full final row promised by Create.
    CFDataRef copy = CFDataCreate(NULL, b->data, b->stride * b->height);
    if (!copy)
        return NULL;
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(copy);
    CFRelease(copy);
    if (!provider)
        return NULL;
    CGImageRef image = CGImageCreate(b->width, b->height, 8, 32, b->stride, b->space, b->info,
                                     provider, NULL, false, kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    return image;
}

void *CGBitmapContextGetData(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    return b ? b->data : NULL;
}

size_t CGBitmapContextGetWidth(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    return b ? b->width : 0;
}

size_t CGBitmapContextGetHeight(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    return b ? b->height : 0;
}

size_t CGBitmapContextGetBitsPerComponent(CGContextRef c)
{
    return target(c) ? 8 : 0;
}

size_t CGBitmapContextGetBitsPerPixel(CGContextRef c)
{
    return target(c) ? 32 : 0;
}

size_t CGBitmapContextGetBytesPerRow(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    return b ? b->stride : 0;
}

CGColorSpaceRef CGBitmapContextGetColorSpace(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    return b ? b->space : NULL;
}

CGBitmapInfo CGBitmapContextGetBitmapInfo(CGContextRef c)
{
    const struct bitmap_target *b = target(c);
    return b ? b->info : 0;
}

CGImageAlphaInfo CGBitmapContextGetAlphaInfo(CGContextRef c)
{
    return CGBitmapContextGetBitmapInfo(c) & kCGBitmapAlphaInfoMask;
}

static void import_row(uint8_t *dst, const uint8_t *src, int width, const struct cg_pixel_layout *layout)
{
    for (int x = 0; x < width; ++x, dst += 4, src += 4) {
        unsigned alpha = layout->alpha == CG_PIXEL_SKIP ? 255 : src[layout->index[3]];
        for (int i = 0; i < 3; ++i) {
            unsigned v = src[layout->index[i]];
            dst[2 - i] = layout->alpha == CG_PIXEL_STRAIGHT ? (v * alpha + 127) / 255 : v;
        }
        dst[3] = alpha;
    }
}

static void export_row(uint8_t *dst, const uint8_t *src, int width, const struct cg_pixel_layout *layout)
{
    for (int x = 0; x < width; ++x, dst += 4, src += 4) {
        for (int i = 0; i < 3; ++i)
            dst[layout->index[i]] = src[2 - i];
        if (layout->alpha != CG_PIXEL_SKIP)
            dst[layout->index[3]] = src[3];
    }
}

// Between operations guest memory is authoritative. Re-read the affected
// area even if GetData was never called, since Create can borrow storage.
void cg_bitmap_transfer(CGContextRef c, const cairo_rectangle_int_t *area, bool to_surface)
{
    const struct bitmap_target *b = &c->bitmap;
    if (!to_surface)
        cairo_surface_flush(c->surface);
    if (cairo_surface_status(c->surface) != CAIRO_STATUS_SUCCESS)
        return;
    if (!b->direct) {
        uint8_t *pixels = cairo_image_surface_get_data(c->surface);
        size_t stride = cairo_image_surface_get_stride(c->surface);
        for (int y = area->y; y < area->y + area->height; ++y) {
            uint8_t *guest = b->data + y * b->stride + 4 * area->x;
            uint8_t *native = pixels + y * stride + 4 * area->x;
            if (to_surface)
                import_row(native, guest, area->width, &b->layout);
            else
                export_row(guest, native, area->width, &b->layout);
        }
    }
    if (to_surface)
        cairo_surface_mark_dirty(c->surface);
}

// A PDF can defer reading the surface until after the guest releases its
// image. Owning this copy also makes drawing from overlapping storage safe.
cairo_surface_t *cg_image_surface(const struct cg_bitmap *image)
{
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, image->width, image->height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return NULL;
    }
    struct cg_pixel_layout layout = cg_layout(image->info);
    cairo_surface_flush(surface);
    size_t stride = cairo_image_surface_get_stride(surface);
    uint8_t *pixels = cairo_image_surface_get_data(surface);
    for (size_t y = 0; y < image->height; ++y) {
        const uint8_t *row = (const uint8_t *)image->pixels + y * image->row_bytes;
        import_row(pixels + y * stride, row, image->width, &layout);
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}
