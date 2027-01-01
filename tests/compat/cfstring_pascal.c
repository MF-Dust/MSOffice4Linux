// Run the same Mach-O on both runtimes. Byte zero counts the payload only.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(Str255) == 256 && sizeof(CFStringEncoding) == 4, "Pascal string ABI");

static int check_output(CFStringRef s, CFStringEncoding enc, ConstStr255Param expected)
{
    UInt8 out[258];
    CFIndex size = expected[0] + 1;
    memset(out, 0xa5, sizeof(out));
    REQUIRE(CFStringGetPascalString(s, out + 1, size, enc));
    REQUIRE(!memcmp(out + 1, expected, size) && out[0] == 0xa5 && out[size + 1] == 0xa5);
    return 0;
}

static int test_text(void)
{
    const UInt8 bytes[] = {11, 'A', 0, 0xc3, 0xa9, 0xe4, 0xb8, 0xad, 0xf0, 0x9f, 0x98, 0x80};
    UInt8 input[sizeof(bytes) + 1];
    memcpy(input, bytes, sizeof(bytes));
    input[sizeof(bytes)] = '!';
    CFStringRef s = CFStringCreateWithPascalString(NULL, input, kCFStringEncodingUTF8);
    memset(input, 0, sizeof(input));
    CFStringRef ref = CFStringCreateWithCharacters(NULL, u"A\0é中😀", 6);
    REQUIRE(s && ref && CFEqual(s, ref) && CFStringGetLength(s) == 6);
    CFRelease(ref);
    REQUIRE(!check_output(s, kCFStringEncodingUTF8, bytes));
    UInt8 out[16];
    memset(out, 0xa5, sizeof(out));
    REQUIRE(!CFStringGetPascalString(s, out, sizeof(bytes) - 1, kCFStringEncodingUTF8));
    REQUIRE(!out[0] && !memcmp(out + 1, bytes + 1, 7) && out[8] == 0xa5);
    REQUIRE(!CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingASCII));
    REQUIRE(!out[0] && out[1] == 'A' && out[2] == 0);
    REQUIRE(!check_output(s, kCFStringEncodingUTF8, bytes));
    const UInt8 big[] = {12, 0, 'A', 0, 0, 0, 0xe9, 0x4e, 0x2d, 0xd8, 0x3d, 0xde, 0};
    const UInt8 little[] = {12, 'A', 0, 0, 0, 0xe9, 0, 0x2d, 0x4e, 0x3d, 0xd8, 0, 0xde};
    REQUIRE(!check_output(s, kCFStringEncodingUTF16, little));
    REQUIRE(!check_output(s, kCFStringEncodingUTF16LE, little));
    REQUIRE(!check_output(s, kCFStringEncodingUTF16BE, big));
    ref = CFStringCreateWithPascalString(NULL, big, kCFStringEncodingUTF16BE);
    REQUIRE(ref && CFEqual(s, ref));
    CFRelease(ref);
    CFRelease(s);

    const UInt8 marked[] = {5, 0xef, 0xbb, 0xbf, 'a', 0};
    const UInt8 plain[] = {2, 'a', 0};
    s = CFStringCreateWithPascalString(NULL, marked, kCFStringEncodingUTF8);
    REQUIRE(s && !check_output(s, kCFStringEncodingUTF8, plain));
    CFRelease(s);
    const UInt8 truncated[] = {2, 0xe4, 0xb8, 0xad};
    REQUIRE(!CFStringCreateWithPascalString(NULL, truncated, kCFStringEncodingUTF8));

    const UInt8 latin[] = {3, 0xe9, 0, 0xff};
    s = CFStringCreateWithPascalString(NULL, latin, kCFStringEncodingISOLatin1);
    ref = CFStringCreateWithPascalString(NULL, latin, kCFStringEncodingASCII);
    REQUIRE(s && ref && CFEqual(s, ref) && !check_output(s, kCFStringEncodingISOLatin1, latin));
    REQUIRE(!CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingASCII) && !out[0]);
    CFRelease(ref);
    CFRelease(s);
    return 0;
}

