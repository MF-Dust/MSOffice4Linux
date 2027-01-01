// Rectangle dictionaries store the original coordinates, including signed sizes.
#include "include/CoreGraphics/CoreGraphics.h"

static const char *const fields[] = {"X", "Y", "Width", "Height"};

CFDictionaryRef CGRectCreateDictionaryRepresentation(CGRect rect)
{
    CGFloat components[] = {rect.origin.x, rect.origin.y, rect.size.width, rect.size.height};
    const void *keys[4] = {0}, *values[4] = {0};
    CFDictionaryRef result = NULL;
    for (int i = 0; i < 4; ++i) {
        keys[i] = CFStringCreateWithCString(NULL, fields[i], kCFStringEncodingASCII);
        values[i] = CFNumberCreate(NULL, kCFNumberCGFloatType, &components[i]);
        if (!keys[i] || !values[i])
            goto done;
    }
    result = CFDictionaryCreate(NULL, keys, values, 4, &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks);
done:
    for (int i = 0; i < 4; ++i) {
        CFRelease(keys[i]);
        CFRelease(values[i]);
    }
    return result;
}

bool CGRectMakeWithDictionaryRepresentation(CFDictionaryRef dict, CGRect *rect)
{
    if (!rect || (uintptr_t)rect > UINTPTR_MAX - sizeof(*rect) || CFGetTypeID(dict) != CFDictionaryGetTypeID())
        return false;
    // Hash and equality callbacks can release the caller's dictionary reference.
    if (!CFRetain(dict))
        return false;
    CGFloat components[4];
    bool ok = false;
    for (int i = 0; i < 4; ++i) {
        CFStringRef key = CFStringCreateWithCString(NULL, fields[i], kCFStringEncodingASCII);
        if (!key)
            goto done;
        CFNumberRef value = CFDictionaryGetValue(dict, key);
        CFRelease(key);
        if (!CFNumberGetValue(value, kCFNumberCGFloatType, &components[i]))
            goto done;
    }
    *rect = CGRectMake(components[0], components[1], components[2], components[3]);
    ok = true;
done:
    CFRelease(dict);
    return ok;
}
