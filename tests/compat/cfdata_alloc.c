// Native link-time failures. No hooks in the runner or guest ABI.
#define _POSIX_C_SOURCE 200809L
#include "cf_internal.h"
#include "coregraphics_internal.h"
#include <cairo.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define REQUIRE(expr) do { if (!(expr)) { printf("failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int fail_at;
static bool fail_surface, fail_path, fail_flat;
cairo_path_t *__real_cairo_copy_path(cairo_t *);
cairo_path_t *__real_cairo_copy_path_flat(cairo_t *);

cairo_path_t *__wrap_cairo_copy_path_flat(cairo_t *cr)
{
    cairo_path_t *path = __real_cairo_copy_path_flat(cr);
    if (fail_flat)
        path->status = CAIRO_STATUS_NO_MEMORY;
    return path;
}

cairo_path_t *__wrap_cairo_copy_path(cairo_t *cr)
{
    cairo_path_t *path = __real_cairo_copy_path(cr);
    if (fail_path)
        path->status = CAIRO_STATUS_NO_MEMORY;
    return path;
}

cairo_surface_t *__real_cairo_image_surface_create(cairo_format_t, int, int);

cairo_surface_t *__wrap_cairo_image_surface_create(cairo_format_t format, int width, int height)
{
    // Cairo returns an error surface on failure. Force that path without
    // allocating a large image or modifying the backend.
    return __real_cairo_image_surface_create(format, fail_surface ? -1 : width, height);
}

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);

static int should_fail(void)
{
    return fail_at > 0 && --fail_at == 0;
}

void *__wrap_malloc(size_t size)
{
    return should_fail() ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    return should_fail() ? NULL : __real_calloc(count, size);
}

void *__wrap_realloc(void *ptr, size_t size)
{
    return should_fail() ? NULL : __real_realloc(ptr, size);
}

static int file_fd = -1, read_calls;
static enum { SHORT_READS, READ_ERROR, EARLY_EOF, EXTRA_BYTE } read_mode;
ssize_t __real_read(int, void *, size_t);

ssize_t __wrap_read(int fd, void *buffer, size_t count)
{
    if (fd != file_fd)
        return __real_read(fd, buffer, count);
    if (++read_calls == 1) {
        errno = EINTR;
        return -1;
    }
    // Let the first two bytes through before simulating a failure.
    if (read_calls == 3 && read_mode == READ_ERROR) {
        errno = EIO;
        return -1;
    }
    if (read_calls == 3 && read_mode == EARLY_EOF)
        return 0;
    ssize_t n = __real_read(fd, buffer, count > 2 ? 2 : count);
    if (n == 0 && count && read_mode == EXTRA_BYTE) {
        *(UInt8 *)buffer = 99;
        return 1;
    }
    return n;
}

static int test_string(void)
{
    const UniChar input[] = {'a', 0xd83d, 0xde00, 0, 'b'};
    fail_at = 1;
    REQUIRE(!CFStringCreateWithCharacters(NULL, input, 5) && !fail_at);
    CFStringRef s = CFStringCreateWithCharacters(NULL, input, 5);
    REQUIRE(s);
    const UInt8 utf8[] = "a😀\0b";
    const CFStringEncoding encodings[] = {kCFStringEncodingUTF8, kCFStringEncodingUTF16, kCFStringEncodingASCII};
    for (int i = 0; i < 3; ++i) {
        const UInt8 *src = i == 1 ? (const UInt8 *)input : utf8;
        CFIndex size = i == 1 ? sizeof(input) : sizeof(utf8) - 1;
        fail_at = 1;
        REQUIRE(!CFStringCreateWithBytes(NULL, src, size, encodings[i], 0) && !fail_at);
        CFStringRef retry = CFStringCreateWithBytes(NULL, src, size, encodings[i], 0);
        REQUIRE(retry && (i == 2 || CFEqual(retry, s)));
        CFRelease(retry);
    }
    fail_at = 1;
    REQUIRE(!CFStringCreateCopy(NULL, s) && !fail_at);
    fail_at = 1;
    REQUIRE(!CFStringCreateWithSubstring(NULL, s, CFRangeMake(1, 2)) && !fail_at);
    REQUIRE(CFGetRetainCount(s) == 1);
    CFStringRef face = CFStringCreateWithSubstring(NULL, s, CFRangeMake(1, 2));
    CFStringRef copy = CFStringCreateCopy(NULL, s);
    CFRelease(s);
    REQUIRE(face && copy);
    UniChar out[5];
    char bytes[5];
    fail_at = 1;
    CFStringGetCharacters(copy, CFRangeMake(0, 5), out);
    REQUIRE(!memcmp(out, input, sizeof(input)) && CFStringGetCharactersPtr(copy));
    REQUIRE(CFStringGetCString(face, bytes, sizeof(bytes), kCFStringEncodingUTF8));
    REQUIRE(!strcmp(bytes, "😀") && fail_at == 1);
    UInt8 encoded[12];
    CFIndex used;
    for (int i = 0; i < 3; ++i) {
        CFIndex measured;
        CFRange all = CFRangeMake(0, 5);
        REQUIRE(CFStringGetBytes(copy, all, encodings[i], '?', 1, NULL, 0, &measured) == 5);
        REQUIRE(CFStringGetBytes(copy, all, encodings[i], '?', 1, encoded, sizeof(encoded), &used) == 5);
        REQUIRE(measured == used && fail_at == 1);
    }
    fail_at = 0;
    for (int i = 0; i < 3; ++i) {
        CFIndex size;
        REQUIRE(CFStringGetBytes(copy, CFRangeMake(0, 5), encodings[i], '?', 1,
                                 encoded, sizeof(encoded), &size) == 5);
        // Non-UTF-8 paths allocate the byte buffer before its CFData owner.
        for (int n = 1; n <= (i == 0 ? 1 : 2); ++n) {
            fail_at = n;
            REQUIRE(!CFStringCreateExternalRepresentation(NULL, copy, encodings[i], '?') && !fail_at);
            REQUIRE(CFGetRetainCount(copy) == 1);
        }
        CFDataRef data = CFStringCreateExternalRepresentation(NULL, copy, encodings[i], '?');
        REQUIRE(data && CFDataGetLength(data) == size && !memcmp(CFDataGetBytePtr(data), encoded, size));
        fail_at = 1;
        REQUIRE(!CFStringCreateFromExternalRepresentation(NULL, data, encodings[i]) && !fail_at);
        REQUIRE(CFGetRetainCount(data) == 1 && !memcmp(CFDataGetBytePtr(data), encoded, size));
        CFStringRef decoded = CFStringCreateFromExternalRepresentation(NULL, data, encodings[i]);
        CFRelease(data);
        REQUIRE(decoded && (i == 2 ? CFStringGetCharacterAtIndex(decoded, 1) == '?' : CFEqual(decoded, copy)));
        CFRelease(decoded);
    }
    CFRelease(copy);
    CFRelease(face);
    return 0;
}

static int test_pascal(void)
{
    const UInt8 input[] = {4, 'A', 0, 0xdb, 0xf0};
    const UInt8 utf8[] = {8, 'A', 0, 0xe2, 0x82, 0xac, 0xef, 0xa3, 0xbf};
    CFStringEncoding enc = CFStringGetSystemEncoding();
    fail_at = 1;
    REQUIRE(!CFStringCreateWithPascalString(NULL, input, enc) && !fail_at);
    CFStringRef s = CFStringCreateWithPascalString(NULL, input, enc);
    REQUIRE(s && CFStringGetLength(s) == 4);
    Str255 out;
    fail_at = 1;
    REQUIRE(CFStringGetPascalString(s, out, sizeof(out), kCFStringEncodingUTF8));
    REQUIRE(!memcmp(out, utf8, sizeof(utf8)) && fail_at == 1);
    REQUIRE(!CFStringCreateWithPascalString(NULL, out, kCFStringEncodingUTF8) && !fail_at);
    CFStringRef copy = CFStringCreateWithPascalString(NULL, out, kCFStringEncodingUTF8);
    CFRelease(s);
    REQUIRE(copy && CFStringGetPascalString(copy, out, sizeof(out), enc));
    REQUIRE(!memcmp(out, input, sizeof(input)) && CFGetRetainCount(copy) == 1);
    CFRelease(copy);
    return 0;
}

