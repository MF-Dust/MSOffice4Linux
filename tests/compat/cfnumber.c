// Run this same x86_64 Mach-O against Darling and the standalone bindings.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CFNumberType) == 8 && sizeof(CFComparisonResult) == 8 && sizeof(Boolean) == 1,
               "Darwin numeric ABI");
_Static_assert(sizeof(SInt8) == 1 && sizeof(SInt16) == 2 && sizeof(SInt32) == 4 && sizeof(SInt64) == 8 &&
               sizeof(Float32) == 4 && sizeof(Float64) == 8, "Darwin numeric widths");

static int test_types(void)
{
    // Compare raw bytes so a write of the wrong width cannot go unnoticed.
    static const int types[] = {0, 1, 2, 3, 4, 5, 6, 1, 2, 3, 4, 4, 5, 6, 4, 4, 6};
    static const int bytes[] = {0, 1, 2, 4, 8, 4, 8};
    SInt64 integer = -27;
    float single = -27;
    double real = -27;
    const void *inputs[] = {NULL, &integer, &integer, &integer, &integer, &single, &real};
    for (int i = 1; i <= kCFNumberMaxType; ++i) {
        int type = types[i];
        uint64_t input = 0;
        memcpy(&input, inputs[type], bytes[type]);
        CFNumberRef n = CFNumberCreate(NULL, i, &input);
        input = 0;
        REQUIRE(n && CFGetTypeID(n) == CFNumberGetTypeID() && CFNumberGetType(n) == type);
        REQUIRE(CFNumberGetByteSize(n) == bytes[type] && CFNumberIsFloatType(n) == (type >= 5));
        for (int j = 1; j <= kCFNumberMaxType; ++j) {
            uint64_t actual = UINT64_MAX / 3, expected = actual;
            memcpy(&expected, inputs[types[j]], bytes[types[j]]);
            REQUIRE(CFNumberGetValue(n, j, &actual) && actual == expected);
        }
        CFRelease(n);
    }
    return 0;
}

static int test_conversions(void)
{
    SInt8 byte;
    SInt16 word;
    SInt32 integer;
    SInt64 wide;
    float single;
    double real;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &(int){255});
    REQUIRE(n && CFNumberGetValue(n, kCFNumberSInt8Type, &byte) && byte == -1);
    CFRelease(n);
    n = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){255});
    REQUIRE(n && !CFNumberGetValue(n, kCFNumberCharType, &byte) && byte == -1);
    CFRelease(n);
    n = CFNumberCreate(NULL, kCFNumberIntType, &(int){65535});
    REQUIRE(n && CFNumberGetValue(n, kCFNumberShortType, &word) && word == -1);
    REQUIRE(!CFNumberGetValue(n, kCFNumberCharType, &byte) && byte == -1);
    CFRelease(n);
    n = CFNumberCreate(NULL, kCFNumberFloatType, &(float){-12.75f});
    REQUIRE(n && !CFNumberGetValue(n, kCFNumberSInt64Type, &wide) && wide == -12);
    REQUIRE(!CFNumberGetValue(n, kCFNumberSInt32Type, &integer) && integer == -12);
    REQUIRE(CFNumberGetValue(n, kCFNumberCGFloatType, &real) && real == -12.75);
    CFRelease(n);
    n = CFNumberCreate(NULL, kCFNumberSInt64Type, &(SInt64){INT64_MAX});
    REQUIRE(n && !CFNumberGetValue(n, kCFNumberIntType, &integer) && integer == -1);
    REQUIRE(!CFNumberGetValue(n, kCFNumberDoubleType, &real) && real == 0x1p63);
    REQUIRE(CFNumberGetValue(n, kCFNumberLongLongType, &wide) && wide == INT64_MAX);
    CFRelease(n);
    n = CFNumberCreate(NULL, kCFNumberSInt32Type, &(SInt32){16777217});
    REQUIRE(n && !CFNumberGetValue(n, kCFNumberFloatType, &single) && single == 0x1p24f);
    REQUIRE(CFNumberGetValue(n, kCFNumberDoubleType, &real) && real == 16777217);
    CFRelease(n);
    n = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){0x1.0000000000001p0});
    REQUIRE(n && !CFNumberGetValue(n, kCFNumberFloat32Type, &single) && single == 1);
    REQUIRE(CFNumberGetValue(n, kCFNumberFloat64Type, NULL) && !CFNumberGetValue(n, kCFNumberIntType, NULL));
    CFRelease(n);
    return 0;
}

