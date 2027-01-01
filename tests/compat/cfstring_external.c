// Run the same Mach-O against the standalone bindings and Darling.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int round_trip(CFStringEncoding enc, const UniChar *units, CFIndex length,
                      const UInt8 *expected, CFIndex size)
{
    CFStringRef s = CFStringCreateWithCharacters(NULL, units, length);
    REQUIRE(s);
    CFDataRef data = CFStringCreateExternalRepresentation(kCFAllocatorMalloc, s, enc, 0);
    CFRelease(s);
    REQUIRE(data && CFGetTypeID(data) == CFDataGetTypeID() && CFDataGetLength(data) == size);
    REQUIRE(!size || !memcmp(CFDataGetBytePtr(data), expected, size));

    CFStringRef decoded = CFStringCreateFromExternalRepresentation(kCFAllocatorSystemDefault, data, enc);
    CFRelease(data);
    REQUIRE(decoded && CFGetTypeID(decoded) == CFStringGetTypeID() && CFStringGetLength(decoded) == length);
    for (CFIndex i = 0; i < length; ++i)
        REQUIRE(CFStringGetCharacterAtIndex(decoded, i) == units[i]);
    CFRelease(decoded);
    return 0;
}

static int test_encodings(void)
{
    const CFStringEncoding encodings[] = {kCFStringEncodingUTF8, kCFStringEncodingUTF16,
        kCFStringEncodingUTF16LE, kCFStringEncodingUTF16BE, kCFStringEncodingASCII, kCFStringEncodingISOLatin1};
    const UInt8 little[] = {0xff, 0xfe, 'A', 0, 0, 0, 0xfe, 0x56, 0x3d, 0xd8, 0, 0xde};
    const UInt8 big[] = {0, 'A', 0, 0, 0x56, 0xfe, 0xd8, 0x3d, 0xde, 0};
    const UInt8 utf8[] = "A\0图😀";
    const UniChar text[] = u"A\0图😀";
    for (size_t i = 0; i < sizeof(encodings) / sizeof(*encodings); ++i)
        REQUIRE(!round_trip(encodings[i], text, 0, little, encodings[i] == kCFStringEncodingUTF16 ? 2 : 0));
    REQUIRE(!round_trip(kCFStringEncodingUTF8, text, 5, utf8, sizeof(utf8) - 1));
    REQUIRE(!round_trip(kCFStringEncodingUTF16, text, 5, little, sizeof(little)));
    REQUIRE(!round_trip(kCFStringEncodingUTF16LE, text, 5, little + 2, sizeof(little) - 2));
    REQUIRE(!round_trip(kCFStringEncodingUTF16BE, text, 5, big, sizeof(big)));
    REQUIRE(!round_trip(kCFStringEncodingASCII, text, 2, utf8, 2));
    REQUIRE(!round_trip(kCFStringEncodingISOLatin1, u"é\0ÿ", 3, (const UInt8 *)"\xe9\0\xff", 3));
    return 0;
}

static int test_decode(void)
{
    const UInt8 marked[] = {0xfe, 0xff, 0, 'A', 0, 0, 0, 'Z'};
    const UInt8 utf8[] = {0xef, 0xbb, 0xbf, 'A', 0, 'Z'};
    // Unmarked external UTF-16 defaults to big endian. Explicit BE keeps U+FEFF.
    const struct {
        CFStringEncoding encoding;
        const UInt8 *bytes;
        CFIndex size;
        const UniChar *text;
        CFIndex length;
    } cases[] = {
        {kCFStringEncodingUTF16, marked, 8, u"A\0Z", 3},
        {kCFStringEncodingUTF16, marked + 2, 6, u"A\0Z", 3},
        {kCFStringEncodingUTF16BE, marked, 8, u"\ufeffA\0Z", 4},
        {kCFStringEncodingUTF8, utf8, 6, u"A\0Z", 3},
        {kCFStringEncodingUTF16, marked, 0, u"", 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFMutableDataRef bytes = CFDataCreateMutable(NULL, 0);
        REQUIRE(bytes);
        CFDataAppendBytes(bytes, cases[i].bytes, cases[i].size);
        REQUIRE(CFDataGetLength(bytes) == cases[i].size);
        CFStringRef s = CFStringCreateFromExternalRepresentation(NULL, bytes, cases[i].encoding);
        if (cases[i].size)
            memset(CFDataGetMutableBytePtr(bytes), 0x44, cases[i].size);
        CFDataSetLength(bytes, 0);
        CFRelease(bytes);
        CFStringRef expected = CFStringCreateWithCharacters(NULL, cases[i].text, cases[i].length);
        REQUIRE(s && expected && CFEqual(s, expected));
        CFRelease(s);
        CFRelease(expected);
    }
    CFDataRef bad = CFDataCreate(NULL, (const UInt8 *)"A\xf0\x90", 3);
    REQUIRE(bad && !CFStringCreateFromExternalRepresentation(NULL, bad, kCFStringEncodingUTF8));
    CFRelease(bad);
    return 0;
}

static int test_loss(void)
{
    CFStringRef s = CFStringCreateWithCharacters(NULL, u"A\0é图😀!", 7);
    REQUIRE(s);
    // A valid prefix is useful to GetBytes but is not a complete representation.
    CFIndex used;
    REQUIRE(CFStringGetBytes(s, CFRangeMake(0, 7), kCFStringEncodingASCII, 0, 1, NULL, 0, &used) == 2);
    REQUIRE(used == 2 && !CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingASCII, 0));
    REQUIRE(!CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingISOLatin1, 0));
    CFDataRef ascii = CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingASCII, '?');
    CFDataRef latin = CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingISOLatin1, '*');
    CFRelease(s);
    REQUIRE(ascii && CFDataGetLength(ascii) == 7 && !memcmp(CFDataGetBytePtr(ascii), "A\0????" "!", 7));
    REQUIRE(latin && CFDataGetLength(latin) == 7 && !memcmp(CFDataGetBytePtr(latin), "A\0\xe9***!", 7));
    CFRelease(ascii);
    CFRelease(latin);
    const UniChar broken[] = {'A', 0xd800, 'Z'};
    s = CFStringCreateWithCharacters(NULL, broken, 3);
    REQUIRE(s && !CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingUTF8, 0));
    CFRelease(s);
    REQUIRE(!round_trip(kCFStringEncodingUTF16BE, broken, 3, (const UInt8 *)"\0A\xd8\0\0Z", 6));
    return 0;
}

int main(void)
{
    if (test_encodings() || test_decode() || test_loss())
        return 1;
    printf("CFSTRING_EXTERNAL_OK\n");
    return 0;
}
