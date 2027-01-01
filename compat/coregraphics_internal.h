// Standalone Core Graphics. A borrowed view is valid while the caller holds the image.
#pragma once
#include "include/CoreGraphics/CoreGraphics.h"

enum cg_alpha_mode { CG_PIXEL_STRAIGHT, CG_PIXEL_PREMULTIPLIED, CG_PIXEL_SKIP };

struct cg_pixel_layout {
    uint8_t index[4]; // memory offsets of R, G, B and alpha (or padding)
    enum cg_alpha_mode alpha;
};

bool cg_valid_rgb32(CGBitmapInfo info);
bool cg_supported_bitmap_size(size_t width, size_t height);
// Only for previously validated four-channel formats.
struct cg_pixel_layout cg_layout(CGBitmapInfo info);

struct cg_bitmap {
    size_t width, height, row_bytes;
    CGColorSpaceRef space;
    CGBitmapInfo info;
    CGDataProviderRef provider;
    const void *pixels;
    bool interpolate;
    CGColorRenderingIntent intent;
};

const struct cg_bitmap *cg_image_bitmap(CGImageRef image);
// Pass a retained provider. First access may call guest code. The returned
// bytes stay valid until the provider is released.
const UInt8 *cg_provider_bytes(CGDataProviderRef, size_t *size);
// Only the creator may fill a new buffer before handing it to other code.
CGDataProviderRef cg_provider_create_buffer(size_t size, UInt8 **bytes);
// Compare two validated spaces. Device, generic and sRGB are distinct.
bool cg_same_color_space(CGColorSpaceRef, CGColorSpaceRef);
extern CGColorSpaceRef const cg_device_gray;
extern CGColorSpaceRef const cg_device_rgb;

// Copy and clamp gray+alpha or RGB+alpha. Return the index of alpha, or 0 on error.
size_t cg_read_components(CGColorSpaceRef, const CGFloat *components, CGFloat values[4]);

static inline CGFloat cg_unit(CGFloat value)
{
    return value < 0 ? 0 : value > 1 ? 1 : value;
}

bool cg_transform_finite(CGAffineTransform t);
long double cg_determinant(CGAffineTransform t);
void cg_transform_corners(CGRect rect, CGAffineTransform t, CGPoint corners[4]);

// Send one chunk. A short write is returned to the caller without retrying.
size_t cg_consumer_write(CGDataConsumerRef, const void *bytes, size_t count);
