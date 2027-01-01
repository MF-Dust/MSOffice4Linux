// One Mach-O for both runtimes. All lengths exclude any C terminator.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int check_bytes(CFStringRef s, CFRange r, CFStringEncoding encoding, UInt8 loss,
                       Boolean external, CFIndex capacity, CFIndex converted,
                       const UInt8 *expected, CFIndex count)
{
    UInt8 out[32];
    memset(out, 0xa5, sizeof(out));
    REQUIRE(count <= capacity && capacity <= (CFIndex)sizeof(out) - 2);
    CFIndex used = -1;
    REQUIRE(CFStringGetBytes(s, r, encoding, loss, external, out + 1, capacity, &used) == converted);
    REQUIRE(used == count && !memcmp(out + 1, expected, count));
    REQUIRE(out[0] == 0xa5 && out[count + 1] == 0xa5);
    return 0;
}

static int test_utf8(void)
{
    const UInt8 bytes[] = "A\0é中😀Z";
    UInt8 input[sizeof(bytes) - 1];
    memcpy(input, bytes, sizeof(input));
    CFStringRef s = CFStringCreateWithBytes(NULL, input, sizeof(input), kCFStringEncodingUTF8, 0);
    memset(input, 0, sizeof(input));
    CFStringRef ref = CFStringCreateWithCharacters(NULL, u"A\0é中😀Z", 7);
    REQUIRE(s && ref && CFEqual(s, ref) && CFStringGetLength(s) == 7);
    CFRelease(ref);
    CFIndex used = -1;
    CFRange all = CFRangeMake(0, 7);
    REQUIRE(CFStringGetBytes(s, all, kCFStringEncodingUTF8, 0, 0, NULL, 0, &used) == 7 && used == 12);
    REQUIRE(CFStringGetBytes(s, all, kCFStringEncodingUTF8, 0, 0, NULL, 1, NULL) == 7);

    // Prefix boundaries in bytes and UTF-16 units. Retry from the returned
    // unit offset, even if there was only room for part of the next scalar.
    const CFIndex offsets[] = {0, 1, 2, 4, 7, 11, 12}, units[] = {0, 1, 2, 3, 4, 6, 7};
    for (int cap = 1, i = 0; cap <= 12; ++cap) {
        if (cap == offsets[i + 1])
            ++i;
        REQUIRE(!check_bytes(s, all, kCFStringEncodingUTF8, 0, 0, cap, units[i], bytes, offsets[i]));
        CFRange rest = CFRangeMake(units[i], 7 - units[i]);
        REQUIRE(!check_bytes(s, rest, kCFStringEncodingUTF8, 0, 0, 12, rest.length,
                             bytes + offsets[i], 12 - offsets[i]));
    }
    UInt8 face[4];
    REQUIRE(CFStringGetBytes(s, CFRangeMake(4, 2), kCFStringEncodingUTF8, 0, 0, face, 4, NULL) == 2);
    REQUIRE(!memcmp(face, bytes + 7, 4));
    for (int i = 4; i <= 5; ++i)
        REQUIRE(!check_bytes(s, CFRangeMake(i, 1), kCFStringEncodingUTF8, 0, 0, 4, 0, bytes, 0));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingUTF8, 0, 1, 16, 7, bytes, 12));
    CFRelease(s);

    const UInt8 bom[] = {0xef, 0xbb, 0xbf, 'a', 0, 'b'};
    s = CFStringCreateWithBytes(NULL, bom, sizeof(bom), kCFStringEncodingUTF8, 1);
    REQUIRE(s && CFStringGetLength(s) == 3);
    REQUIRE(!check_bytes(s, CFRangeMake(0, 3), kCFStringEncodingUTF8, 0, 0, 3, 3, bom + 3, 3));
    CFRelease(s);
    REQUIRE(!CFStringCreateWithBytes(NULL, (const UInt8 *)"a\0\xf0\x90", 4, kCFStringEncodingUTF8, 0));
    return 0;
}

