// Standalone only. Darling owns its Core Foundation converters and CV plans.
#include "vimage_internal.h"
#include "coregraphics_internal.h"
#include <stdio.h>

struct vImageConverter {
    struct cg_pixel_layout src, dst;
    uint8_t background[3];
    CGColorSpaceRef src_space, dst_space;
};

static vImage_Error parse_layout(const vImage_CGImageFormat *format, struct cg_pixel_layout *layout)
{
    CGBitmapInfo info = format->bitmapInfo;
    unsigned alpha = info & kCGBitmapAlphaInfoMask;
    if (!format->bitsPerComponent || !format->bitsPerPixel || format->version ||
        format->renderingIntent < kCGRenderingIntentDefault ||
        format->renderingIntent > kCGRenderingIntentSaturation ||
        alpha > kCGImageAlphaNoneSkipFirst ||
        (info & ~(kCGBitmapAlphaInfoMask | kCGBitmapByteOrderMask | kCGBitmapFloatComponents)))
        return kvImageInvalidImageFormat;

    // The supported RGB spaces share component values here, without ICC conversion.
    if ((format->colorSpace && CGColorSpaceGetModel(format->colorSpace) != kCGColorSpaceModelRGB) ||
        format->decode || format->bitsPerComponent != 8)
        return kvImageUnsupportedConversion;
    if (info == kCGImageAlphaNone && format->bitsPerPixel == 24)
        return kvImageUnsupportedConversion;
    if (format->bitsPerPixel != 32 || !cg_valid_rgb32(info))
        return kvImageInvalidImageFormat;

    *layout = cg_layout(info);
    return kvImageNoError;
}

static vImage_Error report(const char *operation, vImage_Flags flags, vImage_Error error)
{
    if (error < 0 && (flags & kvImagePrintDiagnosticsToConsole))
        fprintf(stderr, "%s: error %ld\n", operation, error);
    return error;
}

static vImage_Error init_plan(struct vImageConverter *plan, const vImage_CGImageFormat *src,
                              const vImage_CGImageFormat *dst, const CGFloat *background)
{
    vImage_Error status = parse_layout(src, &plan->src);
    if (!status)
        status = parse_layout(dst, &plan->dst);
    if (!status && background && plan->src.alpha != CG_PIXEL_SKIP && plan->dst.alpha == CG_PIXEL_SKIP) {
        // The background is in RGB order regardless of how the pixel is stored.
        for (int c = 0; c < 3; ++c) {
            CGFloat value = background[c];
            if (!(value >= 0 && value <= 1))
                return kvImageInvalidParameter;
            plan->background[c] = (uint8_t)(value * 255 + 0.5);
        }
    }
    return status;
}

vImageConverterRef vImageConverter_CreateWithCGImageFormat(const vImage_CGImageFormat *src,
                                                          const vImage_CGImageFormat *dst,
                                                          const CGFloat *background,
                                                          vImage_Flags flags, vImage_Error *error)
{
    struct vImageConverter plan = {0};
    vImage_Error status;
    if (!src || !dst)
        status = kvImageNullPointerArgument;
    else if (flags & ~(kvImageDoNotTile | kvImagePrintDiagnosticsToConsole))
        status = kvImageUnknownFlagsBit;
    else
        status = init_plan(&plan, src, dst, background);
    vImageConverterRef converter = NULL;
    if (!status) {
        converter = malloc(sizeof(*converter));
        if (converter) {
            *converter = plan;
            converter->src_space = CGColorSpaceRetain(src->colorSpace);
            converter->dst_space = CGColorSpaceRetain(dst->colorSpace);
            if ((src->colorSpace && !converter->src_space) || (dst->colorSpace && !converter->dst_space)) {
                vImageConverter_Release(converter);
                converter = NULL;
                status = kvImageUnsupportedConversion;
            }
        } else
            status = kvImageMemoryAllocationError;
    }
    if (error)
        *error = status;
    report(__func__, flags, status);
    return converter;
}

void vImageConverter_Release(vImageConverterRef converter)
{
    if (!converter)
        return;
    CGColorSpaceRelease(converter->src_space);
    CGColorSpaceRelease(converter->dst_space);
    free(converter);
}

