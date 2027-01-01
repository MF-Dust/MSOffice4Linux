// Standalone policies for invalid ranges, non-scalar text and file names.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_conversions(void)
{
    const UniChar units[] = {1, 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff,
                             0xd800, 0xdc00, 0xdbff, 0xdfff};
    const char utf8[] = "\x01\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf"
                        "\xf0\x90\x80\x80\xf4\x8f\xbf\xbf";
    CFStringRef s = CFStringCreateWithCharacters(NULL, units, 12);
    CFStringRef decoded = CFStringCreateWithCString(NULL, utf8, kCFStringEncodingUTF8);
    REQUIRE(s && decoded && CFEqual(s, decoded));
    REQUIRE(!memcmp(CFStringGetCharactersPtr(decoded), units, sizeof(units)));
    REQUIRE(!memcmp(CFStringGetCStringPtr(s, kCFStringEncodingUTF8), utf8, sizeof(utf8)));
    REQUIRE(!CFStringGetCStringPtr(s, kCFStringEncodingASCII));
    CFRelease(s);
    CFRelease(decoded);

    const UniChar with_zero[] = {'a', 0, 'z'};
    s = CFStringCreateWithCharacters(NULL, with_zero, 3);
    char out[6] = "!!!!!";
    REQUIRE(s && !CFStringGetCString(s, out, 3, kCFStringEncodingUTF8) && !strcmp(out, "!!!!!"));
    REQUIRE(CFStringGetCString(s, out, 4, kCFStringEncodingUTF8) && !memcmp(out, "a\0z\0!", 5));
    memset(out, '!', 5);
    REQUIRE(CFStringGetCString(s, out, 4, kCFStringEncodingASCII) && !memcmp(out, "a\0z\0!", 5));
    CFRelease(s);

    CFStringRef label = CFStringCreateWithCharacters(NULL, u"kCGColorBlack", 13);
    CFStringRef part = CFStringCreateWithSubstring(NULL, kCGColorBlack, CFRangeMake(8, 5));
    REQUIRE(label && CFEqual(kCGColorBlack, label) && part);
    REQUIRE(!memcmp(CFStringGetCharactersPtr(kCGColorBlack), u"kCGColorBlack", 13 * sizeof(UniChar)));
    REQUIRE(CFStringGetCharacterAtIndex(kCGColorBlack, 8) == 'B');
    REQUIRE(CFStringGetCString(part, out, 6, kCFStringEncodingASCII) && !strcmp(out, "Black"));
    CFRelease(part);
    CFRelease(label);
    return 0;
}

static int test_non_path_text(void)
{
    const UniChar cases[][3] = {{'a', 0, 'b'}, {'a', 'b', 0}, {'a', 0xd800, 'b'},
                                {'a', 0xdc00, 'b'}, {'a', 'b', 0xdbff}};
    CFURLRef base = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/tmp", 4, true);
    REQUIRE(base);
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFStringRef s = CFStringCreateWithCharacters(NULL, cases[i], 3);
        CFStringRef copy = CFStringCreateCopy(NULL, s);
        REQUIRE(s && copy && CFEqual(s, copy) && CFStringGetLength(s) == 3);
        CFDataRef data = CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingUTF16, 0);
        CFStringRef decoded = CFStringCreateFromExternalRepresentation(NULL, data, kCFStringEncodingUTF16);
        CFRelease(data);
        REQUIRE(decoded && CFEqual(decoded, s));
        REQUIRE(!CFURLCreateWithFileSystemPath(NULL, decoded, kCFURLPOSIXPathStyle, false));
        CFRelease(decoded);
        if (i >= 2)
            REQUIRE(!CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingUTF8, '?'));
        REQUIRE(!CFStringGetCStringPtr(s, kCFStringEncodingUTF8));
        char buffer[8] = "intact";
        if (i >= 2)
            REQUIRE(!CFStringGetCString(s, buffer, sizeof(buffer), kCFStringEncodingUTF8));
        REQUIRE(!CFStringGetMaximumSizeOfFileSystemRepresentation(s));
        REQUIRE(!CFStringGetFileSystemRepresentation(s, buffer, sizeof(buffer)) && !strcmp(buffer, "intact"));
        REQUIRE(!CFURLCreateWithFileSystemPath(NULL, s, kCFURLPOSIXPathStyle, false));
        REQUIRE(!CFURLCreateWithString(NULL, s, base));
        REQUIRE(!CFURLCreateCopyAppendingPathComponent(NULL, base, s, false));
        REQUIRE(!CFURLCreateCopyAppendingPathExtension(NULL, base, s));

        const void *items[] = {s, copy};
        CFArrayRef a = CFArrayCreate(NULL, items, 2, &kCFTypeArrayCallBacks);
        CFRelease(copy);
        CFRelease(s);
        CFStringRef desc = CFCopyDescription(a);
        CFRelease(a);
        const UniChar *text = CFStringGetCharactersPtr(desc);
        REQUIRE(text && CFStringGetLength(desc) == 10);
        REQUIRE(text[0] == '(' && text[4] == ',' && text[5] == ' ' && text[9] == ')');
        REQUIRE(!memcmp(text + 1, cases[i], sizeof(cases[i])) && !memcmp(text + 6, cases[i], sizeof(cases[i])));
        CFRelease(desc);
    }
    CFRelease(base);
    return 0;
}

