// Value operations shared by collections and callers of the CFType API.
#include "cf_internal.h"
#include "coregraphics_internal.h"
#include <stdio.h>
#include <string.h>

Boolean CFEqual(CFTypeRef left, CFTypeRef right)
{
    CFTypeID kind = CFGetTypeID(left);
    if (!kind || kind != CFGetTypeID(right))
        return false;
    if (left == right)
        return true;
    switch (kind) {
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
        return cf_array_equal(left, right);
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

CFStringRef CFCopyDescription(CFTypeRef object)
{
    static const char *const names[] = {
        [CF_ALLOCATOR] = "CFAllocator", [CG_SPACE] = "CGColorSpace", [CG_PROVIDER] = "CGDataProvider",
        [CG_IMAGE] = "CGImage", [CG_CONSUMER] = "CGDataConsumer", [CG_CONTEXT] = "CGContext",
        [CG_COLOR] = "CGColor", [CG_GRADIENT] = "CGGradient", [CG_PATH] = "CGPath",
    };
    CFTypeID kind = CFGetTypeID(object);
    switch (kind) {
    case CF_STRING:
        return CFRetain(object);
    case CF_URL:
        return CFRetain(CFURLGetString(object));
    case CF_ARRAY:
        return cf_array_description(object);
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
