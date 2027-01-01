// Use the same x86_64 Mach-O to check integer and floating-point results
// in the standalone runner and Darling.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
#define TEXT(literal) u##literal, (sizeof(u##literal) / sizeof(UniChar) - 1)

_Static_assert(sizeof(SInt32) == 4 && (SInt32)-1 < 0 && sizeof(double) == 8, "Darwin numeric ABI");
_Static_assert(_Generic(CFStringGetIntValue(NULL), SInt32: 1, default: 0), "signed 32-bit result");
_Static_assert(_Generic(CFStringGetDoubleValue(NULL), double: 1, default: 0), "double result");

static int test_values(void)
{
    const struct {
        const UniChar *text;
        CFIndex length;
        SInt32 integer;
        double real;
    } cases[] = {
        {TEXT(""), 0, 0},
        {TEXT(" \t\r\n"), 0, 0},
        {TEXT("+"), 0, 0},
        {TEXT("-."), 0, 0},
        {TEXT("+-4"), 0, 0},
        {TEXT("abc123"), 0, 0},
        {TEXT("００７"), 0, 0},
        {TEXT("٢٣"), 0, 0},
        {TEXT("−42"), 0, 0},
        {TEXT("0x1.fp3"), 0, 0},
        {TEXT("-Infinity"), 0, 0},
        {TEXT("NaN"), 0, 0},
        {TEXT("\r\n +0123.25pt"), 123, 123.25},
        {TEXT("\u00a0\u2003\u3000-7.5图"), -7, -7.5},
        {TEXT("-  2"), -2, 0},
        {TEXT("+\t03"), 3, 0},
        {TEXT("\0-3"), -3, -3},
        {TEXT("7\0.5"), 7, 7},
        {TEXT("-12.5\0e2"), -12, -12.5},
        {TEXT("8,75"), 8, 8},
        {TEXT("-.5px"), 0, -0.5},
        {TEXT("1.25.75"), 1, 1.25},
        {TEXT("1.e+3"), 1, 1000},
        {TEXT("+.125E2"), 0, 12.5},
        {TEXT("25e-1"), 25, 2.5},
        {TEXT("-17e+"), -17, -17},
        {TEXT("2e 3"), 2, 2},
        {TEXT("2147483647"), INT32_MAX, 2147483647.0},
        {TEXT("2147483648"), INT32_MAX, 2147483648.0},
        {TEXT("-2147483648"), INT32_MIN, -2147483648.0},
        {TEXT("-2147483649"), INT32_MIN, -2147483649.0},
        {TEXT("18446744073709551616"), INT32_MAX, 0x1p64},
        {TEXT("-9007199254740993"), INT32_MIN, -0x1p53},
        {TEXT("-0"), 0, -0.0},
        {TEXT("-1e-500"), -1, -0.0},
        {TEXT("5e-324"), 5, 0x1p-1074},
        {TEXT("1.7976931348623157e308"), 1, 0x1.fffffffffffffp1023},
        {TEXT("1e309"), 1, __builtin_inf()},
        {TEXT("-1e309"), -1, -__builtin_inf()},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFStringRef s = CFStringCreateWithCharacters(NULL, cases[i].text, cases[i].length);
        REQUIRE(s);
        SInt32 integer = CFStringGetIntValue(s);
        double real = CFStringGetDoubleValue(s);
        CFRelease(s);
        if (integer != cases[i].integer || real != cases[i].real ||
            __builtin_signbit(real) != __builtin_signbit(cases[i].real)) {
            fprintf(stderr, "failed case %ld: %d %a\n", (long)i, integer, real);
            return 1;
        }
    }
    return 0;
}

static int test_fields(void)
{
    CFStringRef line = CFStringCreateWithCString(NULL, "图😀=-125.5e-1pt", kCFStringEncodingUTF8);
    CFStringRef sep = CFStringCreateWithCharacters(NULL, TEXT("="));
    REQUIRE(line && sep);
    CFRange pos = CFStringFind(line, sep, 0);
    REQUIRE(pos.location == 3 && pos.length == 1);
    CFStringRef field = CFStringCreateWithSubstring(NULL, line, CFRangeMake(pos.location + pos.length, 9));
    CFRelease(line);
    CFRelease(sep);
    REQUIRE(field && CFStringGetIntValue(field) == -125 && CFStringGetDoubleValue(field) == -12.55);
    CFRelease(field);

    // Converting the significand alone would overflow. The exponent
    // must participate in rounding, even after a long run of zeroes.
    UniChar digits[405] = {'1'};
    for (int i = 1; i < 400; ++i)
        digits[i] = '0';
    digits[400] = 'e';
    digits[401] = '-';
    digits[402] = '3';
    digits[403] = digits[404] = '9';
    CFStringRef large = CFStringCreateWithCharacters(NULL, digits, 405);
    REQUIRE(large && CFStringGetIntValue(large) == INT32_MAX && CFStringGetDoubleValue(large) == 1.0);
    CFRelease(large);
    return 0;
}

int main(void)
{
    if (test_values() || test_fields())
        return 1;
    printf("CFSTRING_NUMBER_OK\n");
    return 0;
}