static int test_counted_bytes(void)
{
    const CFStringEncoding encodings[] = {kCFStringEncodingUTF8, kCFStringEncodingASCII,
        kCFStringEncodingISOLatin1, kCFStringEncodingUTF16, kCFStringEncodingUTF16LE, kCFStringEncodingUTF16BE,
        kCFStringEncodingMacRoman};
    const int widths[] = {3, 1, 1, 2, 2, 2, 1};
    const UInt8 input[] = {'a', 0, 'b', 0};
    CFRange all = CFRangeMake(0, 13);
    UInt8 out[8] = "intact";
    CFIndex used = -1;
    for (size_t i = 0; i < sizeof(encodings) / sizeof(*encodings); ++i) {
        CFStringEncoding enc = encodings[i];
        CFIndex limit = PTRDIFF_MAX / widths[i];
        REQUIRE(CFStringGetMaximumSizeForEncoding(limit, enc) == limit * widths[i]);
        if (widths[i] > 1)
            REQUIRE(CFStringGetMaximumSizeForEncoding(limit + 1, enc) == kCFNotFound);
        REQUIRE(CFStringGetMaximumSizeForEncoding(-1, enc) == kCFNotFound);
        REQUIRE(!CFStringGetMaximumSizeForEncoding(0, enc));
        CFStringRef empty = CFStringCreateWithBytes(NULL, NULL, 0, enc, 0);
        REQUIRE(empty && !CFStringGetLength(empty));
        CFRelease(empty);
        REQUIRE(!CFStringCreateWithBytes(NULL, NULL, 2, enc, 0));
        REQUIRE(!CFStringCreateWithBytes(NULL, input, -2, enc, 0));
        REQUIRE(!CFStringCreateWithBytes(NULL, input, PTRDIFF_MAX - 1, enc, 1));
        REQUIRE(!CFStringCreateWithBytes(NULL, (const UInt8 *)(UINTPTR_MAX - 1), 2, enc, 1));
        REQUIRE(!CFStringCreateWithBytes(kCFAllocatorNull, input, 2, enc, 0));
        if (widths[i] == 2)
            REQUIRE(!CFStringCreateWithBytes(NULL, input, 3, enc, 1));
        for (CFIndex cap = -1; cap <= (enc == kCFStringEncodingUTF16 ? 1 : 0); ++cap) {
            used = -1;
            REQUIRE(!CFStringGetBytes(kCGColorBlack, all, enc, 0, 1, out, cap, &used) && !used);
        }
        REQUIRE(!CFStringGetBytes(kCGColorBlack, all, enc, 0, 0, (UInt8 *)(UINTPTR_MAX - 1), 2, &used));
        REQUIRE(!CFStringGetBytes(NULL, all, enc, 0, 0, out, sizeof(out), &used));
        REQUIRE(!CFStringGetBytes((CFStringRef)kCFAllocatorMalloc, all, enc, 0, 0, out, sizeof(out), &used));
    }
    REQUIRE(CFStringGetMaximumSizeForEncoding(1, 123) == kCFNotFound);
    REQUIRE(!CFStringCreateWithBytes(NULL, input, 4, 123, 0));
    REQUIRE(!CFStringGetBytes(kCGColorBlack, all, 123, '?', 0, out, sizeof(out), &used) && !used);
    REQUIRE(!CFStringGetBytes(kCGColorBlack, all, kCFStringEncodingUTF8, 0, 0, out, sizeof(out),
                              (CFIndex *)(UINTPTR_MAX - 1)));
    REQUIRE(!memcmp(out, "intact\0", sizeof(out)));
    memset(out, 0xa5, sizeof(out));
    REQUIRE(CFStringGetBytes(kCGColorBlack, CFRangeMake(8, 5), kCFStringEncodingUTF8, 0, 0, out, 5, &used) == 5);
    REQUIRE(used == 5 && !memcmp(out, "Black", 5) && out[5] == 0xa5);

    // The byte API can hold embedded and trailing zeroes. No resulting
    // string may be passed to a file API as a silently truncated name.
    const UInt8 marked[] = {0xef, 0xbb, 0xbf, 'a', 0, 'b', 0};
    for (CFIndex n = 5; n <= 7; ++n) {
        CFStringRef s = CFStringCreateWithBytes(NULL, marked, n, kCFStringEncodingUTF8, 0);
        REQUIRE(s && CFStringGetLength(s) == n - 3 && !CFStringGetCStringPtr(s, kCFStringEncodingUTF8));
        REQUIRE(!CFURLCreateWithFileSystemPath(NULL, s, kCFURLPOSIXPathStyle, false));
        CFRelease(s);
    }
    CFStringRef name = CFStringCreateWithFileSystemRepresentation(NULL, (const char *)marked);
    REQUIRE(name && CFStringGetLength(name) == 2 && CFStringGetCharacterAtIndex(name, 0) == 0xfeff);
    CFRelease(name);
    const UInt8 raw[] = {42, 0, 'A', 0xd8, 0, 0, 'Z'};
    CFStringRef s = CFStringCreateWithBytes(NULL, raw + 1, 6, kCFStringEncodingUTF16BE, 0);
    REQUIRE(s && !CFStringGetCStringPtr(s, kCFStringEncodingUTF8));
    REQUIRE(!CFURLCreateWithFileSystemPath(NULL, s, kCFURLPOSIXPathStyle, false));
    all = CFRangeMake(0, 3);
    memset(out, 0xa5, sizeof(out));
    REQUIRE(CFStringGetBytes(s, all, kCFStringEncodingUTF8, '?', 0, out, 8, &used) == 1);
    REQUIRE(used == 1 && out[0] == 'A' && out[1] == 0xa5);
    REQUIRE(CFStringGetBytes(s, CFRangeMake(2, 1), kCFStringEncodingUTF8, 0, 0, out, 8, &used) == 1);
    REQUIRE(used == 1 && out[0] == 'Z');
    REQUIRE(CFStringGetBytes(s, all, kCFStringEncodingUTF16BE, 0, 1, out, 8, &used) == 3);
    REQUIRE(used == 6 && !memcmp(out, raw + 1, 6));
    CFRelease(s);
    return 0;
}

