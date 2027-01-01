// Local POSIX file URLs only. Keep the escaped URL separate from the path
// passed to open(2), so that literal percent signs never get decoded twice.
#define _GNU_SOURCE
#include "cf_internal.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

struct __CFURL {
    struct cf_object object;
    CFStringRef path, string;
    CFURLRef base; // Always absolute, including for nested relative URLs.
    size_t path_offset; // Byte offset in string, after any file scheme and authority.
    bool directory;
};

static const char *utf8(CFStringRef s)
{
    return CFStringGetCStringPtr(s, kCFStringEncodingUTF8);
}

static void finalize_url(void *object)
{
    CFURLRef url = object;
    CFRelease(url->path);
    CFRelease(url->string);
    CFRelease(url->base);
}

CFTypeID CFURLGetTypeID(void)
{
    return CF_URL;
}

CFURLRef CFURLGetBaseURL(CFURLRef url)
{
    return cf_lookup(url, CF_URL, false) ? url->base : NULL;
}

CFStringRef CFURLGetString(CFURLRef url)
{
    return cf_lookup(url, CF_URL, false) ? url->string : NULL;
}

Boolean CFURLHasDirectoryPath(CFURLRef url)
{
    return cf_lookup(url, CF_URL, false) && url->directory;
}

CFStringRef CFURLCopyFileSystemPath(CFURLRef url, CFURLPathStyle style)
{
    if (style != kCFURLPOSIXPathStyle || !cf_lookup(url, CF_URL, false))
        return NULL;
    return CFRetain(url->path);
}

static bool path_char(UInt8 c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c && strchr("-._~!$&'()*+,=:@/", c));
}

// The prefix is already escaped. Only the newly supplied bytes are literal.
static CFStringRef append_escaped(CFAllocatorRef allocator, const char *prefix, size_t n, char separator,
                                  const UInt8 *path, size_t length, bool slash)
{
    static const char hex[] = "0123456789ABCDEF";
    if (n > PTRDIFF_MAX - 2 || length > (PTRDIFF_MAX - n - 2) / 3)
        return NULL;
    UInt8 *bytes = CFAllocatorAllocate(allocator, n + length * 3 + 2, 0);
    if (!bytes)
        return NULL;
    memcpy(bytes, prefix, n);
    if (separator)
        bytes[n++] = separator;
    for (size_t i = 0; i < length; ++i) {
        UInt8 c = path[i];
        if (path_char(c)) {
            bytes[n++] = c;
        } else {
            bytes[n++] = '%';
            bytes[n++] = hex[c >> 4];
            bytes[n++] = hex[c & 15];
        }
    }
    if (slash)
        bytes[n++] = '/';
    CFStringRef result = cf_string_create_utf8(allocator, bytes, n);
    free(bytes);
    return result;
}

static CFURLRef current_directory(CFAllocatorRef allocator)
{
    char *cwd = getcwd(NULL, 0);
    CFURLRef base = NULL;
    if (cwd && *cwd == '/')
        base = CFURLCreateFromFileSystemRepresentation(allocator, (const UInt8 *)cwd, strlen(cwd), true);
    free(cwd);
    return base;
}

// Preserve a supplied URL string verbatim. File system constructors instead
// synthesize an escaped representation from the counted path.
static CFURLRef create_url(CFAllocatorRef allocator, const UInt8 *path, size_t size, bool directory,
                           CFURLRef base, CFStringRef original, size_t path_offset)
{
    if (!path || !size || size > (PTRDIFF_MAX - 8) / 3 || size > UINTPTR_MAX - (uintptr_t)path)
        return NULL;
    while (size && !path[size - 1])
        --size;
    if (!size)
        return NULL;
    bool slash = false;
    if (!original) {
        // A directory has one trailing marker. Preserve any empty components
        // before it, including when the path was supplied with two slashes.
        slash = directory && !(size == 1 && path[0] == '/');
        while (size > 1 && path[size - 1] == '/') {
            --size;
            if (directory)
                break;
        }
    }
    struct __CFURL *url = CFAllocatorAllocate(allocator, sizeof(*url), 0);
    if (!url)
        return NULL;
    url->directory = directory;
    url->path_offset = original ? path_offset : (path[0] == '/' ? 7 : 0);
    url->path = cf_string_create_utf8(allocator, path, size);
    url->string = NULL;
    url->base = NULL;
    if (!url->path)
        goto fail;
    // A rooted reference like "/docs" borrows the scheme of its file base.
    // An absolute POSIX input or an explicit file: URL has no base.
    // Only POSIX path constructors supply an implicit working directory.
    // A base-less URL from counted bytes stays base-less across edits.
    if (original ? (!path_offset && base) : path[0] != '/') {
        url->base = base ? CFURLCopyAbsoluteURL(base) : current_directory(allocator);
        // Resolution needs an absolute local file URL, not another
        // unbased reference (which may not even contain a slash).
        if (!url->base || !url->base->path_offset)
            goto fail;
    }
    url->string = original ? CFRetain(original) :
        append_escaped(allocator, "file://", url->path_offset, 0, path, size, slash);
    if (!url->string)
        goto fail;
    cf_publish(&url->object, CF_URL, finalize_url);
    return url;

fail:
    finalize_url(url);
    free(url);
    return NULL;
}

