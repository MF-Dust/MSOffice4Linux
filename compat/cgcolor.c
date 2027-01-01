// Solid colors and their color spaces. Only framework-owned name pointers
// are recognized. Never try to read an arbitrary CFString as a C string.
#include "coregraphics_internal.h"
#include "cf_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct CGColorSpace {
    struct cf_object base;
    CGColorSpaceModel model;
    CFStringRef name;
};

struct CGColor {
    struct cf_object base;
    CGColorSpaceRef space;
    CGFloat components[4]; // Gray, alpha or red, green, blue, alpha.
};

#define COLOR_NAME(symbol) \
    static const struct __CFString symbol##_name = { \
        .length = sizeof(#symbol) - 1, .byte_count = sizeof(#symbol) - 1, \
        .characters = u"" #symbol, .bytes = #symbol, \
    }; \
    const CFStringRef symbol = &symbol##_name
COLOR_NAME(kCGColorSpaceSRGB);
COLOR_NAME(kCGColorSpaceGenericRGB);
COLOR_NAME(kCGColorSpaceGenericGray);
COLOR_NAME(kCGColorBlack);
COLOR_NAME(kCGColorWhite);
COLOR_NAME(kCGColorClear);
#undef COLOR_NAME

// The context's default paints and device setters need no heap allocation.
static struct CGColorSpace device_gray = {.model = kCGColorSpaceModelMonochrome};
static struct CGColorSpace device_rgb = {.model = kCGColorSpaceModelRGB};
CGColorSpaceRef const cg_device_gray = &device_gray;
CGColorSpaceRef const cg_device_rgb = &device_rgb;

static struct CGColorSpace generic_gray = {
    .model = kCGColorSpaceModelMonochrome, .name = &kCGColorSpaceGenericGray_name,
};
static struct CGColor black = {.space = &generic_gray, .components = {0, 1}};
static struct CGColor white = {.space = &generic_gray, .components = {1, 1}};
static struct CGColor clear = {.space = &generic_gray, .components = {0, 0}};

enum cf_kind cg_constant_kind(CFTypeRef key)
{
    if (key == &black || key == &white || key == &clear)
        return CG_COLOR;
    if (key == &generic_gray || key == cg_device_gray || key == cg_device_rgb)
        return CG_SPACE;
    if (key == kCGColorSpaceSRGB || key == kCGColorSpaceGenericRGB || key == kCGColorSpaceGenericGray ||
        key == kCGColorBlack || key == kCGColorWhite || key == kCGColorClear)
        return CF_STRING;
    return CF_ANY;
}

CGColorRef CGColorGetConstantColor(CFStringRef name)
{
    if (name == kCGColorBlack)
        return &black;
    if (name == kCGColorWhite)
        return &white;
    return name == kCGColorClear ? &clear : NULL;
}

static CGColorSpaceRef create_space(CGColorSpaceModel model, CFStringRef name)
{
    CGColorSpaceRef space = malloc(sizeof(*space));
    if (space) {
        space->model = model;
        space->name = name;
        cf_publish(&space->base, CG_SPACE, NULL);
    }
    return space;
}

CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void)
{
    return create_space(kCGColorSpaceModelRGB, NULL);
}

CGColorSpaceRef CGColorSpaceCreateDeviceGray(void)
{
    return create_space(kCGColorSpaceModelMonochrome, NULL);
}

CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef name)
{
    if (name == kCGColorSpaceSRGB || name == kCGColorSpaceGenericRGB)
        return create_space(kCGColorSpaceModelRGB, name);
    if (name == kCGColorSpaceGenericGray)
        return create_space(kCGColorSpaceModelMonochrome, name);
    return NULL;
}

CGColorSpaceRef CGColorSpaceRetain(CGColorSpaceRef space)
{
    return cf_lookup(space, CG_SPACE, true);
}

void CGColorSpaceRelease(CGColorSpaceRef space)
{
    cf_release(space, CG_SPACE);
}

CFTypeID CGColorSpaceGetTypeID(void)
{
    return CG_SPACE;
}

CGColorSpaceModel CGColorSpaceGetModel(CGColorSpaceRef space)
{
    return cf_lookup(space, CG_SPACE, false) ? space->model : kCGColorSpaceModelUnknown;
}

static size_t channels(CGColorSpaceRef space)
{
    return space->model == kCGColorSpaceModelRGB ? 3 : 1;
}

