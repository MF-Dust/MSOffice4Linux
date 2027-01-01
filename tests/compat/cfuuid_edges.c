// Standalone handle checks and UUID lifetime under interning and removal.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_invalid(void)
{
    CFUUIDBytes zero = {0};
    CFUUIDRef nil = CFUUIDCreateFromUUIDBytes(NULL, zero);
    REQUIRE(nil && CFGetRetainCount(nil) == 1);
    CFStringRef text = CFUUIDCreateString(NULL, nil);
    REQUIRE(text);
    const void *bad[] = {NULL, (void *)(uintptr_t)1, kCFBooleanTrue, kCFNumberNaN};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        CFUUIDBytes out = CFUUIDGetUUIDBytes(bad[i]);
        REQUIRE(!memcmp(&out, &zero, sizeof(out)) && !CFUUIDCreateString(NULL, bad[i]));
        REQUIRE(!CFUUIDCreateFromString(NULL, bad[i]));
    }
    CFAllocatorRef allocators[] = {kCFAllocatorNull, (CFAllocatorRef)(uintptr_t)1};
    for (int i = 0; i < 2; ++i) {
        CFAllocatorRef a = allocators[i];
        REQUIRE(!CFUUIDCreate(a) && !CFUUIDCreateFromUUIDBytes(a, zero));
        REQUIRE(!CFUUIDGetConstantUUIDWithBytes(a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0));
        REQUIRE(!CFUUIDCreateString(a, nil) && !CFUUIDCreateFromString(a, text));
    }
    REQUIRE(!CFUUIDCreateFromString(NULL, (CFStringRef)nil) && !CFUUIDCreateString(NULL, (CFUUIDRef)text));
    CFRelease(text);
    REQUIRE(CFGetRetainCount(nil) == 1);
    CFRelease(nil);
    return 0;
}

static int test_units(void)
{
    UniChar units[104] = {0};
    units[92] = '1'; units[93] = 'a';
    units[94] = 0x0142; units[95] = '0'; // Low byte alone would be 'B'.
    units[96] = 0; units[97] = 'F';
    units[98] = 'C'; units[99] = 'd';
    units[101] = 'e'; units[102] = 'f'; // Beyond the 100-unit limit.
    CFStringRef text = CFStringCreateWithCharacters(NULL, units, 104);
    CFUUIDRef uuid = CFUUIDCreateFromString(NULL, text);
    CFRelease(text);
    REQUIRE(uuid);
    CFStringRef desc = CFCopyDescription(uuid);
    CFRelease(uuid);
    REQUIRE(desc && !strcmp(CFStringGetCStringPtr(desc, kCFStringEncodingASCII), "1A0000CD-0000-0000-0000-000000000000"));
    CFRelease(desc);
    return 0;
}

static int test_lifetime(void)
{
    CFUUIDBytes bytes = {.byte0 = 42, .byte15 = 7};
    CFUUIDRef first = CFUUIDCreateFromUUIDBytes(NULL, bytes);
    REQUIRE(first && CFGetRetainCount(first) == 1);
    for (int i = 0; i < 3; ++i) {
        CFUUIDRef key = CFUUIDGetConstantUUIDWithBytes(NULL, 42, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7);
        REQUIRE(first == key && CFGetRetainCount(key) == 2);
    }
    CFRelease(first);
    REQUIRE(CFGetRetainCount(first) == 1 && CFUUIDGetUUIDBytes(first).byte0 == 42);

    // There are more live values than buckets. Remove every other entry
    // before checking that all surviving values still have just one object.
    CFUUIDRef live[512];
    for (unsigned i = 0; i < 512; ++i) {
        bytes.byte1 = i >> 8;
        bytes.byte15 = i;
        live[i] = CFUUIDCreateFromUUIDBytes(NULL, bytes);
        REQUIRE(live[i]);
    }
    for (int i = 0; i < 512; i += 2)
        CFRelease(live[i]);
    for (int i = 1; i < 512; i += 2) {
        CFUUIDRef copy = CFUUIDCreateFromUUIDBytes(NULL, CFUUIDGetUUIDBytes(live[i]));
        REQUIRE(copy == live[i] && CFGetRetainCount(copy) == (i == 7 ? 3 : 2));
        CFRelease(copy);
        CFRelease(live[i]);
    }
    REQUIRE(CFGetRetainCount(first) == 1);
    return 0;
}

int main(void)
{
    if (test_invalid() || test_units() || test_lifetime())
        return 1;
    printf("CFUUID_EDGES_OK\n");
    return 0;
}
