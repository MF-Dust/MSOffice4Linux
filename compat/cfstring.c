// Immutable strings indexed by UTF-16 code unit. Keep a stable UTF-8 view
// where possible so file URLs never have to transcode a borrowed pointer.
#define _GNU_SOURCE
#include "cf_internal.h"
#include <limits.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>

// Each UTF-16 unit needs at most three UTF-8 bytes, plus one NUL per string.
static const size_t max_units = (PTRDIFF_MAX - sizeof(struct __CFString) - 1) / (sizeof(UniChar) + 3);

CFTypeID CFStringGetTypeID(void)
{
    return CF_STRING;
}

CFStringEncoding CFStringGetSystemEncoding(void)
{
    // Match the m2 guest's legacy text encoding, independent of the Linux locale.
    return kCFStringEncodingMacRoman;
}

// Bytes 0x80 through 0xff, in order. The lower half is ASCII.
static const UniChar mac_roman[] =
    u"ÄÅÇÉÑÖÜáàâäãåçéè"
    u"êëíìîïñóòôöõúùûü"
    u"†°¢£§•¶ß®©™´¨≠ÆØ"
    u"∞±≤≥¥µ∂∑∏π∫ªºΩæø"
    u"¿¡¬√ƒ≈∆«»…\u00a0ÀÃÕŒœ"
    u"–—“”‘’÷◊ÿŸ⁄€‹›ﬁﬂ"
    u"‡·‚„‰ÂÊÁËÈÍÎÏÌÓÔ"
    u"\uf8ffÒÚÛÙıˆ˜¯˘˙˚¸˝˛ˇ";

_Static_assert(sizeof(mac_roman) / sizeof(*mac_roman) == 128 + 1, "MacRoman high bytes");

static int mac_roman_byte(UniChar c)
{
    if (c < 0x80)
        return c;
    if (c == 0x2126) // OHM SIGN also encodes as Greek capital omega.
        c = 0x03a9;
    for (int i = 0; i < 128; ++i)
        if (mac_roman[i] == c)
            return i + 0x80;
    return -1;
}

// Each list alternates base and precomposed character. An empty list
// marks an accent which groups with its base but has no MacRoman form.
static const UniChar *mac_roman_pairs(UniChar mark)
{
    switch (mark) {
    case 0x0300: return u"AÀEÈIÌOÒUÙaàeèiìoòuù";
    case 0x0301: return u"AÁEÉIÍOÓUÚaáeéiíoóuú";
    case 0x0302: return u"AÂEÊIÎOÔUÛaâeêiîoôuû";
    case 0x0303: return u"AÃNÑOÕaãnñoõ";
    case 0x0308: return u"AÄEËIÏOÖUÜYŸaäeëiïoöuüyÿ";
    case 0x030a: return u"AÅaå";
    case 0x0327: return u"CÇcç";
    case 0x0304: case 0x0306: case 0x0307: case 0x030b: case 0x030c:
    case 0x030f: case 0x0311: case 0x031b: case 0x0328:
        return u"";
    default: return NULL;
    }
}

static int mac_roman_pair(UniChar base, const UniChar *pairs)
{
    for (; *pairs; pairs += 2)
        if (pairs[0] == base)
            return mac_roman_byte(pairs[1]);
    return -1;
}

