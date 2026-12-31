#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CFIndex) == 8 && sizeof(CFRange) == 16 && sizeof(CFTypeID) == 8, "x86_64 CF ABI");

static int test_copy(void)
{
    UInt8 bytes[] = {0xff, 0, 8, 12, 0, 16};
    CFDataRef data = CFDataCreate(kCFAllocatorDefault, bytes, sizeof(bytes));
    REQUIRE(data && CFDataGetLength(data) == 6 && CFDataGetBytePtr(data) != bytes);
    REQUIRE(CFGetTypeID(data) == CFDataGetTypeID() && CFDataGetTypeID());
    REQUIRE(CFRetain(data) == data && CFGetRetainCount(data) == 2);
    CFRelease(data);
    memset(bytes, 33, sizeof(bytes));
    CFDataGetBytes(data, CFRangeMake(1, 4), bytes + 1);
    REQUIRE(!memcmp(bytes, (UInt8[]){33, 0, 8, 12, 0, 33}, 6));
    CFDataGetBytes(data, CFRangeMake(5, 1), bytes);
    REQUIRE(bytes[0] == 16);
    CFDataRef copy = CFDataCreateCopy(kCFAllocatorSystemDefault, data);
    CFRelease(data);
    REQUIRE(copy && CFDataGetLength(copy) == 6);
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), (UInt8[]){0xff, 0, 8, 12, 0, 16}, 6));
    CFRelease(copy);

    data = CFDataCreate(NULL, NULL, 0);
    REQUIRE(data && !CFDataGetLength(data));
    CFDataGetBytes(data, CFRangeMake(0, 0), bytes);
    REQUIRE(bytes[0] == 16);
    CFRelease(data);
    return 0;
}

static int test_external(void)
{
    REQUIRE(!kCFAllocatorDefault && kCFAllocatorSystemDefault && kCFAllocatorMalloc && kCFAllocatorNull);
    REQUIRE(CFAllocatorGetDefault() == kCFAllocatorSystemDefault);
    REQUIRE(CFRetain(kCFAllocatorMalloc) == kCFAllocatorMalloc);
    CFRelease(kCFAllocatorMalloc);
    const CFAllocatorRef allocators[] = {NULL, kCFAllocatorMalloc, kCFAllocatorSystemDefault};
    for (unsigned i = 0; i < 3; ++i) {
        UInt8 *bytes = CFAllocatorAllocate(allocators[i], 4, 0);
        REQUIRE(bytes);
        memset(bytes, 42, 4);
        CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, bytes, 4, allocators[i]);
        REQUIRE(data && CFDataGetLength(data) == 4 && CFDataGetBytePtr(data) == bytes);
        CFRelease(data);
    }
    UInt8 borrowed[] = {9, 0, 7};
    CFDataRef data = CFDataCreateWithBytesNoCopy(kCFAllocatorMalloc, borrowed, 3, kCFAllocatorNull);
    REQUIRE(data && CFDataGetBytePtr(data) == borrowed);
    CFDataRef copy = CFDataCreateCopy(NULL, data);
    CFRelease(data);
    borrowed[0] = 0;
    REQUIRE(copy && CFDataGetBytePtr(copy)[0] == 9);
    CFRelease(copy);
    return 0;
}

static int test_rejected(void)
{
    UInt8 bytes[] = {1, 2, 3}, out[] = {7, 8, 9};
    CFDataRef data = CFDataCreate(NULL, bytes, 3);
    REQUIRE(data);
    const CFRange invalid[] = {{-1, 1}, {0, -1}, {2, 2}, {3, 1}, {INTPTR_MAX, 2}, {1, INTPTR_MAX}};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
        CFDataGetBytes(data, invalid[i], out);
    CFDataGetBytes(data, CFRangeMake(3, 0), out);
    CFDataGetBytes(data, CFRangeMake(0, 1), NULL);
    CFDataGetBytes((CFDataRef)bytes, CFRangeMake(0, 1), out);
    REQUIRE(!memcmp(out, (UInt8[]){7, 8, 9}, 3));
    REQUIRE(!CFDataCreate(NULL, NULL, 1) && !CFDataCreate(NULL, bytes, -1));
    REQUIRE(!CFDataCreate(NULL, bytes, INTPTR_MAX));
    REQUIRE(!CFDataCreate(NULL, (const UInt8 *)(UINTPTR_MAX - 1), 2));
    REQUIRE(!CFDataCreate(kCFAllocatorNull, bytes, 3));
    REQUIRE(!CFDataCreateCopy(NULL, (CFDataRef)kCFAllocatorMalloc));
    REQUIRE(!CFDataGetBytePtr((CFDataRef)(uintptr_t)1) && !CFDataGetLength(NULL));
    REQUIRE(!CFRetain(bytes) && !CFGetTypeID(bytes) && !CFGetRetainCount(bytes));
    CFRelease(bytes);
    CFRelease(NULL);
    REQUIRE(!CFAllocatorAllocate(kCFAllocatorNull, 8, 0) && !CFAllocatorAllocate(NULL, -1, 0));
    UInt8 *owned = malloc(4);
    REQUIRE(owned);
    owned[0] = 24;
    REQUIRE(!CFDataCreateWithBytesNoCopy(NULL, owned, 4, (CFAllocatorRef)data));
    REQUIRE(!CFDataCreateWithBytesNoCopy((CFAllocatorRef)data, owned, 4, NULL));
    REQUIRE(!CFDataCreateWithBytesNoCopy(NULL, owned, -1, NULL));
    REQUIRE(!CFDataCreateWithBytesNoCopy(NULL, NULL, 1, kCFAllocatorNull));
    REQUIRE(owned[0] == 24 && CFGetRetainCount(data) == 1);
    CFAllocatorDeallocate(kCFAllocatorMalloc, owned);
    CFRelease(data);
    return 0;
}

int main(void)
{
    if (test_copy() || test_external() || test_rejected())
        return 1;
    printf("CFDATA_OK\n");
    return 0;
}
