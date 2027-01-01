// Test the public file URL ABI and PNG provider in the fixture directory.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

_Static_assert(sizeof(Boolean) == 1 && sizeof(CFURLPathStyle) == 8 && sizeof(CFStringEncoding) == 4,
               "Darwin x86_64 CF ABI");

static int matches(CFStringRef s, const char *expected)
{
    const char *bytes = CFStringGetCStringPtr(s, kCFStringEncodingUTF8);
    return bytes && !strcmp(bytes, expected);
}

static CFURLRef from_text(const char *text, CFURLRef base)
{
    CFStringRef s = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithString(NULL, s, base);
    CFRelease(s);
    return url;
}

static int test_strings(void)
{
    char name[] = "中文😀.png";
    CFStringRef s = CFStringCreateWithFileSystemRepresentation(kCFAllocatorMalloc, name);
    REQUIRE(s && CFGetTypeID(s) == CFStringGetTypeID() && CFStringGetLength(s) == 8);
    name[0] = 'a';
    REQUIRE(matches(s, "中文😀.png") && !CFStringGetCStringPtr(s, kCFStringEncodingASCII));
    char bytes[sizeof(name) + 1];
    memset(bytes, 41, sizeof(bytes));
    REQUIRE(CFStringGetMaximumSizeOfFileSystemRepresentation(s) >= (CFIndex)sizeof(name));
    REQUIRE(!CFStringGetFileSystemRepresentation(s, bytes, sizeof(name) - 1));
    REQUIRE(!CFStringGetCString(s, bytes, sizeof(bytes), kCFStringEncodingASCII));
    REQUIRE(!CFStringGetCString(s, NULL, sizeof(bytes), kCFStringEncodingUTF8));
    REQUIRE(!CFStringGetCString(s, bytes, -1, kCFStringEncodingUTF8));
    REQUIRE(bytes[0] == 41 && CFStringGetFileSystemRepresentation(s, bytes, sizeof(name)));
    REQUIRE(!strcmp(bytes, "中文😀.png") && bytes[sizeof(name)] == 41);
    CFRelease(s);
    REQUIRE(!CFStringCreateWithCString(NULL, NULL, kCFStringEncodingUTF8));
    REQUIRE(!CFStringCreateWithCString(NULL, "text", 123));
    REQUIRE(!CFStringCreateWithCString(NULL, "中", kCFStringEncodingASCII));
    REQUIRE(!CFStringCreateWithFileSystemRepresentation(kCFAllocatorNull, "text"));
    const char *invalid[] = {"\x80", "\xc0\x80", "\xe0\x80\x80", "\xed\xa0\x80",
                             "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xe4\xb8", "\xc2z"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
        REQUIRE(!CFStringCreateWithFileSystemRepresentation(NULL, invalid[i]));
    REQUIRE(CFGetTypeID(kCGColorBlack) == CFStringGetTypeID());
    REQUIRE(CFStringGetCString(kCGColorBlack, bytes, sizeof(bytes), kCFStringEncodingASCII));
    REQUIRE(!strcmp(bytes, "kCGColorBlack") && CFStringGetLength(kCGColorBlack) == 13);
    return 0;
}

static int test_paths(void)
{
    UInt8 path[] = {'/', 'x', '/', 'a', '/', 'b'};
    CFURLRef base = CFURLCreateFromFileSystemRepresentation(kCFAllocatorSystemDefault, path, sizeof(path), true);
    path[1] = 'y';
    REQUIRE(base && CFURLGetTypeID() == CFGetTypeID(base) && CFURLHasDirectoryPath(base));
    REQUIRE(!CFURLGetBaseURL(base) && matches(CFURLGetString(base), "file:///x/a/b/"));
    REQUIRE(CFGetRetainCount(base) == 1 && CFRetain(base) == base);
    CFRelease(base);
    const UInt8 rel[] = ".././d";
    CFURLRef dir = CFURLCreateFromFileSystemRepresentationRelativeToBase(NULL, rel, sizeof(rel), true, base);
    CFRelease(base);
    REQUIRE(dir && CFURLHasDirectoryPath(dir) && matches(CFURLGetString(dir), ".././d/"));
    REQUIRE(matches(CFURLGetString(CFURLGetBaseURL(dir)), "file:///x/a/b/"));
    CFStringRef leaf = CFStringCreateWithCString(NULL, "中 #%.png", kCFStringEncodingUTF8);
    CFURLRef file = CFURLCreateWithFileSystemPathRelativeToBase(NULL, leaf, kCFURLPOSIXPathStyle, false, dir);
    CFRelease(dir);
    CFRelease(leaf);
    REQUIRE(file && !CFURLHasDirectoryPath(file));
    REQUIRE(matches(CFURLGetString(file), "%E4%B8%AD%20%23%25.png"));
    REQUIRE(matches(CFURLGetString(CFURLGetBaseURL(file)), "file:///x/a/d/"));
    UInt8 out[64];
    const char absolute[] = "/x/a/d/中 #%.png";
    memset(out, 37, sizeof(out));
    REQUIRE(!CFURLGetFileSystemRepresentation(file, true, out, sizeof(absolute) - 1));
    REQUIRE(!CFURLGetFileSystemRepresentation(file, true, out, -1));
    REQUIRE(!CFURLGetFileSystemRepresentation(file, false, NULL, 1));
    REQUIRE(out[0] == 37 && CFURLGetFileSystemRepresentation(file, true, out, sizeof(absolute)));
    REQUIRE(!strcmp((char *)out, absolute) && out[sizeof(absolute)] == 37);
    REQUIRE(CFURLGetFileSystemRepresentation(file, false, out, sizeof(out)) && !strcmp((char *)out, "中 #%.png"));
    CFStringRef copy = CFURLCopyFileSystemPath(file, kCFURLPOSIXPathStyle);
    CFURLRef abs = CFURLCopyAbsoluteURL(file);
    CFRelease(file);
    REQUIRE(copy && matches(copy, "中 #%.png"));
    CFRelease(copy);
    REQUIRE(abs && !CFURLGetBaseURL(abs) && matches(CFURLGetString(abs), "file:///x/a/d/%E4%B8%AD%20%23%25.png"));
    CFURLRef sibling = from_text("some%20name", abs);
    CFURLRef root = CFURLCreateFromFileSystemRepresentationRelativeToBase(NULL, (const UInt8 *)"/", 1, true, abs);
    CFRelease(abs);
    REQUIRE(sibling && CFURLGetFileSystemRepresentation(sibling, true, out, sizeof(out)));
    REQUIRE(!strcmp((char *)out, "/x/a/d/some name"));
    REQUIRE(root && !CFURLGetBaseURL(root) && matches(CFURLGetString(root), "file:///"));
    CFRelease(root);
    CFRelease(sibling);

    const char text[] = "file://localhost/tmp/a%2520+b%3F%23";
    file = from_text(text, NULL);
    REQUIRE(file && matches(CFURLGetString(file), text));
    REQUIRE(CFURLGetFileSystemRepresentation(file, false, out, sizeof(out)));
    REQUIRE(!strcmp((char *)out, "/tmp/a%20+b?#"));
    CFRelease(file);

    // A literal colon in a POSIX name must not become a scheme on edit.
    const UInt8 colon[] = "a:b.tmp";
    file = CFURLCreateFromFileSystemRepresentation(NULL, colon, sizeof(colon) - 1, false);
    CFURLRef stem = CFURLCreateCopyDeletingPathExtension(NULL, file);
    REQUIRE(stem && CFURLGetBaseURL(stem) == CFURLGetBaseURL(file));
    CFRelease(file);
    REQUIRE(matches(CFURLGetString(stem), "a:b"));
    REQUIRE(!CFURLCreateWithString(NULL, CFURLGetString(stem), CFURLGetBaseURL(stem)));
    abs = CFURLCopyAbsoluteURL(stem);
    CFURLRef parsed = CFURLCreateWithString(NULL, CFURLGetString(abs), NULL);
    CFRelease(abs);
    CFStringRef colon_name = CFURLCopyLastPathComponent(parsed);
    CFRelease(parsed);
    REQUIRE(matches(colon_name, "a:b"));
    CFRelease(colon_name);
    CFURLRef child = CFURLCreateCopyAppendingPathComponent(NULL, stem, kCGColorBlack, true);
    CFRelease(stem);
    REQUIRE(child && CFURLHasDirectoryPath(child) && matches(CFURLGetString(child), "a:b/kCGColorBlack/"));
    CFRelease(child);

    file = from_text("file:///tmp//", NULL);
    CFStringRef last = CFURLCopyLastPathComponent(file);
    REQUIRE(matches(last, "") && !CFURLCopyPathExtension(file));
    CFRelease(last);
    CFRelease(file);
    return 0;
}

static int test_image(CFURLRef url)
{
    REQUIRE(url);
    CGDataProviderRef p = CGDataProviderCreateWithURL(url);
    CFRelease(url);
    REQUIRE(p && CFGetRetainCount(p) == 1);
    CGImageRef image = CGImageCreateWithPNGDataProvider(p, NULL, false, kCGRenderingIntentDefault);
    CGDataProviderRelease(p);
    REQUIRE(image && CGImageGetWidth(image) == 2 && CGImageGetHeight(image) == 2);
    CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(image));
    CGImageRelease(image);
    const UInt8 pixels[] = {255,0,0,255, 15,26,100,128, 0,0,0,0, 0,0,255,255};
    REQUIRE(data && CFDataGetLength(data) == sizeof(pixels));
    REQUIRE(!memcmp(CFDataGetBytePtr(data), pixels, sizeof(pixels)));
    CFRelease(data);
    return 0;
}

