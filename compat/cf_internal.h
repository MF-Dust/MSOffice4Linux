// Private object registry for the standalone Core Foundation and Core Graphics.
#pragma once
#include "include/CoreFoundation/CoreFoundation.h"
#include <stdbool.h>

enum cf_kind {
    CF_ANY, CF_ALLOCATOR, CF_STRING, CF_DATA,
    CG_SPACE, CG_PROVIDER, CG_IMAGE, CG_CONSUMER, CG_CONTEXT, CG_COLOR, CG_GRADIENT, CG_PATH,
    CF_URL, CF_ARRAY, CF_DICTIONARY, CF_BOOLEAN, CF_NUMBER, CF_UUID, CF_DATE, CF_TIME_ZONE,
    CF_ATTR_STRING, CT_FONT, CT_FONT_DESC, CT_LINE, CT_RUN,
    CT_FRAMESETTER, CT_FRAME, CT_PARA_STYLE, CG_LAYER,
};

// Known static objects are recognized by address and never finalized.
enum cf_kind cg_constant_kind(CFTypeRef);
enum cf_kind cf_numeric_constant_kind(CFTypeRef);

// First member of each heap object. Finalizers release owned resources only.
struct cf_object {
    enum cf_kind kind;
    CFIndex refs;
    struct cf_object *next;
    void (*finalize)(void *);
};

// Heap strings own both buffers in one allocation. The registered Core
// Graphics names use the same layout with pointers to static literals.
struct __CFString {
    struct cf_object object;
    CFIndex length, byte_count;
    const UniChar *characters;
    const char *bytes; // NULL if UTF-16 contains an unpaired surrogate.
    bool has_nul;
};

void cf_publish(struct cf_object *, enum cf_kind, void (*finalize)(void *));
// A borrowed result is valid while the caller owns a reference.
void *cf_lookup(const void *, enum cf_kind, bool retain);
void cf_release(const void *, enum cf_kind);
bool cf_allocator_uses_malloc(CFAllocatorRef);

static inline int cf_hex_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

CFHashCode cf_hash_bytes(const UInt8 *, size_t count);
CFHashCode cf_number_hash(CFNumberRef);
CFStringRef cf_number_description(CFNumberRef);

const void *cf_retain_type(CFAllocatorRef, const void *);
void cf_release_type(CFAllocatorRef, const void *);
bool cf_append_text(CFMutableDataRef, const UniChar *, CFIndex length);
bool cf_append_description(CFMutableDataRef, CFStringRef (*describe)(const void *), const void *value);
bool cf_dictionary_equal(CFDictionaryRef, CFDictionaryRef);
CFStringRef cf_dictionary_description(CFDictionaryRef);

bool cf_array_equal(CFArrayRef, CFArrayRef);
CFStringRef cf_array_description(CFArrayRef);
// Like CFArrayAppendValue, but reports storage and retain failures.
bool cf_array_append(CFMutableArrayRef, const void *value);
// Only for a newly built array that has not been shared with any caller.
CFArrayRef cf_array_freeze(CFMutableArrayRef);

// Counted, NUL-free UTF-8. The returned string owns its bytes.
CFStringRef cf_string_create_utf8(CFAllocatorRef, const UInt8 *bytes, size_t size);
CFStringRef cf_string_join(CFAllocatorRef, const void *const *values, CFIndex count, CFStringRef separator);

// Returns an owned, immutable view. Only mutable input needs a copy.
CFDataRef cf_data_snapshot(CFDataRef);
bool cf_data_is_mutable(CFMutableDataRef);
// Like CFDataAppendBytes, but reports whether the entire append succeeded.
bool cf_data_append(CFMutableDataRef, const UInt8 *bytes, CFIndex length);
