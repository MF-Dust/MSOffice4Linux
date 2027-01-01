#include "cf_internal.h"
#include <stdlib.h>
#include <string.h>

// Only the predefined allocators used for byte buffers are supported.
static const unsigned char allocator_ids[3];
const CFAllocatorRef kCFAllocatorDefault = NULL;
const CFAllocatorRef kCFAllocatorSystemDefault = (CFAllocatorRef)&allocator_ids[0];
const CFAllocatorRef kCFAllocatorMalloc = (CFAllocatorRef)&allocator_ids[1];
const CFAllocatorRef kCFAllocatorNull = (CFAllocatorRef)&allocator_ids[2];

bool cf_allocator_uses_malloc(CFAllocatorRef allocator)
{
    return !allocator || allocator == kCFAllocatorSystemDefault || allocator == kCFAllocatorMalloc;
}

CFAllocatorRef CFAllocatorGetDefault(void)
{
    return kCFAllocatorSystemDefault;
}

void *CFAllocatorAllocate(CFAllocatorRef allocator, CFIndex size, CFOptionFlags hint)
{
    (void)hint;
    return cf_allocator_uses_malloc(allocator) && size > 0 ? malloc((size_t)size) : NULL;
}

void CFAllocatorDeallocate(CFAllocatorRef allocator, void *ptr)
{
    if (cf_allocator_uses_malloc(allocator))
        free(ptr);
}

struct __CFData {
    struct cf_object base;
    enum { IMMUTABLE, FIXED, GROWABLE } mode;
    CFIndex length, capacity;
    UInt8 *bytes;
    UInt8 storage[];
};

// Every mutable buffer must also fit in a single-allocation immutable copy.
#define MAX_DATA_LENGTH ((CFIndex)(PTRDIFF_MAX - sizeof(struct __CFData)))

CFTypeID CFDataGetTypeID(void)
{
    return CF_DATA;
}

static bool valid_bytes(const UInt8 *bytes, CFIndex length)
{
    return length >= 0 && (bytes || !length) && (size_t)length <= UINTPTR_MAX - (uintptr_t)bytes;
}

CFDataRef CFDataCreate(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex length)
{
    if (!valid_bytes(bytes, length) || length > MAX_DATA_LENGTH)
        return NULL;
    struct __CFData *data = CFAllocatorAllocate(allocator, sizeof(*data) + length, 0);
    if (!data)
        return NULL;
    if (length)
        memcpy(data->storage, bytes, length);
    data->mode = IMMUTABLE;
    data->bytes = data->storage;
    data->length = data->capacity = length;
    cf_publish(&data->base, CF_DATA, NULL);
    return data;
}

CFDataRef CFDataCreateCopy(CFAllocatorRef allocator, CFDataRef data)
{
    if (!cf_lookup(data, CF_DATA, false))
        return NULL;
    return CFDataCreate(allocator, data->bytes, data->length);
}

CFDataRef cf_data_snapshot(CFDataRef data)
{
    if (!cf_lookup(data, CF_DATA, false))
        return NULL;
    return data->mode == IMMUTABLE ? CFRetain(data) : CFDataCreate(NULL, data->bytes, data->length);
}

static void free_external_bytes(void *obj)
{
    CFDataRef data = obj;
    free(data->bytes);
}

CFDataRef CFDataCreateWithBytesNoCopy(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex length,
                                      CFAllocatorRef bytesDeallocator)
{
    if (!valid_bytes(bytes, length) || (!cf_allocator_uses_malloc(bytesDeallocator) && bytesDeallocator != kCFAllocatorNull))
        return NULL;
    struct __CFData *data = CFAllocatorAllocate(allocator, sizeof(*data), 0);
    if (!data)
        return NULL;
    // This mode never exposes a writable pointer, even for caller-owned bytes.
    data->mode = IMMUTABLE;
    data->bytes = bytes ? (UInt8 *)bytes : data->storage;
    data->length = data->capacity = length;
    cf_publish(&data->base, CF_DATA, bytes && cf_allocator_uses_malloc(bytesDeallocator) ? free_external_bytes : NULL);
    return data;
}

CFIndex CFDataGetLength(CFDataRef data)
{
    return cf_lookup(data, CF_DATA, false) ? data->length : 0;
}

const UInt8 *CFDataGetBytePtr(CFDataRef data)
{
    return cf_lookup(data, CF_DATA, false) ? data->bytes : NULL;
}

static bool valid_range(CFDataRef data, CFRange range)
{
    return range.location >= 0 && range.length >= 0 && range.location <= data->length &&
           range.length <= data->length - range.location;
}

void CFDataGetBytes(CFDataRef data, CFRange range, UInt8 *buffer)
{
    if (!cf_lookup(data, CF_DATA, false) || !valid_range(data, range) ||
        !range.length || !valid_bytes(buffer, range.length))
        return;
    memmove(buffer, data->bytes + range.location, range.length);
}

