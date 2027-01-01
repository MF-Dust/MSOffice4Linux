// Bitmap images, data providers and consumers for the standalone runner.
#define _POSIX_C_SOURCE 200809L
#include "coregraphics_internal.h"
#include "cf_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct sequential_source {
    CGDataProviderSequentialCallbacks callbacks;
    atomic_bool reading;
    CFDataRef snapshot;
};

struct CGDataProvider {
    struct cf_object base;
    void *info;
    const void *data;
    size_t size;
    CGDataProviderReleaseDataCallback release;
    struct sequential_source *stream;
    UInt8 storage[];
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

static void finalize_provider(void *obj)
{
    CGDataProviderRef provider = obj;
    struct sequential_source *stream = provider->stream;
    if (stream) {
        CFRelease(stream->snapshot);
        if (stream->callbacks.releaseInfo)
            stream->callbacks.releaseInfo(provider->info);
        free(stream);
    } else if (provider->release)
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
        provider->stream = NULL;
        cf_publish(&provider->base, CG_PROVIDER, finalize_provider);
    }
    return provider;
}

static void release_owner(void *info, const void *bytes, size_t size)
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
                                                              CFDataGetLength(owner), release_owner);
    if (!provider)
        CFRelease(owner);
    return provider;
}

CGDataProviderRef cg_provider_create_buffer(size_t size, UInt8 **bytes)
{
    if (size > PTRDIFF_MAX - sizeof(struct CGDataProvider))
        return NULL;
    CGDataProviderRef provider = malloc(sizeof(*provider) + size);
    if (!provider)
        return NULL;
    *bytes = provider->storage;
    provider->data = provider->storage;
    provider->size = size;
    provider->info = NULL;
    provider->release = NULL;
    provider->stream = NULL;
    cf_publish(&provider->base, CG_PROVIDER, NULL);
    return provider;
}

static CGDataProviderRef read_file_provider(int fd)
{
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0)
        return NULL;

    // Images keep a stable byte pointer, even if the file is later truncated.
    size_t remaining = st.st_size;
    UInt8 *bytes, extra;
    CGDataProviderRef provider = cg_provider_create_buffer(remaining, &bytes);
    if (!provider)
        return NULL;
    for (;;) {
        // Check for EOF even when the file reports a length of zero.
        ssize_t n = remaining ? read(fd, bytes, remaining) : read(fd, &extra, 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n == 0 && !remaining)
            return provider;
        if (n <= 0 || !remaining) {
            CGDataProviderRelease(provider);
            return NULL;
        }
        bytes += n;
        remaining -= n;
    }
}