static int test_single_byte(void)
{
    const UInt8 bytes[] = {'A', 0, 0xe9, 0xff};
    CFStringRef s = CFStringCreateWithBytes(NULL, bytes, 4, kCFStringEncodingISOLatin1, 0);
    CFStringRef a = CFStringCreateWithBytes(NULL, bytes, 4, kCFStringEncodingASCII, 0);
    REQUIRE(s && a && CFEqual(s, a) && CFStringGetCharacterAtIndex(s, 3) == 0xff);
    CFRelease(a);
    CFRange all = CFRangeMake(0, 4);
    REQUIRE(!check_bytes(s, all, kCFStringEncodingISOLatin1, 0, 0, 4, 4, bytes, 4));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingASCII, 0, 0, 4, 2, bytes, 2));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingASCII, '?', 0, 4, 4, (const UInt8 *)"A\0??", 4));
    CFRelease(s);
    s = CFStringCreateWithCharacters(NULL, u"é中😀!", 5);
    REQUIRE(s);
    all = CFRangeMake(0, 5);
    CFIndex used = -1;
    REQUIRE(CFStringGetBytes(s, all, kCFStringEncodingISOLatin1, 0, 0, NULL, 0, &used) == 1 && used == 1);
    REQUIRE(!check_bytes(s, all, kCFStringEncodingASCII, '*', 0, 5, 5, (const UInt8 *)"****!", 5));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingISOLatin1, '?', 0, 3, 3, (const UInt8 *)"\xe9??", 3));
    CFRelease(s);
    return 0;
}

static int test_utf16(void)
{
    const UInt8 little[] = {0xff, 0xfe, 'A', 0, 0, 0, 0x3d, 0xd8, 0, 0xde};
    const UInt8 big[] = {0xfe, 0xff, 0, 'A', 0, 0, 0xd8, 0x3d, 0xde, 0};
    CFStringRef s = CFStringCreateWithCharacters(NULL, u"A\0😀", 4);
    REQUIRE(s);
    CFRange all = CFRangeMake(0, 4);
    CFIndex used = -1;
    REQUIRE(CFStringGetBytes(s, all, kCFStringEncodingUnicode, 0, 1, NULL, 0, &used) == 4 && used == 10);
    for (int cap = 2; cap <= 11; ++cap)
        REQUIRE(!check_bytes(s, all, kCFStringEncodingUTF16, 0, 1, cap, cap / 2 - 1, little, cap & ~1));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingUTF16, 0, 0, 8, 4, little + 2, 8));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingUTF16BE, 0, 1, 8, 4, big + 2, 8));
    REQUIRE(!check_bytes(s, all, kCFStringEncodingUTF16LE, 0, 1, 8, 4, little + 2, 8));
    const CFStringEncoding enc[] = {kCFStringEncodingUTF16, kCFStringEncodingUTF16, kCFStringEncodingUTF16,
                                    kCFStringEncodingUTF16, kCFStringEncodingUTF16LE, kCFStringEncodingUTF16BE};
    const UInt8 *inputs[] = {little, big, big + 2, little + 2, little + 2, big + 2};
    for (int i = 0; i < 6; ++i) {
        CFStringRef decoded = CFStringCreateWithBytes(NULL, inputs[i], i < 2 ? 10 : 8, enc[i], i != 3);
        REQUIRE(decoded && CFEqual(s, decoded));
        CFRelease(decoded);
    }
    CFRelease(s);
    s = CFStringCreateWithBytes(NULL, big, 2, kCFStringEncodingUTF16BE, 1);
    REQUIRE(s && CFStringGetLength(s) == 1 && CFStringGetCharacterAtIndex(s, 0) == 0xfeff);
    CFRelease(s);
    s = CFStringCreateWithBytes(NULL, little, 0, kCFStringEncodingUTF16, 1);
    REQUIRE(s && !CFStringGetLength(s));
    REQUIRE(!check_bytes(s, CFRangeMake(0, 0), kCFStringEncodingUTF16, 0, 1, 2, 0, little, 2));
    CFRelease(s);
    return 0;
}

int main(void)
{
    REQUIRE(CFStringGetMaximumSizeForEncoding(7, kCFStringEncodingUTF8) == 21);
    REQUIRE(CFStringGetMaximumSizeForEncoding(7, kCFStringEncodingASCII) == 7);
    REQUIRE(CFStringGetMaximumSizeForEncoding(7, kCFStringEncodingUTF16) == 14);
    REQUIRE(CFStringGetMaximumSizeForEncoding(PTRDIFF_MAX, kCFStringEncodingUTF8) == kCFNotFound);
    if (test_utf8() || test_single_byte() || test_utf16())
        return 1;
    printf("CFSTRING_BYTES_OK\n");
    return 0;
}
