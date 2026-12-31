// Exercise the internal writer directly, without exporting it to Mach-O.
#include "coregraphics_internal.h"
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

struct sink {
    UInt8 bytes[5];
    size_t length, calls, releases;
    CGDataConsumerRef owner;
    bool in_callback, released_early;
};

static size_t write_some(void *info, const void *bytes, size_t count)
{
    struct sink *sink = info;
    ++sink->calls;
    size_t remaining = sizeof(sink->bytes) - sink->length;
    size_t n = count < remaining ? count : remaining;
    memcpy(sink->bytes + sink->length, bytes, n);
    sink->length += n;
    if (sink->owner) {
        sink->in_callback = true;
        CFRelease(sink->owner);
        sink->in_callback = false;
    }
    return n;
}

static void release_sink(void *info)
{
    struct sink *sink = info;
    ++sink->releases;
    sink->released_early = sink->in_callback;
}

static size_t invalid_count(void *info, const void *bytes, size_t count)
{
    (void)info;
    (void)bytes;
    return count + 1;
}

static size_t without_info(void *info, const void *bytes, size_t count)
{
    return !info && bytes ? count : 0;
}

static int test_callbacks(void)
{
    struct sink sink = {0};
    CGDataConsumerCallbacks callbacks = {write_some, release_sink};
    CGDataConsumerRef consumer = CGDataConsumerCreate(&sink, &callbacks);
    callbacks.putBytes = invalid_count;
    callbacks.releaseConsumer = NULL;
    const UInt8 bytes[] = {7, 0, 9, 10};
    REQUIRE(consumer);
    REQUIRE(!cg_consumer_write(NULL, bytes, 4));
    REQUIRE(!cg_consumer_write(consumer, NULL, 1));
    REQUIRE(!cg_consumer_write(consumer, bytes, 0));
    REQUIRE(!cg_consumer_write(consumer, (void *)(UINTPTR_MAX - 1), 2));
    REQUIRE(!sink.calls && CFGetRetainCount(consumer) == 1);
    REQUIRE(cg_consumer_write(consumer, bytes, 3) == 3);
    REQUIRE(cg_consumer_write(consumer, bytes, 4) == 2);
    REQUIRE(sink.calls == 2 && sink.length == 5);
    REQUIRE(!memcmp(sink.bytes, (UInt8[]){7, 0, 9, 7, 0}, 5));
    REQUIRE(!sink.releases && CFGetRetainCount(consumer) == 1);
    // The final write drops the last external reference inside putBytes.
    sink.owner = consumer;
    REQUIRE(!cg_consumer_write(consumer, bytes, 1));
    REQUIRE(sink.calls == 3 && sink.releases == 1 && !sink.released_early);

    consumer = CGDataConsumerCreate(NULL, &callbacks);
    REQUIRE(consumer && !cg_consumer_write(consumer, bytes, 4));
    CGDataConsumerRelease(consumer);
    callbacks.putBytes = without_info;
    consumer = CGDataConsumerCreate(NULL, &callbacks);
    REQUIRE(consumer && cg_consumer_write(consumer, bytes, 4) == 4);
    CGDataConsumerRelease(consumer);
    return 0;
}

static int test_growing(void)
{
    const UInt8 pixel[] = {1, 0, 3, 255};
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer && CFGetRetainCount(data) == 2);
    REQUIRE(!cg_consumer_write((CGDataConsumerRef)data, pixel, 4));
    REQUIRE(cg_consumer_write(consumer, pixel, 4) == 4);
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    REQUIRE(provider);
    // The destination survives the caller's release. Each append may move it.
    CFRelease(data);
    for (size_t n = 4; n < 4096; n *= 2)
        REQUIRE(cg_consumer_write(consumer, CFDataGetBytePtr(data), n) == n);
    REQUIRE(CFDataGetLength(data) == 4096);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    for (size_t i = 0; i < 4096; ++i)
        REQUIRE(bytes[i] == pixel[i % 4]);
    CGDataConsumerRelease(consumer);
    CFDataRef snapshot = CGDataProviderCopyData(provider);
    CGDataProviderRelease(provider);
    REQUIRE(snapshot && CFDataGetLength(snapshot) == 4);
    REQUIRE(!memcmp(CFDataGetBytePtr(snapshot), pixel, 4));
    CFRelease(snapshot);
    return 0;
}

static int test_fixed(void)
{
    const UInt8 bytes[] = {3, 0, 7};
    CFMutableDataRef data = CFDataCreateMutable(NULL, 5);
    CFDataAppendBytes(data, bytes, 3);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer && !cg_consumer_write(consumer, bytes, 3));
    REQUIRE(!cg_consumer_write(consumer, bytes, (size_t)INTPTR_MAX + 1));
    REQUIRE(!cg_consumer_write(consumer, CFDataGetBytePtr(data) + 2, 2));
    REQUIRE(CFDataGetLength(data) == 3 && !memcmp(CFDataGetBytePtr(data), bytes, 3));
    REQUIRE(cg_consumer_write(consumer, bytes + 1, 2) == 2);
    REQUIRE(!cg_consumer_write(consumer, bytes, 1));
    CFDataSetLength(data, 4);
    REQUIRE(cg_consumer_write(consumer, bytes, 1) == 1);
    CFRelease(consumer);
    REQUIRE(CFDataGetLength(data) == 5 && !memcmp(CFDataGetBytePtr(data), (UInt8[]){3, 0, 7, 0, 3}, 5));
    CFRelease(data);
    return 0;
}

int main(void)
{
    if (test_callbacks() || test_growing() || test_fixed())
        return 1;
    printf("PASS cgconsumer_write\n");
    return 0;
}
