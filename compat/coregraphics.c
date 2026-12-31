// Bitmap images, data providers and consumers for the standalone runner.
#include "coregraphics_internal.h"
#include "cf_internal.h"
#include <limits.h>
#include <stdlib.h>

struct CGColorSpace {
    struct cf_object base;
    CFStringRef name;
};

struct CGDataProvider {
    struct cf_object base;
    void *info;
    const void *data;
    size_t size;
    CGDataProviderReleaseDataCallback release;
};

struct CGDataConsumer {
    struct cf_object base;
    void *info;
    CGDataConsumerCallbacks callbacks;
};

struct CGImage {
    struct cf_object base;
    struct cg_bitmap bitmap;
};

// The only recognized name is the framework's own constant. No external
// CFString is interpreted as a C string.
static const char srgb_name[] = "kCGColorSpaceSRGB";
const CFStringRef kCGColorSpaceSRGB = (CFStringRef)srgb_name;

static CGColorSpaceRef create_rgb(CFStringRef name)
{
    CGColorSpaceRef space = malloc(sizeof(*space));
    if (space) {
        space->name = name;
        cf_publish(&space->base, CG_SPACE, NULL);
    }
    return space;
}

CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void)
{
    return create_rgb(NULL);
}

CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef name)
{
    return name == kCGColorSpaceSRGB ? create_rgb(name) : NULL;
}

CGColorSpaceRef CGColorSpaceRetain(CGColorSpaceRef space)
{
    return cf_lookup(space, CG_SPACE, true);
}

void CGColorSpaceRelease(CGColorSpaceRef space)
{
    cf_release(space, CG_SPACE);
}

CGColorSpaceModel CGColorSpaceGetModel(CGColorSpaceRef space)
{
    return cf_lookup(space, CG_SPACE, false) ? kCGColorSpaceModelRGB : kCGColorSpaceModelUnknown;
}

size_t CGColorSpaceGetNumberOfComponents(CGColorSpaceRef space)
{
    return CGColorSpaceGetModel(space) == kCGColorSpaceModelRGB ? 3 : 0;
}

bool cg_is_device_rgb(CGColorSpaceRef space)
{
    return cf_lookup(space, CG_SPACE, false) && !space->name;
}

static void finalize_provider(void *obj)
{
    CGDataProviderRef provider = obj;
    if (provider->release)
        provider->release(provider->info, provider->data, provider->size);
}

CGDataProviderRef CGDataProviderCreateWithData(void *info, const void *data, size_t size,
                                               CGDataProviderReleaseDataCallback release)
{
    if (!data || size > UINTPTR_MAX - (uintptr_t)data)
        return NULL;
    CGDataProviderRef provider = malloc(sizeof(*provider));
    if (provider) {
        provider->info = info;
        provider->data = data;
        provider->size = size;
        provider->release = release;
        cf_publish(&provider->base, CG_PROVIDER, finalize_provider);
    }
    return provider;
}

static void release_cf_data(void *info, const void *bytes, size_t size)
{
    (void)bytes;
    (void)size;
    CFRelease(info);
}

CGDataProviderRef CGDataProviderCreateWithCFData(CFDataRef data)
{
    // Providers and images cache this byte address for their entire lifetime.
    CFDataRef owner = cf_data_snapshot(data);
    if (!owner)
        return NULL;
    CGDataProviderRef provider = CGDataProviderCreateWithData((void *)owner, CFDataGetBytePtr(owner),
                                                              CFDataGetLength(owner), release_cf_data);
    if (!provider)
        CFRelease(owner);
    return provider;
}

CFDataRef CGDataProviderCopyData(CGDataProviderRef provider)
{
    if (!cf_lookup(provider, CG_PROVIDER, false) || provider->size > LONG_MAX)
        return NULL;
    // Snapshot the full provider, including padding and any non-image bytes.
    return CFDataCreate(NULL, provider->data, (CFIndex)provider->size);
}

