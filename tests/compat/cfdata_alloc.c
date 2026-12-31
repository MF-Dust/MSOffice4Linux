// Native link-time allocation failures. No hooks in the runner or guest ABI.
#include "coregraphics_internal.h"
#include <cairo.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int fail_at;
static bool fail_surface, fail_path;
cairo_path_t *__real_cairo_copy_path(cairo_t *);

cairo_path_t *__wrap_cairo_copy_path(cairo_t *cr)
{
    cairo_path_t *path = __real_cairo_copy_path(cr);
    if (fail_path)
        path->status = CAIRO_STATUS_NO_MEMORY;
    return path;
}

cairo_surface_t *__real_cairo_image_surface_create(cairo_format_t, int, int);

cairo_surface_t *__wrap_cairo_image_surface_create(cairo_format_t format, int width, int height)
{
    // Cairo returns an error surface on failure. Force that path without
    // allocating a large image or modifying the backend.
    return __real_cairo_image_surface_create(format, fail_surface ? -1 : width, height);
}

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);

static int should_fail(void)
{
    return fail_at > 0 && --fail_at == 0;
}

void *__wrap_malloc(size_t size)
{
    return should_fail() ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    return should_fail() ? NULL : __real_calloc(count, size);
}

void *__wrap_realloc(void *ptr, size_t size)
{
    return should_fail() ? NULL : __real_realloc(ptr, size);
}

static size_t put_bytes(void *info, const void *bytes, size_t count)
{
    (void)info;
    (void)bytes;
    return count;
}

static void released(void *info)
{
    ++*(int *)info;
}

static int test_consumer(void)
{
    int releases = 0;
    const CGDataConsumerCallbacks callbacks = {put_bytes, released};
    fail_at = 1;
    REQUIRE(!CGDataConsumerCreate(&releases, &callbacks) && !fail_at && !releases);
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    fail_at = 1;
    REQUIRE(!CGDataConsumerCreateWithCFData(data) && !fail_at && CFGetRetainCount(data) == 1);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    UInt8 bytes[32];
    memset(bytes, 42, sizeof(bytes));
    REQUIRE(consumer);
    fail_at = 1;
    REQUIRE(!cg_consumer_write(consumer, bytes, 32) && !fail_at && !CFDataGetLength(data));
    REQUIRE(cg_consumer_write(consumer, bytes, 32) == 32);
    const UInt8 *ptr = CFDataGetBytePtr(data);
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!cg_consumer_write(consumer, ptr, 32) && !fail_at);
        REQUIRE(CFGetRetainCount(consumer) == 1 && CFGetRetainCount(data) == 2);
        REQUIRE(CFDataGetLength(data) == 32 && CFDataGetBytePtr(data) == ptr);
        REQUIRE(!memcmp(ptr, bytes, 32));
    }
    REQUIRE(cg_consumer_write(consumer, ptr, 32) == 32 && CFDataGetLength(data) == 64);
    REQUIRE(!memcmp(CFDataGetBytePtr(data) + 32, bytes, 32));
    CGDataConsumerRelease(consumer);
    REQUIRE(CFGetRetainCount(data) == 1);
    CFRelease(data);
    return 0;
}

static int test_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    CFDataAppendBytes(data, (const UInt8 *)"pre", 3);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer);
    // Walk every allocation in our code through the final destination append.
    // The first run without an injected failure has to produce a complete PDF.
    int n;
    for (n = 1; n <= 64; ++n) {
        fail_at = n;
        CGContextRef context = CGPDFContextCreate(consumer, NULL, NULL);
        if (context) {
            for (int i = 0; i < 2; ++i) {
                CGContextBeginPage(context, NULL);
                CGContextSetLineDash(context, 0, (CGFloat[]){1, 2}, 2);
                CGContextClipToRect(context, CGRectMake(1, 1, 500, 500));
                // Force both the initial stack allocation and later growth.
                for (int j = 0; j < 17; ++j) {
                    CGContextSaveGState(context);
                    CGContextTranslateCTM(context, 1, 2);
                }
                CGContextSetLineDash(context, 1, (CGFloat[]){4}, 1);
                CGContextAddRect(context, CGRectMake(0, 0, 150, 80));
                CGContextClip(context);
                // Also fail each workspace allocation for combined clips.
                CGContextClipToRects(context, (CGRect[]){{{1,1},{40,70}}, {{60,1},{80,70}}}, 2);
                CGContextStrokeRect(context, CGRectMake(20, 20, 120, 60));
                CGContextFillRect(context, CGRectMake(i, i, 40, 50));
                for (int j = 0; j < 17; ++j)
                    CGContextRestoreGState(context);
                CGContextEndPage(context);
            }
            CGPDFContextClose(context);
            CGContextRelease(context);
        }
        REQUIRE(CFGetRetainCount(consumer) == 1 && CFGetRetainCount(data) == 2);
        REQUIRE(!memcmp(CFDataGetBytePtr(data), "pre", 3));
        if (fail_at)
            break;
        REQUIRE(CFDataGetLength(data) == 3);
    }
    fail_at = 0;
    REQUIRE(n > 4 && n <= 64 && CFDataGetLength(data) > 14);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    REQUIRE(!memcmp(bytes + 3, "%PDF-", 5));
    REQUIRE(!memcmp(bytes + CFDataGetLength(data) - 6, "%%EOF\n", 6));
    CGDataConsumerRelease(consumer);
    CFRelease(data);
    return 0;
}

