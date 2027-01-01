// Same x86_64 Mach-O on Darling and on the standalone runner. Synthetic values only.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(CFUUIDBytes) == 16 && _Alignof(CFUUIDBytes) == 1 && offsetof(CFUUIDBytes, byte15) == 15,
               "Darwin UUID bytes ABI");

#define BYTES 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
#define TEXT "00112233-4455-6677-8899-AABBCCDDEEFF"

static int test_constant(void)
{
    CFUUIDRef key = CFUUIDGetConstantUUIDWithBytes(NULL, BYTES);
    REQUIRE(key && CFUUIDGetTypeID() && CFGetTypeID(key) == CFUUIDGetTypeID());
    REQUIRE(CFUUIDGetTypeID() != CFStringGetTypeID() && CFUUIDGetTypeID() != CFNumberGetTypeID());
    CFUUIDBytes expected = {BYTES}, bytes = CFUUIDGetUUIDBytes(key);
    REQUIRE(!memcmp(&bytes, &expected, sizeof(bytes)));
    CFUUIDRef copy = CFUUIDCreateFromUUIDBytes(kCFAllocatorMalloc, bytes);
    bytes.byte15 = 0;
    CFUUIDRef other = CFUUIDCreateFromUUIDBytes(NULL, bytes);
    REQUIRE(copy == key && other && !CFEqual(copy, other));
    CFStringRef text = CFUUIDCreateString(NULL, copy);
    char buffer[37];
    REQUIRE(text && CFStringGetLength(text) == 36 && CFStringGetCString(text, buffer, 37, kCFStringEncodingASCII));
    REQUIRE(!strcmp(buffer, TEXT) && !CFEqual(key, text));
    CFDictionaryRef d = CFDictionaryCreate(NULL, (const void *[]){copy}, (const void *[]){text}, 1,
                                          &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(copy);
    CFRelease(text);
    REQUIRE(d && CFDictionaryGetValue(d, key) == text && !CFDictionaryContainsKey(d, other));
    CFStringRef lower = CFStringCreateWithCString(NULL, "00112233-4455-6677-8899-aAbbCcDdeEfF", kCFStringEncodingASCII);
    CFUUIDRef parsed = CFUUIDCreateFromString(NULL, lower);
    CFRelease(lower);
    REQUIRE(parsed && CFEqual(parsed, key) && CFHash(parsed) == CFHash(key));
    REQUIRE(CFDictionaryGetValue(d, parsed) == text);
    CFRelease(parsed);
    CFRelease(other);
    CFRelease(d);
    REQUIRE(CFRetain(key) == key);
    CFRelease(key);
    REQUIRE(CFUUIDGetConstantUUIDWithBytes(NULL, BYTES) == key && CFUUIDGetUUIDBytes(key).byte15 == 255);
    return 0;
}

static int test_strings(void)
{
    static const struct { const char *input, *expected; } cases[] = {
        {"{" TEXT "}", TEXT}, {"  " TEXT " ", TEXT}, {"00112233:4455:6677:8899:aabbccddeeff", TEXT},
        {"", NULL}, {"-", "00000000-0000-0000-0000-000000000000"},
        {"aB01xz23-010", "AB010023-0100-0000-0000-000000000000"},
        {"00112233-4455-6677-8899-aabbccddeef", "00112233-4455-6677-8899-AABBCCDDEE00"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFStringRef input = CFStringCreateWithCString(NULL, cases[i].input, kCFStringEncodingASCII);
        REQUIRE(input);
        CFUUIDRef uuid = CFUUIDCreateFromString(NULL, input);
        CFRelease(input);
        if (!cases[i].expected) {
            REQUIRE(!uuid);
            continue;
        }
        REQUIRE(uuid);
        CFStringRef output = CFUUIDCreateString(NULL, uuid);
        CFRelease(uuid);
        char buffer[37];
        REQUIRE(output && CFStringGetCString(output, buffer, sizeof(buffer), kCFStringEncodingASCII));
        REQUIRE(!strcmp(buffer, cases[i].expected));
        CFRelease(output);
    }
    return 0;
}

static int test_random(void)
{
    CFUUIDRef a = CFUUIDCreate(NULL), b = CFUUIDCreate(kCFAllocatorSystemDefault);
    REQUIRE(a && b && !CFEqual(a, b));
    CFUUIDBytes bytes = CFUUIDGetUUIDBytes(a);
    REQUIRE((bytes.byte6 >> 4) == 4 && (bytes.byte8 >> 6) == 2);
    CFStringRef text = CFUUIDCreateString(NULL, a);
    REQUIRE(text);
    CFUUIDRef from_text = CFUUIDCreateFromString(NULL, text);
    CFUUIDRef from_bytes = CFUUIDCreateFromUUIDBytes(NULL, bytes);
    REQUIRE(from_text == a && from_bytes == a);
    CFRelease(a);
    CFRelease(text);
    CFRelease(from_text);
    CFUUIDBytes out = CFUUIDGetUUIDBytes(from_bytes);
    REQUIRE(!memcmp(&bytes, &out, sizeof(bytes)));
    CFRelease(from_bytes);
    CFRelease(b);
    return 0;
}

int main(void)
{
    if (test_constant() || test_strings() || test_random())
        return 1;
    printf("CFUUID_OK\n");
    return 0;
}