CGDataProviderRef CGDataProviderCreateWithFilename(const char *filename)
{
    if (!filename)
        return NULL;
    // Avoid waiting for a FIFO writer before we can check the opened file.
    int fd;
    do {
        fd = open(filename, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0)
        return NULL;
    CGDataProviderRef provider = read_file_provider(fd);
    close(fd);
    return provider;
}

CGDataProviderRef CGDataProviderCreateWithURL(CFURLRef url)
{
    if (CFURLHasDirectoryPath(url))
        return NULL;
    CFURLRef absolute = CFURLCopyAbsoluteURL(url);
    CFStringRef path = CFURLCopyFileSystemPath(absolute, kCFURLPOSIXPathStyle);
    CFRelease(absolute);
    CGDataProviderRef provider = CGDataProviderCreateWithFilename(
        CFStringGetCStringPtr(path, kCFStringEncodingUTF8));
    CFRelease(path);
    return provider;
}

CGDataProviderRef CGDataProviderCreateSequential(void *info,
                                                 const CGDataProviderSequentialCallbacks *callbacks)
{
    if (!callbacks || callbacks->version || !callbacks->getBytes)
        return NULL;
    CGDataProviderRef provider = calloc(1, sizeof(*provider));
    if (!provider)
        return NULL;
    provider->stream = malloc(sizeof(*provider->stream));
    if (!provider->stream) {
        free(provider);
        return NULL;
    }
    provider->info = info;
    provider->stream->callbacks = *callbacks;
    provider->stream->snapshot = NULL;
    atomic_init(&provider->stream->reading, false);
    cf_publish(&provider->base, CG_PROVIDER, finalize_provider);
    return provider;
}

// This buffer stays private. An image can keep it directly, while CopyData
// exposes only an immutable copy. A short read is not EOF.
static CFDataRef read_stream(void *info, const CGDataProviderSequentialCallbacks *callbacks)
{
    CFMutableDataRef buffer = CFDataCreateMutable(NULL, 0);
    if (!buffer)
        return NULL;
    // A callback may start another provider on the same thread. Keep each
    // 64 KiB read buffer off the caller's stack.
    const size_t capacity = 65536;
    UInt8 *chunk = malloc(capacity);
    if (!chunk) {
        CFRelease(buffer);
        return NULL;
    }
    if (callbacks->rewind)
        callbacks->rewind(info);
    for (;;) {
        size_t n = callbacks->getBytes(info, chunk, capacity);
        if (!n)
            break;
        if (n > capacity || !cf_data_append(buffer, chunk, n)) {
            CFRelease(buffer);
            buffer = NULL;
            break;
        }
    }
    free(chunk);
    if (callbacks->rewind)
        callbacks->rewind(info);
    return buffer;
}

// Never block a guest callback on its own stream. Publish a stable pixel
// address only after a complete pass. Later copies cannot relocate it.
static bool prepare_stream(CGDataProviderRef provider)
{
    struct sequential_source *stream = provider->stream;
    if (atomic_exchange(&stream->reading, true))
        return false;
    if (!stream->snapshot) {
        CFDataRef data = read_stream(provider->info, &stream->callbacks);
        if (data) {
            stream->snapshot = data;
            provider->data = CFDataGetBytePtr(data);
            provider->size = CFDataGetLength(data);
        }
    }
    bool ready = stream->snapshot != NULL;
    atomic_store(&stream->reading, false);
    return ready;
}

const UInt8 *cg_provider_bytes(CGDataProviderRef provider, size_t *size)
{
    if (!cf_lookup(provider, CG_PROVIDER, false) || (provider->stream && !prepare_stream(provider)))
        return NULL;
    if (provider->size > PTRDIFF_MAX)
        return NULL;
    *size = provider->size;
    return provider->data;
}

static CFDataRef copy_stream(CGDataProviderRef provider)
{
    struct sequential_source *stream = provider->stream;
    if (atomic_exchange(&stream->reading, true))
        return NULL;
    // Image validation has already consumed a one-way source. Keep its
    // bytes available via CGImageGetDataProvider. Rewindable streams can
    // supply a fresh pass without disturbing the image's snapshot.
    bool cached = stream->snapshot && !stream->callbacks.rewind;
    CFDataRef data = cached ? stream->snapshot : read_stream(provider->info, &stream->callbacks);
    CFDataRef copy = CFDataCreateCopy(NULL, data);
    if (!cached)
        CFRelease(data);
    atomic_store(&stream->reading, false);
    return copy;
}

CFDataRef CGDataProviderCopyData(CGDataProviderRef provider)
{
    if (!CGDataProviderRetain(provider))
        return NULL;
    // Snapshot the full provider, including padding and any non-image bytes.
    CFDataRef data = NULL;
    if (provider->stream)
        data = copy_stream(provider);
    else if (provider->size <= PTRDIFF_MAX)
        data = CFDataCreate(NULL, provider->data, (CFIndex)provider->size);
    CGDataProviderRelease(provider);
    return data;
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
        !cg_valid_rgb32(info) || CGColorSpaceGetModel(space) != kCGColorSpaceModelRGB)
        return NULL;

    provider = CGDataProviderRetain(provider);
    if (!provider)
        return NULL;
    // A read callback may release either of the caller's references.
    if (!CGColorSpaceRetain(space)) {
        CGDataProviderRelease(provider);
        return NULL;
    }
    // The last row needs its pixels, but the provider may omit trailing padding.
    size_t required = (height - 1) * stride + width * 4;
    size_t size;
    const UInt8 *pixels = cg_provider_bytes(provider, &size);
    CGImageRef image = pixels && size >= required ? malloc(sizeof(*image)) : NULL;
    if (!image) {
        CGDataProviderRelease(provider);
        CGColorSpaceRelease(space);
        return NULL;
    }
    image->bitmap = (struct cg_bitmap){width, height, stride, space, info, provider,
                                      pixels, interpolate, intent};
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

static void release_crop(void *info, const void *pixels, size_t size)
{
    (void)size;
    free((void *)pixels);
    CGImageRelease(info);
}

CGImageRef CGImageCreateWithImageInRect(CGImageRef image, CGRect rect)
{
    const struct cg_bitmap *b = cg_image_bitmap(image);
    if (!b)
        return NULL;
    CGRect bounds = CGRectMake(0, 0, b->width, b->height);
    CGRect region = CGRectIntersection(CGRectIntegral(rect), bounds);
    if (CGRectIsEmpty(region))
        return NULL;

    size_t x = region.origin.x, y = region.origin.y;
    size_t width = region.size.width, height = region.size.height;
    // Check again in integers in case a very large dimension rounded up
    // on conversion to CGFloat. The parent's validated stride bounds all
    // products below, even if the final row has no padding.
    if (x >= b->width || y >= b->height || width > b->width - x || height > b->height - y)
        return NULL;
    size_t stride = width * 4, size = stride * height;
    if (size > PTRDIFF_MAX)
        return NULL;
    if (size == b->provider->size && stride == b->row_bytes && height == b->height)
        return CGImageRetain(image);

    // The first row is the top of the image, independent of any drawing
    // transform. A provider must not expose discarded columns as padding.
    const UInt8 *start = (const UInt8 *)b->pixels + y * b->row_bytes + x * 4;
    if (!CGImageRetain(image))
        return NULL;
    const UInt8 *data = start;
    CGDataProviderReleaseDataCallback release = release_owner;
    if (height > 1 && stride != b->row_bytes) {
        UInt8 *packed = malloc(size);
        if (!packed) {
            CGImageRelease(image);
            return NULL;
        }
        for (size_t row = 0; row < height; ++row)
            memcpy(packed + row * stride, start + row * b->row_bytes, stride);
        data = packed;
        release = release_crop;
    }
    // Copies and separately retained providers also keep the source alive.
    CGDataProviderRef p = CGDataProviderCreateWithData(image, data, size, release);
    if (!p) {
        release(image, data, size);
        return NULL;
    }
    CGImageRef crop = CGImageCreate(width, height, 8, 32, stride, b->space, b->info, p,
                                    NULL, b->interpolate, b->intent);
    CGDataProviderRelease(p);
    return crop;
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
extern bool cg_extra_is_mask(CGImageRef) __attribute__((weak));

bool CGImageIsMask(CGImageRef image)
{
    return cg_extra_is_mask ? cg_extra_is_mask(image) : false;
}

const CGFloat *CGImageGetDecode(CGImageRef image)
{
    (void)image;
    return NULL;
}
