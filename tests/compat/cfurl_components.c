// The same Mach-O also runs against Core Foundation in Darling.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int matches(CFStringRef s, const char *expected)
{
    char buffer[256];
    if (!expected)
        return !s;
    return s && CFStringGetCString(s, buffer, sizeof(buffer), kCFStringEncodingUTF8) && !strcmp(buffer, expected);
}

static CFURLRef from_text(const char *text, CFURLRef base)
{
    CFStringRef s = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithString(NULL, s, base);
    CFRelease(s);
    return url;
}

static int test_names(void)
{
    const struct {
        const char *text, *last, *extension, *parent, *without_extension;
    } cases[] = {
        {"file:///", "/", NULL, "file:///../", "file:///"},
        {"file:/tmp/", "tmp", NULL, "file:/", "file:/tmp/"},
        {"file:///a.b/noext", "noext", NULL, "file:///a.b/", "file:///a.b/noext"},
        {"file:///a/.hidden", ".hidden", "hidden", "file:///a/", "file:///a/"},
        {"file:///a//b.", "b.", "", "file:///a//", "file:///a//b"},
        {"file://localhost/d%3f/%E4%B8%AD.%25/", "中.%", "%", "file://localhost/d%3f/",
         "file://localhost/d%3f/%E4%B8%AD/"},
        {"archive.tar.gz", "archive.tar.gz", "gz", "./", "archive.tar"},
        {"../", "..", "", "../../", "./"},
        {"dir/./", ".", "", "dir/../", "dir//"},
        {"dir/a%2520.%E4%B8%AD", "a%20.中", "中", "dir/", "dir/a%2520"},
        {"dir/a%2Eb", "a.b", "b", "dir/", "dir/a%2Eb"},
        {"dir/a.b%2Ec", "a.b.c", "c", "dir/", "dir/a"},
        {"/a/b.ext", "b.ext", "ext", "/a/", "/a/b"},
    };
    CFURLRef base = from_text("file:///root/dir/", NULL);
    REQUIRE(base);
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFURLRef url = from_text(cases[i].text, base);
        REQUIRE(url);
        CFStringRef name = CFURLCopyLastPathComponent(url);
        CFStringRef ext = CFURLCopyPathExtension(url);
        CFURLRef parent = CFURLCreateCopyDeletingLastPathComponent(NULL, url);
        CFURLRef stem = CFURLCreateCopyDeletingPathExtension(NULL, url);
        REQUIRE(matches(CFURLGetString(url), cases[i].text));
        CFRelease(url);
        REQUIRE(matches(name, cases[i].last) && matches(ext, cases[i].extension));
        REQUIRE(parent && CFURLHasDirectoryPath(parent) && matches(CFURLGetString(parent), cases[i].parent));
        REQUIRE(stem && matches(CFURLGetString(stem), cases[i].without_extension));
        CFRelease(stem);
        CFRelease(parent);
        if (ext)
            CFRelease(ext);
        CFRelease(name);
    }
    CFRelease(base);
    return 0;
}

static int test_append(void)
{
    CFStringRef part = CFStringCreateWithFileSystemRepresentation(NULL, "图 #2%20?😀");
    CFStringRef ext = CFStringCreateWithFileSystemRepresentation(NULL, "a.文%");
    REQUIRE(part && ext);
    for (int directory = 0; directory <= 1; ++directory) {
        CFURLRef source = from_text(directory ? "file:/a%3f/" : "file:/a%3f", NULL);
        REQUIRE(source);
        CFURLRef child = CFURLCreateCopyAppendingPathComponent(kCFAllocatorMalloc, source, part, directory);
        CFRelease(source);
        REQUIRE(child && CFURLHasDirectoryPath(child) == directory);
        CFURLRef extended = CFURLCreateCopyAppendingPathExtension(kCFAllocatorSystemDefault, child, ext);
        REQUIRE(extended && CFURLHasDirectoryPath(extended) == directory);
        REQUIRE(matches(CFURLGetString(extended), directory ?
            "file:/a%3f/%E5%9B%BE%20%232%2520%3F%F0%9F%98%80.a.%E6%96%87%25/" :
            "file:/a%3f/%E5%9B%BE%20%232%2520%3F%F0%9F%98%80.a.%E6%96%87%25"));
        CFStringRef path = CFURLCopyFileSystemPath(extended, kCFURLPOSIXPathStyle);
        CFRelease(extended);
        REQUIRE(matches(path, "/a?/图 #2%20?😀.a.文%"));
        CFRelease(path);
        CFURLRef parent = CFURLCreateCopyDeletingLastPathComponent(NULL, child);
        CFRelease(child);
        REQUIRE(parent && matches(CFURLGetString(parent), "file:/a%3f/"));
        CFRelease(parent);
    }
    CFRelease(ext);
    CFRelease(part);
    return 0;
}