static int test_numbers(void)
{
    // A short numeric prefix needs no heap buffer even with a long suffix.
    UniChar input[512];
    for (size_t i = 0; i < sizeof(input) / sizeof(*input); ++i)
        input[i] = '0';
    memcpy(input, u"12.5pt", 6 * sizeof(*input));
    CFStringRef short_number = CFStringCreateWithCharacters(NULL, input, 512);
    memcpy(input, u"-00000", 6 * sizeof(*input));
    memcpy(input + 508, u"42.5", 4 * sizeof(*input));
    CFStringRef long_number = CFStringCreateWithCharacters(NULL, input, 512);
    REQUIRE(short_number && long_number);
    fail_at = 1;
    REQUIRE(CFStringGetDoubleValue(short_number) == 12.5 && fail_at == 1);
    REQUIRE(CFStringGetIntValue(long_number) == -42 && fail_at == 1);
    REQUIRE(CFStringGetDoubleValue(long_number) == 0 && !fail_at);
    REQUIRE(CFGetRetainCount(long_number) == 1 && CFStringGetLength(long_number) == 512);
    REQUIRE(CFStringGetDoubleValue(long_number) == -42.5);

    // Exercise the caller's LC_NUMERIC when available, including locales
    // with a decimal comma. The scanner must leave the thread locale alone.
    locale_t numeric = newlocale(LC_NUMERIC_MASK, "", (locale_t)0);
    if (numeric) {
        CFStringRef comma = CFStringCreateWithCharacters(NULL, u"12,5", 4);
        REQUIRE(comma);
        locale_t previous = uselocale(numeric);
        REQUIRE(previous);
        REQUIRE(CFStringGetDoubleValue(short_number) == 12.5 && CFStringGetDoubleValue(comma) == 12);
        REQUIRE(uselocale(previous) == numeric);
        CFRelease(comma);
        freelocale(numeric);
    }
    CFRelease(short_number);
    CFRelease(long_number);
    return 0;
}

static int test_find(void)
{
    // Exercise growth of both folded strings, the offset map, mark
    // reordering and the heap prefix table. Fail each allocation in turn.
    UniChar input[260];
    for (size_t i = 0; i < sizeof(input) / sizeof(*input); ++i)
        input[i] = 'a';
    input[258] = 0x0308;
    input[259] = 0x0323;
    CFStringRef text = CFStringCreateWithCharacters(NULL, input, 260);
    CFStringRef pattern = CFStringCreateWithCharacters(NULL, input + 130, 130);
    REQUIRE(text && pattern);
    fail_at = 1;
    REQUIRE(CFStringHasSuffix(text, pattern) && fail_at == 1);
    fail_at = 0;
    for (int mode = 0; mode < 2; ++mode) {
        CFStringCompareFlags flags = mode ? kCFCompareNonliteral | kCFCompareCaseInsensitive : 0;
        int attempt = 1;
        for (; attempt <= 32; ++attempt) {
            CFRange result = {11, 12};
            fail_at = attempt;
            Boolean ok = CFStringFindWithOptions(text, pattern, CFRangeMake(0, 260), flags, &result);
            int pending = fail_at;
            fail_at = 0;
            REQUIRE(CFGetRetainCount(text) == 1 && CFGetRetainCount(pattern) == 1);
            if (pending) {
                REQUIRE(ok && result.location == 130 && result.length == 130);
                break;
            }
            REQUIRE(!ok && result.location == 11 && result.length == 12);
            result = CFStringFind(text, pattern, flags);
            REQUIRE(result.location == 130 && result.length == 130);
        }
        REQUIRE(attempt > 1 && attempt <= 32);
    }
    CFRelease(pattern);
    CFRelease(text);
    return 0;
}

static int test_fields(void)
{
    // Ten long separators exercise heap KMP prefixes, Unicode folding,
    // substring and range allocation, and repeated array growth.
    UniChar units[660];
    for (size_t i = 0; i < 660; ++i)
        units[i] = i % 66 ? 'x' : 0xe9;
    CFStringRef text = CFStringCreateWithCharacters(NULL, units, 660);
    CFStringRef sep = CFStringCreateWithCharacters(NULL, units, 66);
    CFRange all = CFRangeMake(0, 660);
    CFStringCompareFlags flags = kCFCompareCaseInsensitive | kCFCompareBackwards;
    CFArrayRef parts = CFStringCreateArrayBySeparatingStrings(NULL, text, sep);
    CFArrayRef hits = CFStringCreateArrayWithFindResults(NULL, text, sep, all, flags);
    REQUIRE(text && sep && parts && hits && CFArrayGetCount(parts) == 11 && CFArrayGetCount(hits) == 10);
    for (int mode = 0; mode < 4; ++mode) {
        int attempt = 1;
        for (; attempt <= 64; ++attempt) {
            fail_at = attempt;
            CFTypeRef result;
            switch (mode) {
            case 0: result = CFStringCreateArrayBySeparatingStrings(NULL, text, sep); break;
            case 1: result = CFStringCreateArrayWithFindResults(NULL, text, sep, all, flags); break;
            case 2: result = CFArrayCreateCopy(NULL, hits); break;
            default: result = CFStringCreateByCombiningStrings(NULL, parts, sep); break;
            }
            int pending = fail_at;
            fail_at = 0;
            REQUIRE(!!result == !!pending);
            REQUIRE(CFGetRetainCount(text) == 1 && CFGetRetainCount(sep) == 1);
            REQUIRE(CFGetRetainCount(parts) == 1 && CFGetRetainCount(hits) == 1);
            if (result) {
                REQUIRE(CFEqual(result, mode == 0 ? parts : mode == 3 ? (CFTypeRef)text : hits));
                CFRelease(result);
                break;
            }
        }
        REQUIRE(attempt > 1 && attempt <= 64);
    }
    CFRelease(hits);
    CFRelease(parts);

    // A synthetic length lets us reach the size checks without huge
    // allocations. Neither the characters nor the allocator may be used.
    struct __CFString *huge = calloc(1, sizeof(*huge));
    REQUIRE(huge);
    huge->length = PTRDIFF_MAX / 6;
    cf_publish(&huge->object, CF_STRING, NULL);
    const void *values[] = {text, huge, huge};
    CFArrayRef repeated = CFArrayCreate(NULL, values, 3, NULL);
    CFArrayRef small = CFArrayCreate(NULL, (const void *[]){text, text, text}, 3, NULL);
    REQUIRE(small && repeated);
    fail_at = 1;
    REQUIRE(!CFStringCreateByCombiningStrings(NULL, repeated, sep) && fail_at == 1);
    REQUIRE(!CFStringCreateByCombiningStrings(NULL, small, huge) && fail_at == 1);
    fail_at = 0;
    CFRelease(repeated);
    CFRelease(small);
    CFRelease(huge);
    CFRelease(text);
    CFRelease(sep);
    return 0;
}