static int test_pascal(void)
{
    const UInt8 input[] = {3, 'x', 0, 'y'};
    CFStringEncoding enc = CFStringGetSystemEncoding();
    REQUIRE(!CFStringCreateWithPascalString(NULL, NULL, enc));
    REQUIRE(!CFStringCreateWithPascalString(NULL, (ConstStr255Param)UINTPTR_MAX, enc));
    REQUIRE(!CFStringCreateWithPascalString(kCFAllocatorNull, input, enc));
    REQUIRE(!CFStringCreateWithPascalString(NULL, input, 123));
    REQUIRE(!CFStringCreateWithPascalString(NULL, (const UInt8[]){1, 0xa9}, kCFStringEncodingUTF8));
    UInt8 out[300];
    memset(out, 0xa5, sizeof(out));
    REQUIRE(!CFStringGetPascalString(kCGColorBlack, NULL, 14, enc));
    REQUIRE(!CFStringGetPascalString(kCGColorBlack, (StringPtr)(UINTPTR_MAX - 1), 14, enc));
    REQUIRE(!CFStringGetPascalString(kCGColorBlack, out, -1, enc));
    REQUIRE(!CFStringGetPascalString(kCGColorBlack, out, 0, enc));
    REQUIRE(!CFStringGetPascalString(kCGColorBlack, out, 14, 123));
    const CFStringRef bad[] = {NULL, (CFStringRef)(uintptr_t)1, (CFStringRef)kCFAllocatorMalloc};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        REQUIRE(!CFStringGetPascalString(bad[i], out, sizeof(out), enc));
    REQUIRE(out[0] == 0xa5 && out[1] == 0xa5);
    REQUIRE(CFStringGetPascalString(kCGColorBlack, out, 14, enc));
    REQUIRE(out[0] == 13 && !memcmp(out + 1, "kCGColorBlack", 13) && out[14] == 0xa5);
    REQUIRE(CFStringGetCStringPtr(kCGColorBlack, enc));

    CFStringRef s = CFStringCreateWithPascalString(NULL, input, enc);
    REQUIRE(s && !CFStringGetCStringPtr(s, enc) && !CFStringGetCStringPtr(s, kCFStringEncodingUTF8));
    REQUIRE(!CFURLCreateWithFileSystemPath(NULL, s, kCFURLPOSIXPathStyle, false));
    char c[5] = "!!!!";
    REQUIRE(!CFStringGetCString(s, c, 3, enc) && !strcmp(c, "!!!!"));
    REQUIRE(CFStringGetCString(s, c, 4, enc) && !memcmp(c, "x\0y\0", 4));
    CFRelease(s);

    // An unsupported accent must not leave its base in the converted prefix.
    s = CFStringCreateWithCharacters(NULL, u"xA\u0304中", 4);
    CFIndex used;
    REQUIRE(s && !CFStringGetCString(s, c, sizeof(c), enc) && !memcmp(c, "x\0y\0", 4));
    out[1] = 0xa5;
    REQUIRE(CFStringGetBytes(s, CFRangeMake(0, 4), enc, 0, 0, out, 4, &used) == 1);
    REQUIRE(used == 1 && out[0] == 'x' && out[1] == 0xa5);
    REQUIRE(CFStringGetBytes(s, CFRangeMake(0, 4), enc, '?', 0, out, 4, &used) == 4);
    REQUIRE(used == 3 && !memcmp(out, "x??", 3));
    REQUIRE(!CFStringCreateExternalRepresentation(NULL, s, enc, 0));
    CFRelease(s);

    const UInt8 little[] = {8, 0xff, 0xfe, 'A', 0, 0, 0xd8, 0, 0};
    const CFStringEncoding wide[] = {kCFStringEncodingUTF16, kCFStringEncodingUTF16LE, kCFStringEncodingUTF16BE};
    for (int i = 0; i < 3; ++i) {
        REQUIRE(!CFStringCreateWithPascalString(NULL, input, wide[i]));
        s = CFStringCreateWithPascalString(NULL, little, wide[i]);
        REQUIRE(s && CFStringGetLength(s) == 4);
        REQUIRE(CFStringGetCharacterAtIndex(s, 0) == (i == 2 ? 0xfffe : 0xfeff));
        REQUIRE(CFStringGetPascalString(s, out, sizeof(little), wide[i]) && !memcmp(out, little, sizeof(little)));
        if (i != 2) {
            REQUIRE(!CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingUTF8));
            REQUIRE(!out[0] && !memcmp(out + 1, "\xef\xbb\xbf" "A", 4));
        }
        CFRelease(s);
    }

    UniChar units[128];
    for (int i = 0; i < 128; ++i)
        units[i] = 0xe9;
    s = CFStringCreateWithCharacters(NULL, units, 128);
    REQUIRE(s && !CFStringGetCStringPtr(s, enc));
    memset(out, 0xa5, sizeof(out));
    REQUIRE(!CFStringGetPascalString(s, out, 1, enc) && !out[0] && out[1] == 0xa5);
    // A payload of 256 bytes cannot be represented even when it fits.
    REQUIRE(!CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingUTF8));
    REQUIRE(!out[0] && out[254] == 0xa9 && out[255] == 0xa5 && out[256] == 0xa5);
    REQUIRE(!CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingUTF16));
    REQUIRE(!out[0] && !out[254] && out[255] == 0xa5 && out[256] == 0xa5);
    REQUIRE(CFStringGetPascalString(s, out, sizeof(out), enc) && out[0] == 128 && out[128] == 0x8e);
    CFRelease(s);
    return 0;
}

