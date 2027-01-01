// Value operations shared by collections and callers of the CFType API.
#include "cf_internal.h"
#include "coregraphics_internal.h"
#include <stdio.h>
#include <string.h>

const void *cf_retain_type(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    return CFRetain(value);
}

void cf_release_type(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    CFRelease(value);
}

// A mutable collection can participate in a cycle. Track only the current walk,
// so shared objects in separate branches are still compared and printed.
struct walk {
    CFTypeRef first, second;
    struct walk *parent;
};
static _Thread_local struct walk *current_walk;

static bool visiting(CFTypeRef first, CFTypeRef second)
{
    for (struct walk *p = current_walk; p; p = p->parent)
        if (p->first == first && p->second == second)
            return true;
    return false;
}

Boolean CFEqual(CFTypeRef left, CFTypeRef right)
{
    CFTypeID kind = CFGetTypeID(left);
    if (!kind || kind != CFGetTypeID(right))
        return false;
    if (left == right)
        return true;
    switch (kind) {
    case CF_NUMBER:
        return CFNumberCompare(left, right, NULL) == kCFCompareEqualTo;
    case CF_DATE:
        // Unordered dates compare as a tie, but distinct NaNs are not equal.
        return CFDateGetAbsoluteTime(left) == CFDateGetAbsoluteTime(right);
    case CF_TIME_ZONE:
        return CFEqual(CFTimeZoneGetName(left), CFTimeZoneGetName(right));
    case CF_STRING: {
        CFStringRef a = left, b = right;
        return a->length == b->length &&
               !memcmp(a->characters, b->characters, a->length * sizeof(UniChar));
    }
    case CF_DATA: {
        CFIndex length = CFDataGetLength(left);
        return length == CFDataGetLength(right) &&
               (!length || !memcmp(CFDataGetBytePtr(left), CFDataGetBytePtr(right), length));
    }
    case CF_URL: {
        CFURLRef a = CFURLGetBaseURL(left), b = CFURLGetBaseURL(right);
        return (a == b || CFEqual(a, b)) && CFEqual(CFURLGetString(left), CFURLGetString(right));
    }
    case CF_ARRAY:
    case CF_DICTIONARY: {
        if (visiting(left, right))
            return true;
        struct walk walk = {left, right, current_walk};
        current_walk = &walk;
        bool equal = kind == CF_ARRAY ? cf_array_equal(left, right) : cf_dictionary_equal(left, right);
        current_walk = walk.parent;
        return equal;
    }
    case CG_SPACE:
        return cg_same_color_space((CGColorSpaceRef)left, (CGColorSpaceRef)right);
    case CG_COLOR:
        return CGColorEqualToColor((CGColorRef)left, (CGColorRef)right);
    case CG_PATH:
        return CGPathEqualToPath(left, right);
    default:
        return false; // Remaining object types use identity.
    }
}

CFHashCode cf_hash_bytes(const UInt8 *bytes, size_t count)
{
    CFHashCode hash = 5381;
    for (size_t i = 0; i < count; ++i)
        hash = hash * 33 + bytes[i];
    return hash;
}

static CFHashCode hash_component(CGFloat value)
{
    // CG equality treats +0 and -0 alike.
    return value == 0 ? 0 : cf_hash_bytes((const UInt8 *)&value, sizeof(value));
}

CFHashCode CFHash(CFTypeRef object)
{
    switch (CFGetTypeID(object)) {
    case CF_ANY:
        return 0;
    case CF_BOOLEAN:
        return CFBooleanGetValue(object);
    case CF_NUMBER:
        return cf_number_hash(object);
    case CF_TIME_ZONE:
        return CFHash(CFTimeZoneGetName(object));
    case CF_DATE: {
        // Truncate whole seconds like m2, without out-of-range floating-to-integer casts.
        double time = CFDateGetAbsoluteTime(object);
        if (time >= -0x1p63 && time < 0)
            return (CFHashCode)(int64_t)time;
        return time >= 0 && time < 0x1p64 ? (CFHashCode)time : (CFHashCode)INT64_MIN;
    }
    case CF_UUID: {
        CFUUIDBytes bytes = CFUUIDGetUUIDBytes(object);
        return cf_hash_bytes((const UInt8 *)&bytes, sizeof(bytes));
    }
    case CF_STRING: {
        CFStringRef s = object;
        return cf_hash_bytes((const UInt8 *)s->characters, s->length * sizeof(UniChar));
    }
    case CF_DATA:
        return cf_hash_bytes(CFDataGetBytePtr(object), CFDataGetLength(object));
    case CF_URL:
        return CFHash(CFURLGetBaseURL(object)) * 33 + CFHash(CFURLGetString(object));
    // Collection elements can have custom equality without a matching hash
    // callback, or form cycles. Count is invariant under either equality.
    case CF_ARRAY:
        return CFArrayGetCount(object);
    case CF_DICTIONARY:
        return CFDictionaryGetCount(object);
    case CG_SPACE:
        return CGColorSpaceGetNumberOfComponents((CGColorSpaceRef)object);
    case CG_COLOR: {
        CGColorRef color = (CGColorRef)object;
        const CGFloat *components = CGColorGetComponents(color);
        size_t count = CGColorGetNumberOfComponents(color);
        CFHashCode hash = 0;
        for (size_t i = 0; i < count; ++i)
            hash = hash * 33 + hash_component(components[i]);
        return hash;
    }
    case CG_PATH: {
        CGPoint p = CGPathGetCurrentPoint(object);
        return hash_component(p.x) * 33 + hash_component(p.y);
    }
    default:
        return (uintptr_t)object;
    }
}