// With no output buffer, validate the bytes and measure their UTF-16 length.
static CFIndex decode_utf8(const UInt8 *bytes, size_t size, UniChar *out, CFIndex capacity)
{
    CFIndex units = 0;
    for (size_t i = 0; i < size; ) {
        unsigned c = bytes[i++];
        if (c >= 0x80) {
            if (c < 0xc2 || c > 0xf4)
                return -1;
            unsigned count = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            if (count > size - i)
                return -1;
            c &= 0x3f >> count;
            for (unsigned j = 0; j < count; ++j) {
                UInt8 next = bytes[i++];
                if ((next & 0xc0) != 0x80)
                    return -1;
                c = (c << 6) | (next & 0x3f);
            }
            if ((count == 2 && c < 0x800) || (count == 3 && c < 0x10000) ||
                (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff)
                return -1;
        }
        if (out && capacity - units < (c >= 0x10000 ? 2 : 1))
            return -1;
        if (c >= 0x10000) {
            c -= 0x10000;
            if (out)
                out[units] = 0xd800 + (c >> 10);
            ++units;
            c = 0xdc00 + (c & 0x3ff);
        }
        if (out)
            out[units] = c;
        ++units;
    }
    return units;
}

// Commit a scalar only after both its input units and output bytes fit.
static CFIndex encode_utf8(const UniChar *chars, CFIndex length, UInt8 *out, CFIndex capacity,
                           CFIndex *used)
{
    CFIndex i = 0, size = 0;
    while (i < length) {
        unsigned c = chars[i];
        if (c >= 0xd800 && c <= 0xdfff) {
            if (c >= 0xdc00 || i + 1 == length || chars[i + 1] < 0xdc00 || chars[i + 1] > 0xdfff)
                break;
            c = 0x10000 + ((c - 0xd800) << 10) + (chars[i + 1] - 0xdc00);
        }
        unsigned n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (capacity - size < n)
            break;
        if (out) {
            for (unsigned j = n - 1; j; --j) {
                out[size + j] = 0x80 | (c & 0x3f);
                c >>= 6;
            }
            out[size] = c | (n == 1 ? 0 : n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0);
        }
        size += n;
        i += n == 4 ? 2 : 1;
    }
    *used = size;
    return i;
}

// A partial conversion is useful to CFStringGetBytes, but never to a caller
// borrowing the UTF-8 representation of an entire string or file name.
static CFIndex complete_utf8(const UniChar *chars, CFIndex length, UInt8 *out, CFIndex capacity)
{
    CFIndex used;
    return encode_utf8(chars, length, out, capacity, &used) == length ? used : -1;
}

// Both representations live in the same allocation. A negative capacity
// means the input is already known to contain an unpaired surrogate.
static struct __CFString *allocate_string(CFAllocatorRef allocator, CFIndex length, CFIndex capacity)
{
    size_t storage = length * sizeof(UniChar) + (capacity >= 0 ? (size_t)capacity + 1 : 0);
    return CFAllocatorAllocate(allocator, sizeof(struct __CFString) + storage, 0);
}

static CFStringRef publish_string(struct __CFString *s, CFIndex length, CFIndex size)
{
    UniChar *units = (UniChar *)(s + 1);
    UInt8 *encoded = (UInt8 *)(units + length);
    if (size >= 0)
        encoded[size] = 0;
    s->length = length;
    s->characters = units;
    s->byte_count = size;
    s->bytes = size >= 0 ? (const char *)encoded : NULL;
    s->has_nul = size > 0 && memchr(encoded, 0, size);
    cf_publish(&s->object, CF_STRING, NULL);
    return s;
}

static CFStringRef create_utf8(CFAllocatorRef allocator, const UInt8 *bytes, size_t size, bool counted_text)
{
    // Each byte produces at most one UTF-16 unit.
    if ((!bytes && size) || size > (PTRDIFF_MAX - sizeof(struct __CFString) - 1) / (1 + sizeof(UniChar)) ||
        size > UINTPTR_MAX - (uintptr_t)bytes)
        return NULL;
    // The byte constructor recognizes a UTF-8 signature even without the
    // external flag. File names instead treat those bytes literally.
    if (counted_text && size >= 3 && !memcmp(bytes, "\xef\xbb\xbf", 3)) {
        bytes += 3;
        size -= 3;
    }
    CFIndex length = decode_utf8(bytes, size, NULL, 0);
    if (length < 0)
        return NULL;
    struct __CFString *s = allocate_string(allocator, length, size);
    if (!s)
        return NULL;
    UniChar *units = (UniChar *)(s + 1);
    UInt8 *encoded = (UInt8 *)(units + length);
    if (size)
        memcpy(encoded, bytes, size);
    if ((!counted_text && memchr(encoded, 0, size)) || decode_utf8(encoded, size, units, length) != length) {
        free(s);
        return NULL;
    }
    return publish_string(s, length, size);
}

CFStringRef cf_string_create_utf8(CFAllocatorRef allocator, const UInt8 *bytes, size_t size)
{
    return bytes ? create_utf8(allocator, bytes, size, false) : NULL;
}

static CFStringRef copy_units(CFAllocatorRef allocator, const UniChar *chars, CFIndex length, CFIndex size)
{
    struct __CFString *s = allocate_string(allocator, length, size);
    if (!s)
        return NULL;
    UniChar *units = (UniChar *)(s + 1);
    if (length)
        memcpy(units, chars, length * sizeof(*units));
    if (size >= 0 && complete_utf8(units, length, (UInt8 *)(units + length), size) != size) {
        free(s);
        return NULL;
    }
    return publish_string(s, length, size);
}

CFStringRef CFStringCreateWithCharacters(CFAllocatorRef allocator, const UniChar *chars, CFIndex length)
{
    if (length < 0 || (!chars && length) || (size_t)length > max_units ||
        (size_t)length > (UINTPTR_MAX - (uintptr_t)chars) / sizeof(*chars))
        return NULL;
    return copy_units(allocator, chars, length, complete_utf8(chars, length, NULL, LONG_MAX));
}

static bool valid_range(CFStringRef s, CFRange range)
{
    return cf_lookup(s, CF_STRING, false) && range.location >= 0 && range.location <= s->length &&
           range.length >= 0 && range.length <= s->length - range.location;
}

CFStringRef CFStringCreateWithSubstring(CFAllocatorRef allocator, CFStringRef s, CFRange range)
{
    if (!valid_range(s, range))
        return NULL;
    return CFStringCreateWithCharacters(allocator, s->characters + range.location, range.length);
}

CFStringRef CFStringCreateCopy(CFAllocatorRef allocator, CFStringRef s)
{
    if (!cf_lookup(s, CF_STRING, false))
        return NULL;
    return copy_units(allocator, s->characters, s->length, s->byte_count);
}

CFStringRef cf_string_join(CFAllocatorRef allocator, const void *const *values, CFIndex count,
                           CFStringRef separator)
{
    if (!cf_allocator_uses_malloc(allocator) || !cf_lookup(separator, CF_STRING, false))
        return NULL;
    if (!count)
        return CFStringCreateWithCharacters(allocator, NULL, 0);
    if (count == 1)
        return cf_lookup(values[0], CF_STRING, true);

    // Check every length before copying any characters. Repeated references
    // can make the result much larger than the combined input allocations.
    if ((size_t)separator->length > max_units / (count - 1))
        return NULL;
    CFIndex length = separator->length * (count - 1);
    for (CFIndex i = 0; i < count; ++i) {
        CFStringRef item = cf_lookup(values[i], CF_STRING, false);
        if (!item || (size_t)item->length > max_units - length)
            return NULL;
        length += item->length;
    }
    struct __CFString *s = allocate_string(allocator, length, 3 * length);
    if (!s)
        return NULL;
    UniChar *units = (UniChar *)(s + 1), *out = units;
    for (CFIndex i = 0; i < count; ++i) {
        if (i) {
            memcpy(out, separator->characters, separator->length * sizeof(*out));
            out += separator->length;
        }
        CFStringRef item = values[i];
        memcpy(out, item->characters, item->length * sizeof(*out));
        out += item->length;
    }
    // Surrogates in different elements can form a pair across a join.
    CFIndex size = complete_utf8(units, length, (UInt8 *)out, 3 * length);
    return publish_string(s, length, size);
}

static unsigned max_bytes_per_unit(CFStringEncoding encoding)
{
    switch (encoding) {
    case kCFStringEncodingMacRoman:
    case kCFStringEncodingASCII:
    case kCFStringEncodingISOLatin1:
        return 1;
    case kCFStringEncodingUTF16:
    case kCFStringEncodingUTF16LE:
    case kCFStringEncodingUTF16BE:
        return 2;
    case kCFStringEncodingUTF8:
        return 3; // A four-byte scalar occupies two input units.
    default:
        return 0;
    }
}

CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding encoding)
{
    unsigned width = max_bytes_per_unit(encoding);
    return !width || length < 0 || length > LONG_MAX / width ? kCFNotFound : length * width;
}