static int test_external(void)
{
    CFStringRef empty = CFStringCreateWithCharacters(NULL, NULL, 0);
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(empty && data);
    REQUIRE(!CFStringCreateExternalRepresentation(NULL, empty, 123, '?'));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, data, 123));
    REQUIRE(!CFStringCreateExternalRepresentation(NULL, NULL, kCFStringEncodingUTF16, 0));
    REQUIRE(!CFStringCreateExternalRepresentation(NULL, (CFStringRef)data, kCFStringEncodingUTF8, 0));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, NULL, kCFStringEncodingUTF8));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, (CFDataRef)empty, kCFStringEncodingUTF16));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, (CFDataRef)(uintptr_t)1, kCFStringEncodingASCII));
    REQUIRE(!CFStringCreateExternalRepresentation(kCFAllocatorNull, empty, kCFStringEncodingASCII, 0));
    REQUIRE(!CFStringCreateFromExternalRepresentation(kCFAllocatorNull, data, kCFStringEncodingUTF8));
    CFRelease(empty);

    const UInt8 odd[] = {0xff, 0xfe, 'A'};
    CFDataAppendBytes(data, odd, sizeof(odd));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, data, kCFStringEncodingUTF16));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, data, kCFStringEncodingUTF16LE));
    REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, data, kCFStringEncodingUTF16BE));
    REQUIRE(CFGetRetainCount(data) == 1 && CFDataGetLength(data) == 3);
    REQUIRE(!memcmp(CFDataGetBytePtr(data), odd, sizeof(odd)));
    CFRelease(data);

    CFDataRef label = CFStringCreateExternalRepresentation(NULL, kCGColorBlack, kCFStringEncodingUTF8, 0);
    REQUIRE(label && CFDataGetLength(label) == 13 && !memcmp(CFDataGetBytePtr(label), "kCGColorBlack", 13));
    REQUIRE(!CFDataGetMutableBytePtr((CFMutableDataRef)label));
    CFRelease(label);
    CFStringRef s = CFStringCreateWithCharacters(NULL, u"A\u0301é", 3);
    REQUIRE(s && !CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingISOLatin1, 0));
    CFDataRef ascii = CFStringCreateExternalRepresentation(NULL, s, kCFStringEncodingASCII, 0xff);
    CFRelease(s);
    REQUIRE(ascii && !CFDataGetMutableBytePtr((CFMutableDataRef)ascii));
    REQUIRE(CFDataGetLength(ascii) == 3 && !memcmp(CFDataGetBytePtr(ascii), "A\xff\xff", 3));
    CFRelease(ascii);
    return 0;
}