static CFMutableDataRef create_mutable(CFAllocatorRef allocator, CFIndex capacity, CFDataRef source)
{
    CFIndex length = source ? source->length : 0;
    if (capacity < 0 || capacity > MAX_DATA_LENGTH || length > MAX_DATA_LENGTH ||
        (capacity && capacity < length))
        return NULL;

    CFMutableDataRef data = CFAllocatorAllocate(allocator, sizeof(*data), 0);
    if (!data)
        return NULL;
    data->mode = capacity ? FIXED : GROWABLE;
    data->capacity = capacity ? capacity : length;
    data->length = length;
    data->bytes = CFAllocatorAllocate(allocator, data->capacity, 0);
    if (data->capacity && !data->bytes) {
        free(data);
        return NULL;
    }
    if (length)
        memcpy(data->bytes, source->bytes, length);
    cf_publish(&data->base, CF_DATA, free_external_bytes);
    return data;
}

CFMutableDataRef CFDataCreateMutable(CFAllocatorRef allocator, CFIndex capacity)
{
    return create_mutable(allocator, capacity, NULL);
}

CFMutableDataRef CFDataCreateMutableCopy(CFAllocatorRef allocator, CFIndex capacity, CFDataRef source)
{
    if (!cf_lookup(source, CF_DATA, false))
        return NULL;
    return create_mutable(allocator, capacity, source);
}

bool cf_data_is_mutable(CFMutableDataRef data)
{
    return cf_lookup(data, CF_DATA, false) && data->mode != IMMUTABLE;
}

UInt8 *CFDataGetMutableBytePtr(CFMutableDataRef data)
{
    return cf_data_is_mutable(data) ? data->bytes : NULL;
}

static bool reserve(CFMutableDataRef data, CFIndex length)
{
    if (length <= data->capacity)
        return true;
    if (data->mode != GROWABLE || length > MAX_DATA_LENGTH)
        return false;

    CFIndex capacity = data->capacity ? data->capacity : 16;
    if (capacity < length && capacity <= MAX_DATA_LENGTH / 2)
        capacity *= 2;
    if (capacity < length)
        capacity = length;
    UInt8 *bytes = realloc(data->bytes, capacity);
    if (!bytes)
        return false;
    data->bytes = bytes;
    data->capacity = capacity;
    return true;
}

static void resize(CFMutableDataRef data, CFIndex length)
{
    if (!reserve(data, length))
        return;
    if (length > data->length)
        memset(data->bytes + data->length, 0, length - data->length);
    data->length = length;
}

void CFDataSetLength(CFMutableDataRef data, CFIndex length)
{
    if (cf_data_is_mutable(data) && length >= 0)
        resize(data, length);
}

void CFDataIncreaseLength(CFMutableDataRef data, CFIndex extraLength)
{
    if (cf_data_is_mutable(data) && extraLength >= 0 && extraLength <= MAX_DATA_LENGTH - data->length)
        resize(data, data->length + extraLength);
}

static bool replace_bytes(CFMutableDataRef data, CFRange range, const UInt8 *bytes, CFIndex length)
{
    if (!valid_range(data, range) || !valid_bytes(bytes, length))
        return false;
    CFIndex kept = data->length - range.length;
    if (length > MAX_DATA_LENGTH - kept)
        return false;
    CFIndex total = kept + length;
    if (data->mode == FIXED && total > data->capacity)
        return false;

    // A self-replacement must read the original sequence, even if realloc
    // moves it or shifting the suffix would overwrite the input.
    UInt8 *copy = NULL;
    uintptr_t offset = (uintptr_t)bytes - (uintptr_t)data->bytes;
    if (length && offset <= (uintptr_t)data->capacity) {
        if (offset > (uintptr_t)data->length || length > data->length - (CFIndex)offset)
            return false;
        copy = malloc(length);
        if (!copy)
            return false;
        memcpy(copy, bytes, length);
        bytes = copy;
    }
    bool success = reserve(data, total);
    if (success) {
        CFIndex tail = kept - range.location;
        if (tail && range.length != length)
            memmove(data->bytes + range.location + length,
                    data->bytes + range.location + range.length, tail);
        if (length)
            memcpy(data->bytes + range.location, bytes, length);
        data->length = total;
    }
    free(copy);
    return success;
}

bool cf_data_append(CFMutableDataRef data, const UInt8 *bytes, CFIndex length)
{
    return cf_data_is_mutable(data) && replace_bytes(data, CFRangeMake(data->length, 0), bytes, length);
}

void CFDataAppendBytes(CFMutableDataRef data, const UInt8 *bytes, CFIndex length)
{
    cf_data_append(data, bytes, length);
}

void CFDataReplaceBytes(CFMutableDataRef data, CFRange range, const UInt8 *newBytes, CFIndex newLength)
{
    if (cf_data_is_mutable(data))
        replace_bytes(data, range, newBytes, newLength);
}

void CFDataDeleteBytes(CFMutableDataRef data, CFRange range)
{
    CFDataReplaceBytes(data, range, NULL, 0);
}