CFStringRef CFStringCreateWithBytes(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex size,
                                    CFStringEncoding encoding, Boolean external)
{
    if (size < 0 || (!bytes && size) || (size_t)size > UINTPTR_MAX - (uintptr_t)bytes)
        return NULL;
    if (encoding == kCFStringEncodingUTF8)
        return create_utf8(allocator, bytes, size, true);

    // The remaining encodings are fixed-width, including individual UTF-16
    // surrogates. Check the full size before reading even the first byte.
    unsigned width = max_bytes_per_unit(encoding);
    if (!width || size % width || (size_t)(size / width) > max_units)
        return NULL;
    CFIndex length = size / width;
    bool big = encoding == kCFStringEncodingUTF16BE;
    // Native x86_64 UTF-16 is little-endian. External UTF-16 defaults
    // to big-endian without a signature. Explicit LE/BE keep U+FEFF.
    if (encoding == kCFStringEncodingUTF16 && external && length) {
        unsigned first = (bytes[0] << 8) | bytes[1];
        big = first != 0xfffe;
        if (first == 0xfffe || first == 0xfeff) {
            bytes += 2;
            --length;
        }
    }
    // MacRoman includes three-byte UTF-8 scalars such as the euro sign.
    CFIndex capacity = length * (width == 1 && encoding != kCFStringEncodingMacRoman ? 2 : 3);
    struct __CFString *s = allocate_string(allocator, length, capacity);
    if (!s)
        return NULL;
    UniChar *units = (UniChar *)(s + 1);
    for (CFIndex i = 0; i < length; ++i) {
        // Counted ASCII input maps high bytes to U+0080..U+00FF. ASCII
        // output and the existing C-string and URL APIs remain 7-bit.
        if (width == 1) {
            UInt8 b = bytes[i];
            units[i] = encoding == kCFStringEncodingMacRoman && b >= 0x80 ? mac_roman[b - 0x80] : b;
        } else if (big)
            units[i] = (bytes[2 * i] << 8) | bytes[2 * i + 1];
        else
            units[i] = bytes[2 * i] | (bytes[2 * i + 1] << 8);
    }
    CFIndex used = complete_utf8(units, length, (UInt8 *)(units + length), capacity);
    return publish_string(s, length, used);
}