static uint8_t convert_channel(const struct vImageConverter *plan, int c, unsigned value, unsigned alpha)
{
    if (plan->src.alpha == plan->dst.alpha || alpha == 255)
        return value;
    if (plan->dst.alpha == CG_PIXEL_PREMULTIPLIED)
        return premultiply8(value, alpha);
    if (plan->dst.alpha == CG_PIXEL_STRAIGHT)
        return unpremultiply8(value, alpha);

    // Composite onto an opaque background with one rounding step. An
    // already premultiplied sample must not be multiplied by alpha again.
    if (!alpha)
        return plan->background[c];
    unsigned foreground = plan->src.alpha == CG_PIXEL_PREMULTIPLIED ? value * 255 : value * alpha;
    unsigned result = (foreground + plan->background[c] * (255 - alpha) + 127) / 255;
    return result > 255 ? 255 : result;
}

static void convert_pixels(const struct vImageConverter *converter, const vImage_Buffer *src,
                           const vImage_Buffer *dst)
{
    const struct cg_pixel_layout *s = &converter->src, *d = &converter->dst;
    for (size_t y = 0; y < dst->height; ++y) {
        const uint8_t *in = row(src, y);
        uint8_t *out = row(dst, y);
        for (size_t x = 0; x < dst->width; ++x, in += 4, out += 4) {
            unsigned alpha = s->alpha == CG_PIXEL_SKIP ? 255 : in[s->index[3]];
            Pixel_8888 pixel;
            for (int c = 0; c < 3; ++c)
                pixel[d->index[c]] = convert_channel(converter, c, in[s->index[c]], alpha);
            pixel[d->index[3]] = d->alpha == CG_PIXEL_SKIP ? 255 : alpha;
            memcpy(out, pixel, sizeof(pixel));
        }
    }
}

vImage_Error vImageConvert_AnyToAny(vImageConverterRef converter, const vImage_Buffer *input,
                                    const vImage_Buffer *dst, void *tempBuffer, vImage_Flags flags)
{
    (void)tempBuffer; // single pass, no workspace
    if (!converter || !input || !dst)
        return report(__func__, flags, kvImageNullPointerArgument);
    if (flags & ~(kvImageDoNotTile | kvImagePrintDiagnosticsToConsole | kvImageGetTempBufferSize))
        return report(__func__, flags, kvImageUnknownFlagsBit);
    if (dst->width > input->width || dst->height > input->height)
        return report(__func__, flags, kvImageRoiLargerThanInputBuffer);
    if (!dst->width || !dst->height)
        return kvImageNoError;
    if (flags & kvImageGetTempBufferSize) {
        vImage_Error err = validate_layout(input, 4);
        return report(__func__, flags, err ? err : validate_layout(dst, 4));
    }
    if (!input->data || !dst->data)
        return report(__func__, flags, kvImageInvalidParameter);

    void *snapshot = NULL;
    vImage_Buffer src = *input;
    vImage_Error err = prepare(&src, dst, 4, true, &snapshot);
    if (err)
        return report(__func__, flags, err);

    convert_pixels(converter, &src, dst);
    free(snapshot);
    return kvImageNoError;
}

static bool empty_format(const vImage_CGImageFormat *f)
{
    return !f->bitsPerComponent && !f->bitsPerPixel && !f->colorSpace && !f->bitmapInfo &&
           !f->version && !f->decode && !f->renderingIntent;
}

static vImage_Error allocate_image(vImage_Buffer *out, bool native_stride)
{
    // Native copies keep the original stride. For converted data follow the
    // 16/32/64 byte scanline sizing used by the transitional vImage framework.
    if (!native_stride) {
        size_t bytes = out->width * 4;
        if (bytes > SIZE_MAX - 63)
            return kvImageMemoryAllocationError;
        out->rowBytes = bytes <= 16 ? 16 : bytes < 32 ? 32 : (bytes + 63) & ~(size_t)63;
    }
    if (out->height > PTRDIFF_MAX / out->rowBytes)
        return kvImageMemoryAllocationError;
    size_t size = out->height * out->rowBytes;
    out->data = !native_stride && out->rowBytes >= 64 ? aligned_alloc(64, size) : malloc(size);
    return out->data ? kvImageNoError : kvImageMemoryAllocationError;
}