static int test_order(void)
{
    CFNumberRef values[] = {
        kCFNumberNegativeInfinity,
        CFNumberCreate(NULL, kCFNumberDoubleType, &(double){-0x1p63}),
        CFNumberCreate(NULL, kCFNumberDoubleType, &(double){-0.5}),
        CFNumberCreate(NULL, kCFNumberFloatType, &(float){-0.0f}),
        kCFNumberNaN,
        CFNumberCreate(NULL, kCFNumberIntType, &(int){0}),
        CFNumberCreate(NULL, kCFNumberDoubleType, &(double){0x1p53}),
        CFNumberCreate(NULL, kCFNumberSInt64Type, &(SInt64){9007199254740993LL}),
        CFNumberCreate(NULL, kCFNumberSInt64Type, &(SInt64){INT64_MAX}),
        CFNumberCreate(NULL, kCFNumberDoubleType, &(double){0x1p63}),
        kCFNumberPositiveInfinity,
    };
    const int count = sizeof(values) / sizeof(*values);
    double zero;
    REQUIRE(CFNumberGetValue(values[3], kCFNumberDoubleType, &zero) && zero == 0 && __builtin_signbit(zero));
    for (int i = 0; i < count; ++i) {
        REQUIRE(values[i] && CFGetTypeID(values[i]) == CFNumberGetTypeID());
        for (int j = 0; j < count; ++j) {
            REQUIRE(CFNumberCompare(values[i], values[j], NULL) == (i > j) - (i < j));
            REQUIRE(CFEqual(values[i], values[j]) == (i == j));
        }
    }
    CFNumberRef minimum = CFNumberCreate(NULL, kCFNumberSInt64Type, &(SInt64){INT64_MIN});
    REQUIRE(minimum && CFEqual(minimum, values[1]) && CFHash(minimum) == CFHash(values[1]));
    CFRelease(minimum);
    for (int i = 1; i < count - 1; ++i)
        if (values[i] != kCFNumberNaN)
            CFRelease(values[i]);
    return 0;
}

static int test_dictionary(void)
{
    CFBooleanRef yes = kCFBooleanTrue, no = kCFBooleanFalse;
    REQUIRE(yes && no && CFBooleanGetValue(yes) && !CFBooleanGetValue(no) && !CFEqual(yes, no));
    REQUIRE(CFGetTypeID(yes) == CFBooleanGetTypeID() && CFGetTypeID(no) == CFBooleanGetTypeID());
    REQUIRE(CFBooleanGetTypeID() != CFNumberGetTypeID() && CFRetain(yes) == yes);
    CFRelease(yes);
    CFNumberRef key = CFNumberCreate(NULL, kCFNumberSInt16Type, &(SInt16){1});
    CFNumberRef same = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){1});
    CFNumberRef val = CFNumberCreate(NULL, kCFNumberFloatType, &(float){12.5f});
    REQUIRE(key && same && val && !CFEqual(yes, key) && CFEqual(key, same) && CFHash(key) == CFHash(same));
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                        &kCFTypeDictionaryValueCallBacks);
    REQUIRE(d);
    CFDictionarySetValue(d, yes, val);
    CFDictionarySetValue(d, key, no);
    CFRelease(key);
    CFRelease(val);
    REQUIRE(CFDictionaryGetCount(d) == 2 && CFDictionaryGetValue(d, same) == no);
    CFDictionarySetValue(d, same, yes);
    CFDictionaryRef copy = CFDictionaryCreateCopy(NULL, d);
    REQUIRE(copy && CFEqual(copy, d));
    CFRelease(d);
    REQUIRE(CFBooleanGetValue(CFDictionaryGetValue(copy, same)));
    double points;
    REQUIRE(CFNumberGetValue(CFDictionaryGetValue(copy, yes), kCFNumberCGFloatType, &points) && points == 12.5);
    CFStringRef desc = CFCopyDescription(copy);
    REQUIRE(desc && CFStringGetLength(desc));
    CFRelease(desc);
    CFRelease(copy);
    CFRelease(same);
    return 0;
}

int main(void)
{
    if (test_types() || test_conversions() || test_order() || test_dictionary())
        return 1;
    printf("CFNUMBER_OK\n");
    return 0;
}
