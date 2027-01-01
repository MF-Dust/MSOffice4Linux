// Color and graphics-state ownership through the public Darwin x86_64 ABI.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int test_objects(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceGenericRGB);
    REQUIRE(space && CFGetTypeID(space) == CGColorSpaceGetTypeID());
    REQUIRE(CGColorSpaceGetModel(space) == kCGColorSpaceModelRGB);
    CGFloat input[] = {-1, 0.25, 2, 0.5};
    CGColorRef color = CGColorCreate(space, input);
    REQUIRE(color && CGColorGetTypeID() == CFGetTypeID(color));
    REQUIRE(CGColorGetTypeID() != CGColorSpaceGetTypeID());
    REQUIRE(CFGetRetainCount(space) == 2 && CGColorGetColorSpace(color) == space);
    CGColorSpaceRelease(space);
    memset(input, 0, sizeof(input));
    const CGFloat *values = CGColorGetComponents(color);
    REQUIRE(CGColorGetNumberOfComponents(color) == 4 && CGColorSpaceGetNumberOfComponents(space) == 3);
    REQUIRE(values && values[0] == 0 && values[1] == 0.25 && values[2] == 1 && values[3] == 0.5);
    REQUIRE(CGColorRetain(color) == color && CFRetain(color) == color && CFGetRetainCount(color) == 3);
    CFRelease(color);
    CGColorRelease(color);
    REQUIRE(CFGetRetainCount(color) == 1);

    CGColorRef generic = CGColorCreateGenericRGB(-0., 0.25, 1, 0.5);
    CGColorRef srgb = CGColorCreateSRGB(0, 0.25, 1, 0.5);
    CGColorSpaceRef named = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGColorRef other = CGColorCreate(named, values);
    CGColorSpaceRelease(named);
    REQUIRE(other && CGColorEqualToColor(srgb, other));
    CGColorRelease(other);
    CGColorSpaceRef device = CGColorSpaceCreateDeviceRGB();
    CGColorRef rgb = CGColorCreate(device, values);
    CGColorSpaceRelease(device);
    REQUIRE(generic && srgb && rgb && CGColorEqualToColor(color, generic));
    REQUIRE(!CGColorEqualToColor(srgb, generic) && !CGColorEqualToColor(rgb, srgb));
    REQUIRE(!CGColorEqualToColor(rgb, generic));
    CGColorRelease(srgb);
    CGColorRelease(rgb);

    CGColorRef copy = CGColorCreateCopy(color);
    CGColorRef changed = CGColorCreateCopyWithAlpha(color, 0.75);
    REQUIRE(copy && changed && CGColorEqualToColor(copy, color));
    REQUIRE(CGColorGetColorSpace(changed) == space && !CGColorEqualToColor(changed, color));
    REQUIRE(CGColorGetAlpha(color) == 0.5 && CGColorGetAlpha(changed) == 0.75);
    CGColorRelease(color);
    REQUIRE(CGColorEqualToColor(copy, generic) && CGColorGetAlpha(copy) == 0.5);
    CFRelease(copy);
    CGColorRelease(generic);
    REQUIRE(CGColorGetComponents(changed)[1] == 0.25 && CGColorGetComponents(changed)[3] == 0.75);
    REQUIRE(CFGetRetainCount(space) == 1);
    CGColorRelease(changed);
    return 0;
}

