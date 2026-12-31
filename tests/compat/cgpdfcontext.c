// Mach-O guest. Only public CF/CG calls are used to produce the PDF bytes.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CGRect) == 32 && offsetof(CGRect, size) == 16, "Darwin x86_64 CGRect");

struct sink {
    CFMutableDataRef bytes;
    CGContextRef owner;
    int calls, releases;
    bool released_early, refuse;
};

static size_t put_bytes(void *info, const void *bytes, size_t count)
{
    struct sink *sink = info;
    ++sink->calls;
    if (sink->owner) {
        // Try to write another page, close again and drop our last reference.
        CGContextBeginPage(sink->owner, NULL);
        CGContextEndPage(sink->owner);
        CGPDFContextClose(sink->owner);
        CGContextRelease(sink->owner);
        sink->owner = NULL;
        sink->released_early = sink->releases != 0;
    }
    if (sink->refuse)
        return 0;
    if (!sink->bytes)
        return count / 2;
    CFDataAppendBytes(sink->bytes, bytes, count);
    return count;
}

static void release_sink(void *info)
{
    ++((struct sink *)info)->releases;
}

static const CGDataConsumerCallbacks callbacks = {put_bytes, release_sink};

static void draw_pages(CGContextRef context)
{
    CGRect full = CGRectMake(0, 0, 612, 792);
    CGContextFillRect(context, full); // Outside a page.
    CGPDFContextBeginPage(context, NULL);
    CGContextSetRGBFillColor(context, 0, 1, 0, __builtin_nan(""));
    CGContextFillRect(context, CGRectMake(0, 0, __builtin_inf(), 40));
    CGContextFillRect(context, CGRectMake(39, 5, 3, 6)); // Default black.
    CGContextSetRGBFillColor(context, 1, 0, 0, 1);
    CGContextFillRect(context, CGRectMake(-2, 3, 22, 15));
    CGContextSetRGBFillColor(context, 0, 0, 1, 0.5);
    CGContextFillRect(context, CGRectMake(10, 9, 20, 12));
    CGPDFContextEndPage(context);
    CGContextFillRect(context, full);

    CGRect override = CGRectMake(0, 0, 35, 52);
    CGContextBeginPage(context, &override);
    CGContextSetRGBFillColor(context, 0, 1, 0, 1);
    CGContextFillRect(context, CGRectMake(28, 40, 30, 20));
    CGContextSetRGBFillColor(context, 1, 0, 0, 0);
    CGContextFillRect(context, full);
    CGContextSetRGBFillColor(context, 1, 0, 1, 0.5);
    CGContextEndPage(context);

    CGContextBeginPage(context, NULL); // Restore creation bounds, keep the fill.
    CGContextFillRect(context, CGRectMake(4, 8, 7, 9));
    CGContextEndPage(context);
    CGPDFContextBeginPage(context, NULL); // A deliberately blank page.
    CGPDFContextEndPage(context);
}

static int document(bool callback)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    struct sink sink = {.bytes = data};
    CGDataConsumerRef consumer = callback ? CGDataConsumerCreate(&sink, &callbacks)
                                          : CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer);
    CGRect box = CGRectMake(0, 0, 64, 48);
    CGContextRef context = CGPDFContextCreate(consumer, callback ? NULL : &box, NULL);
    REQUIRE(context && CFGetRetainCount(consumer) == 2);
    CGDataConsumerRelease(consumer);
    box.size.width = 1; // The context must own the original bounds.
    REQUIRE(CGContextGetTypeID() && CFGetTypeID(context) == CGContextGetTypeID());
    REQUIRE(CGContextGetTypeID() != CGDataConsumerGetTypeID());
    REQUIRE(CGContextRetain(context) == context && CFGetRetainCount(context) == 2);
    draw_pages(context);
    CGContextRelease(context);
    REQUIRE(!sink.releases && !sink.calls && !CFDataGetLength(data));
    if (callback) {
        CFRelease(context); // Final release without an explicit close.
        REQUIRE(sink.calls == 1 && sink.releases == 1);
    } else {
        CGPDFContextClose(context);
        CFIndex length = CFDataGetLength(data);
        REQUIRE(length > 10);
        draw_pages(context);
        CGPDFContextClose(context);
        CGContextRelease(context);
        REQUIRE(CFDataGetLength(data) == length);
    }
    REQUIRE(CFGetRetainCount(data) == 1);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    CFIndex length = CFDataGetLength(data);
    REQUIRE(length > 10 && !memcmp(bytes, "%PDF-", 5));
    for (CFIndex i = 0; i < length; ++i)
        REQUIRE(printf("%c", bytes[i]) == 1);
    CFRelease(data);
    return 0;
}