static int test_find(void)
{
    CFRange all = CFRangeMake(0, 13), result = {71, 72};
    CFStringRef black = CFStringCreateWithCharacters(NULL, u"Black", 5);
    REQUIRE(black && CFStringHasSuffix(kCGColorBlack, black));
    REQUIRE(CFStringFindWithOptions(kCGColorBlack, black, all, 0, &result));
    REQUIRE(result.location == 8 && result.length == 5);
    const CFStringRef bad[] = {NULL, (CFStringRef)(uintptr_t)1, (CFStringRef)kCFAllocatorMalloc};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        REQUIRE(!CFStringHasPrefix(bad[i], black) && !CFStringHasSuffix(black, bad[i]));
        REQUIRE(!CFStringFindWithOptions(bad[i], black, all, 0, &result));
        REQUIRE(!CFStringFindWithOptions(kCGColorBlack, bad[i], all, kCFCompareCaseInsensitive, &result));
        REQUIRE(!CFStringCreateArrayWithFindResults(NULL, bad[i], black, all, 0));
        REQUIRE(!CFStringCreateArrayWithFindResults(NULL, kCGColorBlack, bad[i], all, 0));
        REQUIRE(!CFStringCreateArrayBySeparatingStrings(NULL, bad[i], black));
        REQUIRE(!CFStringCreateArrayBySeparatingStrings(NULL, black, bad[i]));
        CFRange miss = CFStringFind(bad[i], bad[i], 0);
        REQUIRE(miss.location == kCFNotFound && miss.length == 0);
    }
    const CFStringCompareFlags unsupported[] = {2, kCFCompareLocalized, 1UL << 63, ~0UL};
    for (size_t i = 0; i < sizeof(unsupported) / sizeof(*unsupported); ++i) {
        REQUIRE(!CFStringFindWithOptions(kCGColorBlack, black, all, unsupported[i], &result));
        REQUIRE(!CFStringCreateArrayWithFindResults(NULL, kCGColorBlack, black, all, unsupported[i]));
        CFRange miss = CFStringFind(kCGColorBlack, black, unsupported[i]);
        REQUIRE(miss.location == kCFNotFound && miss.length == 0);
    }
    REQUIRE(!CFStringFindWithOptions(kCGColorBlack, black, all, 0, (CFRange *)(UINTPTR_MAX - 1)));
    REQUIRE(result.location == 8 && result.length == 5);
    CFRelease(black);

    // The returned range indexes the original text, including after an
    // expansion, embedded zero, supplementary case pair and reordered marks.
    const UniChar input[] = u"ß\0𐐀a\u0308\u0323ßZ";
    CFStringRef text = CFStringCreateWithCharacters(NULL, input, 9);
    CFStringRef part = CFStringCreateWithCharacters(NULL, u"𐐨ạ\u0308SS", 6);
    REQUIRE(text && part);
    CFStringCompareFlags options = kCFCompareCaseInsensitive | kCFCompareNonliteral;
    REQUIRE(CFStringFindWithOptions(text, part, CFRangeMake(1, 7), options | kCFCompareBackwards |
                                    kCFCompareAnchored, &result));
    REQUIRE(result.location == 2 && result.length == 6);
    REQUIRE(!CFStringFindWithOptions(text, part, CFRangeMake(1, 6), options, &result));
    CFRelease(part);
    part = CFStringCreateWithCharacters(NULL, u"\u0323", 1);
    REQUIRE(part && !CFStringFindWithOptions(text, part, CFRangeMake(4, 3), kCFCompareNonliteral, NULL));
    REQUIRE(CFStringFindWithOptions(text, part, CFRangeMake(4, 3), kCFCompareDiacriticInsensitive, &result));
    REQUIRE(result.location == 6 && result.length == 1);
    CFRelease(part);
    CFRelease(text);

    // Halfwidth ka plus its voicing mark needs both width folding and
    // canonical decomposition to match a precomposed fullwidth ga.
    text = CFStringCreateWithCharacters(NULL, u"ｶﾞ", 2);
    part = CFStringCreateWithCharacters(NULL, u"ガ", 1);
    REQUIRE(text && part && !CFStringHasPrefix(text, part) && !CFStringHasSuffix(text, part));
    REQUIRE(CFStringFind(text, part, kCFCompareWidthInsensitive).location == kCFNotFound);
    options = kCFCompareWidthInsensitive | kCFCompareNonliteral;
    result = CFStringFind(text, part, options);
    REQUIRE(result.location == 0 && result.length == 2);
    result = CFStringFind(part, text, options);
    REQUIRE(result.location == 0 && result.length == 1);
    CFRelease(part);
    CFRelease(text);
    return 0;
}