static int test_compare(void)
{
    UniChar x[260], y[260];
    for (int i = 0; i < 260; ++i)
        x[i] = y[i] = 'a';
    x[0] = 'A';
    x[257] = y[257] = 0x0308;
    x[258] = y[258] = 0x0323;
    x[259] = 'b';
    CFStringRef a = CFStringCreateWithCharacters(NULL, x, 260);
    CFStringRef b = CFStringCreateWithCharacters(NULL, y, 260);
    CFStringRef num = CFStringCreateWithCharacters(NULL, u"A02a2", 5);
    CFStringRef key = CFStringCreateWithCharacters(NULL, u"a2A10", 5);
    REQUIRE(a && b && num && key);
    CFStringCompareFlags flags = kCFCompareCaseInsensitive | kCFCompareNumerically;
    fail_at = 1;
    REQUIRE(CFStringCompare(a, b, 0) == kCFCompareLessThan);
    REQUIRE(CFStringCompare(num, key, flags) == kCFCompareLessThan && fail_at == 1);
    fail_at = 0;
    CFRelease(num);
    CFRelease(key);

    // Fail each growth and mark reordering allocation in both operands.
    // Literal order and the complete folded order deliberately differ.
    flags = kCFCompareCaseInsensitive | kCFCompareNonliteral;
    int attempt = 1;
    for (; attempt <= 32; ++attempt) {
        fail_at = attempt;
        CFComparisonResult result = CFStringCompare(a, b, flags);
        int pending = fail_at;
        fail_at = 0;
        REQUIRE(CFGetRetainCount(a) == 1 && CFGetRetainCount(b) == 1);
        if (pending) {
            REQUIRE(result == kCFCompareGreaterThan);
            break;
        }
        REQUIRE(result == kCFCompareLessThan);
        REQUIRE(CFStringCompare(a, b, flags) == kCFCompareGreaterThan);
    }
    REQUIRE(attempt > 2 && attempt <= 32);
    CFRelease(a);
    CFRelease(b);
    return 0;
}

static CFComparisonResult compare_lengths(const void *left, const void *right, void *context)
{
    ++*(int *)context;
    CFIndex a = CFStringGetLength(left), b = CFStringGetLength(right);
    return (a > b) - (a < b);
}

static int test_array(void)
{
    CFStringRef item = CFStringCreateWithCString(NULL, "test", kCFStringEncodingASCII);
    const void *values[] = {kCGColorBlack, item, item, item};
    CFArrayRef source = CFArrayCreate(NULL, values, 4, &kCFTypeArrayCallBacks);
    REQUIRE(item && source && CFGetRetainCount(item) == 4);
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!CFArrayCreate(NULL, values, 4, &kCFTypeArrayCallBacks) && !fail_at);
        fail_at = n;
        REQUIRE(!CFArrayCreateMutableCopy(NULL, 0, source) && !fail_at);
        REQUIRE(CFGetRetainCount(source) == 1 && CFGetRetainCount(item) == 4);
    }
    CFMutableArrayRef a = CFArrayCreateMutableCopy(NULL, 0, source);
    REQUIRE(a && CFGetRetainCount(item) == 7);
    CFRange all = CFRangeMake(0, 4);
    fail_at = 1;
    CFArrayAppendArray(a, a, all);
    REQUIRE(!fail_at && CFEqual(a, source) && CFGetRetainCount(item) == 7);
    fail_at = 1;
    CFArrayInsertValueAtIndex(a, 2, item);
    REQUIRE(!fail_at && CFEqual(a, source) && CFGetRetainCount(item) == 7);
    int comparisons = 0;
    fail_at = 1;
    CFArraySortValues(a, all, compare_lengths, &comparisons);
    REQUIRE(!fail_at && !comparisons && CFEqual(a, source));
    CFArraySortValues(a, all, compare_lengths, &comparisons);
    REQUIRE(comparisons && CFArrayGetValueAtIndex(a, 3) == kCGColorBlack);
    CFArrayAppendArray(a, a, all);
    REQUIRE(CFArrayGetCount(a) == 8 && CFGetRetainCount(item) == 10);
    CFRelease(source);
    for (int n = 1; n <= 16; ++n) {
        fail_at = n;
        CFStringRef desc = CFCopyDescription(a);
        REQUIRE(!!desc == !!fail_at && CFGetRetainCount(a) == 1 && CFGetRetainCount(item) == 7);
        CFRelease(desc);
        if (fail_at)
            break;
    }
    REQUIRE(fail_at == 1);
    fail_at = 0;
    CFRelease(a);
    REQUIRE(CFGetRetainCount(item) == 1);
    CFRelease(item);
    return 0;
}

static int test_dictionary(void)
{
    CFStringRef value = CFStringCreateWithCharacters(NULL, u"item", 4);
    const void *keys[] = {kCGColorBlack, kCGColorWhite, kCGColorClear};
    const void *values[] = {value, value, value};
    CFDictionaryRef source = CFDictionaryCreate(NULL, keys, values, 3, &kCFCopyStringDictionaryKeyCallBacks,
                                                &kCFTypeDictionaryValueCallBacks);
    REQUIRE(source && CFGetRetainCount(value) == 4);
    // Fail each allocation, including partial copies of the string keys.
    for (int op = 0; op < 4; ++op) {
        for (int n = 1; n <= 32; ++n) {
            fail_at = n;
            CFTypeRef result;
            switch (op) {
            case 0:
                result = CFDictionaryCreate(NULL, keys, values, 3, &kCFCopyStringDictionaryKeyCallBacks,
                                            &kCFTypeDictionaryValueCallBacks);
                break;
            case 1: result = CFDictionaryCreateMutableCopy(NULL, 0, source); break;
            case 2: result = CFDictionaryCreateCopy(NULL, source); break;
            default: result = CFCopyDescription(source); break;
            }
            REQUIRE(!!result == !!fail_at);
            if (result && op != 3)
                REQUIRE(CFEqual(result, source));
            CFRelease(result);
            REQUIRE(CFGetRetainCount(value) == 4 && CFGetRetainCount(source) == 1);
            if (fail_at)
                break;
        }
        REQUIRE(fail_at == 1);
        fail_at = 0;
    }

    CFMutableDictionaryRef d = CFDictionaryCreateMutableCopy(NULL, 0, source);
    REQUIRE(d && CFGetRetainCount(value) == 7);
    fail_at = 1;
    CFDictionarySetValue(d, keys[0], kCGColorClear);
    REQUIRE(!fail_at && CFEqual(d, source) && CFGetRetainCount(value) == 7);
    CFDictionarySetValue(d, keys[0], kCGColorClear);
    REQUIRE(CFDictionaryGetValue(d, keys[0]) == kCGColorClear && CFGetRetainCount(value) == 6);
    CFRelease(source);
    CFRelease(d);
    REQUIRE(CFGetRetainCount(value) == 1);

    // Reject every growth attempt once, then retry it with identical inputs.
    d = CFDictionaryCreateMutable(NULL, 0, NULL, &kCFTypeDictionaryValueCallBacks);
    REQUIRE(d);
    int ids[64], failures = 0;
    for (int i = 0; i < 64; ++i) {
        fail_at = 1;
        CFDictionaryAddValue(d, ids + i, value);
        if (!fail_at) {
            ++failures;
            REQUIRE(CFDictionaryGetCount(d) == i && !CFDictionaryContainsKey(d, ids + i));
            REQUIRE(CFGetRetainCount(value) == i + 1);
            for (int j = 0; j < i; ++j)
                REQUIRE(CFDictionaryGetValue(d, ids + j) == value);
            CFDictionaryAddValue(d, ids + i, value);
        }
        fail_at = 0;
        REQUIRE(CFDictionaryGetCount(d) == i + 1 && CFGetRetainCount(value) == i + 2);
    }
    CFRelease(d);
    REQUIRE(failures > 1 && CFGetRetainCount(value) == 1);
    CFRelease(value);
    return 0;
}

static int random_calls;
static enum { RANDOM_ERROR, RANDOM_EOF, RANDOM_SHORT } random_mode;

ssize_t __wrap_getrandom(void *buffer, size_t size, unsigned int flags)
{
    (void)flags;
    ++random_calls;
    if (random_mode == RANDOM_EOF)
        return 0;
    if (random_mode == RANDOM_ERROR || random_calls == 1) {
        errno = random_mode == RANDOM_ERROR ? EIO : EINTR;
        return -1;
    }
    if (size > 5)
        size = 5;
    memset(buffer, 0xf0 + random_calls, size);
    return (ssize_t)size;
}

