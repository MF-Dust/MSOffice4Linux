// Standalone Core Graphics. A borrowed view is valid while the caller holds the image.
#pragma once
#include "include/CoreGraphics/CoreGraphics.h"

enum cg_alpha_mode { CG_PIXEL_STRAIGHT, CG_PIXEL_PREMULTIPLIED, CG_PIXEL_SKIP };

struct cg_pixel_layout {
    uint8_t index[4]; // memory offsets of R, G, B and alpha (or padding)
    enum cg_alpha_mode alpha;
};

bool cg_valid_rgb32(CGBitmapInfo info);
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
bool cg_is_device_rgb(CGColorSpaceRef space);

bool cg_transform_finite(CGAffineTransform t);
long double cg_determinant(CGAffineTransform t);
void cg_transform_corners(CGRect rect, CGAffineTransform t, CGPoint corners[4]);

// Send one chunk. A short write is returned to the caller without retrying.
size_t cg_consumer_write(CGDataConsumerRef, const void *bytes, size_t count);