CGDataProviderRef CGDataProviderRetain(CGDataProviderRef provider)
{
    return cf_lookup(provider, CG_PROVIDER, true);
}

void CGDataProviderRelease(CGDataProviderRef provider)
{
    cf_release(provider, CG_PROVIDER);
}

static void finalize_consumer(void *obj)
{
    CGDataConsumerRef consumer = obj;
    if (consumer->callbacks.releaseConsumer)
        consumer->callbacks.releaseConsumer(consumer->info);
}

CGDataConsumerRef CGDataConsumerCreate(void *info, const CGDataConsumerCallbacks *callbacks)
{
    if (!callbacks || !callbacks->putBytes)
        return NULL;
    CGDataConsumerRef consumer = malloc(sizeof(*consumer));
    if (consumer) {
        consumer->info = info;
        consumer->callbacks = *callbacks;
        cf_publish(&consumer->base, CG_CONSUMER, finalize_consumer);
    }
    return consumer;
}

static size_t append_data(void *info, const void *bytes, size_t count)
{
    return count <= LONG_MAX && cf_data_append(info, bytes, (CFIndex)count) ? count : 0;
}

static void release_destination(void *info)
{
    CFRelease(info);
}

CGDataConsumerRef CGDataConsumerCreateWithCFData(CFMutableDataRef data)
{
    // An empty growable buffer is writable even before it has a byte pointer.
    if (!cf_data_is_mutable(data) || !CFRetain(data))
        return NULL;
    const CGDataConsumerCallbacks callbacks = {append_data, release_destination};
    CGDataConsumerRef consumer = CGDataConsumerCreate(data, &callbacks);
    if (!consumer)
        CFRelease(data);
    return consumer;
}

CGDataConsumerRef CGDataConsumerRetain(CGDataConsumerRef consumer)
{
    return cf_lookup(consumer, CG_CONSUMER, true);
}

void CGDataConsumerRelease(CGDataConsumerRef consumer)
{
    cf_release(consumer, CG_CONSUMER);
}

CFTypeID CGDataConsumerGetTypeID(void)
{
    return CG_CONSUMER;
}

size_t cg_consumer_write(CGDataConsumerRef consumer, const void *bytes, size_t count)
{
    if (!bytes || !count || count > UINTPTR_MAX - (uintptr_t)bytes || !CGDataConsumerRetain(consumer))
        return 0;
    // Keep info alive if the callback drops the caller's last reference.
    size_t written = consumer->callbacks.putBytes(consumer->info, bytes, count);
    CGDataConsumerRelease(consumer);
    return written <= count ? written : 0;
}

bool cg_valid_rgb32(CGBitmapInfo info)
{
    unsigned alpha = info & kCGBitmapAlphaInfoMask;
    unsigned order = info & kCGBitmapByteOrderMask;
    return !(info & ~(kCGBitmapAlphaInfoMask | kCGBitmapByteOrderMask)) &&
           alpha >= kCGImageAlphaPremultipliedLast && alpha <= kCGImageAlphaNoneSkipFirst &&
           (order == kCGBitmapByteOrderDefault || order == kCGBitmapByteOrder32Little ||
            order == kCGBitmapByteOrder32Big);
}

struct cg_pixel_layout cg_layout(CGBitmapInfo info)
{
    struct cg_pixel_layout layout;
    unsigned alpha = info & kCGBitmapAlphaInfoMask;
    unsigned order = info & kCGBitmapByteOrderMask;
    bool first = alpha == kCGImageAlphaFirst || alpha == kCGImageAlphaPremultipliedFirst ||
                 alpha == kCGImageAlphaNoneSkipFirst;
    layout.alpha = CG_PIXEL_STRAIGHT;
    if (alpha == kCGImageAlphaPremultipliedFirst || alpha == kCGImageAlphaPremultipliedLast)
        layout.alpha = CG_PIXEL_PREMULTIPLIED;
    else if (alpha == kCGImageAlphaNoneSkipFirst || alpha == kCGImageAlphaNoneSkipLast)
        layout.alpha = CG_PIXEL_SKIP;