static int test_system(void)
{
    CFStringEncoding enc = CFStringGetSystemEncoding();
    REQUIRE(enc == kCFStringEncodingMacRoman && enc == 0);
    REQUIRE(CFStringGetMaximumSizeForEncoding(255, enc) == 255);
    // Cover the entire single-byte alphabet, including embedded zero.
    for (int i = 0; i < 256; ++i) {
        UInt8 input[] = {1, i};
        CFStringRef s = CFStringCreateWithPascalString(NULL, input, enc);
        REQUIRE(s && CFStringGetLength(s) == 1 && !check_output(s, enc, input));
        CFRelease(s);
    }
    const UInt8 legacy[] = {8, 'C', 'a', 'f', 0x8e, ' ', 0xdb, 0xb9, 0xf0};
    CFStringRef s = CFStringCreateWithPascalString(NULL, legacy, enc);
    CFStringRef ref = CFStringCreateWithCharacters(NULL, u"Café €π\uf8ff", 8);
    REQUIRE(s && ref && CFEqual(s, ref));
    CFRelease(s);
    char c[9];
    REQUIRE(CFStringGetCString(ref, c, sizeof(c), enc) && !memcmp(c, legacy + 1, 8) && !c[8]);
    s = CFStringCreateWithCString(NULL, c, enc);
    REQUIRE(s && CFEqual(s, ref));
    CFRelease(s);
    CFDataRef data = CFStringCreateExternalRepresentation(NULL, ref, enc, 0);
    REQUIRE(data && CFDataGetLength(data) == 8 && !memcmp(CFDataGetBytePtr(data), legacy + 1, 8));
    s = CFStringCreateFromExternalRepresentation(NULL, data, enc);
    CFRelease(data);
    REQUIRE(s && CFEqual(s, ref));
    CFRelease(s);
    CFRelease(ref);

    const UInt8 accents[] = {3, 0x8e, 0x80, 0xbd};
    s = CFStringCreateWithCharacters(NULL, u"e\u0301A\u0308Ω", 5);
    REQUIRE(s && !check_output(s, enc, accents));
    CFIndex used;
    UInt8 b[2] = {0, 42};
    REQUIRE(CFStringGetBytes(s, CFRangeMake(0, 5), enc, 0, 0, b, 1, &used) == 2);
    REQUIRE(used == 1 && b[0] == 0x8e && b[1] == 42);
    REQUIRE(CFStringGetBytes(s, CFRangeMake(0, 1), enc, 0, 0, b, 1, &used) == 1);
    REQUIRE(used == 1 && b[0] == 'e' && b[1] == 42);
    CFRelease(s);
    return 0;
}

static int test_limits(void)
{
    Str255 input, out;
    memset(input, 'a', sizeof(input));
    for (int i = 0; i <= 255; ++i) {
        input[0] = i;
        CFStringRef s = CFStringCreateWithPascalString(NULL, input, kCFStringEncodingASCII);
        REQUIRE(s && CFStringGetLength(s) == i && !check_output(s, kCFStringEncodingUTF8, input));
        memset(out, 0xa5, sizeof(out));
        REQUIRE(!CFStringGetPascalString(s, out, i, kCFStringEncodingASCII));
        REQUIRE(out[0] == 0xa5 && out[i] == 0xa5);
        CFRelease(s);
    }
    UniChar units[256];
    for (int i = 0; i < 256; ++i)
        units[i] = 'a';
    CFStringRef s = CFStringCreateWithCharacters(NULL, units, 256);
    REQUIRE(s && !CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingASCII));
    CFRelease(s);
    for (int i = 0; i < 86; ++i)
        units[i] = 0x4e2d;
    for (int i = 0; i < 85; ++i)
        memcpy(input + 1 + 3 * i, "中", 3);
    s = CFStringCreateWithCharacters(NULL, units, 85);
    REQUIRE(s && !check_output(s, kCFStringEncodingUTF8, input));
    CFRelease(s);
    s = CFStringCreateWithCharacters(NULL, units, 86);
    REQUIRE(s && !CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingUTF8));
    REQUIRE(!out[0] && !memcmp(out + 1, input + 1, 255));
    CFRelease(s);
    return 0;
}

int main(void)
{
    if (test_text() || test_system() || test_limits())
        return 1;
    printf("CFSTRING_PASCAL_OK\n");
    return 0;
}