CFURLRef CFURLCreateFromFileSystemRepresentationRelativeToBase(CFAllocatorRef allocator, const UInt8 *bytes,
                                                              CFIndex length, Boolean directory, CFURLRef base)
{
    return length > 0 ? create_url(allocator, bytes, length, directory, base, NULL, 0) : NULL;
}

CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef allocator, const UInt8 *bytes,
                                                CFIndex length, Boolean directory)
{
    return CFURLCreateFromFileSystemRepresentationRelativeToBase(allocator, bytes, length, directory, NULL);
}

CFURLRef CFURLCreateWithFileSystemPathRelativeToBase(CFAllocatorRef allocator, CFStringRef path,
                                                    CFURLPathStyle style, Boolean directory, CFURLRef base)
{
    const char *bytes = utf8(path);
    if (!bytes || style != kCFURLPOSIXPathStyle)
        return NULL;
    return create_url(allocator, (const UInt8 *)bytes, strlen(bytes), directory, base, NULL, 0);
}

CFURLRef CFURLCreateWithFileSystemPath(CFAllocatorRef allocator, CFStringRef path, CFURLPathStyle style,
                                      Boolean directory)
{
    return CFURLCreateWithFileSystemPathRelativeToBase(allocator, path, style, directory, NULL);
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static const char *last_component(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

// Edits keep the original path boundary. In particular a colon in a relative
// file name must not turn it into a new URL scheme when a suffix changes.
static CFURLRef parse_path(CFAllocatorRef allocator, CFStringRef string, size_t offset, CFURLRef base)
{
    const char *p = utf8(string) + offset;
    size_t size = strlen(p);
    if (!size)
        return NULL;
    UInt8 *bytes = CFAllocatorAllocate(allocator, size, 0);
    if (!bytes)
        return NULL;
    size_t n = 0;
    CFURLRef url = NULL;
    for (size_t i = 0; i < size; ++i) {
        UInt8 c = p[i];
        if (c == '%') {
            if (size - i < 3)
                goto done;
            int hi = hex_value(p[i + 1]), lo = hex_value(p[i + 2]);
            if (hi < 0 || lo < 0)
                goto done;
            c = hi * 16 + lo;
            if (!c || c == '/')
                goto done;
            i += 2;
        } else if (!path_char(c) && c != ';') {
            goto done;
        }
        bytes[n++] = c;
    }
    // Only the final directory marker is omitted from the POSIX path.
    const char *leaf = last_component(p);
    bool directory = p[size - 1] == '/' || !strcmp(leaf, ".") || !strcmp(leaf, "..");
    if (n > 1 && bytes[n - 1] == '/')
        --n;
    url = create_url(allocator, bytes, n, directory, base, string, offset);
done:
    free(bytes);
    return url;
}

static CFURLRef parse_url(CFAllocatorRef allocator, CFStringRef string, CFURLRef base, bool allow_unbased)
{
    const char *p = utf8(string);
    if (!p || !*p)
        return NULL;
    const char *start = p;
    if (!strncasecmp(p, "file:/", 6)) {
        p += 5;
        if (p[1] == '/') {
            p += 2;
            if (!strncasecmp(p, "localhost/", 10))
                p += 9;
            if (*p != '/')
                return NULL;
        }
    } else {
        // Only counted bytes can supply an unbased reference. Never treat
        // another scheme or a network authority as a local filename.
        if ((!base && !allow_unbased) || !strncmp(p, "//", 2) || p[strcspn(p, ":/")] == ':')
            return NULL;
    }
    return parse_path(allocator, string, p - start, base);
}

CFURLRef CFURLCreateWithString(CFAllocatorRef allocator, CFStringRef string, CFURLRef base)
{
    return parse_url(allocator, string, base, false);
}

CFURLRef CFURLCreateAbsoluteURLWithBytes(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex length,
                                         CFStringEncoding encoding, CFURLRef base, Boolean compatibility)
{
    if (!bytes || length <= 0 ||
        (encoding != kCFStringEncodingUTF8 && encoding != kCFStringEncodingASCII))
        return NULL;
    CFStringRef string = cf_string_create_utf8(allocator, bytes, (size_t)length);
    if (!string)
        return NULL;
    if (encoding == kCFStringEncodingASCII && !CFStringGetCStringPtr(string, kCFStringEncodingASCII)) {
        CFRelease(string);
        return NULL;
    }
    CFURLRef relative = parse_url(allocator, string, base, true);
    CFRelease(string);
    if (!relative)
        return NULL;
    // The compatibility parser is intentionally limited to the local file
    // URL grammar implemented here. Legal file references have identical
    // strict and compatibility results.
    (void)compatibility;
    if (!base)
        return relative;
    CFURLRef absolute = CFURLCopyAbsoluteURL(relative);
    CFRelease(relative);
    return absolute;
}

CFStringRef CFURLCopyScheme(CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    const char *s = utf8(url->string);
    if (url->path_offset == 0)
        return url->base ? CFURLCopyScheme(url->base) : NULL;
    if (url->path_offset >= 5 && !strncasecmp(s, "file:", 5))
        return CFStringCreateWithCString(NULL, "file", kCFStringEncodingASCII);
    return NULL;
}

CFStringRef CFURLCopyPath(CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    const char *s = utf8(url->string);
    size_t length = strlen(s);
    if (url->path_offset > length)
        return NULL;
    return cf_string_create_utf8(NULL, (const UInt8 *)s + url->path_offset, length - url->path_offset);
}

CFStringRef CFURLCopyLastPathComponent(CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    if (!strcmp(utf8(url->string) + url->path_offset, "/"))
        return CFRetain(url->path);
    return CFStringCreateWithFileSystemRepresentation(NULL, last_component(utf8(url->path)));
}

CFStringRef CFURLCopyPathExtension(CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    const char *dot = strrchr(last_component(utf8(url->path)), '.');
    return dot ? CFStringCreateWithFileSystemRepresentation(NULL, dot + 1) : NULL;
}

static CFURLRef replace_suffix(CFAllocatorRef allocator, CFURLRef url, size_t keep, char separator,
                               const char *suffix, bool slash)
{
    CFStringRef text = append_escaped(allocator, utf8(url->string), keep, separator,
                                      (const UInt8 *)suffix, strlen(suffix), slash);
    if (!text)
        return NULL;
    CFURLRef result = parse_path(allocator, text, url->path_offset, url->base);
    CFRelease(text);
    return result;
}

CFURLRef CFURLCreateCopyAppendingPathComponent(CFAllocatorRef allocator, CFURLRef url,
                                              CFStringRef component, Boolean directory)
{
    const char *part = utf8(component);
    if (!part || !cf_lookup(url, CF_URL, false))
        return NULL;
    const char *s = utf8(url->string);
    size_t n = strlen(s);
    char separator = s[n - 1] == '/' || *part == '/' ? 0 : '/';
    return replace_suffix(allocator, url, n, separator, part, directory);
}

// Locate the end of the escaped name, before a directory marker. The slash
// of a root URL belongs to the path itself.
static size_t name_end(CFURLRef url, const char *s)
{
    size_t n = strlen(s);
    return n > url->path_offset + 1 && s[n - 1] == '/' ? n - 1 : n;
}

CFURLRef CFURLCreateCopyDeletingLastPathComponent(CFAllocatorRef allocator, CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    const char *s = utf8(url->string);
    size_t end = name_end(url, s), start = end;
    while (start > url->path_offset && s[start - 1] != '/')
        --start;
    // Keep the reference relative. A parent of ".." needs one more "..",
    // and deleting the only ordinary name leaves the base directory "./".
    if (start == end || (end - start == 2 && !memcmp(s + start, "..", 2))) {
        size_t n = strlen(s);
        return replace_suffix(allocator, url, n, s[n - 1] == '/' ? 0 : '/', "..", true);
    }
    if (end - start == 1 && s[start] == '.')
        return replace_suffix(allocator, url, start, 0, "..", true);
    return replace_suffix(allocator, url, start, 0, start ? "" : "./", false);
}

CFURLRef CFURLCreateCopyAppendingPathExtension(CFAllocatorRef allocator, CFURLRef url, CFStringRef extension)
{
    const char *part = utf8(extension);
    // An extension is a single name. Encoded slashes are not local file names.
    if (!part || strchr(part, '/') || !cf_lookup(url, CF_URL, false))
        return NULL;
    const char *s = utf8(url->string);
    size_t end = name_end(url, s);
    return replace_suffix(allocator, url, end, '.', part, s[end] == '/');
}

CFURLRef CFURLCreateCopyDeletingPathExtension(CFAllocatorRef allocator, CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    // Editing acts on the URL spelling. An escaped %2E is part of the name.
    const char *s = utf8(url->string);
    size_t end = name_end(url, s);
    for (size_t i = end; i > url->path_offset && s[i - 1] != '/'; --i) {
        if (s[i - 1] == '.') {
            if (i == 1) // Do not turn a relative dotfile into an empty path or root.
                return NULL;
            return replace_suffix(allocator, url, i - 1, 0, "", s[end] == '/');
        }
    }
    const char *path = utf8(url->path);
    return create_url(allocator, (const UInt8 *)path, strlen(path), url->directory, url->base,
                      url->string, url->path_offset);
}

// Resolve dot components lexically, before opening the file. A URL may
// describe a nonexistent file. Keep empty components and unmatched "..".
static void resolve_dots(char *path)
{
    char *out = path + 1;
    for (char *p = path + 1, *next; *p; p = next) {
        char *end = p + strcspn(p, "/");
        size_t length = end - p;
        bool slash = *end != 0;
        next = end + slash;
        if (length == 1 && *p == '.')
            continue;
        if (length == 2 && !memcmp(p, "..", 2) && out > path + 1) {
            char *last = out - 1;
            while (last > path + 1 && last[-1] != '/')
                --last;
            if (out - last != 3 || memcmp(last, "../", 3)) {
                out = last;
                continue;
            }
        }
        memmove(out, p, length);
        out += length;
        if (slash)
            *out++ = '/';
    }
    *out = 0;
}

CFURLRef CFURLCopyAbsoluteURL(CFURLRef url)
{
    if (!cf_lookup(url, CF_URL, false))
        return NULL;
    if (!url->base)
        return CFRetain(url);

    const char *base = utf8(url->base->path), *path = utf8(url->path);
    if (path[0] == '/')
        return CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), url->directory);
    // A file base contributes only its containing directory.
    size_t prefix = url->base->directory ? strlen(base) : (size_t)(strrchr(base, '/') - base + 1);
    size_t length = strlen(path);
    if (prefix > PTRDIFF_MAX - length - 2)
        return NULL;
    char *joined = malloc(prefix + length + 2);
    if (!joined)
        return NULL;
    memcpy(joined, base, prefix);
    if (base[prefix - 1] != '/')
        joined[prefix++] = '/';
    memcpy(joined + prefix, path, length + 1);
    resolve_dots(joined);
    CFURLRef absolute = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)joined,
                                                                strlen(joined), url->directory);
    free(joined);
    return absolute;
}

Boolean CFURLGetFileSystemRepresentation(CFURLRef url, Boolean resolve, UInt8 *buffer, CFIndex capacity)
{
    if (!cf_lookup(url, CF_URL, false))
        return false;
    CFURLRef absolute = resolve ? CFURLCopyAbsoluteURL(url) : NULL;
    if (resolve && !absolute)
        return false;
    Boolean ok = CFStringGetFileSystemRepresentation(absolute ? absolute->path : url->path,
                                                     (char *)buffer, capacity);
    CFRelease(absolute);
    return ok;
}