// Recreate the same unpinned value while another thread drops its last reference.
static void *race_uuid(void *arg)
{
    CFUUIDBytes bytes = *(const CFUUIDBytes *)arg;
    for (int i = 0; i < 2000; ++i) {
        CFUUIDRef a = CFUUIDCreateFromUUIDBytes(NULL, bytes);
        CFUUIDRef b = CFUUIDCreateFromUUIDBytes(NULL, bytes);
        if (!a || a != b || CFUUIDGetUUIDBytes(a).byte3 != bytes.byte3)
            return NULL;
        CFRelease(a);
        CFRelease(b);
    }
    return arg;
}

static int test_uuid(void)
{
    random_mode = RANDOM_ERROR;
    REQUIRE(!CFUUIDCreate(NULL));
    random_mode = RANDOM_EOF;
    REQUIRE(!CFUUIDCreate(NULL));
    random_mode = RANDOM_SHORT;
    random_calls = 0;
    REQUIRE(!CFUUIDCreate(kCFAllocatorNull) && random_calls == 0);
    CFUUIDRef uuid = CFUUIDCreate(NULL);
    REQUIRE(uuid && random_calls == 5);
    CFUUIDBytes bytes = CFUUIDGetUUIDBytes(uuid);
    REQUIRE(bytes.byte0 == 0xf2 && bytes.byte6 == 0x43 && bytes.byte8 == 0xb3 && bytes.byte15 == 0xf5);
    fail_at = 1;
    CFUUIDRef copy = CFUUIDCreateFromUUIDBytes(NULL, bytes);
    REQUIRE(copy == uuid && fail_at && CFGetRetainCount(uuid) == 2);
    CFRelease(copy);
    REQUIRE(!CFUUIDCreateString(NULL, uuid) && !fail_at && CFGetRetainCount(uuid) == 1);
    CFStringRef text = CFUUIDCreateString(NULL, uuid);
    CFRelease(uuid);
    REQUIRE(text);
    fail_at = 1;
    REQUIRE(!CFUUIDCreateFromString(NULL, text) && !fail_at);
    uuid = CFUUIDCreateFromString(NULL, text);
    CFRelease(text);
    REQUIRE(uuid && CFGetRetainCount(uuid) == 1);
    CFUUIDBytes out = CFUUIDGetUUIDBytes(uuid);
    REQUIRE(!memcmp(&bytes, &out, sizeof(bytes)));
    CFRelease(uuid);
    fail_at = 1;
    REQUIRE(!CFUUIDGetConstantUUIDWithBytes(NULL, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16) && !fail_at);
    REQUIRE(CFUUIDGetConstantUUIDWithBytes(NULL, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16));

    pthread_t workers[4];
    for (int i = 0; i < 4; ++i)
        REQUIRE(!pthread_create(&workers[i], NULL, race_uuid, &bytes));
    for (int i = 0; i < 4; ++i) {
        void *result;
        REQUIRE(!pthread_join(workers[i], &result) && result == &bytes);
    }
    return 0;
}

static struct timespec wall_clock;

int __wrap_timespec_get(struct timespec *ts, int base)
{
    if (base != TIME_UTC || wall_clock.tv_nsec < 0)
        return 0;
    *ts = wall_clock;
    return TIME_UTC;
}

static int test_date(void)
{
    REQUIRE(CFAbsoluteTimeGetCurrent() == -978307200.0);
    wall_clock = (struct timespec){978307199, 750000000};
    REQUIRE(CFAbsoluteTimeGetCurrent() == -0.25);
    wall_clock = (struct timespec){978307200, 1};
    REQUIRE(CFAbsoluteTimeGetCurrent() == 1e-9);
    wall_clock.tv_nsec = -1;
    REQUIRE(CFAbsoluteTimeGetCurrent() == 0);
    wall_clock = (struct timespec){978307201, 500000000};
    REQUIRE(CFAbsoluteTimeGetCurrent() == 1.5);

    fail_at = 1;
    REQUIRE(!CFDateCreate(NULL, 1.5) && !fail_at);
    CFDateRef date = CFDateCreate(NULL, CFAbsoluteTimeGetCurrent());
    REQUIRE(date && CFDateGetAbsoluteTime(date) == 1.5);
    fail_at = 1;
    REQUIRE(!CFCopyDescription(date) && !fail_at && CFGetRetainCount(date) == 1);
    CFStringRef text = CFCopyDescription(date);
    CFRelease(date);
    REQUIRE(text && CFStringGetLength(text) > 0);
    CFRelease(text);
    return 0;
}

static void *race_zone(void *arg)
{
    CFTimeZoneRef zone = *(CFTimeZoneRef *)arg;
    for (int i = 0; i < 1000; ++i) {
        CFAbsoluteTime t = i % 2 ? 731746799 : 731746800;
        if (CFTimeZoneGetSecondsFromGMT(zone, t) != (i % 2 ? -18000 : -14400) ||
            CFTimeZoneGetNextDaylightSavingTimeTransition(zone, t) != (i % 2 ? 731746800 : 752306400))
            return NULL;
    }
    return arg;
}

static int test_time_zone(void)
{
    CFStringRef name = CFStringCreateWithCString(NULL, "America/New_York", kCFStringEncodingASCII);
    REQUIRE(name);
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!CFTimeZoneCreateWithName(NULL, name, 0) && !fail_at && CFGetRetainCount(name) == 1);
        fail_at = n;
        REQUIRE(!CFTimeZoneCreateWithTimeIntervalFromGMT(NULL, -3600) && !fail_at);
        fail_at = n;
        REQUIRE(!CFTimeZoneCopySystem() && !fail_at);
    }
    CFTimeZoneRef system = CFTimeZoneCopySystem(), current = CFTimeZoneCopyDefault();
    REQUIRE(system && system == current && CFGetRetainCount(system) == 3);
    CFRelease(current);
    CFRelease(system);
    CFTimeZoneRef zone = CFTimeZoneCreateWithName(NULL, name, 0);
    CFRelease(name);
    REQUIRE(zone && CFGetRetainCount(zone) == 1);
    pthread_t workers[4];
    for (int i = 0; i < 4; ++i)
        REQUIRE(!pthread_create(&workers[i], NULL, race_zone, &zone));
    for (int i = 0; i < 4; ++i) {
        void *result;
        REQUIRE(!pthread_join(workers[i], &result) && result == &zone);
    }
    CFRelease(zone);
    return 0;
}

static int test_numeric_objects(void)
{
    fail_at = 1;
    REQUIRE(!CFNumberCreate(NULL, kCFNumberDoubleType, &(double){12.5}) && !fail_at);
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &(double){12.5});
    REQUIRE(n && CFGetRetainCount(n) == 1);
    fail_at = 1;
    double points;
    REQUIRE(CFNumberGetValue(n, kCFNumberCGFloatType, &points) && points == 12.5 && fail_at);
    REQUIRE(!CFCopyDescription(n) && !fail_at && CFGetRetainCount(n) == 1);
    CFStringRef text = CFCopyDescription(n);
    CFRelease(n);
    REQUIRE(text && CFStringGetDoubleValue(text) == points);
    CFRelease(text);

    // Fail each field, then the dictionary and its slots, before retrying.
    CGRect rect = CGRectMake(1.5, 2, 3, 4);
    CFDictionaryRef dict = NULL;
    for (int i = 1; i <= 16 && !dict; ++i) {
        fail_at = i;
        dict = CGRectCreateDictionaryRepresentation(rect);
        REQUIRE(!!dict == !!fail_at);
    }
    REQUIRE(dict && fail_at == 1);
    fail_at = 0;
    CGRect out = CGRectZero;
    for (int i = 1; i <= 4; ++i) {
        fail_at = i;
        REQUIRE(!CGRectMakeWithDictionaryRepresentation(dict, &out) && !fail_at);
        REQUIRE(CGRectEqualToRect(out, CGRectZero) && CFGetRetainCount(dict) == 1);
    }
    REQUIRE(CGRectMakeWithDictionaryRepresentation(dict, &out) && CGRectEqualToRect(out, rect));
    CFRelease(dict);
    return 0;
}