CFStringRef CFStringCreateFromExternalRepresentation(CFAllocatorRef allocator, CFDataRef data,
                                                     CFStringEncoding encoding)
{
    // An empty mutable data object can have a NULL byte pointer.
    if (!cf_lookup(data, CF_DATA, false))
        return NULL;
    return CFStringCreateWithBytes(allocator, CFDataGetBytePtr(data), CFDataGetLength(data), encoding, true);
}

CFStringRef CFStringCreateWithPascalString(CFAllocatorRef allocator, ConstStr255Param text,
                                           CFStringEncoding encoding)
{
    if (!text || (uintptr_t)text == UINTPTR_MAX)
        return NULL;
    return CFStringCreateWithBytes(allocator, text + 1, text[0], encoding, false);
}

CFStringRef CFStringCreateWithCString(CFAllocatorRef allocator, const char *text, CFStringEncoding encoding)
{
    if (!text)
        return NULL;
    if (encoding == kCFStringEncodingMacRoman)
        return CFStringCreateWithBytes(allocator, (const UInt8 *)text, strlen(text), encoding, false);
    if (encoding != kCFStringEncodingUTF8 && encoding != kCFStringEncodingASCII)
        return NULL;
    CFStringRef s = cf_string_create_utf8(allocator, (const UInt8 *)text, strlen(text));
    if (s && encoding == kCFStringEncodingASCII && s->length != s->byte_count) {
        CFRelease(s);
        return NULL;
    }
    return s;
}