size_t CGColorSpaceGetNumberOfComponents(CGColorSpaceRef space)
{
    return cf_lookup(space, CG_SPACE, false) ? channels(space) : 0;
}

bool cg_same_color_space(CGColorSpaceRef a, CGColorSpaceRef b)
{
    return a->model == b->model && a->name == b->name;
}

static void finalize_color(void *obj)
{
    CGColorRef color = obj;
    CGColorSpaceRelease(color->space);
}

size_t cg_read_components(CGColorSpaceRef space, const CGFloat *components, CGFloat values[4])
{
    size_t n = CGColorSpaceGetNumberOfComponents(space);
    if ((n != 1 && n != 3) || !components || (n + 1) * sizeof(*components) > UINTPTR_MAX - (uintptr_t)components)
        return 0;
    for (size_t i = 0; i <= n; ++i) {
        if (!isfinite(components[i]))
            return 0;
        values[i] = cg_unit(components[i]);
    }
    return n;
}

CGColorRef CGColorCreate(CGColorSpaceRef space, const CGFloat *components)
{
    CGFloat values[4] = {0};
    if (!cg_read_components(space, components, values) || !CGColorSpaceRetain(space))
        return NULL;
    CGColorRef color = malloc(sizeof(*color));
    if (!color) {
        CGColorSpaceRelease(space);
        return NULL;
    }
    color->space = space;
    memcpy(color->components, values, sizeof(values));
    cf_publish(&color->base, CG_COLOR, finalize_color);
    return color;
}

static CGColorRef named_color(CFStringRef name, const CGFloat *components)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(name);
    CGColorRef color = CGColorCreate(space, components);
    CGColorSpaceRelease(space);
    return color;
}

CGColorRef CGColorCreateGenericGray(CGFloat gray, CGFloat alpha)
{
    return named_color(kCGColorSpaceGenericGray, (CGFloat[]){gray, alpha});
}

CGColorRef CGColorCreateGenericRGB(CGFloat r, CGFloat g, CGFloat b, CGFloat alpha)
{
    return named_color(kCGColorSpaceGenericRGB, (CGFloat[]){r, g, b, alpha});
}

CGColorRef CGColorCreateSRGB(CGFloat r, CGFloat g, CGFloat b, CGFloat alpha)
{
    return named_color(kCGColorSpaceSRGB, (CGFloat[]){r, g, b, alpha});
}

CGColorRef CGColorRetain(CGColorRef color)
{
    return cf_lookup(color, CG_COLOR, true);
}

void CGColorRelease(CGColorRef color)
{
    cf_release(color, CG_COLOR);
}

CFTypeID CGColorGetTypeID(void)
{
    return CG_COLOR;
}

CGColorRef CGColorCreateCopy(CGColorRef color)
{
    // A solid color and its component buffer are immutable.
    return CGColorRetain(color);
}

CGColorRef CGColorCreateCopyWithAlpha(CGColorRef color, CGFloat alpha)
{
    if (!cf_lookup(color, CG_COLOR, false))
        return NULL;
    CGFloat values[4];
    memcpy(values, color->components, sizeof(values));
    values[channels(color->space)] = alpha;
    return CGColorCreate(color->space, values);
}

CGColorSpaceRef CGColorGetColorSpace(CGColorRef color)
{
    return cf_lookup(color, CG_COLOR, false) ? color->space : NULL;
}

size_t CGColorGetNumberOfComponents(CGColorRef color)
{
    return cf_lookup(color, CG_COLOR, false) ? channels(color->space) + 1 : 0;
}

const CGFloat *CGColorGetComponents(CGColorRef color)
{
    return cf_lookup(color, CG_COLOR, false) ? color->components : NULL;
}

CGFloat CGColorGetAlpha(CGColorRef color)
{
    return cf_lookup(color, CG_COLOR, false) ? color->components[channels(color->space)] : 0;
}

bool CGColorEqualToColor(CGColorRef a, CGColorRef b)
{
    if (!cf_lookup(a, CG_COLOR, false) || !cf_lookup(b, CG_COLOR, false) ||
        !cg_same_color_space(a->space, b->space))
        return false;
    // Numeric equality includes alpha and treats the two signed zeros alike.
    size_t n = channels(a->space);
    for (size_t i = 0; i <= n; ++i)
        if (a->components[i] != b->components[i])
            return false;
    return true;
}