static int test_url_edits(void)
{
    const UInt8 folder[] = "/tmp/documents";
    const UInt8 path[] = "dir/report.xlsx";
    CFURLRef base = CFURLCreateFromFileSystemRepresentation(NULL, folder, sizeof(folder) - 1, true);
    REQUIRE(base);
    CFURLRef url = CFURLCreateFromFileSystemRepresentationRelativeToBase(NULL, path, sizeof(path) - 1, false, base);
    CFRelease(base);
    CFStringRef part = CFStringCreateWithFileSystemRepresentation(NULL, "副本 #1%");
    REQUIRE(url && CFURLGetBaseURL(url) == base && part);
    // Fail each allocation in turn, then check the first successful retry.
    enum { NAME, EXTENSION, PARENT, CHILD, APPEND, DELETE, UNCHANGED, PATH, SCHEME, BYTES, UNBASED };
    for (int op = NAME; op <= UNBASED; ++op) {
        int n;
        for (n = 1; n <= 16; ++n) {
            CFTypeRef copy = NULL;
            fail_at = n;
            switch (op) {
            case NAME: copy = CFURLCopyLastPathComponent(url); break;
            case EXTENSION: copy = CFURLCopyPathExtension(url); break;
            case PARENT: copy = CFURLCreateCopyDeletingLastPathComponent(NULL, url); break;
            case CHILD: copy = CFURLCreateCopyAppendingPathComponent(NULL, url, part, true); break;
            case APPEND: copy = CFURLCreateCopyAppendingPathExtension(NULL, url, part); break;
            case DELETE: copy = CFURLCreateCopyDeletingPathExtension(NULL, url); break;
            case UNCHANGED: copy = CFURLCreateCopyDeletingPathExtension(NULL, base); break;
            case PATH: copy = CFURLCopyPath(url); break;
            case SCHEME: copy = CFURLCopyScheme(url); break;
            case BYTES:
            case UNBASED:
                copy = CFURLCreateAbsoluteURLWithBytes(NULL, path, sizeof(path) - 1, kCFStringEncodingUTF8,
                                                       op == BYTES ? base : NULL, false);
                break;
            }
            REQUIRE(!!copy == !!fail_at);
            CFRelease(copy);
            REQUIRE(CFGetRetainCount(base) == 1 && CFGetRetainCount(url) == 1 && CFGetRetainCount(part) == 1);
            REQUIRE(CFGetRetainCount(CFURLGetString(url)) == 1 && CFGetRetainCount(CFURLGetString(base)) == 1);
            if (fail_at)
                break;
        }
        REQUIRE(n > 1 && n <= 16 && fail_at == 1);
        fail_at = 0;
    }
    CFRelease(part);
    CFRelease(url);
    return 0;
}

static int test_file_url(void)
{
    char name[] = "url-file-XXXXXX", directory[] = "url-dir-XXXXXX";
    int fd = mkstemp(name);
    REQUIRE(fd >= 0 && write(fd, "abc", 3) == 3 && !close(fd));
    REQUIRE(mkdtemp(directory));

    // Fail every allocation, including creation of the implicit base URL.
    CFURLRef url = NULL;
    for (int n = 1; n <= 16; ++n) {
        fail_at = n;
        url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)name, strlen(name), false);
        if (fail_at)
            break;
        REQUIRE(!url);
    }
    REQUIRE(url && fail_at == 1);
    fail_at = 0;
    CFStringRef string = CFURLGetString(url);
    CFURLRef base = CFURLGetBaseURL(url);
    REQUIRE(base && string && CFGetRetainCount(string) == 1);
    for (int n = 1; n <= 16; ++n) {
        fail_at = n;
        CFURLRef parsed = CFURLCreateWithString(NULL, string, base);
        if (fail_at) {
            REQUIRE(parsed);
            CFRelease(parsed);
            break;
        }
        REQUIRE(!parsed && CFGetRetainCount(base) == 1 && CFGetRetainCount(string) == 1);
    }
    REQUIRE(fail_at == 1 && CFGetRetainCount(base) == 1 && CFGetRetainCount(string) == 1);
    fail_at = 0;

    // Changing cwd after creation must not redirect a relative file URL.
    REQUIRE(!chdir(directory) && !CGDataProviderCreateWithFilename(name));
    UInt8 out[] = {42, 42};
    fail_at = 1;
    REQUIRE(!CFURLGetFileSystemRepresentation(url, true, out, sizeof(out)) && !fail_at && out[0] == 42);
    CGDataProviderRef p = NULL;
    for (int n = 1; n <= 16; ++n) {
        fail_at = n;
        p = CGDataProviderCreateWithURL(url);
        REQUIRE(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
        REQUIRE(CFGetRetainCount(url) == 1 && CFGetRetainCount(base) == 1);
        if (fail_at)
            break;
        REQUIRE(!p);
    }
    REQUIRE(p && fail_at == 1);
    fail_at = 0;
    CFRelease(url);
    REQUIRE(!chdir("..") && !rmdir(directory) && !truncate(name, 0) && !unlink(name));
    CFDataRef copy = CGDataProviderCopyData(p);
    CGDataProviderRelease(p);
    REQUIRE(copy && CFDataGetLength(copy) == 3 && !memcmp(CFDataGetBytePtr(copy), "abc", 3));
    CFRelease(copy);
    return 0;
}

static int test_file_provider(void)
{
    const UInt8 bytes[] = {0, 255, 1, 2, 3};
    char path[] = "provider-XXXXXX";
    // In this single-threaded test the next open reuses the lowest free fd.
    file_fd = mkstemp(path);
    REQUIRE(file_fd >= 0 && write(file_fd, bytes, sizeof(bytes)) == sizeof(bytes));
    REQUIRE(!close(file_fd));
    fail_at = 1;
    REQUIRE(!CGDataProviderCreateWithFilename(path) && !fail_at);
    REQUIRE(fcntl(file_fd, F_GETFD) == -1 && errno == EBADF);
    for (read_mode = READ_ERROR; read_mode <= EXTRA_BYTE; ++read_mode) {
        read_calls = 0;
        REQUIRE(!CGDataProviderCreateWithFilename(path) && read_calls >= 3);
        REQUIRE(fcntl(file_fd, F_GETFD) == -1 && errno == EBADF);
    }
    read_mode = SHORT_READS;
    read_calls = 0;
    CGDataProviderRef p = CGDataProviderCreateWithFilename(path);
    REQUIRE(p && read_calls >= 4);
    REQUIRE(fcntl(file_fd, F_GETFD) == -1 && errno == EBADF);
    file_fd = -1;
    REQUIRE(!truncate(path, 0) && !unlink(path));
    fail_at = 1;
    REQUIRE(!CGDataProviderCopyData(p) && !fail_at && CFGetRetainCount(p) == 1);
    CFDataRef copy = CGDataProviderCopyData(p);
    CGDataProviderRelease(p);
    REQUIRE(copy && CFDataGetLength(copy) == sizeof(bytes));
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), bytes, sizeof(bytes)));
    CFRelease(copy);
    return 0;
}

struct input_stream {
    const UInt8 *bytes;
    size_t size, offset;
    int releases, rewinds;
};

static size_t read_part(void *info, void *out, size_t count)
{
    struct input_stream *s = info;
    size_t n = s->size - s->offset;
    if (n > 13)
        n = 13;
    if (n > count)
        n = count;
    memcpy(out, s->bytes + s->offset, n);
    s->offset += n;
    return n;
}

static void rewind_input(void *info)
{
    struct input_stream *s = info;
    ++s->rewinds;
    s->offset = 0;
}

static void release_input(void *info)
{
    ++((struct input_stream *)info)->releases;
}