static int test_constants(void)
{
    CFStringRef names[] = {kCGColorBlack, kCGColorWhite, kCGColorClear};
    CFTypeID string_type = CFGetTypeID(kCGColorSpaceSRGB);
    REQUIRE(string_type && CFGetTypeID(kCGColorSpaceGenericGray) == string_type);
    REQUIRE(CFGetTypeID(kCGColorSpaceGenericRGB) == string_type);
    CGColorSpaceRef gray = CGColorSpaceCreateWithName(kCGColorSpaceGenericGray);
    REQUIRE(gray && CGColorSpaceGetModel(gray) == kCGColorSpaceModelMonochrome);
    for (int i = 0; i < 3; ++i) {
        REQUIRE(names[i] && CFGetTypeID(names[i]) == string_type && CFRetain(names[i]) == names[i]);
        CFRelease(names[i]);
        CGColorRef color = CGColorGetConstantColor(names[i]);
        REQUIRE(color && CFGetTypeID(color) == CGColorGetTypeID());
        REQUIRE(CGColorRetain(color) == color && CFRetain(color) == color);
        CGColorRelease(color);
        CFRelease(color);
        REQUIRE(color == CGColorGetConstantColor(names[i]));
        CGColorSpaceRef space = CGColorGetColorSpace(color);
        REQUIRE(CGColorSpaceRetain(space) == space && CFGetTypeID(space) == CGColorSpaceGetTypeID());
        CGColorSpaceRelease(space);
        REQUIRE(CGColorSpaceGetNumberOfComponents(space) == 1 && CGColorGetNumberOfComponents(color) == 2);
        const CGFloat *values = CGColorGetComponents(color);
        REQUIRE(values && values[0] == (i == 1) && values[1] == (i != 2));
        CGColorRef other = CGColorCreate(gray, values);
        CGColorRef copy = CGColorCreateCopyWithAlpha(color, i == 2 ? 2 : -1);
        REQUIRE(other && copy && CGColorEqualToColor(other, color));
        REQUIRE(CGColorGetAlpha(copy) == (i == 2) && CGColorGetComponents(copy)[0] == values[0]);
        REQUIRE(!CGColorEqualToColor(copy, other));
        CGColorRelease(copy);
        CGColorRelease(other);
    }
    CGColorSpaceRelease(gray);
    CGColorRef white = CGColorCreateGenericGray(2, 5);
    REQUIRE(white && CGColorEqualToColor(white, CGColorGetConstantColor(kCGColorWhite)));
    CGColorRelease(white);
    return 0;
}

static int test_invalid(void)
{
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    REQUIRE(gray && CGColorSpaceGetModel(gray) == kCGColorSpaceModelMonochrome);
    CGColorRef wrong[] = {NULL, (CGColorRef)gray, (CGColorRef)(uintptr_t)1};
    for (int i = 0; i < 3; ++i) {
        REQUIRE(!CGColorRetain(wrong[i]) && !CGColorCreateCopy(wrong[i]));
        REQUIRE(!CGColorCreateCopyWithAlpha(wrong[i], 0.5));
        REQUIRE(!CGColorGetNumberOfComponents(wrong[i]) && !CGColorGetComponents(wrong[i]));
        REQUIRE(!CGColorGetColorSpace(wrong[i]) && CGColorGetAlpha(wrong[i]) == 0);
        REQUIRE(!CGColorEqualToColor(wrong[i], wrong[i]));
        CGColorRelease(wrong[i]);
    }
    REQUIRE(!CGColorGetConstantColor(kCGColorSpaceGenericGray) && !CGColorGetConstantColor(NULL));
    REQUIRE(!CGColorSpaceCreateWithName(kCGColorBlack));
    REQUIRE(!CGColorCreate(NULL, (CGFloat[]){0, 1}) && !CGColorCreate(gray, NULL));
    REQUIRE(!CGColorCreate(gray, (const CGFloat *)(UINTPTR_MAX-7)));
    REQUIRE(!CGColorCreateGenericRGB(1, 0, __builtin_nan(""), 0));
    REQUIRE(!CGColorCreateGenericGray(__builtin_inf(), 0));
    REQUIRE(!CGColorCreateCopyWithAlpha(CGColorGetConstantColor(kCGColorBlack), __builtin_nan("")));
    // A gray paint is valid, but a gray RGB32 image or drawing target is not.
    uint8_t pixels[4] = {0};
    CGDataProviderRef p = CGDataProviderCreateWithData(NULL, pixels, 4, NULL);
    REQUIRE(p && !CGImageCreate(1, 1, 8, 32, 4, gray, kCGImageAlphaLast, p, NULL, false, 0));
    REQUIRE(CFGetRetainCount(p) == 1);
    CGDataProviderRelease(p);
    REQUIRE(!CGBitmapContextCreate(NULL, 1, 1, 8, 4, gray, kCGImageAlphaPremultipliedLast));
    REQUIRE(CFGetRetainCount(gray) == 1);
    CGColorSpaceRelease(gray);
    return 0;
}

