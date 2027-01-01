// Standalone behavior for invalid handles, lossy outputs and mixed numeric keys.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_invalid(void)
{
    CFNumberRef bad = (CFNumberRef)(uintptr_t)1;
    CFNumberRef wrong = (CFNumberRef)kCFBooleanTrue;
    SInt64 out = 123;
    void *wrap = (void *)(UINTPTR_MAX - 2);
    REQUIRE(!CFBooleanGetValue(NULL) && !CFBooleanGetValue((CFBooleanRef)bad));
    REQUIRE(!CFNumberGetType(NULL) && !CFNumberGetType(wrong) && !CFNumberGetByteSize(bad));
    REQUIRE(!CFNumberIsFloatType(wrong) && !CFNumberGetValue(bad, kCFNumberIntType, &out));
    REQUIRE(!CFNumberGetValue(wrong, kCFNumberIntType, &out) && out == 123);
    REQUIRE(!CFNumberCompare(bad, kCFNumberNaN, NULL) && !CFNumberCompare(kCFNumberNaN, NULL, NULL));
    REQUIRE(!CFNumberCreate(NULL, kCFNumberSInt64Type, NULL));
    REQUIRE(!CFNumberCreate(NULL, kCFNumberSInt64Type, wrap));
    REQUIRE(!CFNumberCreate(kCFAllocatorNull, kCFNumberIntType, &(int){1}));
    REQUIRE(!CFNumberCreate((CFAllocatorRef)bad, kCFNumberDoubleType, &(double){__builtin_inf()}));
    REQUIRE(!CFNumberGetValue(kCFNumberNaN, kCFNumberSInt64Type, wrap));
    CFNumberType invalid[] = {-1, 0, kCFNumberMaxType + 1, PTRDIFF_MAX};
    for (int i = 0; i < 4; ++i) {
        REQUIRE(!CFNumberCreate(NULL, invalid[i], &out));
        REQUIRE(!CFNumberGetValue(kCFNumberNaN, invalid[i], &out) && out == 123);
    }

    UInt8 bytes[10] = {0};
    SInt64 input = INT64_MIN + 3;
    memcpy(bytes + 1, &input, 8);
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberLongLongType, bytes + 1);
    memset(bytes, 0x55, sizeof(bytes));
    REQUIRE(n && CFNumberGetValue(n, kCFNumberCFIndexType, bytes + 1));
    REQUIRE(bytes[0] == 0x55 && bytes[9] == 0x55 && !memcmp(bytes + 1, &input, 8));
    CFRelease(n);
    return 0;
}

static int test_special(void)
{
    float values[] = {__builtin_inff(), -__builtin_inff(), __builtin_nanf("123")};
    CFNumberRef expected[] = {kCFNumberPositiveInfinity, kCFNumberNegativeInfinity, kCFNumberNaN};
    for (int i = 0; i < 3; ++i) {
        CFNumberRef n = CFNumberCreate(NULL, kCFNumberFloat32Type, values + i);
        REQUIRE(n && n == expected[i] && CFNumberGetType(n) == kCFNumberFloat64Type);
        CFRelease(n);
        REQUIRE(CFGetRetainCount(expected[i]) == PTRDIFF_MAX);
        double d;
        float f;
        REQUIRE(CFNumberGetValue(n, kCFNumberDoubleType, &d));
        REQUIRE(CFNumberGetValue(n, kCFNumberFloatType, &f) == (i < 2));
        REQUIRE(i < 2 ? d == values[i] && f == values[i] : __builtin_isnan(d) && __builtin_isnan(f));
        SInt64 wide;
        SInt32 integer;
        REQUIRE(!CFNumberGetValue(n, kCFNumberLongType, &wide) && wide == INT64_MIN);
        REQUIRE(!CFNumberGetValue(n, kCFNumberSInt32Type, &integer) && integer == INT32_MIN);
    }
    const double inputs[] = {0x1.fffffe1p127, 0x1.ffffffp127, -1e99, -1e-99, 0x1p63, -0x1.0000000000001p63};
    const float outputs[] = {__FLT_MAX__, __builtin_inff(), -__builtin_inff(), -0.f, 0x1p63f, -0x1p63f};
    for (int i = 0; i < 6; ++i) {
        CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, inputs + i);
        SInt64 wide;
        float f;
        REQUIRE(n && CFNumberGetValue(n, kCFNumberFloatType, &f) == (i == 4));
        REQUIRE(!memcmp(&f, outputs + i, sizeof(f)));
        REQUIRE(!CFNumberGetValue(n, kCFNumberSInt64Type, &wide) && wide == (i == 3 ? 0 : INT64_MIN));
        CFRelease(n);
    }
    return 0;
}