static void count_release(void *info, void *pixels)
{
    if (pixels)
        ++*(int *)info;
}

static int test_clip(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    REQUIRE(space && sink);
    CGRect box = CGRectMake(0, 0, 2, 1);
    for (int mode = 0; mode < 4; ++mode) {
        UInt8 pixels[8] = {0};
        CGContextRef c = CGBitmapContextCreate(pixels, 2, 1, 8, 8, space, kCGImageAlphaPremultipliedLast);
        REQUIRE(c);
        CGContextSaveGState(c);
        if (mode < 2) {
            // The transformed corners and the first clip-stack allocation.
            fail_at = mode+1;
            CGContextClipToRect(c, box);
            REQUIRE(!fail_at);
        } else {
            CGContextAddRect(c, box);
            fail_path = mode == 2;
            fail_at = mode == 3;
            CGContextEOClip(c);
            fail_path = false;
            REQUIRE(!fail_at);
        }
        CGContextRestoreGState(c);
        CGContextFillRect(c, box);
        REQUIRE(!CGBitmapContextCreateImage(c) && !memcmp(pixels, (UInt8[8]){0}, 8));
        CGContextRelease(c);
    }
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    REQUIRE(c);
    CGContextBeginPage(c, NULL);
    CGContextFillRect(c, box);
    CGContextAddRect(c, box);
    CGContextClip(c);
    for (int i = 1; i <= 2; ++i) {
        // A query can be retried without changing the clip or pending path.
        CGContextMoveToPoint(c, 0, 0);
        fail_at = i;
        REQUIRE(CGRectIsNull(CGContextGetClipBoundingBox(c)) && !fail_at);
        REQUIRE(!CGContextIsPathEmpty(c) && CGContextGetClipBoundingBox(c).size.width == 2);
    }
    fail_path = true;
    CGContextClip(c);
    fail_path = false;
    CGContextRelease(c);
    REQUIRE(!CFDataGetLength(data));
    CGDataConsumerRelease(sink);
    CFRelease(data);
    CGColorSpaceRelease(space);
    return 0;
}