static int test_sequential(void)
{
    CGDataProviderRef file = CGDataProviderCreateWithFilename("图像 #2.png");
    CFDataRef png = CGDataProviderCopyData(file);
    CGDataProviderRelease(file);
    REQUIRE(png && CFDataGetLength(png) > 64);
    const CGDataProviderSequentialCallbacks callbacks = {0, read_part, NULL, rewind_input, release_input};
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    REQUIRE(space);
    // Fail each allocation from creation through the last copy or image.
    // A failed read must not publish a partial snapshot or consume a retry.
    enum { COPY_STREAM, RAW_IMAGE, PNG_IMAGE };
    for (int mode = COPY_STREAM; mode <= PNG_IMAGE; ++mode) {
        int n;
        for (n = 1; n <= 32; ++n) {
            struct input_stream s = {.bytes = CFDataGetBytePtr(png), .size = CFDataGetLength(png)};
            fail_at = n;
            CGDataProviderRef p = CGDataProviderCreateSequential(&s, &callbacks);
            if (!p) {
                REQUIRE(!fail_at && !s.releases && !s.rewinds);
                continue;
            }
            for (int attempt = 0; attempt <= 1; ++attempt) {
                CFDataRef copy = NULL;
                CGImageRef image = NULL;
                if (mode == COPY_STREAM)
                    copy = CGDataProviderCopyData(p);
                else if (mode == RAW_IMAGE)
                    image = CGImageCreate(1, 1, 8, 32, 4, space, kCGImageAlphaLast, p, NULL, false, 0);
                else
                    image = CGImageCreateWithPNGDataProvider(p, NULL, false, 0);
                REQUIRE(!s.offset && !(s.rewinds % 2) && !s.releases);
                if (!attempt && !fail_at) {
                    REQUIRE(!copy && !image && CFGetRetainCount(p) == 1 && CFGetRetainCount(space) == 1);
                    continue;
                }
                if (mode == COPY_STREAM) {
                    REQUIRE(copy && CFDataGetLength(copy) == CFDataGetLength(png));
                    REQUIRE(!memcmp(CFDataGetBytePtr(copy), s.bytes, s.size));
                    CFRelease(copy);
                } else {
                    size_t dimension = mode == RAW_IMAGE ? 1 : 2;
                    REQUIRE(image && CGImageGetWidth(image) == dimension && CGImageGetHeight(image) == dimension);
                    CGImageRelease(image);
                }
                break;
            }
            REQUIRE(CFGetRetainCount(p) == 1 && CFGetRetainCount(space) == 1);
            CGDataProviderRelease(p);
            REQUIRE(s.releases == 1);
            if (fail_at)
                break;
        }
        REQUIRE(n > 4 && n <= 32);
        fail_at = 0;
    }
    // A failed immutable copy must leave a one-way image source intact.
    CGDataProviderSequentialCallbacks one_way = callbacks;
    one_way.rewind = NULL;
    struct input_stream s = {.bytes = CFDataGetBytePtr(png), .size = CFDataGetLength(png)};
    CGDataProviderRef p = CGDataProviderCreateSequential(&s, &one_way);
    CGImageRef image = CGImageCreateWithPNGDataProvider(p, NULL, false, 0);
    REQUIRE(image && s.offset == s.size);
    CGImageRelease(image);
    fail_at = 1;
    REQUIRE(!CGDataProviderCopyData(p) && !fail_at && !s.releases);
    CFDataRef copy = CGDataProviderCopyData(p);
    CGDataProviderRelease(p);
    REQUIRE(copy && s.releases == 1 && CFDataGetLength(copy) == CFDataGetLength(png));
    REQUIRE(!memcmp(CFDataGetBytePtr(copy), s.bytes, s.size));
    CFRelease(copy);
    CGColorSpaceRelease(space);
    CFRelease(png);
    return 0;
}

static int test_png(void)
{
    CGDataProviderRef source = CGDataProviderCreateWithFilename("图像 #2.png");
    REQUIRE(source);
    // Fail the decoded buffer, then the CGImage. The source is reusable.
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!CGImageCreateWithPNGDataProvider(source, NULL, false, 0) && !fail_at);
        REQUIRE(CFGetRetainCount(source) == 1);
    }
    CGImageRef image = CGImageCreateWithPNGDataProvider(source, NULL, false, 0);
    CGDataProviderRelease(source);
    REQUIRE(image && CGImageGetWidth(image) == 2 && CGImageGetHeight(image) == 2);
    CGImageRelease(image);
    return 0;
}

static size_t put_bytes(void *info, const void *bytes, size_t count)
{
    (void)info;
    (void)bytes;
    return count;
}

static void released(void *info)
{
    ++*(int *)info;
}

static int test_consumer(void)
{
    int releases = 0;
    const CGDataConsumerCallbacks callbacks = {put_bytes, released};
    fail_at = 1;
    REQUIRE(!CGDataConsumerCreate(&releases, &callbacks) && !fail_at && !releases);
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    fail_at = 1;
    REQUIRE(!CGDataConsumerCreateWithCFData(data) && !fail_at && CFGetRetainCount(data) == 1);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    UInt8 bytes[32];
    memset(bytes, 42, sizeof(bytes));
    REQUIRE(consumer);
    fail_at = 1;
    REQUIRE(!cg_consumer_write(consumer, bytes, 32) && !fail_at && !CFDataGetLength(data));
    REQUIRE(cg_consumer_write(consumer, bytes, 32) == 32);
    const UInt8 *ptr = CFDataGetBytePtr(data);
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!cg_consumer_write(consumer, ptr, 32) && !fail_at);
        REQUIRE(CFGetRetainCount(consumer) == 1 && CFGetRetainCount(data) == 2);
        REQUIRE(CFDataGetLength(data) == 32 && CFDataGetBytePtr(data) == ptr);
        REQUIRE(!memcmp(ptr, bytes, 32));
    }
    REQUIRE(cg_consumer_write(consumer, ptr, 32) == 32 && CFDataGetLength(data) == 64);
    REQUIRE(!memcmp(CFDataGetBytePtr(data) + 32, bytes, 32));
    CGDataConsumerRelease(consumer);
    REQUIRE(CFGetRetainCount(data) == 1);
    CFRelease(data);
    return 0;
}

static int test_color(void)
{
    for (int i = 1; i <= 2; ++i) {
        fail_at = i;
        REQUIRE(!CGColorCreateGenericRGB(1, 0, 0, 1) && !fail_at);
        fail_at = i;
        REQUIRE(!CGColorCreateGenericGray(0, 1) && !fail_at);
    }
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGColorRef color = CGColorCreate(space, (CGFloat[]){1, 0, 0, 1});
    REQUIRE(color && CFGetRetainCount(space) == 2);
    const CGFloat stops[] = {1,0,0,1, 0,0,1,1};
    fail_at = 1;
    REQUIRE(!CGGradientCreateWithColorComponents(space, stops, NULL, 2) && !fail_at);
    REQUIRE(CFGetRetainCount(space) == 2);
    fail_at = 1;
    REQUIRE(!CGColorCreateCopyWithAlpha(color, 0) && !fail_at);
    REQUIRE(CGColorGetAlpha(color) == 1 && CFGetRetainCount(space) == 2);
    CGContextRef c = CGBitmapContextCreate(NULL, 1, 1, 8, 4, space, kCGImageAlphaPremultipliedLast);
    REQUIRE(c);
    CGContextSetFillColorWithColor(c, color);
    CGContextSetStrokeColorSpace(c, space);
    for (int i = 0; i < 8; ++i)
        CGContextSaveGState(c);
    fail_at = 1;
    CGContextSaveGState(c);
    REQUIRE(!fail_at && !CGBitmapContextCreateImage(c));
    CGContextRelease(c);
    REQUIRE(CFGetRetainCount(color) == 1 && CFGetRetainCount(space) == 2);
    CGColorRelease(color);
    REQUIRE(CFGetRetainCount(space) == 1);
    CGColorSpaceRelease(space);
    return 0;
}