static int test_relative(void)
{
    for (int directory = 0; directory <= 1; ++directory) {
        const char *base_text = directory ? "file:///root/base/" : "file:///root/base";
        CFURLRef base = from_text(base_text, NULL);
        CFURLRef leaf = from_text("old.docx", base);
        CFURLRef rooted = from_text("/a/b", base);
        CFRelease(base);
        REQUIRE(leaf && rooted);
        CFURLRef dir = CFURLCreateCopyDeletingLastPathComponent(NULL, leaf);
        CFRelease(leaf);
        REQUIRE(dir && matches(CFURLGetString(dir), "./"));
        CFStringRef part = CFStringCreateWithFileSystemRepresentation(NULL, "sub/a+b");
        CFURLRef child = CFURLCreateCopyAppendingPathComponent(NULL, dir, part, 0);
        CFRelease(part);
        CFRelease(dir);
        REQUIRE(child && matches(CFURLGetString(child), "./sub/a+b"));
        REQUIRE(CFURLGetBaseURL(child) && matches(CFURLGetString(CFURLGetBaseURL(child)), base_text));
        UInt8 path[128];
        REQUIRE(CFURLGetFileSystemRepresentation(child, 1, path, sizeof(path)));
        REQUIRE(!strcmp((char *)path, directory ? "/root/base/sub/a+b" : "/root/sub/a+b"));
        CFRelease(child);
        CFURLRef parent = CFURLCreateCopyDeletingLastPathComponent(NULL, rooted);
        CFRelease(rooted);
        REQUIRE(parent && CFURLGetBaseURL(parent) && matches(CFURLGetString(parent), "/a/"));
        REQUIRE(CFURLGetFileSystemRepresentation(parent, 1, path, sizeof(path)) && !strcmp((char *)path, "/a"));
        CFRelease(parent);
    }
    return 0;
}

static int test_path_scheme_and_bytes(void)
{
    CFURLRef base = from_text("file:///root/base/", NULL);
    REQUIRE(base);
    const struct {
        const char *text, *path, *scheme;
    } cases[] = {
        {"file:///tmp/a%20b", "/tmp/a%20b", "file"},
        {"file:/tmp/a%2520", "/tmp/a%2520", "file"},
        {"file://localhost/tmp/x", "/tmp/x", "file"},
        {"child%20name", "child%20name", "file"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        CFURLRef url = from_text(cases[i].text, base);
        REQUIRE(url);
        CFStringRef path = CFURLCopyPath(url);
        CFStringRef scheme = CFURLCopyScheme(url);
        REQUIRE(matches(path, cases[i].path) && matches(scheme, cases[i].scheme));
        CFRelease(path);
        CFRelease(scheme);
        CFRelease(url);
    }
    CFStringRef name = CFStringCreateWithFileSystemRepresentation(NULL, "a b");
    CFURLRef file = CFURLCreateWithFileSystemPath(NULL, name, kCFURLPOSIXPathStyle, 0);
    CFRelease(name);
    REQUIRE(file);
    CFStringRef path = CFURLCopyPath(file);
    CFStringRef scheme = CFURLCopyScheme(file);
    REQUIRE(matches(path, "a%20b") && matches(scheme, "file"));
    CFRelease(path);
    CFRelease(scheme);
    CFRelease(file);

    const UInt8 relative_bytes[] = {'c', 'h', 'i', 'l', 'd', '%', '2', '0', 'x'};
    CFURLRef absolute = CFURLCreateAbsoluteURLWithBytes(NULL, relative_bytes, sizeof(relative_bytes),
                                                        kCFStringEncodingUTF8, base, 0);
    REQUIRE(absolute && matches(CFURLGetString(absolute), "file:///root/base/child%20x"));
    CFRelease(absolute);
    absolute = CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"file:///tmp/a%20b", 17,
                                               kCFStringEncodingUTF8, NULL, 1);
    REQUIRE(absolute && matches(CFURLGetString(absolute), "file:///tmp/a%20b"));
    CFRelease(absolute);
    absolute = CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"child", 5,
                                               kCFStringEncodingUTF8, NULL, 0);
    REQUIRE(absolute && !CFURLGetBaseURL(absolute) && matches(CFURLGetString(absolute), "child"));
    CFStringRef ext = CFStringCreateWithCString(NULL, "png", kCFStringEncodingASCII);
    CFURLRef edited = CFURLCreateCopyAppendingPathExtension(NULL, absolute, ext);
    CFRelease(ext);
    CFRelease(absolute);
    REQUIRE(edited && !CFURLGetBaseURL(edited) && !CFURLCopyScheme(edited));
    REQUIRE(matches(CFURLGetString(edited), "child.png"));
    CFRelease(edited);
    absolute = CFURLCreateAbsoluteURLWithBytes(NULL, (const UInt8 *)"/tmp/x", 6,
                                               kCFStringEncodingUTF8, NULL, 0);
    REQUIRE(absolute && !CFURLGetBaseURL(absolute) && matches(CFURLGetString(absolute), "/tmp/x"));
    CFRelease(absolute);
    absolute = CFURLCreateAbsoluteURLWithBytes(NULL, relative_bytes, 5, kCFStringEncodingASCII, base, 0);
    REQUIRE(absolute && matches(CFURLGetString(absolute), "file:///root/base/child"));
    CFRelease(absolute);
    CFRelease(base);
    return 0;
}

int main(void)
{
    if (test_names() || test_append() || test_relative() || test_path_scheme_and_bytes())
        return 1;
    printf("CFURL_COMPONENTS_OK\n");
    return 0;
}