static int test_ownership(void)
{
    CGColorSpaceRef target = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 2, 1, 8, 0, target, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(target);
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CGColorRef color = CGColorCreate(gray, (CGFloat[]){1, 0.5});
    REQUIRE(c && color);
    CGContextSetFillColorWithColor(c, color);
    CGContextSetStrokeColorWithColor(c, color);
    CGContextSaveGState(c);
    CGColorRelease(color);
    REQUIRE(CFGetRetainCount(color) == 4);
    CGContextSetFillColorSpace(c, gray);
    CGContextSetGrayStrokeColor(c, 0, 0);
    REQUIRE(CFGetRetainCount(color) == 2 && CFGetRetainCount(gray) == 3);
    CGContextRestoreGState(c);
    REQUIRE(CFGetRetainCount(color) == 2 && CFGetRetainCount(gray) == 2);
    CGContextSetStrokeColor(c, (CGFloat[]){0, 1});
    REQUIRE(CFGetRetainCount(color) == 1 && CFGetRetainCount(gray) == 3);
    // Replacing the fill drops the last color reference. Copy the borrowed
    // buffer and acquire its space before the color is destroyed.
    CGContextSetFillColor(c, CGColorGetComponents(color));
    REQUIRE(CFGetRetainCount(gray) == 3);
    CGContextFillRect(c, CGRectMake(0, 0, 1, 1));
    CGContextStrokeLineSegments(c, (CGPoint[]){{1, 0.5}, {2, 0.5}}, 2);
    REQUIRE(!memcmp(CGBitmapContextGetData(c), (uint8_t[]){128,128,128,128, 0,0,0,255}, 8));
    CGContextRelease(c);
    REQUIRE(CFGetRetainCount(gray) == 1);
    CGColorSpaceRelease(gray);
    return 0;
}

static int test_components(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceGenericRGB);
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CGContextRef c = CGBitmapContextCreate(NULL, 6, 2, 8, 0, space, kCGImageAlphaPremultipliedLast);
    REQUIRE(c && gray);
    const CGFloat half[] = {0.5, 1};
    const CGFloat red[] = {1, 0, 0, 1};
    CGContextSetFillColor(c, half);
    CGContextFillRect(c, CGRectMake(0, 0, 1, 2));
    CGContextSetFillColorSpace(c, space);
    CGContextSetStrokeColorSpace(c, gray);
    REQUIRE(CFGetRetainCount(space) == 3 && CFGetRetainCount(gray) == 2);
    CGContextFillRect(c, CGRectMake(1, 0, 1, 2)); // Reset to opaque black.
    CGContextSaveGState(c);
    CGContextSetGrayFillColor(c, 0, 0);
    CGContextSetRGBStrokeColor(c, 0, 0, 1, 1);
    CGContextSetFillColor(c, half);
    CGContextSetStrokeColor(c, red);
    CGContextFillRect(c, CGRectMake(2, 0, 1, 2));
    CGContextSetLineWidth(c, 2);
    CGContextStrokeLineSegments(c, (CGPoint[]){{3, 1}, {4, 1}}, 2);
    CGContextRestoreGState(c);
    CGContextSetFillColor(c, red);
    CGContextSetStrokeColor(c, half);
    CGContextSetFillColorWithColor(c, NULL);
    CGContextSetStrokeColorWithColor(c, (CGColorRef)space);
    CGContextSetFillColorSpace(c, NULL);
    CGContextSetStrokeColorSpace(c, (CGColorSpaceRef)c);
    CGContextSetFillColor(c, (CGFloat[]){0, 0, 0, __builtin_inf()});
    CGContextSetGrayFillColor(c, __builtin_nan(""), 1);
    CGContextSetStrokeColor(c, NULL);
    CGContextSetStrokeColor(c, (const CGFloat *)(UINTPTR_MAX-7));
    CGContextFillRect(c, CGRectMake(4, 0, 1, 2));
    CGContextSetLineWidth(c, 2);
    CGContextStrokeLineSegments(c, (CGPoint[]){{5, 1}, {6, 1}}, 2);
    const uint8_t expected[] = {128,128,128,255, 0,0,0,255, 128,128,128,255,
                                255,0,0,255, 255,0,0,255, 128,128,128,255};
    const uint8_t *pixels = CGBitmapContextGetData(c);
    REQUIRE(!memcmp(pixels, expected, 24) && !memcmp(pixels+24, expected, 24));
    CGContextSaveGState(c); // Destroy with live references in the stack.
    CGContextRelease(c);
    REQUIRE(CFGetRetainCount(space) == 1 && CFGetRetainCount(gray) == 1);
    CGColorSpaceRelease(space);
    CGColorSpaceRelease(gray);
    return 0;
}