CFStringRef CFStringCreateWithFileSystemRepresentation(CFAllocatorRef allocator, const char *path)
{
    return CFStringCreateWithCString(allocator, path, kCFStringEncodingUTF8);
}

CFIndex CFStringGetLength(CFStringRef s)
{
    return cf_lookup(s, CF_STRING, false) ? s->length : 0;
}

UniChar CFStringGetCharacterAtIndex(CFStringRef s, CFIndex index)
{
    return index >= 0 && index < CFStringGetLength(s) ? s->characters[index] : 0;
}

void CFStringGetCharacters(CFStringRef s, CFRange range, UniChar *buffer)
{
    if (buffer && valid_range(s, range) && range.length &&
        (size_t)range.length <= (UINTPTR_MAX - (uintptr_t)buffer) / sizeof(*buffer))
        memcpy(buffer, s->characters + range.location, range.length * sizeof(*buffer));
}

const UniChar *CFStringGetCharactersPtr(CFStringRef s)
{
    return cf_lookup(s, CF_STRING, false) ? s->characters : NULL;
}

// The CF numeric scanners skip control characters including NUL at the
// start. Work on counted UTF-16 even when the string has no UTF-8 view.
static CFIndex skip_number_space(CFStringRef s, CFIndex i)
{
    while (i < s->length) {
        UniChar c = s->characters[i];
        if (!(c <= 0x20 || (c >= 0x7f && c <= 0xa0) ||
              (c >= 0x2000 && c <= 0x200b) || c == 0x3000))
            break;
        ++i;
    }
    return i;
}

SInt32 CFStringGetIntValue(CFStringRef s)
{
    const UniChar *chars = CFStringGetCharactersPtr(s);
    if (!chars)
        return 0;
    CFIndex i = skip_number_space(s, 0);
    bool negative = i < s->length && chars[i] == '-';
    if (negative || (i < s->length && chars[i] == '+'))
        i = skip_number_space(s, i + 1);

    SInt32 value = 0;
    while (i < s->length && chars[i] >= '0' && chars[i] <= '9') {
        int digit = chars[i++] - '0';
        // This also handles the exact magnitude of INT32_MIN without
        // ever storing it in a positive signed integer.
        if (value > (INT32_MAX - digit) / 10)
            return negative ? INT32_MIN : INT32_MAX;
        value = value * 10 + digit;
    }
    return negative ? -value : value;
}

double CFStringGetDoubleValue(CFStringRef s)
{
    const UniChar *chars = CFStringGetCharactersPtr(s);
    if (!chars)
        return 0;
    CFIndex start = skip_number_space(s, 0), end = start;
    // Restrict strtod_l to decimal syntax. In particular, it must not
    // recognize hexadecimal numbers, infinities or NaNs. Let it handle
    // incomplete exponents and round the whole prefix in one conversion.
    while (end < s->length) {
        UniChar c = chars[end];
        if (!(c >= '0' && c <= '9') && c != '+' && c != '-' && c != '.' && c != 'e' && c != 'E')
            break;
        ++end;
    }
    size_t length = end - start;
    if (!length)
        return 0;
    char small[128], *text = length < sizeof(small) ? small : malloc(length + 1);
    if (!text)
        return 0;
    for (size_t i = 0; i < length; ++i)
        text[i] = (char)chars[start + i];
    text[length] = 0;

    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    double value = 0;
    if (locale) {
        value = strtod_l(text, NULL, locale);
        freelocale(locale);
    }
    if (text != small)
        free(text);
    return value;
}

