// Live UUIDs are unique by value, including UUIDs first requested as constants.
#include "cf_internal.h"
#include <errno.h>
#include <pthread.h>
#include <string.h>
#include <sys/random.h>

_Static_assert(sizeof(CFUUIDBytes) == 16, "Darwin UUID ABI");

struct __CFUUID {
    struct cf_object object;
    CFUUIDBytes bytes;
    bool pinned;
    struct __CFUUID *next;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct __CFUUID *uuids[256];

static struct __CFUUID **bucket(const CFUUIDBytes *bytes)
{
    return &uuids[cf_hash_bytes((const UInt8 *)bytes, sizeof(*bytes)) % (sizeof(uuids) / sizeof(*uuids))];
}

static void remove_uuid(void *object)
{
    struct __CFUUID *uuid = object;
    pthread_mutex_lock(&lock);
    struct __CFUUID **link = bucket(&uuid->bytes);
    while (*link != uuid)
        link = &(*link)->next;
    *link = uuid->next;
    pthread_mutex_unlock(&lock);
}

static CFUUIDRef intern(CFAllocatorRef allocator, CFUUIDBytes bytes, bool constant)
{
    if (!cf_allocator_uses_malloc(allocator))
        return NULL;
    struct __CFUUID **head = bucket(&bytes);
    pthread_mutex_lock(&lock);
    struct __CFUUID *uuid;
    for (uuid = *head; uuid; uuid = uuid->next) {
        if (memcmp(&uuid->bytes, &bytes, sizeof(bytes)))
            continue;
        // The last release unpublishes before remove_uuid takes this lock.
        // Never resurrect that entry. A constant owns one permanent reference.
        if (cf_lookup(uuid, CF_UUID, !constant || !uuid->pinned)) {
            if (constant)
                uuid->pinned = true;
            break;
        }
    }
    if (!uuid) {
        uuid = CFAllocatorAllocate(allocator, sizeof(*uuid), 0);
        if (uuid) {
            uuid->bytes = bytes;
            uuid->pinned = constant;
            uuid->next = *head;
            cf_publish(&uuid->object, CF_UUID, remove_uuid);
            *head = uuid;
        }
    }
    pthread_mutex_unlock(&lock);
    return uuid;
}

CFTypeID CFUUIDGetTypeID(void)
{
    return CF_UUID;
}

CFUUIDRef CFUUIDCreateFromUUIDBytes(CFAllocatorRef allocator, CFUUIDBytes bytes)
{
    return intern(allocator, bytes, false);
}

CFUUIDRef CFUUIDGetConstantUUIDWithBytes(CFAllocatorRef allocator,
                                         UInt8 b0, UInt8 b1, UInt8 b2, UInt8 b3, UInt8 b4, UInt8 b5, UInt8 b6, UInt8 b7,
                                         UInt8 b8, UInt8 b9, UInt8 b10, UInt8 b11, UInt8 b12, UInt8 b13, UInt8 b14, UInt8 b15)
{
    CFUUIDBytes bytes = {b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12, b13, b14, b15};
    return intern(allocator, bytes, true);
}

CFUUIDBytes CFUUIDGetUUIDBytes(CFUUIDRef uuid)
{
    return cf_lookup(uuid, CF_UUID, false) ? uuid->bytes : (CFUUIDBytes){0};
}

CFUUIDRef CFUUIDCreate(CFAllocatorRef allocator)
{
    if (!cf_allocator_uses_malloc(allocator))
        return NULL;
    CFUUIDBytes bytes;
    size_t used = 0;
    while (used < sizeof(bytes)) {
        ssize_t n = getrandom((UInt8 *)&bytes + used, sizeof(bytes) - used, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return NULL;
        used += n;
    }
    bytes.byte6 = (bytes.byte6 & 0x0f) | 0x40;
    bytes.byte8 = (bytes.byte8 & 0x3f) | 0x80;
    return CFUUIDCreateFromUUIDBytes(allocator, bytes);
}

static bool separator_before(size_t i)
{
    return i == 4 || i == 6 || i == 8 || i == 10;
}

CFStringRef CFUUIDCreateString(CFAllocatorRef allocator, CFUUIDRef uuid)
{
    if (!cf_lookup(uuid, CF_UUID, false))
        return NULL;
    static const UInt8 hex[] = "0123456789ABCDEF";
    const UInt8 *bytes = (const UInt8 *)&uuid->bytes;
    UInt8 text[36];
    size_t pos = 0;
    for (size_t i = 0; i < sizeof(uuid->bytes); ++i) {
        if (separator_before(i))
            text[pos++] = '-';
        text[pos++] = hex[bytes[i] >> 4];
        text[pos++] = hex[bytes[i] & 15];
    }
    return cf_string_create_utf8(allocator, text, pos);
}

CFUUIDRef CFUUIDCreateFromString(CFAllocatorRef allocator, CFStringRef string)
{
    if (!cf_lookup(string, CF_STRING, false) || !string->length)
        return NULL;
    // The legacy CF reader scans only the first 100 UTF-16 units. It skips
    // leading non-hex text and separator slots, leaving bad pairs as zero.
    const UniChar *s = string->characters;
    CFIndex end = string->length < 100 ? string->length : 100;
    CFIndex pos = 0;
    while (pos < end && cf_hex_value(s[pos]) < 0)
        ++pos;
    CFUUIDBytes bytes = {0};
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        if (separator_before(i))
            ++pos;
        if (pos + 1 >= end)
            break;
        int hi = cf_hex_value(s[pos]), lo = cf_hex_value(s[pos + 1]);
        if (hi >= 0 && lo >= 0)
            ((UInt8 *)&bytes)[i] = hi * 16 + lo;
        pos += 2;
    }
    return CFUUIDCreateFromUUIDBytes(allocator, bytes);
}
