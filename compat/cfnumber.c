// Immutable numeric objects for the x86_64 Core Foundation ABI.
#include "cf_internal.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

struct __CFBoolean { Boolean value; };
static const struct __CFBoolean booleans[] = {{false}, {true}};
const CFBooleanRef kCFBooleanFalse = &booleans[0];
const CFBooleanRef kCFBooleanTrue = &booleans[1];

CFTypeID CFBooleanGetTypeID(void)
{
    return CF_BOOLEAN;
}

Boolean CFBooleanGetValue(CFBooleanRef b)
{
    return b == kCFBooleanTrue;
}

// Extended precision represents every signed 64-bit integer and every double
// exactly. In particular comparisons never round a large integer to double.
_Static_assert(LDBL_MANT_DIG >= 64, "CFNumber requires x86 extended precision");
struct __CFNumber {
    struct cf_object object;
    CFNumberType type;
    long double value;
};

// Darling reports SInt32 for small integers shared by the default allocator.
#define SMALL(n) {.type = kCFNumberSInt32Type, .value = (n)}
static const struct __CFNumber small[] = {
    SMALL(-1), SMALL(0), SMALL(1), SMALL(2), SMALL(3), SMALL(4), SMALL(5),
    SMALL(6), SMALL(7), SMALL(8), SMALL(9), SMALL(10), SMALL(11), SMALL(12),
};
#undef SMALL

static const struct __CFNumber nan_value = {.type = kCFNumberFloat64Type, .value = NAN};
static const struct __CFNumber pos_inf = {.type = kCFNumberFloat64Type, .value = INFINITY};
static const struct __CFNumber neg_inf = {.type = kCFNumberFloat64Type, .value = -INFINITY};
const CFNumberRef kCFNumberNaN = &nan_value;
const CFNumberRef kCFNumberPositiveInfinity = &pos_inf;
const CFNumberRef kCFNumberNegativeInfinity = &neg_inf;

enum cf_kind cf_numeric_constant_kind(CFTypeRef key)
{
    if (key == kCFBooleanTrue || key == kCFBooleanFalse)
        return CF_BOOLEAN;
    uintptr_t offset = (uintptr_t)key - (uintptr_t)small;
    if ((offset < sizeof(small) && offset % sizeof(*small) == 0) ||
        key == kCFNumberNaN || key == kCFNumberPositiveInfinity || key == kCFNumberNegativeInfinity)
        return CF_NUMBER;
    return CF_ANY;
}

CFTypeID CFNumberGetTypeID(void)
{
    return CF_NUMBER;
}

static CFNumberType canonical(CFNumberType type)
{
    switch (type) {
    case kCFNumberCharType: return kCFNumberSInt8Type;
    case kCFNumberShortType: return kCFNumberSInt16Type;
    case kCFNumberIntType: return kCFNumberSInt32Type;
    case kCFNumberLongType:
    case kCFNumberLongLongType:
    case kCFNumberCFIndexType:
    case kCFNumberNSIntegerType: return kCFNumberSInt64Type;
    case kCFNumberFloatType: return kCFNumberFloat32Type;
    case kCFNumberDoubleType:
    case kCFNumberCGFloatType: return kCFNumberFloat64Type;
    default: return type >= kCFNumberSInt8Type && type <= kCFNumberFloat64Type ? type : 0;
    }
}

static const UInt8 widths[] = {0, 1, 2, 4, 8, 4, 8};

CFNumberType CFNumberGetType(CFNumberRef n)
{
    return cf_lookup(n, CF_NUMBER, false) ? n->type : 0;
}

CFIndex CFNumberGetByteSize(CFNumberRef n)
{
    return widths[CFNumberGetType(n)];
}

Boolean CFNumberIsFloatType(CFNumberRef n)
{
    return CFNumberGetType(n) >= kCFNumberFloat32Type;
}

CFNumberRef CFNumberCreate(CFAllocatorRef allocator, CFNumberType type, const void *input)
{
    type = canonical(type);
    if (!cf_allocator_uses_malloc(allocator) || !type || !input || (uintptr_t)input > UINTPTR_MAX - widths[type])
        return NULL;

    // Read only the declared width, including for unaligned guest buffers.
    union { SInt8 i8; SInt16 i16; SInt32 i32; SInt64 i64; float f; double d; } raw;
    memcpy(&raw, input, widths[type]);
    long double value;
    switch (type) {
    case kCFNumberSInt8Type: value = raw.i8; break;
    case kCFNumberSInt16Type: value = raw.i16; break;
    case kCFNumberSInt32Type: value = raw.i32; break;
    case kCFNumberSInt64Type: value = raw.i64; break;
    case kCFNumberFloat32Type: value = raw.f; break;
    default: value = raw.d; break;
    }
    if (isnan(value))
        return kCFNumberNaN;
    if (isinf(value))
        return value < 0 ? kCFNumberNegativeInfinity : kCFNumberPositiveInfinity;
    if (allocator != kCFAllocatorMalloc && type <= kCFNumberSInt64Type && value >= -1 && value <= 12)
        return &small[(int)value + 1];

    struct __CFNumber *n = CFAllocatorAllocate(allocator, sizeof(*n), 0);
    if (!n)
        return NULL;
    n->type = type;
    n->value = value;
    cf_publish(&n->object, CF_NUMBER, NULL);
    return n;
}