static int test_errors(void)
{
    struct sink sink = {0};
    CGDataConsumerRef consumer = CGDataConsumerCreate(&sink, &callbacks);
    REQUIRE(consumer && !CGPDFContextCreate(NULL, NULL, NULL));
    REQUIRE(!CGPDFContextCreate((CGDataConsumerRef)kCGColorSpaceSRGB, NULL, NULL));
    REQUIRE(!CGPDFContextCreate(consumer, NULL, (CFDictionaryRef)consumer));
    REQUIRE(!CGContextRetain((CGContextRef)consumer));
    CGContextRelease((CGContextRef)consumer);
    CGPDFContextClose((CGContextRef)consumer);
    CGContextFillRect((CGContextRef)consumer, CGRectMake(0, 0, 1, 1));
    REQUIRE(CFGetRetainCount(consumer) == 1);
    const CGRect invalid[] = {
        {{0, 0}, {0, 5}}, {{0, 0}, {8, -1}}, {{1, 0}, {8, 5}},
        {{0, 0}, {1e-300, 5}}, {{0, 0}, {8, 14401}},
        {{0, 0}, {__builtin_nan(""), 5}}, {{0, 0}, {8, __builtin_inf()}},
    };
    CGContextRef context = CGPDFContextCreate(consumer, NULL, NULL);
    REQUIRE(context);
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        REQUIRE(!CGPDFContextCreate(consumer, &invalid[i], NULL));
        CGContextBeginPage(context, &invalid[i]);
        CGContextEndPage(context);
    }
    CGPDFContextBeginPage(context, (CFDictionaryRef)consumer);
    CGPDFContextEndPage(context);
    CGContextRelease(context);
    REQUIRE(!sink.calls && !sink.releases && CFGetRetainCount(consumer) == 1);

    sink.owner = CGPDFContextCreate(consumer, NULL, NULL);
    REQUIRE(sink.owner);
    CGDataConsumerRelease(consumer);
    draw_pages(sink.owner);
    CGPDFContextClose(sink.owner); // Re-entrant close and a short write.
    REQUIRE(!sink.owner && sink.calls == 1 && sink.releases == 1 && !sink.released_early);

    sink = (struct sink){.refuse = true};
    consumer = CGDataConsumerCreate(&sink, &callbacks);
    context = CGPDFContextCreate(consumer, NULL, NULL);
    REQUIRE(context);
    CGDataConsumerRelease(consumer);
    CGContextBeginPage(context, NULL);
    CGContextFillRect(context, CGRectMake(4, 5, 6, 7));
    CGPDFContextClose(context); // Finish an open page, do not retry a zero write.
    REQUIRE(sink.calls == 1 && !sink.releases);
    CGContextRelease(context);
    REQUIRE(sink.calls == 1 && sink.releases == 1);

    CFMutableDataRef data = CFDataCreateMutable(NULL, 64);
    REQUIRE(data);
    CFDataAppendBytes(data, (const UInt8 *)"keep", 4);
    consumer = CGDataConsumerCreateWithCFData(data);
    context = CGPDFContextCreate(consumer, NULL, NULL);
    REQUIRE(context);
    CGDataConsumerRelease(consumer);
    draw_pages(context);
    CGPDFContextClose(context);
    CGPDFContextClose(context);
    CGContextRelease(context);
    REQUIRE(CFGetRetainCount(data) == 1);
    REQUIRE(CFDataGetLength(data) == 4 && !memcmp(CFDataGetBytePtr(data), "keep", 4));
    CFRelease(data);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "data"))
        return document(false);
    if (argc == 2 && !strcmp(argv[1], "callback"))
        return document(true);
    if (argc != 1 || test_errors())
        return 1;
    printf("CGPDFCONTEXT_OK\n");
    return 0;
}