CFIndex CFStringGetBytes(CFStringRef s, CFRange range, CFStringEncoding encoding, UInt8 loss,
                         Boolean external, UInt8 *buffer, CFIndex capacity, CFIndex *used)
{
    CFIndex size = 0, count = 0;
    if (used && sizeof(*used) > UINTPTR_MAX - (uintptr_t)used)
        return 0;
    if (used)
        *used = 0;
    if (!valid_range(s, range))
        return 0;
    if (!buffer)
        capacity = LONG_MAX;
    else if (capacity < 0 || (size_t)capacity > UINTPTR_MAX - (uintptr_t)buffer)
        return 0;

    const UniChar *chars = s->characters + range.location;
    switch (encoding) {
    case kCFStringEncodingUTF8:
        count = encode_utf8(chars, range.length, buffer, capacity, &size);
        break;
    case kCFStringEncodingMacRoman:
        while (count < range.length && size < capacity) {
            // Commit the base and any composing mark as a single byte.
            const UniChar *pairs = count + 1 < range.length ? mac_roman_pairs(chars[count + 1]) : NULL;
            int byte = pairs ? mac_roman_pair(chars[count], pairs) : mac_roman_byte(chars[count]);
            if (byte < 0 && !loss)
                break;
            if (buffer)
                buffer[size] = byte < 0 ? loss : byte;
            ++size;
            count += pairs ? 2 : 1;
        }
        break;
    case kCFStringEncodingASCII:
    case kCFStringEncodingISOLatin1: {
        unsigned limit = encoding == kCFStringEncodingASCII ? 0x7f : 0xff;
        while (count < range.length && count < capacity) {
            unsigned c = chars[count];
            if (c > limit && !loss)
                break;
            if (buffer)
                buffer[count] = c > limit ? loss : c;
            ++count;
        }
        size = count;
        break;
    }
    case kCFStringEncodingUTF16:
    case kCFStringEncodingUTF16LE:
    case kCFStringEncodingUTF16BE:
        if (encoding == kCFStringEncodingUTF16 && external) {
            if (capacity < 2)
                return 0;
            if (buffer) {
                buffer[0] = 0xff;
                buffer[1] = 0xfe;
            }
            size = 2;
        }
        count = (capacity - size) / 2;
        if (count > range.length)
            count = range.length;
        if (buffer && encoding == kCFStringEncodingUTF16BE) {
            for (CFIndex i = 0; i < count; ++i) {
                buffer[2 * i] = chars[i] >> 8;
                buffer[2 * i + 1] = chars[i] & 0xff;
            }
        } else if (buffer && count) {
            memcpy(buffer + size, chars, count * sizeof(*chars));
        }
        size += 2 * count;
        break;
    default:
        return 0;
    }
    if (used)
        *used = size;
    return count;
}

CFDataRef CFStringCreateExternalRepresentation(CFAllocatorRef allocator, CFStringRef s,
                                               CFStringEncoding encoding, UInt8 loss)
{
    if (!cf_lookup(s, CF_STRING, false) || !max_bytes_per_unit(encoding))
        return NULL;
    // The cached UTF-8 view is complete or absent. Its length includes
    // embedded zeroes but excludes the terminator.
    if (encoding == kCFStringEncodingUTF8)
        return s->bytes ? CFDataCreate(allocator, (const UInt8 *)s->bytes, s->byte_count) : NULL;

    CFRange all = CFRangeMake(0, s->length);
    CFIndex size = 0, used = 0;
    if (CFStringGetBytes(s, all, encoding, loss, true, NULL, 0, &size) != all.length)
        return NULL;
    // Even an empty string may have a byte order mark.
    if (!size)
        return CFDataCreate(allocator, NULL, 0);
    UInt8 *bytes = CFAllocatorAllocate(allocator, size, 0);
    if (!bytes)
        return NULL;
    CFDataRef data = NULL;
    if (CFStringGetBytes(s, all, encoding, loss, true, bytes, size, &used) == all.length && used == size)
        data = CFDataCreateWithBytesNoCopy(allocator, bytes, size, allocator);
    if (!data)
        CFAllocatorDeallocate(allocator, bytes);
    return data;
}