static int test_files(void)
{
    const UInt8 name[] = "图像 #2%20?.png";
    CFURLRef file = CFURLCreateFromFileSystemRepresentation(NULL, name, sizeof(name) - 1, false);
    REQUIRE(file && matches(CFURLGetString(file), "%E5%9B%BE%E5%83%8F%20%232%2520%3F.png"));
    CFURLRef abs = CFURLCopyAbsoluteURL(file);
    REQUIRE(abs && !CFURLGetBaseURL(abs));
    CFURLRef parsed = CFURLCreateWithString(NULL, CFURLGetString(abs), NULL);
    const void *inputs[] = {file, abs, parsed};
    CFArrayRef sources = CFArrayCreate(NULL, inputs, 3, &kCFTypeArrayCallBacks);
    REQUIRE(sources);
    CFRelease(file);
    CFRelease(abs);
    CFRelease(parsed);
    REQUIRE(CFArrayGetCount(sources) == 3);
    for (CFIndex i = 0; i < 3; ++i)
        REQUIRE(!test_image(CFRetain(CFArrayGetValueAtIndex(sources, i))));
    CFRelease(sources);

    const UniChar filename[] = u"图像 #2%20?.png";
    CFStringRef text = CFStringCreateWithCharacters(NULL, filename, sizeof(filename) / sizeof(*filename) - 1);
    UInt8 external[sizeof(filename)];
    CFIndex used;
    CFRange all = CFRangeMake(0, CFStringGetLength(text));
    REQUIRE(CFStringGetBytes(text, all, kCFStringEncodingUTF16, 0, true,
                             external, sizeof(external), &used) == all.length);
    REQUIRE(used == sizeof(external));
    CFStringRef decoded = CFStringCreateWithBytes(NULL, external, used, kCFStringEncodingUTF16, true);
    REQUIRE(decoded && CFEqual(text, decoded));
    CFDataRef saved = CFStringCreateExternalRepresentation(NULL, decoded, kCFStringEncodingUTF16, 0);
    CFRelease(decoded);
    REQUIRE(saved && CFDataGetLength(saved) == used && !memcmp(CFDataGetBytePtr(saved), external, used));
    CFStringRef restored = CFStringCreateFromExternalRepresentation(NULL, saved, kCFStringEncodingUTF16);
    CFRelease(saved);
    REQUIRE(restored && CFEqual(restored, text));
    CFStringRef suffix = CFStringCreateWithCharacters(NULL, u".PNG", 4);
    CFStringCompareFlags options = kCFCompareCaseInsensitive | kCFCompareBackwards | kCFCompareAnchored;
    CFRange match = CFStringFind(restored, suffix, options);
    REQUIRE(match.location == all.length - 4 && match.length == 4);
    REQUIRE(CFStringCompareWithOptions(restored, suffix, match, options) == kCFCompareEqualTo);
    REQUIRE(CFStringCompareWithOptions(restored, suffix, match, 0) == kCFCompareGreaterThan);
    CFRelease(suffix);
    CFRange ext_range = CFRangeMake(match.location + 1, match.length - 1);
    CFStringRef extension = CFStringCreateWithSubstring(NULL, restored, ext_range);
    REQUIRE(extension && matches(extension, "png"));
    CFStringRef dot = CFStringCreateWithCharacters(NULL, u".", 1);
    CFArrayRef fields = CFStringCreateArrayBySeparatingStrings(NULL, restored, dot);
    CFRelease(restored);
    REQUIRE(fields && CFArrayGetCount(fields) == 2 && CFEqual(CFArrayGetValueAtIndex(fields, 1), extension));
    CFStringRef recombined = CFStringCreateByCombiningStrings(NULL, fields, dot);
    CFRelease(fields);
    CFRelease(dot);
    REQUIRE(recombined && CFEqual(recombined, text));
    CFURLRef from_bytes = CFURLCreateWithFileSystemPath(NULL, recombined, kCFURLPOSIXPathStyle, false);
    CFRelease(recombined);
    REQUIRE(!test_image(from_bytes));
    Str255 pascal;
    REQUIRE(CFStringGetPascalString(text, pascal, sizeof(pascal), kCFStringEncodingUTF8));
    CFStringRef leaf = CFStringCreateWithPascalString(NULL, pascal, kCFStringEncodingUTF8);
    REQUIRE(leaf && CFEqual(leaf, text));
    CFURLRef from_pascal = CFURLCreateWithFileSystemPath(NULL, leaf, kCFURLPOSIXPathStyle, false);
    CFMutableDictionaryRef files = CFDictionaryCreateMutable(NULL, 0, &kCFCopyStringDictionaryKeyCallBacks,
                                                             &kCFTypeDictionaryValueCallBacks);
    REQUIRE(files && from_pascal);
    CFDictionarySetValue(files, leaf, from_pascal);
    CFRelease(leaf);
    REQUIRE(!test_image(from_pascal));
    CFURLRef indexed = CFRetain(CFDictionaryGetValue(files, text));
    CFRelease(files);
    REQUIRE(!test_image(indexed));
    CFURLRef from_units = CFURLCreateWithFileSystemPath(NULL, text, kCFURLPOSIXPathStyle, false);
    CFRelease(text);
    REQUIRE(!test_image(from_units));

    // Build the same file from a sibling, replacing its extension before
    // opening anything. None of the intermediate URLs need to exist on disk.
    const UInt8 sibling[] = "other.docx";
    CFURLRef other = CFURLCreateFromFileSystemRepresentation(NULL, sibling, sizeof(sibling) - 1, false);
    CFURLRef dir = CFURLCreateCopyDeletingLastPathComponent(NULL, other);
    CFRelease(other);
    CFStringRef part = CFStringCreateWithFileSystemRepresentation(NULL, "图像 #2%20?.tmp");
    CFURLRef temp = CFURLCreateCopyAppendingPathComponent(NULL, dir, part, false);
    CFRelease(part);
    CFRelease(dir);
    CFURLRef stem = CFURLCreateCopyDeletingPathExtension(NULL, temp);
    CFRelease(temp);
    file = CFURLCreateCopyAppendingPathExtension(NULL, stem, extension);
    CFRelease(extension);
    CFRelease(stem);
    CFStringRef last = CFURLCopyLastPathComponent(file);
    REQUIRE(!test_image(file) && matches(last, (const char *)name));
    CFRelease(last);

    CFStringRef s = CFStringCreateWithCString(NULL, "empty", kCFStringEncodingASCII);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, s, kCFURLPOSIXPathStyle, false);
    REQUIRE(!CFURLCreateWithFileSystemPath(NULL, s, kCFURLWindowsPathStyle, false));
    CFRelease(s);
    CGDataProviderRef provider = CGDataProviderCreateWithURL(url);
    CFRelease(url);
    CFDataRef data = CGDataProviderCopyData(provider);
    CGDataProviderRelease(provider);
    REQUIRE(data && !CFDataGetLength(data));
    CFRelease(data);

    const char *bad[] = {"missing.rgba", ".", "fifo", "empty"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        s = CFStringCreateWithFileSystemRepresentation(NULL, bad[i]);
        url = CFURLCreateWithFileSystemPath(NULL, s, kCFURLPOSIXPathStyle, i == 3);
        REQUIRE(url && !CGDataProviderCreateWithURL(url));
        CFRelease(url);
        CFRelease(s);
    }
    return 0;
}

