#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

struct observation {
    int writes, releases;
    CFDataRef marker;
};

static size_t put_bytes(void *info, const void *buffer, size_t count)
{
    (void)buffer;
    struct observation *state = info;
    ++state->writes;
    return count;
}

static void release_info(void *info)
{
    struct observation *state = info;
    ++state->releases;
    // Re-enter Core Foundation from a Mach-O callback.
    state->marker = CFDataCreate(NULL, (const UInt8 *)"ok", 2);
}

static int test_lifetime(void)
{
    struct observation state = {0};
    CGDataConsumerCallbacks callbacks = {put_bytes, release_info};
    CGDataConsumerRef consumer = CGDataConsumerCreate(&state, &callbacks);
    callbacks.releaseConsumer = NULL;
    REQUIRE(consumer && CFRetain(consumer) == consumer);
    CGDataConsumerRelease(consumer);
    REQUIRE(!state.writes && !state.releases);
    CFRelease(consumer);
    REQUIRE(!state.writes && state.releases == 1 && state.marker);
    REQUIRE(CFDataGetLength(state.marker) == 2 && !memcmp(CFDataGetBytePtr(state.marker), "ok", 2));
    CFRelease(state.marker);

    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    CFDataAppendBytes(data, (UInt8[]){0, 42}, 2);
    consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer && CFDataGetLength(data) == 2);
    CGDataConsumerRelease(consumer);
    REQUIRE(CFDataGetLength(data) == 2 && CFDataGetBytePtr(data)[1] == 42);
    CFRelease(data);
    return 0;
}

static int test_types(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(data && consumer && CFGetRetainCount(data) == 2);
    REQUIRE(CGDataConsumerGetTypeID() && CGDataConsumerGetTypeID() != CFDataGetTypeID());
    REQUIRE(CFGetTypeID(consumer) == CGDataConsumerGetTypeID());
    REQUIRE(CGDataConsumerRetain(consumer) == consumer);
    CFRelease(consumer);
    CGDataProviderRelease((CGDataProviderRef)consumer);
    REQUIRE(!CGDataProviderRetain((CGDataProviderRef)consumer));
    REQUIRE(!CGDataConsumerRetain((CGDataConsumerRef)data));
    CGDataConsumerRelease((CGDataConsumerRef)data);
    REQUIRE(CFGetRetainCount(consumer) == 1 && CFGetRetainCount(data) == 2);
    CGDataConsumerRelease(consumer);
    REQUIRE(CFGetRetainCount(data) == 1);
    CFRelease(data);

    struct observation state = {0};
    CGDataConsumerCallbacks callbacks = {NULL, release_info};
    REQUIRE(!CGDataConsumerCreate(&state, NULL));
    REQUIRE(!CGDataConsumerCreate(&state, &callbacks) && !state.releases);
    REQUIRE(!CGDataConsumerRetain(NULL));
    CGDataConsumerRelease(NULL);
    CFDataRef immutable = CFDataCreate(NULL, NULL, 0);
    REQUIRE(immutable && !CGDataConsumerCreateWithCFData((CFMutableDataRef)immutable));
    REQUIRE(CFGetRetainCount(immutable) == 1);
    CFRelease(immutable);
    REQUIRE(!CGDataConsumerCreateWithCFData(NULL));
    REQUIRE(!CGDataConsumerCreateWithCFData((CFMutableDataRef)(uintptr_t)1));
    REQUIRE(!CGDataConsumerCreateWithCFData((CFMutableDataRef)kCGColorSpaceSRGB));
    return 0;
}

int main(void)
{
    if (test_lifetime() || test_types())
        return 1;
    printf("CGCONSUMER_OK\n");
    return 0;
}
