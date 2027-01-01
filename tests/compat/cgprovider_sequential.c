// Callbacks run in the Mach-O guest, including during provider destruction.
#include <Accelerate/Accelerate.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

typedef CGDataProviderSequentialCallbacks Callbacks;
_Static_assert(sizeof(Callbacks) == 40 && sizeof(off_t) == 8, "Darwin x86_64 ABI");
_Static_assert(offsetof(Callbacks, version) == 0 && sizeof(((Callbacks *)0)->version) == 4 &&
               offsetof(Callbacks, getBytes) == 8 && offsetof(Callbacks, skipForward) == 16 &&
               offsetof(Callbacks, rewind) == 24 && offsetof(Callbacks, releaseInfo) == 32,
               "sequential callback layout");

struct stream {
    const UInt8 *bytes;
    size_t size, offset;
    int reads, rewinds, skips, eof, releases;
    bool overreport, drop, nested, failed;
    CGDataProviderRef provider;
    CGColorSpaceRef space;
};

static void reenter(struct stream *s)
{
    if (!s->drop || s->nested)
        return;
    s->nested = true;
    // Drop the external references. The outer operation must still own its
    // inputs, and a nested request must not consume the same stream.
    CGDataProviderRelease(s->provider);
    CGColorSpaceRelease(s->space);
    if (s->releases || !CFGetRetainCount(s->provider) || CGDataProviderCopyData(s->provider) ||
        CGImageCreateWithPNGDataProvider(s->provider, NULL, false, 0))
        s->failed = true;
}

static size_t get_bytes(void *info, void *out, size_t count)
{
    struct stream *s = info;
    reenter(s);
    ++s->reads;
    if (!count || !out || s->releases) {
        s->failed = true;
        return 0;
    }
    if (s->overreport && s->offset)
        return count + 1;
    size_t n = s->size - s->offset;
    if (!n) {
        ++s->eof;
        return 0;
    }
    if (n > 37)
        n = 37;
    if (n > count)
        n = count;
    memcpy(out, s->bytes + s->offset, n);
    s->offset += n;
    return n;
}

static off_t skip(void *info, off_t count)
{
    (void)count;
    ++((struct stream *)info)->skips;
    return 0;
}

static void reset(void *info)
{
    struct stream *s = info;
    reenter(s);
    s->offset = 0;
    ++s->rewinds;
}

static void release_info(void *info)
{
    struct stream *s = info;
    ++s->releases;
    if (CFGetRetainCount(s->provider) || CGDataProviderCopyData(s->provider))
        s->failed = true;
}

static CGDataProviderRef create(struct stream *s, bool rewindable)
{
    Callbacks callbacks = {0, get_bytes, skip, rewindable ? reset : NULL, release_info};
    s->provider = CGDataProviderCreateSequential(s, &callbacks);
    memset(&callbacks, 0, sizeof(callbacks));
    return s->provider;
}

static size_t empty(void *info, void *out, size_t count)
{
    return !info && out && count ? 0 : (size_t)-1;
}

static int test_edges(void)
{
    struct stream s = {0};
    Callbacks callbacks = {1, get_bytes, NULL, NULL, release_info};
    REQUIRE(!CGDataProviderCreateSequential(&s, NULL));
    REQUIRE(!CGDataProviderCreateSequential(&s, &callbacks));
    callbacks.version = 0;
    callbacks.getBytes = NULL;
    REQUIRE(!CGDataProviderCreateSequential(&s, &callbacks) && !s.releases);
    CGDataProviderRef p = create(&s, true);
    REQUIRE(p && !s.reads && !s.rewinds && CGDataProviderRetain(p) == p);
    CFRelease(p);
    REQUIRE(!s.releases);
    CGDataProviderRelease(p);
    REQUIRE(s.releases == 1 && !s.reads && !s.rewinds && !s.failed);

    callbacks = (Callbacks){.getBytes = empty};
    p = CGDataProviderCreateSequential(NULL, &callbacks);
    CFDataRef data = CGDataProviderCopyData(p);
    CGDataProviderRelease(p);
    REQUIRE(data && CFDataGetLength(data) == 0);
    CFRelease(data);

    s = (struct stream){.bytes = (UInt8[]){9, 0, 7}, .size = 3, .overreport = true};
    p = create(&s, true);
    REQUIRE(p && !CGDataProviderCopyData(p) && !s.offset && !s.releases);
    s.overreport = false;
    data = CGDataProviderCopyData(p);
    CFRelease(p);
    REQUIRE(data && CFDataGetLength(data) == 3 && !memcmp(CFDataGetBytePtr(data), s.bytes, 3));
    REQUIRE(s.releases == 1 && !s.failed);
    CFRelease(data);
    return 0;
}

