// Round-trip a rectangle through a dictionary and replace one coordinate.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main(void)
{
    CGRect rect = CGRectMake(-3, 2.25, -8, 11.5), out = CGRectZero;
    CFDictionaryRef d = CGRectCreateDictionaryRepresentation(rect);
    REQUIRE(d && CFDictionaryGetCount(d) == 4);
    REQUIRE(CGRectMakeWithDictionaryRepresentation(d, &out));
    REQUIRE(out.origin.x == -3 && out.origin.y == 2.25 && out.size.width == -8 && out.size.height == 11.5);
    CFMutableDictionaryRef copy = CFDictionaryCreateMutableCopy(NULL, 0, d);
    CFRelease(d);
    REQUIRE(copy);
    const char *names[] = {"X", "Y", "Width", "Height"};
    const double original[] = {-3, 2.25, -8, 11.5};
    for (int i = 0; i < 4; ++i) {
        CFStringRef key = CFStringCreateWithCString(NULL, names[i], kCFStringEncodingASCII);
        CFNumberRef number = CFDictionaryGetValue(copy, key);
        CGFloat value;
        REQUIRE(key && number && CFNumberGetValue(number, kCFNumberCGFloatType, &value) && value == original[i]);
        CFNumberRef replacement = CFNumberCreate(NULL, kCFNumberIntType, &(int){i + 1});
        REQUIRE(replacement);
        CFDictionarySetValue(copy, key, replacement);
        CFRelease(replacement);
        CFRelease(key);
    }
    REQUIRE(CGRectMakeWithDictionaryRepresentation(copy, &out));
    REQUIRE(out.origin.x == 1 && out.origin.y == 2 && out.size.width == 3 && out.size.height == 4);
    CFStringRef key = CFStringCreateWithCharacters(NULL, u"Height", 6);
    REQUIRE(key);
    CFDictionarySetValue(copy, key, kCFBooleanTrue);
    REQUIRE(!CGRectMakeWithDictionaryRepresentation(copy, &out));
    CFRelease(key);
    CFRelease(copy);
    printf("CGGEOMETRY_DICT_OK\n");
    return 0;
}
