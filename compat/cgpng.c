// Decode into the same tightly packed RGB32 storage used by bitmap images.
#include "coregraphics_internal.h"
#include <png.h>
#include <setjmp.h>
#include <string.h>

struct png_source {
    const UInt8 *next;
    size_t remaining;
    size_t width, height;
    bool alpha;
    CGDataProviderRef decoded;
};

static void read_bytes(png_structp png, png_bytep out, size_t count)
{
    struct png_source *source = png_get_io_ptr(png);
    if (count > source->remaining)
        png_error(png, "short PNG input");
    memcpy(out, source->next, count);
    source->next += count;
    source->remaining -= count;
}

static void fail_decode(png_structp png, png_const_charp message)
{
    (void)message;
    png_longjmp(png, 1);
}

static void ignore_warning(png_structp png, png_const_charp message)
{
    (void)png;
    (void)message;
}

static bool decode_png(png_structp png, png_infop info, struct png_source *source)
{
    // The caller owns all cleanup state, including any buffer allocated
    // after setjmp. A libpng error can occur as late as the final CRC.
    if (setjmp(png_jmpbuf(png)))
        return false;
    png_set_read_fn(png, source, read_bytes);
    png_set_crc_action(png, PNG_CRC_ERROR_QUIT, PNG_CRC_ERROR_QUIT);
    png_read_info(png, info);
    source->width = png_get_image_width(png, info);
    source->height = png_get_image_height(png, info);
    if (!cg_supported_bitmap_size(source->width, source->height))
        return false;
    source->alpha = (png_get_color_type(png, info) & PNG_COLOR_MASK_ALPHA) ||
                    png_get_valid(png, info, PNG_INFO_tRNS);
    png_set_expand(png);
    png_set_strip_16(png);
    png_set_gray_to_rgb(png);
    if (!source->alpha)
        png_set_add_alpha(png, 0xff, PNG_FILLER_AFTER);
    int passes = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    size_t stride = source->width * 4;
    if (png_get_bit_depth(png, info) != 8 || png_get_channels(png, info) != 4 ||
        png_get_rowbytes(png, info) != stride)
        return false;

    UInt8 *pixels;
    size_t size = stride * source->height;
    source->decoded = cg_provider_create_buffer(size, &pixels);
    if (!source->decoded)
        return false;
    for (int pass = 0; pass < passes; ++pass)
        for (size_t y = 0; y < source->height; ++y)
            png_read_row(png, pixels + y * stride, NULL);
    png_read_end(png, NULL);

    // Adam7 passes can revisit rows. Premultiply only after the last pass.
    if (source->alpha) {
        for (size_t i = 0; i < size; i += 4)
            for (int c = 0; c < 3; ++c)
                pixels[i+c] = (pixels[i+c] * pixels[i+3] + 127) / 255;
    }
    return true;
}

static CGImageRef create_png(CGDataProviderRef provider, bool interpolate, CGColorRenderingIntent intent)
{
    struct png_source source = {0};
    source.next = cg_provider_bytes(provider, &source.remaining);
    if (!source.next || source.remaining < 8 || png_sig_cmp(source.next, 0, 8))
        return NULL;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, fail_decode, ignore_warning);
    if (!png)
        return NULL;
    png_infop info = png_create_info_struct(png);
    bool ok = info && decode_png(png, info, &source);
    png_destroy_read_struct(&png, &info, NULL);
    CGImageRef image = NULL;
    if (ok) {
        CGBitmapInfo layout = kCGBitmapByteOrder32Big |
            (source.alpha ? kCGImageAlphaPremultipliedLast : kCGImageAlphaNoneSkipLast);
        image = CGImageCreate(source.width, source.height, 8, 32, source.width * 4, cg_device_rgb,
                              layout, source.decoded, NULL, interpolate, intent);
    }
    CGDataProviderRelease(source.decoded);
    return image;
}

CGImageRef CGImageCreateWithPNGDataProvider(CGDataProviderRef provider, const CGFloat *decode,
                                           bool interpolate, CGColorRenderingIntent intent)
{
    if (decode || intent < kCGRenderingIntentDefault || intent > kCGRenderingIntentSaturation ||
        !CGDataProviderRetain(provider))
        return NULL;
    CGImageRef image = create_png(provider, interpolate, intent);
    CGDataProviderRelease(provider);
    return image;
}