static int test_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    REQUIRE(data);
    CFDataAppendBytes(data, (const UInt8 *)"pre", 3);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
    REQUIRE(consumer);
    // Walk every allocation in our code through the final destination append.
    // The first run without an injected failure has to produce a complete PDF.
    int n;
    for (n = 1; n <= 64; ++n) {
        fail_at = n;
        CGContextRef context = CGPDFContextCreate(consumer, NULL, NULL);
        if (context) {
            for (int i = 0; i < 2; ++i) {
                CGContextBeginPage(context, NULL);
                CGContextSetLineDash(context, 0, (CGFloat[]){1, 2}, 2);
                CGContextClipToRect(context, CGRectMake(1, 1, 500, 500));
                // Force both the initial stack allocation and later growth.
                for (int j = 0; j < 17; ++j) {
                    CGContextSaveGState(context);
                    CGContextTranslateCTM(context, 1, 2);
                }
                CGContextSetLineDash(context, 1, (CGFloat[]){4}, 1);
                CGContextAddRect(context, CGRectMake(0, 0, 150, 80));
                CGContextClip(context);
                // Also fail each workspace allocation for combined clips.
                CGContextClipToRects(context, (CGRect[]){{{1,1},{40,70}}, {{60,1},{80,70}}}, 2);
                CGContextStrokeRect(context, CGRectMake(20, 20, 120, 60));
                CGContextFillRect(context, CGRectMake(i, i, 40, 50));
                for (int j = 0; j < 17; ++j)
                    CGContextRestoreGState(context);
                CGContextEndPage(context);
            }
            CGPDFContextClose(context);
            CGContextRelease(context);
        }
        REQUIRE(CFGetRetainCount(consumer) == 1 && CFGetRetainCount(data) == 2);
        REQUIRE(!memcmp(CFDataGetBytePtr(data), "pre", 3));
        if (fail_at)
            break;
        REQUIRE(CFDataGetLength(data) == 3);
    }
    fail_at = 0;
    REQUIRE(n > 4 && n <= 64 && CFDataGetLength(data) > 14);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    REQUIRE(!memcmp(bytes + 3, "%PDF-", 5));
    REQUIRE(!memcmp(bytes + CFDataGetLength(data) - 6, "%%EOF\n", 6));
    CGDataConsumerRelease(consumer);
    CFRelease(data);
    return 0;
}

static void count_release(void *info, void *pixels)
{
    if (pixels)
        ++*(int *)info;
}

static int test_crop(void)
{
    const UInt8 bytes[] = {1,2,3,4, 5,6,7,8, 99, 9,10,11,12, 13,14,15,16};
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef p = CGDataProviderCreateWithData(NULL, bytes, sizeof(bytes), NULL);
    CGImageRef image = CGImageCreate(2, 2, 8, 32, 9, space, kCGImageAlphaLast, p, NULL, false, 0);
    REQUIRE(image);
    for (int height = 1; height <= 2; ++height) {
        CGRect rect = CGRectMake(1, 0, 1, height);
        // Only the multi-row crop needs a packing buffer. Both paths
        // allocate a provider and an image and must unwind every retain.
        for (int n = 1; n <= height + 1; ++n) {
            fail_at = n;
            REQUIRE(!CGImageCreateWithImageInRect(image, rect) && !fail_at);
            REQUIRE(CFGetRetainCount(image) == 1 && CFGetRetainCount(p) == 2);
            REQUIRE(CFGetRetainCount(space) == 2);
        }
        CGImageRef crop = CGImageCreateWithImageInRect(image, rect);
        REQUIRE(crop && CFGetRetainCount(image) == 2);
        CGImageRelease(crop);
        REQUIRE(CFGetRetainCount(image) == 1);
    }
    CGImageRelease(image);
    CGDataProviderRelease(p);
    CGColorSpaceRelease(space);
    return 0;
}

static void count_elements(void *info, const CGPathElement *element)
{
    if (element)
        ++*(int *)info;
}

static int test_path(void)
{
    CGRect box = CGRectMake(0, 0, 20, 10);
    CGMutablePathRef path = CGPathCreateMutable();
    REQUIRE(path);
    CGPathAddRect(path, NULL, box);
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!CGPathCreateWithRect(box, NULL) && !fail_at);
        fail_at = n;
        REQUIRE(!CGPathCreateWithEllipseInRect(box, NULL) && !fail_at);
        fail_at = n;
        REQUIRE(!CGPathCreateWithRoundedRect(box, 1, 1, NULL) && !fail_at);
        fail_at = n;
        REQUIRE(!CGPathCreateCopy(path) && !fail_at && CFGetRetainCount(path) == 1);
    }
    int visits = 0;
    fail_at = 1;
    CGPathApply(path, &visits, count_elements);
    REQUIRE(!fail_at && !visits && CFGetRetainCount(path) == 1);
    fail_at = 1;
    CGPathAddPath(path, NULL, path);
    REQUIRE(!fail_at && CGPathIsRect(path, NULL));
    fail_at = 1;
    CGPathAddEllipseInRect(path, NULL, box);
    REQUIRE(!fail_at && CGPathIsRect(path, NULL));
    fail_at = 1;
    CGPathAddArc(path, NULL, 10, 5, 4, 0, 6, false);
    REQUIRE(!fail_at && CGPathIsRect(path, NULL));
    CGPathApply(path, &visits, count_elements);
    REQUIRE(visits == 5);
    fail_surface = true;
    REQUIRE(!CGPathContainsPoint(path, NULL, CGPointMake(1,1), false));
    fail_surface = false;
    REQUIRE(CGPathContainsPoint(path, NULL, CGPointMake(1,1), false));
    CGPathAddEllipseInRect(path, NULL, box);
    REQUIRE(CGPathGetNumberOfElements(path) == 11);
    for (int dash = 0; dash <= 1; ++dash) {
        int n;
        for (n = 1; n <= 32; ++n) {
            fail_at = n;
            CGPathRef copy = dash ?
                CGPathCreateCopyByDashingPath(path, NULL, 1, (CGFloat[]){2,3}, 2) :
                CGPathCreateCopyByStrokingPath(path, NULL, 2, kCGLineCapRound, kCGLineJoinRound, 10);
            REQUIRE(CFGetRetainCount(path) == 1 && CGPathGetNumberOfElements(path) == 11);
            if (!fail_at) {
                REQUIRE(!copy);
            } else {
                REQUIRE(copy && !CGPathIsEmpty(copy));
                CGPathRelease(copy);
                break;
            }
        }
        REQUIRE(n > 4 && n <= 32);
        fail_at = 0;
    }
    CGPathRelease(path);
    return 0;
}

static int test_clip(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    REQUIRE(space && sink);
    CGRect box = CGRectMake(0, 0, 2, 1);
    for (int mode = 0; mode < 5; ++mode) {
        UInt8 pixels[8] = {0};
        CGContextRef c = CGBitmapContextCreate(pixels, 2, 1, 8, 8, space, kCGImageAlphaPremultipliedLast);
        REQUIRE(c);
        CGContextSaveGState(c);
        if (mode < 2) {
            // The transformed corners and the first clip-stack allocation.
            fail_at = mode+1;
            CGContextClipToRect(c, box);
            REQUIRE(!fail_at);
        } else if (mode == 4) {
            CGPathRef ellipse = CGPathCreateWithEllipseInRect(box, NULL);
            REQUIRE(ellipse);
            CGContextAddPath(c, ellipse);
            CGPathRelease(ellipse);
            fail_flat = true;
            CGContextClip(c);
            fail_flat = false;
        } else {
            CGContextAddRect(c, box);
            fail_path = mode == 2;
            fail_at = mode == 3;
            CGContextEOClip(c);
            fail_path = false;
            REQUIRE(!fail_at);
        }
        CGContextRestoreGState(c);
        CGContextFillRect(c, box);
        REQUIRE(!CGBitmapContextCreateImage(c) && !memcmp(pixels, (UInt8[8]){0}, 8));
        CGContextRelease(c);
    }
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    REQUIRE(c);
    CGContextBeginPage(c, NULL);
    CGContextFillRect(c, box);
    CGContextAddRect(c, box);
    CGContextClip(c);
    for (int i = 1; i <= 2; ++i) {
        // A query can be retried without changing the clip or pending path.
        CGContextMoveToPoint(c, 0, 0);
        fail_at = i;
        REQUIRE(CGRectIsNull(CGContextGetClipBoundingBox(c)) && !fail_at);
        REQUIRE(!CGContextIsPathEmpty(c) && CGContextGetClipBoundingBox(c).size.width == 2);
    }
    fail_path = true;
    CGContextClip(c);
    fail_path = false;
    CGContextRelease(c);
    REQUIRE(!CFDataGetLength(data));
    CGDataConsumerRelease(sink);
    CFRelease(data);
    CGColorSpaceRelease(space);
    return 0;
}