Boolean CFStringGetPascalString(CFStringRef s, StringPtr buffer, CFIndex capacity, CFStringEncoding encoding)
{
    unsigned width = max_bytes_per_unit(encoding);
    if (!width || !buffer || capacity <= 0 || (size_t)capacity > UINTPTR_MAX - (uintptr_t)buffer ||
        !cf_lookup(s, CF_STRING, false) || s->length > UINT8_MAX)
        return false;

    // ASCII bytes can be copied directly in every supported encoding
    // except UTF-16. A short buffer on this path is left untouched.
    if (s->length == s->byte_count && width != 2) {
        if (capacity <= s->length)
            return false;
        memcpy(buffer + 1, s->bytes, s->length);
        buffer[0] = (UInt8)s->length;
        return true;
    }

    // Even a larger buffer cannot represent a length above 255.
    CFIndex limit = capacity > UINT8_MAX ? UINT8_MAX : capacity - 1;
    CFIndex used = 0;
    CFRange all = CFRangeMake(0, s->length);
    if (CFStringGetBytes(s, all, encoding, 0, false, buffer + 1, limit, &used) != all.length) {
        buffer[0] = 0;
        return false;
    }
    buffer[0] = (UInt8)used;
    return true;
}

static bool has_cached_bytes(CFStringRef s, CFStringEncoding encoding)
{
    return cf_lookup(s, CF_STRING, false) && s->bytes &&
           (encoding == kCFStringEncodingUTF8 ||
            ((encoding == kCFStringEncodingASCII || encoding == kCFStringEncodingMacRoman) &&
             s->length == s->byte_count));
}

const char *CFStringGetCStringPtr(CFStringRef s, CFStringEncoding encoding)
{
    // URL constructors and edits require a complete, NUL-free C string.
    return has_cached_bytes(s, encoding) && !s->has_nul ? s->bytes : NULL;
}

static Boolean copy_bytes(CFStringRef s, char *buffer, CFIndex capacity)
{
    if (!buffer || capacity <= s->byte_count ||
        (size_t)s->byte_count + 1 > UINTPTR_MAX - (uintptr_t)buffer)
        return false;
    memcpy(buffer, s->bytes, s->byte_count + 1);
    return true;
}

Boolean CFStringGetCString(CFStringRef s, char *buffer, CFIndex capacity, CFStringEncoding encoding)
{
    if (encoding == kCFStringEncodingMacRoman) {
        if (!buffer || capacity <= 0 || !cf_lookup(s, CF_STRING, false))
            return false;
        CFRange all = CFRangeMake(0, s->length);
        CFIndex size = 0;
        if (CFStringGetBytes(s, all, encoding, 0, false, NULL, 0, &size) != all.length ||
            capacity <= size || (size_t)size + 1 > UINTPTR_MAX - (uintptr_t)buffer)
            return false;
        if (CFStringGetBytes(s, all, encoding, 0, false, (UInt8 *)buffer, size, NULL) != all.length)
            return false;
        buffer[size] = 0;
        return true;
    }
    return has_cached_bytes(s, encoding) && copy_bytes(s, buffer, capacity);
}

CFIndex CFStringGetMaximumSizeOfFileSystemRepresentation(CFStringRef s)
{
    return CFStringGetCStringPtr(s, kCFStringEncodingUTF8) ? s->byte_count + 1 : 0;
}

Boolean CFStringGetFileSystemRepresentation(CFStringRef s, char *buffer, CFIndex capacity)
{
    return CFStringGetCStringPtr(s, kCFStringEncodingUTF8) && copy_bytes(s, buffer, capacity);
}