static int set_paints(CGContextRef c)
{
    CGColorRef red = CGColorCreateGenericRGB(1, 0, 0, 0.5);
    CGColorRef blue = CGColorCreateSRGB(0, 0, 1, 1);
    REQUIRE(red && blue);
    CGContextSetFillColorWithColor(c, red);
    CGContextSetStrokeColorWithColor(c, blue);
    CGColorRelease(red);
    CGColorRelease(blue);
    CGContextSetLineWidth(c, 2);
    CGContextSetAlpha(c, 0.5);
    return 0;
}

static void draw_bands(CGContextRef c)
{
    CGContextFillRect(c, CGRectMake(0, 0, 6, 4));
    CGContextStrokeLineSegments(c, (CGPoint[]){{0, 5}, {6, 5}}, 2);
    CGContextSaveGState(c);
    CGContextSetAlpha(c, 1);
    CGContextSetFillColorWithColor(c, CGColorGetConstantColor(kCGColorClear));
    CGContextFillRect(c, CGRectMake(0, 0, 6, 6));
    CGContextSetFillColorWithColor(c, CGColorGetConstantColor(kCGColorBlack));
    CGContextSetStrokeColorWithColor(c, CGColorGetConstantColor(kCGColorWhite));
    CGContextFillRect(c, CGRectMake(6, 0, 6, 6));
    CGContextStrokeLineSegments(c, (CGPoint[]){{6, 5}, {12, 5}}, 2);
    CGContextRestoreGState(c);
    CGContextAddRect(c, CGRectMake(12, 0, 6, 4));
    CGContextFillPath(c);
    CGContextStrokeLineSegments(c, (CGPoint[]){{12, 5}, {18, 5}}, 2);
}

static int test_bitmap(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 18, 6, 8, 0, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    REQUIRE(c && !set_paints(c));
    draw_bands(c);
    const uint8_t *pixels = CGBitmapContextGetData(c);
    const uint8_t colors[][4] = {{64,0,0,64}, {0,0,128,128}, {0,0,0,255}, {255,255,255,255}};
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 18; ++x)
            REQUIRE(!memcmp(pixels+4*(y*18+x), colors[2*(x >= 6 && x < 12)+(y < 2)], 4));
    CGContextRelease(c);
    return 0;
}

static int draw_pdf(void)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGDataConsumerRef sink = CGDataConsumerCreateWithCFData(data);
    CGRect box = CGRectMake(0, 0, 18, 6);
    CGContextRef c = CGPDFContextCreate(sink, &box, NULL);
    CGDataConsumerRelease(sink);
    REQUIRE(c && !set_paints(c));
    CGContextBeginPage(c, NULL);
    draw_bands(c);
    CGContextSaveGState(c);
    CGColorRef gray = CGColorCreateGenericGray(0.5, 1);
    REQUIRE(gray);
    CGContextSetFillColorWithColor(c, gray);
    CGColorRelease(gray);
    CGContextEndPage(c);
    CGContextBeginPage(c, NULL);
    CGContextSetAlpha(c, 1);
    CGContextFillRect(c, CGRectMake(0, 0, 6, 6));
    CGContextSetFillColor(c, (CGFloat[]){0, 1});
    CGContextFillRect(c, CGRectMake(6, 0, 6, 6));
    CGContextRestoreGState(c);
    CGContextSetFillColor(c, (CGFloat[]){0, 1, 0, 1});
    CGContextFillRect(c, CGRectMake(12, 0, 6, 6));
    CGContextRelease(c);
    REQUIRE(CFDataGetLength(data) > 10);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    for (CFIndex i = 0, n = CFDataGetLength(data); i < n; ++i)
        REQUIRE(printf("%c", bytes[i]) == 1);
    CFRelease(data);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "colors"))
        return draw_pdf();
    if (argc != 1 || test_objects() || test_constants() || test_invalid() ||
        test_ownership() || test_components() || test_bitmap())
        return 1;
    printf("CGCOLOR_OK\n");
    return 0;
}