static bool write_integer(CFNumberRef n, CFNumberType type, void *output)
{
    long double value = n->value;
    bool floating = n->type >= kCFNumberFloat32Type;
    // x86 truncates to a 32-bit intermediate for narrower destinations.
    // Emulate its out-of-range result without an undefined C conversion.
    int64_t integer;
    if (!floating)
        integer = (int64_t)value;
    else if (type == kCFNumberSInt64Type)
        integer = value >= -0x1p63L && value < 0x1p63L ? (int64_t)value : INT64_MIN;
    else
        integer = value >= -0x1p31L && value < 0x1p31L ? (int64_t)value : INT32_MIN;

    // The low bytes are the best-effort result even when precision is lost.
    if (output)
        memcpy(output, &integer, widths[type]);
    if (value != integer)
        return false;
    // Legacy integer callers also store unsigned bytes and shorts in CFNumber.
    switch (type) {
    case kCFNumberSInt8Type:
        return integer >= INT8_MIN && integer <= (floating ? INT8_MAX : UINT8_MAX);
    case kCFNumberSInt16Type:
        return integer >= INT16_MIN && integer <= (floating ? INT16_MAX : UINT16_MAX);
    case kCFNumberSInt32Type:
        return integer >= INT32_MIN && integer <= INT32_MAX;
    default:
        return true;
    }
}

Boolean CFNumberGetValue(CFNumberRef n, CFNumberType type, void *output)
{
    type = canonical(type);
    if (!type || (uintptr_t)output > UINTPTR_MAX - widths[type] || !cf_lookup(n, CF_NUMBER, false))
        return false;
    if (type <= kCFNumberSInt64Type)
        return write_integer(n, type, output);
    if (type == kCFNumberFloat32Type) {
        // Halfway between FLT_MAX and 2^128 rounds to infinity.
        long double magnitude = fabsl(n->value);
        float result;
        if (magnitude > FLT_MAX) {
            result = magnitude < 0x1.ffffffp127L ? FLT_MAX : INFINITY;
            if (signbit(n->value))
                result = -result;
        } else {
            result = (float)n->value;
        }
        if (output)
            memcpy(output, &result, sizeof(result));
        return result == n->value;
    }
    double result = (double)n->value;
    if (output)
        memcpy(output, &result, sizeof(result));
    return n->type == kCFNumberFloat64Type || result == n->value;
}

CFComparisonResult CFNumberCompare(CFNumberRef left, CFNumberRef right, void *context)
{
    (void)context;
    if (!cf_lookup(left, CF_NUMBER, false) || !cf_lookup(right, CF_NUMBER, false))
        return kCFCompareEqualTo;
    long double a = left->value, b = right->value;
    // The order at zero is -0, NaN, +0. Integer zero is positive.
    if (isnan(a))
        return isnan(b) ? 0 : signbit(b) ? 1 : -1;
    if (isnan(b))
        return signbit(a) ? -1 : 1;
    if (signbit(a) != signbit(b))
        return signbit(a) ? -1 : 1;
    return (a > b) - (a < b);
}

CFHashCode cf_number_hash(CFNumberRef n)
{
    // Equal integer and floating keys must hash alike. Avoid the padding in
    // long double and preserve all bits of large integer keys.
    long double value = n->value;
    if (value >= -0x1p63L && value < 0x1p63L && value == (int64_t)value)
        return (CFHashCode)(int64_t)value;
    double real = (double)value;
    uint64_t bits;
    memcpy(&bits, &real, sizeof(bits));
    return bits;
}

CFStringRef cf_number_description(CFNumberRef n)
{
    char text[64];
    if (n->type <= kCFNumberSInt64Type)
        snprintf(text, sizeof(text), "%lld", (long long)n->value);
    else
        snprintf(text, sizeof(text), "%.*g", n->type == kCFNumberFloat32Type ? FLT_DECIMAL_DIG : DBL_DECIMAL_DIG,
                 (double)n->value);
    return CFStringCreateWithCString(NULL, text, kCFStringEncodingASCII);
}
