// The same Mach-O exercises counted UTF-16 strings in both runtimes.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(UniChar) == 2 && sizeof(CFRange) == 16, "Darwin x86_64 string ABI");

static int check_units(CFStringRef s, const UniChar *units, CFIndex count)
{
    REQUIRE(s && CFGetTypeID(s) == CFStringGetTypeID() && CFStringGetLength(s) == count);
    const UniChar *ptr = CFStringGetCharactersPtr(s);
    if (ptr && count)
        REQUIRE(!memcmp(ptr, units, count * sizeof(*units)));
    for (CFIndex i = 0; i < count; ++i)
        REQUIRE(CFStringGetCharacterAtIndex(s, i) == units[i]);
    // A range may start or end between the two halves of a surrogate pair.
    for (CFIndex i = 0; i <= count; ++i) {
        for (CFIndex n = 0; n <= count - i; ++n) {
            UniChar out[16];
            REQUIRE(n <= 14);
            out[0] = out[n + 1] = 0xaaaa;
            CFStringGetCharacters(s, CFRangeMake(i, n), out + 1);
            REQUIRE(out[0] == 0xaaaa && out[n + 1] == 0xaaaa);
            REQUIRE(!memcmp(out + 1, units + i, n * sizeof(*units)));
        }
    }
    return 0;
}

static int test_text(void)
{
    const UniChar units[] = {'A', 0xe9, 0x4e2d, 0xd83d, 0xde00, 'e', 0x301};
    const char utf8[] = "Aé中😀e\xcc\x81";
    UniChar input[7];
    memcpy(input, units, sizeof(units));
    CFStringRef s = CFStringCreateWithCharacters(kCFAllocatorDefault, input, 7);
    memset(input, 0, sizeof(input));
    REQUIRE(!check_units(s, units, 7));
    CFStringRef from_bytes = CFStringCreateWithCString(NULL, utf8, kCFStringEncodingUTF8);
    REQUIRE(!check_units(from_bytes, units, 7) && CFEqual(s, from_bytes));
    CFRelease(from_bytes);
    char buffer[sizeof(utf8)];
    REQUIRE(CFStringGetCString(s, buffer, sizeof(buffer), kCFStringEncodingUTF8));
    REQUIRE(!memcmp(buffer, utf8, sizeof(utf8)));
    CFStringRef copy = CFStringCreateCopy(kCFAllocatorMalloc, s);
    CFStringRef face = CFStringCreateWithSubstring(NULL, s, CFRangeMake(3, 2));
    CFStringRef half = CFStringCreateWithSubstring(NULL, s, CFRangeMake(4, 1));
    CFStringRef empty = CFStringCreateWithSubstring(NULL, s, CFRangeMake(7, 0));
    CFRelease(s);
    REQUIRE(!check_units(copy, units, 7) && !check_units(face, units + 3, 2));
    REQUIRE(!check_units(half, units + 4, 1) && !check_units(empty, units, 0));
    REQUIRE(CFStringGetCString(face, buffer, sizeof(buffer), kCFStringEncodingUTF8));
    REQUIRE(!strcmp(buffer, "😀"));
    CFRelease(copy);
    CFRelease(face);
    CFRelease(half);
    CFRelease(empty);
    return 0;
}

static int test_counted(void)
{
    const UniChar first[] = {'a', 0, 'b'}, second[] = {'a', 0, 'c'};
    CFStringRef a = CFStringCreateWithCharacters(NULL, first, 3);
    CFStringRef b = CFStringCreateWithCharacters(NULL, second, 3);
    CFStringRef copy = CFStringCreateWithCharacters(NULL, first, 3);
    REQUIRE(!check_units(a, first, 3) && !check_units(b, second, 3));
    REQUIRE(copy && CFEqual(a, copy) && !CFEqual(a, b));
    const void *items[] = {a, b};
    CFArrayRef names = CFArrayCreate(NULL, items, 2, &kCFTypeArrayCallBacks);
    CFRelease(a);
    CFRelease(b);
    REQUIRE(names && CFArrayGetFirstIndexOfValue(names, CFRangeMake(0, 2), copy) == 0);
    REQUIRE(!CFArrayContainsValue(names, CFRangeMake(1, 1), copy));
    CFRelease(names);
    CFRelease(copy);

    const UniChar raw[] = {0xfeff, 0xd800, 'x', 0xdc00, 0xdbff, 0xdfff, 0};
    CFStringRef s = CFStringCreateWithCharacters(NULL, raw, 7);
    REQUIRE(!check_units(s, raw, 7));
    CFRelease(s);
    s = CFStringCreateWithCharacters(NULL, raw, 0);
    REQUIRE(!check_units(s, raw, 0));
    CFRelease(s);
    return 0;
}

static int test_file_name(void)
{
    const UniChar path[] = {'/', 'a', '/', 0x56fe, 0xd83d, 0xde00, '.', 'p', 'n', 'g'};
    CFStringRef name = CFStringCreateWithCharacters(NULL, path, 10);
    REQUIRE(name);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, name, kCFURLPOSIXPathStyle, 0);
    CFRelease(name);
    REQUIRE(url);
    CFStringRef last = CFURLCopyLastPathComponent(url);
    CFRelease(url);
    REQUIRE(!check_units(last, path + 3, 7));
    CFRelease(last);
    return 0;
}

int main(void)
{
    if (test_text() || test_counted() || test_file_name())
        return 1;
    printf("CFSTRING_OK\n");
    return 0;
}