static int test_invalid(void)
{
    const UInt8 bytes[] = "bad\0name";
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(NULL, bytes, sizeof(bytes), false));
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(NULL, NULL, 1, false));
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(NULL, bytes, 0, false));
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(NULL, bytes, -1, false));
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(NULL, bytes, PTRDIFF_MAX, false));
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)(UINTPTR_MAX - 1), 2, false));
    REQUIRE(!CFURLCreateFromFileSystemRepresentation(kCFAllocatorNull, bytes, 1, false));
    CFURLRef wrong = (CFURLRef)kCGColorWhite;
    REQUIRE(!CFURLCreateFromFileSystemRepresentationRelativeToBase(NULL, bytes, 1, false, wrong));
    REQUIRE(!CFURLGetString(wrong) && !CFURLGetBaseURL(wrong) && !CFURLHasDirectoryPath(wrong));
    REQUIRE(!CFURLCopyAbsoluteURL(wrong) && !CFURLCopyFileSystemPath(wrong, kCFURLPOSIXPathStyle));
    REQUIRE(!CFURLCopyPath(wrong) && !CFURLCopyScheme(wrong));
    REQUIRE(!CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"child", 5,
                                             kCFStringEncodingUTF8, wrong, 0));
    REQUIRE(!CGDataProviderCreateWithURL(wrong) && !CGDataProviderCreateWithURL(NULL));
    REQUIRE(!CGDataProviderCreateWithURL((CFURLRef)(uintptr_t)1));
    CFURLRef base = from_text("file:///tmp/", NULL);
    REQUIRE(base && CFURLHasDirectoryPath(base));
    REQUIRE(!CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"中", 3, kCFStringEncodingASCII,
                                             base, 0));
    REQUIRE(!CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"x", 1, 123, base, 0));
    REQUIRE(!CFURLCreateAbsoluteURLWithBytes(NULL, NULL, 1, kCFStringEncodingUTF8, base, 0));
    REQUIRE(!CFURLCreateAbsoluteURLWithBytes(NULL, bytes, sizeof(bytes), kCFStringEncodingUTF8, NULL, 0));
    CFURLRef unbased = CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"file", 4,
                                                       kCFStringEncodingUTF8, NULL, 0);
    REQUIRE(unbased && !from_text("x", unbased));
    REQUIRE(!CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"x", 1, kCFStringEncodingUTF8, unbased, 0));
    REQUIRE(CFGetRetainCount(unbased) == 1);
    CFRelease(unbased);
    REQUIRE(!CFURLCopyLastPathComponent(wrong) && !CFURLCopyPathExtension(NULL));
    REQUIRE(!CFURLCreateCopyDeletingLastPathComponent(NULL, wrong));
    REQUIRE(!CFURLCreateCopyDeletingPathExtension(NULL, NULL));
    REQUIRE(!CFURLCreateCopyAppendingPathComponent(NULL, wrong, kCGColorBlack, false));
    REQUIRE(!CFURLCreateCopyAppendingPathComponent(NULL, base, (CFStringRef)base, false));
    REQUIRE(!CFURLCreateCopyAppendingPathExtension(NULL, base, NULL));
    REQUIRE(!CFURLCreateCopyAppendingPathExtension(NULL, wrong, kCGColorBlack));
    REQUIRE(!CFURLCreateCopyDeletingLastPathComponent(kCFAllocatorNull, base));
    REQUIRE(!CFURLCreateCopyDeletingPathExtension(kCFAllocatorNull, base));
    REQUIRE(!CFURLCreateCopyAppendingPathComponent(kCFAllocatorNull, base, kCGColorBlack, true));
    REQUIRE(!CFURLCreateCopyAppendingPathExtension(kCFAllocatorNull, base, kCGColorBlack));
    CFStringRef slash = CFStringCreateWithFileSystemRepresentation(NULL, "a/b");
    REQUIRE(slash && !CFURLCreateCopyAppendingPathExtension(NULL, base, slash));
    CFRelease(slash);
    CFURLRef hidden = from_text(".hidden", base);
    REQUIRE(hidden && !CFURLCreateCopyDeletingPathExtension(NULL, hidden));
    CFRelease(hidden);
    REQUIRE(CFGetRetainCount(base) == 1 && matches(CFURLGetString(base), "file:///tmp/"));
    const char *bad[] = {"", "https://example.invalid/a", "file://remote.invalid/tmp", "file://",
                         "//other/path", "file:///a?x", "file:///a#x", "file:///a b",
                         "x%", "x%a", "x%gg", "x%00", "x%2f", "x%FF", "x%C0%AF"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        REQUIRE(!from_text(bad[i], base));
    CFRelease(base);
    return 0;
}

int main(void)
{
    if (test_strings() || test_paths() || test_files() || test_invalid())
        return 1;
    printf("CFURL_OK\n");
    return 0;
}