    // Little endian reverses the whole 32-bit pixel, including its alpha byte.
    for (unsigned c = 0; c < 4; ++c) {
        unsigned pos = first ? (c + 1) % 4 : c;
        layout.index[c] = order == kCGBitmapByteOrder32Little ? 3 - pos : pos;
    }
    return layout;
}

static void finalize_image(void *obj)
{
    CGImageRef image = obj;
    CGDataProviderRelease(image->bitmap.provider);
    CGColorSpaceRelease(image->bitmap.space);
}

CGImageRef CGImageCreate(size_t width, size_t height, size_t bpc, size_t bpp,
                         size_t stride, CGColorSpaceRef space, CGBitmapInfo info,
                         CGDataProviderRef provider, const CGFloat *decode,
                         bool interpolate, CGColorRenderingIntent intent)
{
    if (!width || !height || width > stride / 4 || height > SIZE_MAX / stride ||
        bpc != 8 || bpp != 32 || decode ||
        intent < kCGRenderingIntentDefault || intent > kCGRenderingIntentSaturation ||
        !cg_valid_rgb32(info))
        return NULL;

    provider = CGDataProviderRetain(provider);
    if (!provider)
        return NULL;
    // The last row needs its pixels, but the provider may omit trailing padding.
    size_t required = (height - 1) * stride + width * 4;
    if (required > provider->size || !CGColorSpaceRetain(space)) {
        CGDataProviderRelease(provider);
        return NULL;
    }
    CGImageRef image = malloc(sizeof(*image));
    if (!image) {
        CGDataProviderRelease(provider);
        CGColorSpaceRelease(space);
        return NULL;
    }
    image->bitmap = (struct cg_bitmap){width, height, stride, space, info, provider,
                                      provider->data, interpolate, intent};
    cf_publish(&image->base, CG_IMAGE, finalize_image);
    return image;
}

CGImageRef CGImageRetain(CGImageRef image)
{
    return cf_lookup(image, CG_IMAGE, true);
}

void CGImageRelease(CGImageRef image)
{
    cf_release(image, CG_IMAGE);
}

const struct cg_bitmap *cg_image_bitmap(CGImageRef image)
{
    return cf_lookup(image, CG_IMAGE, false) ? &image->bitmap : NULL;
}

CGImageRef CGImageCreateCopy(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    if (!b)
        return NULL;
    return CGImageCreate(b->width, b->height, 8, 32, b->row_bytes, b->space, b->info,
                         b->provider, NULL, b->interpolate, b->intent);
}

size_t CGImageGetWidth(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->width : 0;
}

size_t CGImageGetHeight(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->height : 0;
}

size_t CGImageGetBytesPerRow(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->row_bytes : 0;
}

size_t CGImageGetBitsPerComponent(CGImageRef image)
{
    return cg_image_bitmap(image) ? 8 : 0;
}

size_t CGImageGetBitsPerPixel(CGImageRef image)
{
    return cg_image_bitmap(image) ? 32 : 0;
}

CGColorSpaceRef CGImageGetColorSpace(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->space : NULL;
}

CGDataProviderRef CGImageGetDataProvider(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->provider : NULL;
}

CGBitmapInfo CGImageGetBitmapInfo(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->info : 0;
}

CGImageAlphaInfo CGImageGetAlphaInfo(CGImageRef image)
{
    return CGImageGetBitmapInfo(image) & kCGBitmapAlphaInfoMask;
}

bool CGImageGetShouldInterpolate(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b && b->interpolate;
}

CGColorRenderingIntent CGImageGetRenderingIntent(CGImageRef image)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    return b ? b->intent : kCGRenderingIntentDefault;
}

// Creation currently excludes masks and non-default decode arrays.
bool CGImageIsMask(CGImageRef image)
{
    (void)image;
    return false;
}

const CGFloat *CGImageGetDecode(CGImageRef image)
{
    (void)image;
    return NULL;
}