static int test_fields(void)
{
    CFStringRef text = CFStringCreateWithCharacters(NULL, u"图😀\0😀\0B", 8);
    CFStringRef sep = CFStringCreateWithCharacters(NULL, u"😀\0", 3);
    CFArrayRef parts = CFStringCreateArrayBySeparatingStrings(kCFAllocatorMalloc, text, sep);
    REQUIRE(parts && CFArrayGetCount(parts) == 3);
    CFArrayRemoveAllValues((CFMutableArrayRef)parts);
    REQUIRE(CFArrayGetCount(parts) == 3 && !CFStringGetLength(CFArrayGetValueAtIndex(parts, 1)));
    CFStringRef joined = CFStringCreateByCombiningStrings(kCFAllocatorSystemDefault, parts, sep);
    REQUIRE(joined && CFEqual(joined, text) && !CFStringGetCStringPtr(joined, kCFStringEncodingUTF8));
    CFRelease(joined);
    REQUIRE(!CFStringCreateByCombiningStrings(NULL, parts, NULL));
    REQUIRE(!CFStringCreateByCombiningStrings(NULL, (CFArrayRef)text, sep));
    REQUIRE(!CFStringCreateByCombiningStrings(kCFAllocatorNull, parts, sep));
    REQUIRE(!CFStringCreateArrayBySeparatingStrings(kCFAllocatorNull, text, sep));
    CFRelease(parts);

    CFRange all = CFRangeMake(0, 8);
    REQUIRE(!CFStringCreateArrayWithFindResults(kCFAllocatorNull, text, sep, all, 0));
    CFArrayRef hits = CFStringCreateArrayWithFindResults(NULL, text, sep, all, 0);
    CFRelease(text);
    CFRelease(sep);
    REQUIRE(hits && CFArrayGetCount(hits) == 2);
    CFArrayRemoveAllValues((CFMutableArrayRef)hits);
    CFRange match = {4, 3};
    REQUIRE(CFArrayGetFirstIndexOfValue(hits, CFRangeMake(0, 2), &match) == 1);
    REQUIRE(!CFStringCreateByCombiningStrings(NULL, hits, kCGColorBlack));
    CFMutableArrayRef work = CFArrayCreateMutableCopy(NULL, 0, hits);
    REQUIRE(work && CFEqual(work, hits));
    CFRelease(hits);
    CFArrayAppendArray(work, work, CFRangeMake(0, 2));
    CFArrayRemoveValueAtIndex(work, 0);
    const CFRange *last = CFArrayGetValueAtIndex(work, 2);
    REQUIRE(last && last->location == 4 && last->length == 3);
    CFRelease(work);

    const UniChar face[] = {0xd83d, 0xde00};
    CFStringRef high = CFStringCreateWithCharacters(NULL, face, 1);
    CFStringRef low = CFStringCreateWithCharacters(NULL, face + 1, 1);
    CFStringRef empty = CFStringCreateWithCharacters(NULL, NULL, 0);
    work = CFArrayCreateMutable(NULL, 0, NULL);
    REQUIRE(high && low && empty && work);
    CFArrayAppendValue(work, high);
    REQUIRE(!CFStringCreateByCombiningStrings(kCFAllocatorNull, work, empty));
    CFArrayAppendValue(work, low);
    joined = CFStringCreateByCombiningStrings(NULL, work, empty);
    REQUIRE(joined && CFStringGetLength(joined) == 2);
    REQUIRE(!strcmp(CFStringGetCStringPtr(joined, kCFStringEncodingUTF8), "😀"));
    CFRelease(joined);
    joined = CFStringCreateByCombiningStrings(NULL, work, kCGColorBlack);
    REQUIRE(joined && CFStringGetLength(joined) == 15 && !CFStringGetCStringPtr(joined, kCFStringEncodingUTF8));
    REQUIRE(CFStringGetCharacterAtIndex(joined, 0) == face[0] && CFStringGetCharacterAtIndex(joined, 14) == face[1]);
    CFRelease(joined);
    CFArrayAppendValue(work, (const void *)(uintptr_t)1);
    REQUIRE(!CFStringCreateByCombiningStrings(NULL, work, empty));
    CFRelease(work);
    CFRelease(high);
    CFRelease(low);
    CFRelease(empty);
    return 0;
}