static int test_keys(void)
{
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                        &kCFTypeDictionaryValueCallBacks);
    REQUIRE(d);
    for (int i = -128; i <= 127; ++i) {
        CFNumberRef a = CFNumberCreate(NULL, kCFNumberCharType, &(char){i});
        CFNumberRef b = CFNumberCreate(kCFAllocatorMalloc, kCFNumberShortType, &(short){i});
        CFNumberRef c = CFNumberCreate(NULL, kCFNumberFloatType, &(float){i});
        REQUIRE(a && b && c && CFNumberGetType(b) == kCFNumberSInt16Type);
        REQUIRE(CFNumberGetType(a) == (i >= -1 && i <= 12 ? kCFNumberSInt32Type : kCFNumberSInt8Type));
        REQUIRE(CFEqual(a, b) && CFEqual(b, c) && CFHash(a) == CFHash(c));
        CFDictionarySetValue(d, a, b);
        CFRelease(a);
        CFRelease(b);
        REQUIRE(CFEqual(CFDictionaryGetValue(d, c), c));
        CFRelease(c);
    }
    CFNumberRef negative = CFNumberCreate(NULL, kCFNumberIntType, &(int){-1});
    CFNumberRef fraction = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){-0.5});
    CFNumberRef zero = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){-0.0});
    REQUIRE(negative && fraction && zero);
    REQUIRE(CFNumberCompare(negative, fraction, NULL) < 0 && CFNumberCompare(fraction, negative, NULL) > 0);
    REQUIRE(CFNumberCompare(negative, kCFNumberNaN, NULL) < 0 && CFNumberCompare(kCFNumberNaN, negative, NULL) > 0);
    REQUIRE(!CFDictionaryContainsKey(d, zero) && !CFDictionaryContainsKey(d, kCFBooleanFalse));
    CFDictionarySetValue(d, zero, kCFBooleanTrue);
    CFDictionarySetValue(d, kCFBooleanFalse, kCFNumberNaN);
    CFDictionarySetValue(d, kCFNumberNaN, fraction);
    REQUIRE(CFDictionaryGetCount(d) == 259 && CFDictionaryGetValue(d, zero) == kCFBooleanTrue);
    CFDictionaryRef copy = CFDictionaryCreateCopy(NULL, d);
    REQUIRE(copy && CFEqual(copy, d) && CFDictionaryGetValue(copy, kCFNumberNaN) == fraction);
    CFRelease(copy);
    CFRelease(d);
    const void *items[] = {kCFBooleanTrue, kCFBooleanFalse, negative, fraction, zero};
    CFArrayRef a = CFArrayCreate(NULL, items, 5, &kCFTypeArrayCallBacks);
    CFStringRef desc = CFCopyDescription(a);
    REQUIRE(desc && !strcmp(CFStringGetCStringPtr(desc, kCFStringEncodingASCII), "(true, false, -1, -0.5, -0)"));
    CFRelease(desc);
    CFRelease(a);
    CFRelease(negative);
    CFRelease(fraction);
    CFRelease(zero);
    return 0;
}

int main(void)
{
    if (test_invalid() || test_special() || test_keys())
        return 1;
    printf("CFNUMBER_EDGES_OK\n");
    return 0;
}