bool cf_append_text(CFMutableDataRef data, const UniChar *text, CFIndex length)
{
    return text && cf_data_append(data, (const UInt8 *)text, length * sizeof(*text));
}

bool cf_append_description(CFMutableDataRef data, CFStringRef (*describe)(const void *), const void *value)
{
    if (!describe)
        return cf_append_text(data, u"<pointer>", 9);
    CFStringRef desc = describe(value);
    bool ok = cf_append_text(data, CFStringGetCharactersPtr(desc), CFStringGetLength(desc));
    CFRelease(desc);
    return ok;
}

CFStringRef CFCopyDescription(CFTypeRef object)
{
    static const char *const names[] = {
        [CF_ALLOCATOR] = "CFAllocator", [CG_SPACE] = "CGColorSpace", [CG_PROVIDER] = "CGDataProvider",
        [CG_IMAGE] = "CGImage", [CG_CONSUMER] = "CGDataConsumer", [CG_CONTEXT] = "CGContext",
        [CG_COLOR] = "CGColor", [CG_GRADIENT] = "CGGradient", [CG_PATH] = "CGPath",
        [CF_ATTR_STRING] = "CFAttributedString", [CT_FONT] = "CTFont", [CT_FONT_DESC] = "CTFontDescriptor",
        [CT_LINE] = "CTLine", [CT_RUN] = "CTRun", [CT_FRAMESETTER] = "CTFramesetter", [CT_FRAME] = "CTFrame",
        [CT_PARA_STYLE] = "CTParagraphStyle", [CG_LAYER] = "CGLayer",
    };
    CFTypeID kind = CFGetTypeID(object);
    switch (kind) {
    case CF_BOOLEAN:
        return CFStringCreateWithCString(NULL, CFBooleanGetValue(object) ? "true" : "false", kCFStringEncodingASCII);
    case CF_NUMBER:
        return cf_number_description(object);
    case CF_TIME_ZONE:
        return CFRetain(CFTimeZoneGetName(object));
    case CF_UUID:
        return CFUUIDCreateString(NULL, object);
    case CF_DATE: {
        char text[64];
        snprintf(text, sizeof(text), "<CFDate %.17g>", CFDateGetAbsoluteTime(object));
        return CFStringCreateWithCString(NULL, text, kCFStringEncodingASCII);
    }
    case CF_STRING:
        return CFRetain(object);
    case CF_URL:
        return CFRetain(CFURLGetString(object));
    case CF_ARRAY:
    case CF_DICTIONARY: {
        if (visiting(object, NULL))
            return CFStringCreateWithCString(NULL, kind == CF_ARRAY ? "(...)" : "{...}", kCFStringEncodingASCII);
        struct walk walk = {object, NULL, current_walk};
        current_walk = &walk;
        CFStringRef result = kind == CF_ARRAY ? cf_array_description(object) : cf_dictionary_description(object);
        current_walk = walk.parent;
        return result;
    }
    case CF_DATA: {
        char text[64];
        snprintf(text, sizeof(text), "<CFData length=%ld>", CFDataGetLength(object));
        return CFStringCreateWithCString(NULL, text, kCFStringEncodingASCII);
    }
    default:
        if (kind >= sizeof(names) / sizeof(*names) || !names[kind])
            return NULL;
        return CFStringCreateWithCString(NULL, names[kind], kCFStringEncodingASCII);
    }
}