static int test_compare(void)
{
    CFStringRef black = CFStringCreateWithCharacters(NULL, u"black", 5);
    CFRange tail = CFRangeMake(8, 5);
    CFStringCompareFlags fold = kCFCompareCaseInsensitive;
    REQUIRE(black && CFStringCompareWithOptions(kCGColorBlack, black, tail, fold) == kCFCompareEqualTo);
    REQUIRE(CFStringCompareWithOptions(kCGColorBlack, black, tail, 0) == kCFCompareLessThan);
    REQUIRE(CFStringCompare(kCGColorBlack, kCGColorWhite, 0) == kCFCompareLessThan);
    const CFStringRef bad[] = {NULL, (CFStringRef)(uintptr_t)1, (CFStringRef)kCFAllocatorMalloc};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        REQUIRE(CFStringCompare(bad[i], black, 0) == kCFCompareEqualTo);
        REQUIRE(CFStringCompare(black, bad[i], fold) == kCFCompareEqualTo);
        REQUIRE(CFStringCompareWithOptions(bad[i], black, CFRangeMake(0, 0), 0) == kCFCompareEqualTo);
        REQUIRE(CFStringCompareWithOptions(kCGColorBlack, bad[i], tail, fold) == kCFCompareEqualTo);
    }
    // No locale service. Unrecognized bits do not suppress supported options.
    REQUIRE(!CFStringCompareWithOptions(kCGColorBlack, black, tail, fold | kCFCompareLocalized | (1UL << 63)));
    CFRelease(black);

    // Neither a NUL nor a UTF-16 surrogate split may end a counted comparison.
    CFStringRef a = CFStringCreateWithCharacters(NULL, u"a\0X", 3);
    CFStringRef b = CFStringCreateWithCharacters(NULL, u"A\0y", 3);
    REQUIRE(a && b && CFStringCompare(a, b, fold) == kCFCompareLessThan);
    CFRelease(a);
    CFRelease(b);
    a = CFStringCreateWithCharacters(NULL, u"𐐀ｶﾞ", 4);
    b = CFStringCreateWithCharacters(NULL, u"𐐨ガ", 3);
    CFStringCompareFlags flags = fold | kCFCompareWidthInsensitive | kCFCompareNonliteral;
    REQUIRE(a && b && !CFStringCompare(a, b, flags) && !CFEqual(a, b));
    REQUIRE(CFStringCompare(a, b, flags | kCFCompareForcedOrdering) == kCFCompareLessThan);
    CFRelease(a);
    CFRelease(b);
    a = CFStringCreateWithCharacters(NULL, u"a\u0301", 2);
    b = CFStringCreateWithCharacters(NULL, u"a", 1);
    flags = kCFCompareDiacriticInsensitive;
    REQUIRE(a && b && !CFStringCompare(a, b, flags) && !CFEqual(a, b));
    REQUIRE(CFStringCompare(a, b, flags | kCFCompareForcedOrdering) == kCFCompareGreaterThan);
    CFRelease(a);
    CFRelease(b);

    // The numeric value does not wrap at 64 bits. Limit both runs to the
    // requested text even when there are more digits on either side.
    a = CFStringCreateWithCharacters(NULL, u"9184467440737095516167", 22);
    b = CFStringCreateWithCharacters(NULL, u"1", 1);
    flags = kCFCompareNumerically;
    REQUIRE(a && b && CFStringCompareWithOptions(a, b, CFRangeMake(1, 20), flags) == kCFCompareGreaterThan);
    REQUIRE(!CFStringCompareWithOptions(a, b, CFRangeMake(1, 1), flags));
    CFRelease(a);
    CFRelease(b);
    a = CFStringCreateWithCharacters(NULL, u"２", 1);
    b = CFStringCreateWithCharacters(NULL, u"１０", 2);
    REQUIRE(a && b && CFStringCompare(a, b, flags) == kCFCompareGreaterThan);
    REQUIRE(CFStringCompare(a, b, flags | kCFCompareWidthInsensitive) == kCFCompareLessThan);
    CFRelease(a);
    CFRelease(b);
    return 0;
}