static int test_passes(void)
{
    static UInt8 bytes[65539];
    for (size_t i = 0; i < sizeof(bytes); ++i)
        bytes[i] = (UInt8)i;
    for (int rewindable = 0; rewindable <= 1; ++rewindable) {
        struct stream s = {.bytes = bytes, .size = sizeof(bytes)};
        CGDataProviderRef p = create(&s, rewindable);
        REQUIRE(p && !s.reads && !s.rewinds && CFGetRetainCount(p) == 1);
        s.offset = rewindable ? 3 : 0;
        CFDataRef first = CGDataProviderCopyData(p);
        REQUIRE(first && CFDataGetLength(first) == sizeof(bytes));
        REQUIRE(!CFDataGetMutableBytePtr((CFMutableDataRef)first));
        REQUIRE(s.eof == 1 && s.reads > 2 && s.rewinds == 2 * rewindable);
        bytes[0] = 42;
        CFDataRef second = CGDataProviderCopyData(p);
        CFRelease(p);
        REQUIRE(second && s.eof == 2 && !s.skips && !s.failed && s.releases == 1);
        CFIndex expected = rewindable ? sizeof(bytes) : 0;
        REQUIRE(s.rewinds == 4 * rewindable && CFDataGetLength(second) == expected);
        REQUIRE(!rewindable || !memcmp(CFDataGetBytePtr(second), bytes, sizeof(bytes)));
        bytes[0] = 0;
        REQUIRE(!memcmp(CFDataGetBytePtr(first), bytes, sizeof(bytes)));
        CFRelease(first);
        CFRelease(second);
    }
    return 0;
}

static int test_image(bool rewindable)
{
    UInt8 bytes[] = {1,2,3,255, 4,5,6,255, 99, 7,8,9,255, 10,11,12,255};
    struct stream s = {.bytes = bytes, .size = sizeof(bytes), .space = CGColorSpaceCreateDeviceRGB()};
    CGDataProviderRef p = create(&s, rewindable);
    REQUIRE(p && s.space);
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 7, s.space, kCGImageAlphaLast, p, NULL, false, 0));
    REQUIRE(!s.reads);
    s.drop = true;
    CGImageRef image = CGImageCreate(2, 2, 8, 32, 9, s.space, kCGImageAlphaLast, p, NULL, false, 0);
    REQUIRE(image && s.nested && !s.failed && !s.releases && CGImageGetDataProvider(image) == p);
    REQUIRE(!CGImageCreate(2, 2, 8, 32, 10, s.space, kCGImageAlphaLast, p, NULL, false, 0));
    bytes[4] = 81;
    // Validating the image already consumed the stream. A one-way source
    // must still expose its original bytes through the image's provider.
    CFDataRef copy = CGDataProviderCopyData(CGImageGetDataProvider(image));
    REQUIRE(copy && CFDataGetLength(copy) == sizeof(bytes));
    CGImageRef duplicate = CGImageCreateCopy(image);
    CGImageRelease(image);
    CGImageRef column = CGImageCreateWithImageInRect(duplicate, CGRectMake(1, 0, 1, 2));
    CGImageRelease(duplicate);
    REQUIRE(column && s.eof == 1 + rewindable && !s.releases);
    UInt8 pixels[8];
    vImage_Buffer out = {pixels, 0, 0, 4};
    vImage_CGImageFormat format = {0};
    REQUIRE(!vImageBuffer_InitWithCGImage(&out, &format, NULL, column, kvImageNoAllocate));
    CGColorSpaceRelease(format.colorSpace);
    CGImageRelease(column);
    REQUIRE(!memcmp(pixels, (UInt8[]){4,5,6,255, 10,11,12,255}, 8));
    REQUIRE(s.releases == 1 && !s.failed);
    REQUIRE(CFDataGetBytePtr(copy)[4] == (rewindable ? 81 : 4));
    CFRelease(copy);
    return 0;
}

static int test_reentry(void)
{
    CGDataProviderRef file = CGDataProviderCreateWithFilename("图像 #2.png");
    CFDataRef png = CGDataProviderCopyData(file);
    CGDataProviderRelease(file);
    REQUIRE(png && CFDataGetLength(png) > 37);
    for (int decode = 0; decode <= 1; ++decode) {
        struct stream s = {.bytes = CFDataGetBytePtr(png), .size = CFDataGetLength(png), .drop = true};
        CGDataProviderRef p = create(&s, false);
        REQUIRE(p && !CGImageCreateWithPNGDataProvider(p, NULL, true, -1) && !s.reads);
        if (decode) {
            CGImageRef image = CGImageCreateWithPNGDataProvider(p, NULL, false, 0);
            REQUIRE(image && s.releases == 1);
            CFDataRef pixels = CGDataProviderCopyData(CGImageGetDataProvider(image));
            CGImageRelease(image);
            REQUIRE(pixels && CFDataGetLength(pixels) == 16);
            REQUIRE(!memcmp(CFDataGetBytePtr(pixels), (UInt8[]){255,0,0,255, 15,26,100,128, 0,0,0,0, 0,0,255,255}, 16));
            CFRelease(pixels);
        } else {
            CFDataRef data = CGDataProviderCopyData(p);
            REQUIRE(data && CFDataGetLength(data) == CFDataGetLength(png));
            REQUIRE(!memcmp(CFDataGetBytePtr(data), s.bytes, s.size));
            CFRelease(data);
        }
        REQUIRE(s.nested && !s.failed && s.releases == 1 && s.eof == 1);
    }
    CFRelease(png);
    return 0;
}

int main(void)
{
    if (test_edges() || test_passes() || test_image(false) || test_image(true) || test_reentry())
        return 1;
    printf("CGPROVIDER_SEQUENTIAL_OK\n");
    return 0;
}