vImage_Error vImageBuffer_InitWithCGImage(vImage_Buffer *buf, vImage_CGImageFormat *format,
                                          const CGFloat *background, CGImageRef image, vImage_Flags flags)
{
    if (!buf || !format || !image)
        return report(__func__, flags, kvImageNullPointerArgument);
    bool reuse = flags & kvImageNoAllocate;
    if (!reuse)
        buf->data = NULL;
    if (flags & ~(kvImageNoAllocate | kvImagePrintDiagnosticsToConsole))
        return report(__func__, flags, kvImageUnknownFlagsBit);

    const struct cg_bitmap *bitmap = cg_image_bitmap(image);
    if (!bitmap)
        return report(__func__, flags, kvImageInvalidImageObject);
    vImage_CGImageFormat native = {8, 32, bitmap->space, bitmap->info, 0, NULL, bitmap->intent};
    bool infer = empty_format(format);
    const vImage_CGImageFormat *target = infer ? &native : format;
    CGBitmapInfo info = target->bitmapInfo;
    uint32_t bits = target->bitsPerComponent;
    if ((info & ~(kCGBitmapAlphaInfoMask | kCGBitmapByteOrderMask | kCGBitmapFloatComponents)) ||
        (info & kCGBitmapAlphaInfoMask) > kCGImageAlphaOnly ||
        (bits != 0 && bits != 1 && bits != 2 && bits != 4 && bits != 5 && bits != 8 &&
         bits != 12 && bits != 16 && bits != 32))
        return report(__func__, flags, kvImageInvalidParameter);
    if (bits == 12)
        return report(__func__, flags, kvImageInvalidImageFormat);

    // Borrow both formats for this call only. A stack plan also lets the
    // no-allocation path convert without constructing a heap converter.
    struct vImageConverter plan = {0};
    vImage_Error error = init_plan(&plan, &native, target, background);
    if (error)
        return report(__func__, flags, error);
    bool copy = native.bitmapInfo == info;
    vImage_Buffer src = {(void *)bitmap->pixels, bitmap->height, bitmap->width, bitmap->row_bytes};
    vImage_Buffer out = {NULL, src.height, src.width, src.rowBytes};
    size_t bytes = src.width * 4;
    if (reuse) {
        out.data = buf->data;
        out.rowBytes = buf->rowBytes;
        error = validate(&out, 4);
        if (error)
            return report(__func__, flags, error);
        // The provider lends immutable data. Do not overwrite it or secretly
        // allocate a snapshot. The last row may end at its last pixel.
        uintptr_t a = (uintptr_t)src.data, b = (uintptr_t)out.data;
        if (a + (src.height - 1) * src.rowBytes + bytes > b &&
            b + (out.height - 1) * out.rowBytes + bytes > a)
            return report(__func__, flags, kvImageOutOfPlaceOperationRequired);
    } else {
        // For stride selection only, the transitional framework groups
        // unspecified RGB with device RGB. Pixel values are unaffected.
        CGColorSpaceRef space = target->colorSpace ? target->colorSpace : cg_device_rgb;
        bool native_stride = copy && cg_same_color_space(native.colorSpace, space);
        error = allocate_image(&out, native_stride);
        if (error)
            return report(__func__, flags, error);
    }

    if (infer) {
        native.colorSpace = CGColorSpaceRetain(native.colorSpace);
        if (!native.colorSpace) {
            if (!reuse)
                free(out.data);
            return report(__func__, flags, kvImageInvalidImageObject);
        }
        *format = native;
    }
    if (copy) {
        for (size_t y = 0; y < out.height; ++y)
            memcpy(row(&out, y), row(&src, y), bytes);
    } else {
        convert_pixels(&plan, &src, &out);
    }
    *buf = out;
    return kvImageNoError;
}