static int test_numbers(void)
{
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)"42", 2);
    REQUIRE(data);
    const CFStringRef bad[] = {NULL, (CFStringRef)(uintptr_t)1, (CFStringRef)kCFAllocatorMalloc,
                               (CFStringRef)data, kCGColorBlack};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        REQUIRE(!CFStringGetIntValue(bad[i]) && CFStringGetDoubleValue(bad[i]) == 0);
    REQUIRE(CFGetRetainCount(data) == 1);
    CFRelease(data);

    // The numeric scanner's whitespace set differs from Unicode White_Space.
    const UniChar spaces[] = {0, 1, 0x20, 0x7f, 0x80, 0x9f, 0xa0, 0x2000, 0x200b, 0x3000};
    const UniChar stops[] = {0x21, 0x7e, 0xa1, 0x1680, 0x1fff, 0x200c, 0x2028, 0x202f, 0x3001, 0xfeff};
    UniChar text[] = {0, '-', '4', '.', '5', 0xd800, '9'};
    for (size_t i = 0; i < sizeof(spaces) / sizeof(*spaces); ++i) {
        text[0] = spaces[i];
        CFStringRef s = CFStringCreateWithCharacters(NULL, text, 7);
        REQUIRE(s && !CFStringGetCStringPtr(s, kCFStringEncodingUTF8));
        REQUIRE(CFStringGetIntValue(s) == -4 && CFStringGetDoubleValue(s) == -4.5);
        REQUIRE(CFStringGetCharacterAtIndex(s, 5) == 0xd800 && CFGetRetainCount(s) == 1);
        CFRelease(s);
    }
    for (size_t i = 0; i < sizeof(stops) / sizeof(*stops); ++i) {
        text[0] = stops[i];
        CFStringRef s = CFStringCreateWithCharacters(NULL, text, 7);
        REQUIRE(s && !CFStringGetIntValue(s) && CFStringGetDoubleValue(s) == 0);
        CFRelease(s);
    }
    return 0;
}

static int test_invalid(void)
{
    CFStringRef empty = CFStringCreateWithCharacters(NULL, NULL, 0);
    REQUIRE(empty && !CFStringGetLength(empty) && !CFStringGetCharacterAtIndex(empty, 0));
    CFRelease(empty);
    REQUIRE(!CFStringCreateWithCharacters(NULL, NULL, 1));
    REQUIRE(!CFStringCreateWithCharacters(NULL, u"x", -1));
    REQUIRE(!CFStringCreateWithCharacters(NULL, u"x", PTRDIFF_MAX));
    REQUIRE(!CFStringCreateWithCharacters(NULL, (const UniChar *)(UINTPTR_MAX - 1), 1));
    REQUIRE(!CFStringCreateWithCharacters(kCFAllocatorNull, u"x", 1));
    CFStringRef bad = (CFStringRef)(uintptr_t)1;
    REQUIRE(!CFStringCreateCopy(NULL, bad) && !CFStringCreateWithSubstring(NULL, NULL, CFRangeMake(0, 0)));
    REQUIRE(!CFStringGetCharactersPtr(bad) && !CFStringGetCharacterAtIndex(bad, 0));
    CFStringRef s = CFStringCreateWithCharacters(NULL, u"ab", 2);
    REQUIRE(s && !CFStringGetCharacterAtIndex(s, -1) && !CFStringGetCharacterAtIndex(s, 2));
    REQUIRE(!CFStringCreateCopy(kCFAllocatorNull, s));
    UniChar out[] = {11, 22};
    CFStringGetCharacters(bad, CFRangeMake(0, 1), out);
    CFStringGetCharacters(s, CFRangeMake(0, 1), NULL);
    CFStringGetCharacters(s, CFRangeMake(0, 1), (UniChar *)(UINTPTR_MAX - 1));
    const CFRange ranges[] = {{-1, 1}, {0, -1}, {1, 2}, {3, 0}, {1, PTRDIFF_MAX}, {PTRDIFF_MAX, 1}};
    for (size_t i = 0; i < sizeof(ranges) / sizeof(*ranges); ++i) {
        CFIndex used = -1;
        CFRange result = {31, 32};
        REQUIRE(!CFStringFindWithOptions(s, s, ranges[i], kCFCompareBackwards, &result));
        REQUIRE(!CFStringCreateArrayWithFindResults(NULL, s, s, ranges[i], kCFCompareBackwards));
        REQUIRE(result.location == 31 && result.length == 32);
        REQUIRE(CFStringCompareWithOptions(s, kCGColorBlack, ranges[i], 0) == kCFCompareEqualTo);
        REQUIRE(!CFStringGetBytes(s, ranges[i], kCFStringEncodingUTF16, 0, 1, (UInt8 *)out, sizeof(out), &used));
        REQUIRE(!used);
        CFStringGetCharacters(s, ranges[i], out);
        REQUIRE(out[0] == 11 && out[1] == 22 && !CFStringCreateWithSubstring(NULL, s, ranges[i]));
    }
    CFRelease(s);
    return 0;
}

int main(void)
{
    if (test_conversions() || test_non_path_text() || test_counted_bytes() || test_external() ||
        test_pascal() || test_find() || test_fields() || test_compare() || test_numbers() || test_invalid())
        return 1;
    printf("CFSTRING_EDGES_OK\n");
    return 0;
}
