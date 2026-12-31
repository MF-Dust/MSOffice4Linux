#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int matches(CFDataRef data, const UInt8 *bytes, CFIndex length)
{
    return data && CFDataGetLength(data) == length &&
           (!length || !memcmp(CFDataGetBytePtr(data), bytes, length));
}

static int test_edits(void)
{
    CFMutableDataRef data = CFDataCreateMutable(kCFAllocatorDefault, 8);
    REQUIRE(matches(data, NULL, 0) && CFGetTypeID(data) == CFDataGetTypeID());
    CFDataAppendBytes(data, (UInt8[]){1, 0, 4, 5}, 4);
    CFDataReplaceBytes(data, CFRangeMake(2, 0), (UInt8[]){2, 3}, 2);
    CFDataReplaceBytes(data, CFRangeMake(1, 2), (UInt8[]){9}, 1);
    REQUIRE(matches(data, (UInt8[]){1, 9, 3, 4, 5}, 5));
    CFDataDeleteBytes(data, CFRangeMake(2, 2));
    CFDataIncreaseLength(data, 5);
    REQUIRE(matches(data, (UInt8[]){1, 9, 5, 0, 0, 0, 0, 0}, 8));
    UInt8 *ptr = CFDataGetMutableBytePtr(data);
    REQUIRE(ptr && ptr == CFDataGetBytePtr(data));
    memset(ptr + 2, 255, 6);
    CFDataSetLength(data, 3);
    CFDataSetLength(data, 5);
    REQUIRE(matches(data, (UInt8[]){1, 9, 255, 0, 0}, 5));

    CFDataRef snapshot = CFDataCreateCopy(NULL, data);
    CFMutableDataRef growing = CFDataCreateMutableCopy(kCFAllocatorMalloc, 0, data);
    CFDataSetLength(data, 0);
    CFRelease(data);
    REQUIRE(matches(growing, (UInt8[]){1, 9, 255, 0, 0}, 5));
    CFDataGetMutableBytePtr(growing)[1] = 7;
    CFDataIncreaseLength(growing, 4096);
    REQUIRE(CFDataGetLength(growing) == 4101);
    const UInt8 *bytes = CFDataGetBytePtr(growing);
    REQUIRE(!memcmp(bytes, (UInt8[]){1, 7, 255}, 3));
    for (int i = 3; i < 4101; ++i)
        REQUIRE(!bytes[i]);
    CFRelease(growing);
    REQUIRE(matches(snapshot, (UInt8[]){1, 9, 255, 0, 0}, 5));
    CFMutableDataRef fixed = CFDataCreateMutableCopy(kCFAllocatorSystemDefault, 5, snapshot);
    CFRelease(snapshot);
    REQUIRE(matches(fixed, (UInt8[]){1, 9, 255, 0, 0}, 5));
    CFDataDeleteBytes(fixed, CFRangeMake(0, 5));
    CFDataAppendBytes(fixed, (UInt8[]){6, 7}, 2);
    REQUIRE(matches(fixed, (UInt8[]){6, 7}, 2));
    CFRelease(fixed);
    return 0;
}

static int test_aliasing(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    CFDataAppendBytes(data, (UInt8[]){1, 2, 3, 4, 5}, 5);
    for (CFIndex length = 5; length < 4096; length *= 2)
        CFDataAppendBytes(data, CFDataGetBytePtr(data), length);
    REQUIRE(CFDataGetLength(data) == 5120);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    for (int i = 0; i < 5120; ++i)
        REQUIRE(bytes[i] == i % 5 + 1);

    // Moving the suffix first would overwrite some of the replacement bytes.
    CFDataSetLength(data, 5);
    CFDataReplaceBytes(data, CFRangeMake(1, 1), CFDataGetBytePtr(data) + 2, 3);
    REQUIRE(matches(data, (UInt8[]){1, 3, 4, 5, 3, 4, 5}, 7));
    CFDataReplaceBytes(data, CFRangeMake(0, 5), CFDataGetMutableBytePtr(data) + 2, 2);
    REQUIRE(matches(data, (UInt8[]){4, 5, 4, 5}, 4));
    CFDataGetBytes(data, CFRangeMake(0, 3), CFDataGetMutableBytePtr(data) + 1);
    REQUIRE(matches(data, (UInt8[]){4, 4, 5, 4}, 4));
    CFRelease(data);
    return 0;
}