static int test_bitmap(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    const CGBitmapInfo rgba = kCGImageAlphaPremultipliedLast;
    UInt8 bytes[9] = {0};
    int releases = 0;
    REQUIRE(space);
    fail_at = 1;
    REQUIRE(!CGBitmapContextCreateWithData(bytes, 2, 1, 8, 9, space, rgba, count_release, &releases));
    REQUIRE(!fail_at && releases == 1 && CFGetRetainCount(space) == 1);
    fail_surface = true;
    REQUIRE(!CGBitmapContextCreateWithData(bytes, 2, 1, 8, 9, space, rgba, count_release, &releases));
    REQUIRE(releases == 2 && CFGetRetainCount(space) == 1);
    fail_surface = false;
    releases = 0;
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!CGBitmapContextCreateWithData(NULL, 2, 1, 8, 0, space, rgba, count_release, &releases));
        REQUIRE(!fail_at && !releases && CFGetRetainCount(space) == 1);
    }
    CGContextRef dashed = CGBitmapContextCreate(bytes, 2, 1, 8, 9, space, rgba);
    REQUIRE(dashed);
    CGContextSetLineDash(dashed, 0, (CGFloat[]){1, 1}, 2);
    CGContextSaveGState(dashed);
    fail_at = 1;
    CGContextSetLineDash(dashed, 0, (CGFloat[]){2}, 1);
    REQUIRE(!fail_at);
    CGContextRestoreGState(dashed);
    CGContextStrokeRect(dashed, CGRectMake(0, 0, 2, 1));
    REQUIRE(!CGBitmapContextCreateImage(dashed) && !memcmp(bytes, (UInt8[9]){0}, 9));
    CGContextRelease(dashed);
    REQUIRE(CFGetRetainCount(space) == 1);
    CGContextRef c = CGBitmapContextCreateWithData(bytes, 2, 1, 8, 9, space, rgba, count_release, &releases);
    REQUIRE(c);
    CGContextFillRect(c, CGRectMake(0, 0, 2, 1));
    for (int n = 1; n <= 3; ++n) {
        // Snapshot bytes, provider, image. Failure must be retryable.
        fail_at = n;
        REQUIRE(!CGBitmapContextCreateImage(c) && !fail_at && !releases);
        REQUIRE(CFGetRetainCount(space) == 2 && CGBitmapContextGetData(c) == bytes);
        REQUIRE(!memcmp(bytes, (UInt8[]){0,0,0,255,0,0,0,255,0}, sizeof(bytes)));
    }
    CGImageRef image = CGBitmapContextCreateImage(c);
    REQUIRE(image);
    fail_at = 1;
    CGContextSaveGState(c);
    REQUIRE(!fail_at);
    CGContextClearRect(c, CGRectMake(0, 0, 2, 1));
    REQUIRE(!CGBitmapContextCreateImage(c) && bytes[3] == 255 && bytes[7] == 255);
    CGContextRelease(c);
    REQUIRE(releases == 1 && CFGetRetainCount(space) == 2);
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGContextRef pdf = CGPDFContextCreate(sink, NULL, NULL);
    CGContextRef dest = CGBitmapContextCreate(NULL, 2, 1, 8, 0, space, rgba);
    REQUIRE(pdf && dest);
    CGContextBeginPage(pdf, NULL);
    CGContextFillRect(pdf, CGRectMake(0, 0, 10, 10));
    fail_surface = true;
    CGContextDrawImage(pdf, CGRectMake(0, 0, 2, 1), image);
    CGContextDrawImage(dest, CGRectMake(0, 0, 2, 1), image);
    fail_surface = false;
    CGContextRelease(pdf);
    REQUIRE(!CFDataGetLength(data) && !CGBitmapContextCreateImage(dest));
    CGContextRelease(dest);

    // Preserve a pending path around a page flip or an image clip. If that
    // copy fails, suppress all output and release the temporary image.
    pdf = CGPDFContextCreate(sink, NULL, NULL);
    dest = CGBitmapContextCreate(NULL, 2, 1, 8, 0, space, rgba);
    REQUIRE(pdf && dest);
    CGContextMoveToPoint(pdf, 0, 0);
    CGContextMoveToPoint(dest, 0, 0);
    fail_path = true;
    CGContextBeginPage(pdf, NULL);
    CGContextDrawImage(dest, CGRectMake(0, 0, 2, 1), image);
    fail_path = false;
    CGContextRelease(pdf);
    REQUIRE(!CFDataGetLength(data) && !CGBitmapContextCreateImage(dest));
    CGContextRelease(dest);
    CGDataConsumerRelease(sink);
    CFRelease(data);
    CGImageRelease(image);
    REQUIRE(releases == 1 && CFGetRetainCount(space) == 1);
    CGColorSpaceRelease(space);
    return 0;
}

int main(void)
{
    if (test_consumer() || test_pdf() || test_bitmap() || test_clip())
        return 1;
    const UInt8 input[] = {1, 0, 3, 4};
    CFDataRef source = CFDataCreate(NULL, input, 4);
    CFMutableDataRef data = CFDataCreateMutableCopy(NULL, 0, source);
    CFRelease(source);
    REQUIRE(data);
    UInt8 *bytes = CFDataGetMutableBytePtr(data);
    REQUIRE(bytes);
    for (int n = 1; n <= 2; ++n) {
        // Object then storage, and snapshot then provider.
        fail_at = n;
        REQUIRE(!CFDataCreateMutableCopy(NULL, 16, data) && !fail_at);
        fail_at = n;
        REQUIRE(!CGDataProviderCreateWithCFData(data) && !fail_at);
        // Self-replacement needs both a temporary copy and a larger buffer.
        fail_at = n;
        CFDataReplaceBytes(data, CFRangeMake(1, 1), bytes, 4);
        REQUIRE(!fail_at && CFGetRetainCount(data) == 1 && CFDataGetLength(data) == 4);
        REQUIRE(CFDataGetBytePtr(data) == bytes && !memcmp(bytes, input, 4));
    }
    fail_at = 1;
    CFDataIncreaseLength(data, 4096);
    REQUIRE(!fail_at && CFDataGetLength(data) == 4);
    REQUIRE(CFDataGetBytePtr(data) == bytes && !memcmp(bytes, input, 4));
    CFDataReplaceBytes(data, CFRangeMake(1, 1), bytes, 4);
    REQUIRE(CFDataGetLength(data) == 7);
    REQUIRE(!memcmp(CFDataGetBytePtr(data), (UInt8[]){1, 1, 0, 3, 4, 3, 4}, 7));
    CFRelease(data);
    printf("PASS cfdata_alloc\n");
    return 0;
}