static int test_bitmap(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    const CGBitmapInfo rgba = kCGImageAlphaPremultipliedLast;
    UInt8 bytes[9] = {0};
    int releases = 0;
    REQUIRE(space);
    fail_at = 1;
    REQUIRE(!CGBitmapContextCreateWithData(bytes, 2, 1, 8, 9, space, rgba, count_release, &releases));
    REQUIRE(!fail_at && releases == 1 && CFGetRetainCount(space) == 1);
    fail_surface = true;
    REQUIRE(!CGBitmapContextCreateWithData(bytes, 2, 1, 8, 9, space, rgba, count_release, &releases));
    REQUIRE(releases == 2 && CFGetRetainCount(space) == 1);
    fail_surface = false;
    releases = 0;
    for (int n = 1; n <= 2; ++n) {
        fail_at = n;
        REQUIRE(!CGBitmapContextCreateWithData(NULL, 2, 1, 8, 0, space, rgba, count_release, &releases));
        REQUIRE(!fail_at && !releases && CFGetRetainCount(space) == 1);
    }
    CGContextRef dashed = CGBitmapContextCreate(bytes, 2, 1, 8, 9, space, rgba);
    REQUIRE(dashed);
    CGContextSetLineDash(dashed, 0, (CGFloat[]){1, 1}, 2);
    CGContextSaveGState(dashed);
    fail_at = 1;
    CGContextSetLineDash(dashed, 0, (CGFloat[]){2}, 1);
    REQUIRE(!fail_at);
    CGContextRestoreGState(dashed);
    CGContextStrokeRect(dashed, CGRectMake(0, 0, 2, 1));
    REQUIRE(!CGBitmapContextCreateImage(dashed) && !memcmp(bytes, (UInt8[9]){0}, 9));
    CGContextRelease(dashed);
    REQUIRE(CFGetRetainCount(space) == 1);
    CGContextRef c = CGBitmapContextCreateWithData(bytes, 2, 1, 8, 9, space, rgba, count_release, &releases);
    REQUIRE(c);
    CGContextFillRect(c, CGRectMake(0, 0, 2, 1));
    for (int n = 1; n <= 3; ++n) {
        // Snapshot bytes, provider, image. Failure must be retryable.
        fail_at = n;
        REQUIRE(!CGBitmapContextCreateImage(c) && !fail_at && !releases);
        REQUIRE(CFGetRetainCount(space) == 2 && CGBitmapContextGetData(c) == bytes);
        REQUIRE(!memcmp(bytes, (UInt8[]){0,0,0,255,0,0,0,255,0}, sizeof(bytes)));
    }
    CGImageRef image = CGBitmapContextCreateImage(c);
    REQUIRE(image);
    fail_at = 1;
    CGContextSaveGState(c);
    REQUIRE(!fail_at);
    CGContextClearRect(c, CGRectMake(0, 0, 2, 1));
    REQUIRE(!CGBitmapContextCreateImage(c) && bytes[3] == 255 && bytes[7] == 255);
    CGContextRelease(c);
    REQUIRE(releases == 1 && CFGetRetainCount(space) == 2);
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGContextRef pdf = CGPDFContextCreate(sink, NULL, NULL);
    CGContextRef dest = CGBitmapContextCreate(NULL, 2, 1, 8, 0, space, rgba);
    REQUIRE(pdf && dest);
    CGContextBeginPage(pdf, NULL);
    CGContextFillRect(pdf, CGRectMake(0, 0, 10, 10));
    fail_surface = true;
    CGContextDrawImage(pdf, CGRectMake(0, 0, 2, 1), image);
    CGContextDrawImage(dest, CGRectMake(0, 0, 2, 1), image);
    fail_surface = false;
    CGContextRelease(pdf);
    REQUIRE(!CFDataGetLength(data) && !CGBitmapContextCreateImage(dest));
    CGContextRelease(dest);

    // Preserve a pending path around a page flip or an image clip. If that
    // copy fails, suppress all output and release the temporary image.
    pdf = CGPDFContextCreate(sink, NULL, NULL);
    dest = CGBitmapContextCreate(NULL, 2, 1, 8, 0, space, rgba);
    REQUIRE(pdf && dest);
    CGContextMoveToPoint(pdf, 0, 0);
    CGContextMoveToPoint(dest, 0, 0);
    fail_path = true;
    CGContextBeginPage(pdf, NULL);
    CGContextDrawImage(dest, CGRectMake(0, 0, 2, 1), image);
    fail_path = false;
    CGContextRelease(pdf);
    REQUIRE(!CFDataGetLength(data) && !CGBitmapContextCreateImage(dest));
    CGContextRelease(dest);
    CGDataConsumerRelease(sink);
    CFRelease(data);
    CGImageRelease(image);
    REQUIRE(releases == 1 && CFGetRetainCount(space) == 1);
    CGColorSpaceRelease(space);
    return 0;
}

int main(void)
{
    if (test_string() || test_pascal() || test_numbers() || test_find() || test_fields() || test_compare() ||
        test_array() || test_dictionary() || test_numeric_objects() || test_uuid() || test_date() || test_time_zone() ||
        test_file_provider() || test_file_url() || test_url_edits() || test_sequential() ||
        test_png() || test_consumer() || test_color() || test_pdf() ||
        test_bitmap() || test_crop() || test_path() || test_clip())
        return 1;
    const UInt8 input[] = {1, 0, 3, 4};
    CFDataRef source = CFDataCreate(NULL, input, 4);
    CFMutableDataRef data = CFDataCreateMutableCopy(NULL, 0, source);
    CFRelease(source);
    REQUIRE(data);
    UInt8 *bytes = CFDataGetMutableBytePtr(data);
    REQUIRE(bytes);
    for (int n = 1; n <= 2; ++n) {
        // Object then storage, and snapshot then provider.
        fail_at = n;
        REQUIRE(!CFDataCreateMutableCopy(NULL, 16, data) && !fail_at);
        fail_at = n;
        REQUIRE(!CGDataProviderCreateWithCFData(data) && !fail_at);
        // Self-replacement needs both a temporary copy and a larger buffer.
        fail_at = n;
        CFDataReplaceBytes(data, CFRangeMake(1, 1), bytes, 4);
        REQUIRE(!fail_at && CFGetRetainCount(data) == 1 && CFDataGetLength(data) == 4);
        REQUIRE(CFDataGetBytePtr(data) == bytes && !memcmp(bytes, input, 4));
    }
    fail_at = 1;
    CFDataIncreaseLength(data, 4096);
    REQUIRE(!fail_at && CFDataGetLength(data) == 4);
    REQUIRE(CFDataGetBytePtr(data) == bytes && !memcmp(bytes, input, 4));
    CFDataReplaceBytes(data, CFRangeMake(1, 1), bytes, 4);
    REQUIRE(CFDataGetLength(data) == 7);
    REQUIRE(!memcmp(CFDataGetBytePtr(data), (UInt8[]){1, 1, 0, 3, 4, 3, 4}, 7));
    CFRelease(data);
    printf("PASS cfdata_alloc\n");
    return 0;
}