static int test_rejected(void)
{
    UInt8 bytes[] = {8, 0, 9};
    CFDataRef source = CFDataCreateWithBytesNoCopy(NULL, bytes, 3, kCFAllocatorNull);
    REQUIRE(source && !CFDataCreateMutableCopy(NULL, 2, source));
    REQUIRE(!CFDataCreateMutable(NULL, -1) && !CFDataCreateMutable(NULL, INTPTR_MAX));
    REQUIRE(!CFDataCreateMutable(kCFAllocatorNull, 0));
    REQUIRE(!CFDataCreateMutableCopy(NULL, -1, source));
    REQUIRE(!CFDataCreateMutableCopy(NULL, 0, NULL));
    REQUIRE(!CFDataCreateMutableCopy(NULL, 0, (CFDataRef)bytes));
    CFMutableDataRef fixed = CFDataCreateMutableCopy(NULL, 4, source);
    CFMutableDataRef growing = CFDataCreateMutableCopy(NULL, 0, source);
    REQUIRE(fixed && growing);
    CFDataAppendBytes(fixed, bytes, 2);
    CFDataSetLength(fixed, 5);
    CFDataIncreaseLength(fixed, 2);
    CFDataReplaceBytes(fixed, CFRangeMake(1, 1), bytes, 3);
    const CFRange invalid[] = {{-1, 1}, {0, -1}, {2, 2}, {4, 0}, {INTPTR_MAX, 2}, {1, INTPTR_MAX}};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        CFDataReplaceBytes(growing, invalid[i], bytes, 1);
        CFDataDeleteBytes(growing, invalid[i]);
    }
    CFDataSetLength(growing, -1);
    CFDataSetLength(growing, INTPTR_MAX);
    CFDataIncreaseLength(growing, -1);
    CFDataIncreaseLength(growing, INTPTR_MAX);
    CFDataAppendBytes(growing, bytes, INTPTR_MAX);
    CFDataAppendBytes(growing, NULL, 0);
    CFDataReplaceBytes(growing, CFRangeMake(0, 1), bytes, -1);
    CFDataReplaceBytes(growing, CFRangeMake(0, 1), NULL, 1);
    CFDataAppendBytes(growing, (const UInt8 *)(UINTPTR_MAX - 1), 2);
    CFDataAppendBytes(growing, CFDataGetBytePtr(growing) + 1, 3);
    REQUIRE(matches(growing, bytes, 3) && matches(fixed, bytes, 3));
    CFRelease(growing);
    CFRelease(fixed);

    CFMutableDataRef invalid_data[] = {NULL, (CFMutableDataRef)source,
        (CFMutableDataRef)kCFAllocatorMalloc, (CFMutableDataRef)(uintptr_t)1};
    for (unsigned i = 0; i < sizeof(invalid_data) / sizeof(invalid_data[0]); ++i) {
        CFMutableDataRef data = invalid_data[i];
        REQUIRE(!CFDataGetMutableBytePtr(data));
        CFDataReplaceBytes(data, CFRangeMake(1, 1), bytes, 1);
        CFDataDeleteBytes(data, CFRangeMake(0, 1));
        CFDataSetLength(data, 0);
        CFDataIncreaseLength(data, 3);
        CFDataAppendBytes(data, bytes, 1);
    }
    REQUIRE(matches(source, (UInt8[]){8, 0, 9}, 3) && CFGetRetainCount(source) == 1);
    CFRelease(source);
    return 0;
}

int main(void)
{
    if (test_edits() || test_aliasing() || test_rejected())
        return 1;
    printf("CFDATA_MUTABLE_OK\n");
    return 0;
}
