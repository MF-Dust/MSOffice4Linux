// Public x86_64 C ABI for colors, images, data sources, destinations and drawing.
#pragma once
#include "../CoreFoundation/CoreFoundation.h"
#include <stdbool.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CGDataProvider *CGDataProviderRef;
typedef struct CGDataConsumer *CGDataConsumerRef;
typedef struct CGContext *CGContextRef;
typedef struct CGImage *CGImageRef;
typedef const struct CGPath *CGPathRef;
typedef struct CGPath *CGMutablePathRef;
typedef void (*CGBitmapContextReleaseDataCallback)(void *releaseInfo, void *data);
typedef void (*CGDataProviderReleaseDataCallback)(void *info, const void *data, size_t size);
typedef size_t (*CGDataProviderGetBytesCallback)(void *info, void *buffer, size_t count);
typedef off_t (*CGDataProviderSkipForwardCallback)(void *info, off_t count);
typedef void (*CGDataProviderRewindCallback)(void *info);
typedef void (*CGDataProviderReleaseInfoCallback)(void *info);
typedef struct CGDataProviderSequentialCallbacks {
    unsigned int version;
    CGDataProviderGetBytesCallback getBytes;
    CGDataProviderSkipForwardCallback skipForward;
    CGDataProviderRewindCallback rewind;
    CGDataProviderReleaseInfoCallback releaseInfo;
} CGDataProviderSequentialCallbacks;
typedef size_t (*CGDataConsumerPutBytesCallback)(void *info, const void *buffer, size_t count);
typedef void (*CGDataConsumerReleaseInfoCallback)(void *info);
typedef struct CGDataConsumerCallbacks {
    CGDataConsumerPutBytesCallback putBytes;
    CGDataConsumerReleaseInfoCallback releaseConsumer;
} CGDataConsumerCallbacks;
typedef uint32_t CGImageAlphaInfo;
typedef int32_t CGColorSpaceModel;
enum {
    kCGColorSpaceModelUnknown = -1,
    kCGColorSpaceModelMonochrome = 0,
    kCGColorSpaceModelRGB = 1,
};
typedef int32_t CGPathDrawingMode;
enum { kCGPathFill, kCGPathEOFill, kCGPathStroke, kCGPathFillStroke, kCGPathEOFillStroke };
typedef int32_t CGInterpolationQuality;
enum {
    kCGInterpolationDefault,
    kCGInterpolationNone,
    kCGInterpolationLow,
    kCGInterpolationHigh,
    kCGInterpolationMedium = 4,
};
typedef int32_t CGLineCap;
enum { kCGLineCapButt, kCGLineCapRound, kCGLineCapSquare };
typedef int32_t CGLineJoin;
enum { kCGLineJoinMiter, kCGLineJoinRound, kCGLineJoinBevel };
typedef double CGFloat;
typedef struct CGPoint { CGFloat x, y; } CGPoint;
typedef struct CGSize { CGFloat width, height; } CGSize;
typedef struct CGRect { CGPoint origin; CGSize size; } CGRect;
typedef struct CGAffineTransform { CGFloat a, b, c, d, tx, ty; } CGAffineTransform;

typedef int32_t CGPathElementType;
enum {
    kCGPathElementMoveToPoint,
    kCGPathElementAddLineToPoint,
    kCGPathElementAddQuadCurveToPoint,
    kCGPathElementAddCurveToPoint,
    kCGPathElementCloseSubpath,
};
typedef struct CGPathElement {
    CGPathElementType type;
    CGPoint *points;
} CGPathElement;
typedef void (*CGPathApplierFunction)(void *info, const CGPathElement *element);

static inline CGPoint CGPointMake(CGFloat x, CGFloat y)
{
    CGPoint point = {x, y};
    return point;
}

static inline CGSize CGSizeMake(CGFloat width, CGFloat height)
{
    CGSize size = {width, height};
    return size;
}

static inline CGRect CGRectMake(CGFloat x, CGFloat y, CGFloat width, CGFloat height)
{
    CGRect rect = {{x, y}, {width, height}};
    return rect;
}

static inline CGAffineTransform CGAffineTransformMake(CGFloat a, CGFloat b, CGFloat c,
                                                       CGFloat d, CGFloat tx, CGFloat ty)
{
    CGAffineTransform t = {a, b, c, d, tx, ty};
    return t;
}

static inline CGPoint CGPointApplyAffineTransform(CGPoint p, CGAffineTransform t)
{
    CGPoint out = {p.x * t.a + p.y * t.c + t.tx, p.x * t.b + p.y * t.d + t.ty};
    return out;
}

static inline CGSize CGSizeApplyAffineTransform(CGSize s, CGAffineTransform t)
{
    CGSize out = {s.width * t.a + s.height * t.c, s.width * t.b + s.height * t.d};
    return out;
}

extern const CGPoint CGPointZero;
extern const CGSize CGSizeZero;
extern const CGRect CGRectZero;
extern const CGRect CGRectNull;
extern const CGRect CGRectInfinite;
CFDictionaryRef CGRectCreateDictionaryRepresentation(CGRect);
bool CGRectMakeWithDictionaryRepresentation(CFDictionaryRef, CGRect *);
CGFloat CGRectGetMinX(CGRect);
CGFloat CGRectGetMidX(CGRect);
CGFloat CGRectGetMaxX(CGRect);
CGFloat CGRectGetMinY(CGRect);
CGFloat CGRectGetMidY(CGRect);
CGFloat CGRectGetMaxY(CGRect);
CGFloat CGRectGetWidth(CGRect);
CGFloat CGRectGetHeight(CGRect);
bool CGRectIsNull(CGRect);
bool CGRectIsEmpty(CGRect);
bool CGRectIsInfinite(CGRect);
bool CGRectEqualToRect(CGRect, CGRect);
bool CGRectContainsPoint(CGRect, CGPoint);
bool CGRectContainsRect(CGRect, CGRect);
bool CGRectIntersectsRect(CGRect, CGRect);
CGRect CGRectStandardize(CGRect);
CGRect CGRectInset(CGRect, CGFloat dx, CGFloat dy);
CGRect CGRectOffset(CGRect, CGFloat dx, CGFloat dy);
CGRect CGRectIntegral(CGRect);
CGRect CGRectIntersection(CGRect, CGRect);
CGRect CGRectUnion(CGRect, CGRect);

extern const CGAffineTransform CGAffineTransformIdentity;
CGAffineTransform CGAffineTransformMakeTranslation(CGFloat tx, CGFloat ty);
CGAffineTransform CGAffineTransformMakeScale(CGFloat sx, CGFloat sy);
CGAffineTransform CGAffineTransformMakeRotation(CGFloat angle);
CGAffineTransform CGAffineTransformTranslate(CGAffineTransform, CGFloat tx, CGFloat ty);
CGAffineTransform CGAffineTransformScale(CGAffineTransform, CGFloat sx, CGFloat sy);
CGAffineTransform CGAffineTransformRotate(CGAffineTransform, CGFloat angle);
CGAffineTransform CGAffineTransformConcat(CGAffineTransform, CGAffineTransform);
CGAffineTransform CGAffineTransformInvert(CGAffineTransform);
bool CGAffineTransformEqualToTransform(CGAffineTransform, CGAffineTransform);
CGRect CGRectApplyAffineTransform(CGRect, CGAffineTransform);

typedef struct CGColorSpace *CGColorSpaceRef;
typedef struct CGColor *CGColorRef;
typedef struct CGGradient *CGGradientRef;
typedef uint32_t CGGradientDrawingOptions;
enum {
    kCGGradientDrawsBeforeStartLocation = 1 << 0,
    kCGGradientDrawsAfterEndLocation = 1 << 1,
};
typedef uint32_t CGBitmapInfo;
typedef int32_t CGColorRenderingIntent;
enum {
    kCGRenderingIntentDefault = 0,
    kCGRenderingIntentAbsoluteColorimetric = 1,
    kCGRenderingIntentRelativeColorimetric = 2,
    kCGRenderingIntentPerceptual = 3,
    kCGRenderingIntentSaturation = 4,
    kCGImageAlphaNone = 0,
    kCGImageAlphaPremultipliedLast = 1,
    kCGImageAlphaPremultipliedFirst = 2,
    kCGImageAlphaLast = 3,
    kCGImageAlphaFirst = 4,
    kCGImageAlphaNoneSkipLast = 5,
    kCGImageAlphaNoneSkipFirst = 6,
    kCGImageAlphaOnly = 7,
    kCGBitmapAlphaInfoMask = 0x1f,
    kCGBitmapFloatComponents = 0x100,
    kCGBitmapByteOrderMask = 0x7000,
    kCGBitmapByteOrderDefault = 0,
    kCGBitmapByteOrder16Little = 0x1000,
    kCGBitmapByteOrder32Little = 0x2000,
    kCGBitmapByteOrder16Big = 0x3000,
    kCGBitmapByteOrder32Big = 0x4000,
    kCGBitmapByteOrder32Host = kCGBitmapByteOrder32Little,
};

extern const CFStringRef kCGColorSpaceSRGB;
extern const CFStringRef kCGColorSpaceGenericRGB;
extern const CFStringRef kCGColorSpaceGenericGray;
CGColorSpaceRef CGColorSpaceCreateDeviceGray(void);
CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void);
CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef);
CGColorSpaceRef CGColorSpaceRetain(CGColorSpaceRef);
void CGColorSpaceRelease(CGColorSpaceRef);
CFTypeID CGColorSpaceGetTypeID(void);
CGColorSpaceModel CGColorSpaceGetModel(CGColorSpaceRef);
size_t CGColorSpaceGetNumberOfComponents(CGColorSpaceRef);

extern const CFStringRef kCGColorBlack;
extern const CFStringRef kCGColorWhite;
extern const CFStringRef kCGColorClear;
CGColorRef CGColorGetConstantColor(CFStringRef name);
CGColorRef CGColorCreate(CGColorSpaceRef, const CGFloat *components);
CGColorRef CGColorCreateGenericGray(CGFloat gray, CGFloat alpha);
CGColorRef CGColorCreateGenericRGB(CGFloat red, CGFloat green, CGFloat blue, CGFloat alpha);
CGColorRef CGColorCreateSRGB(CGFloat red, CGFloat green, CGFloat blue, CGFloat alpha);
CGColorRef CGColorCreateCopy(CGColorRef);
CGColorRef CGColorCreateCopyWithAlpha(CGColorRef, CGFloat alpha);
CGColorRef CGColorRetain(CGColorRef);
void CGColorRelease(CGColorRef);
CFTypeID CGColorGetTypeID(void);
CGColorSpaceRef CGColorGetColorSpace(CGColorRef);
size_t CGColorGetNumberOfComponents(CGColorRef);
const CGFloat *CGColorGetComponents(CGColorRef);
CGFloat CGColorGetAlpha(CGColorRef);
bool CGColorEqualToColor(CGColorRef, CGColorRef);

CGGradientRef CGGradientCreateWithColorComponents(CGColorSpaceRef, const CGFloat *components,
                                                  const CGFloat *locations, size_t count);
CGGradientRef CGGradientRetain(CGGradientRef);
void CGGradientRelease(CGGradientRef);
CFTypeID CGGradientGetTypeID(void);

CGDataProviderRef CGDataProviderCreateWithData(void *info, const void *data, size_t size,
                                               CGDataProviderReleaseDataCallback releaseData);
CGDataProviderRef CGDataProviderCreateWithCFData(CFDataRef);
CGDataProviderRef CGDataProviderCreateWithFilename(const char *filename);
CGDataProviderRef CGDataProviderCreateWithURL(CFURLRef);
CGDataProviderRef CGDataProviderCreateSequential(void *info, const CGDataProviderSequentialCallbacks *);
CFDataRef CGDataProviderCopyData(CGDataProviderRef);
CGDataProviderRef CGDataProviderRetain(CGDataProviderRef);
void CGDataProviderRelease(CGDataProviderRef);

CGDataConsumerRef CGDataConsumerCreate(void *info, const CGDataConsumerCallbacks *);
CGDataConsumerRef CGDataConsumerCreateWithCFData(CFMutableDataRef);
CGDataConsumerRef CGDataConsumerRetain(CGDataConsumerRef);
void CGDataConsumerRelease(CGDataConsumerRef);
CFTypeID CGDataConsumerGetTypeID(void);

CGContextRef CGBitmapContextCreate(void *data, size_t width, size_t height, size_t bitsPerComponent,
                                   size_t bytesPerRow, CGColorSpaceRef, CGBitmapInfo);
CGContextRef CGBitmapContextCreateWithData(void *data, size_t width, size_t height, size_t bitsPerComponent,
                                           size_t bytesPerRow, CGColorSpaceRef, CGBitmapInfo,
                                           CGBitmapContextReleaseDataCallback, void *releaseInfo);
CGImageRef CGBitmapContextCreateImage(CGContextRef);
void *CGBitmapContextGetData(CGContextRef);
size_t CGBitmapContextGetWidth(CGContextRef);
size_t CGBitmapContextGetHeight(CGContextRef);
size_t CGBitmapContextGetBitsPerComponent(CGContextRef);
size_t CGBitmapContextGetBitsPerPixel(CGContextRef);
size_t CGBitmapContextGetBytesPerRow(CGContextRef);
CGColorSpaceRef CGBitmapContextGetColorSpace(CGContextRef);
CGBitmapInfo CGBitmapContextGetBitmapInfo(CGContextRef);
CGImageAlphaInfo CGBitmapContextGetAlphaInfo(CGContextRef);

CGContextRef CGPDFContextCreate(CGDataConsumerRef, const CGRect *mediaBox, CFDictionaryRef auxiliaryInfo);
void CGPDFContextBeginPage(CGContextRef, CFDictionaryRef pageInfo);
void CGPDFContextEndPage(CGContextRef);
void CGPDFContextClose(CGContextRef);
CGContextRef CGContextRetain(CGContextRef);
void CGContextRelease(CGContextRef);
CFTypeID CGContextGetTypeID(void);
void CGContextBeginPage(CGContextRef, const CGRect *mediaBox);
void CGContextEndPage(CGContextRef);
void CGContextSaveGState(CGContextRef);
void CGContextRestoreGState(CGContextRef);
CGAffineTransform CGContextGetCTM(CGContextRef);
void CGContextConcatCTM(CGContextRef, CGAffineTransform);
void CGContextTranslateCTM(CGContextRef, CGFloat tx, CGFloat ty);
void CGContextScaleCTM(CGContextRef, CGFloat sx, CGFloat sy);
void CGContextRotateCTM(CGContextRef, CGFloat angle);
void CGContextSetAlpha(CGContextRef, CGFloat alpha);
CGInterpolationQuality CGContextGetInterpolationQuality(CGContextRef);
void CGContextSetInterpolationQuality(CGContextRef, CGInterpolationQuality);
void CGContextSetFillColorSpace(CGContextRef, CGColorSpaceRef);
void CGContextSetStrokeColorSpace(CGContextRef, CGColorSpaceRef);
void CGContextSetFillColor(CGContextRef, const CGFloat *components);
void CGContextSetStrokeColor(CGContextRef, const CGFloat *components);
void CGContextSetFillColorWithColor(CGContextRef, CGColorRef);
void CGContextSetStrokeColorWithColor(CGContextRef, CGColorRef);
void CGContextSetGrayFillColor(CGContextRef, CGFloat gray, CGFloat alpha);
void CGContextSetRGBFillColor(CGContextRef, CGFloat red, CGFloat green, CGFloat blue, CGFloat alpha);
void CGContextSetGrayStrokeColor(CGContextRef, CGFloat gray, CGFloat alpha);
void CGContextSetRGBStrokeColor(CGContextRef, CGFloat red, CGFloat green, CGFloat blue, CGFloat alpha);
void CGContextSetLineWidth(CGContextRef, CGFloat width);
void CGContextSetLineCap(CGContextRef, CGLineCap);
void CGContextSetLineJoin(CGContextRef, CGLineJoin);
void CGContextSetMiterLimit(CGContextRef, CGFloat limit);
void CGContextSetLineDash(CGContextRef, CGFloat phase, const CGFloat *lengths, size_t count);
void CGContextSetShouldAntialias(CGContextRef, bool);
void CGContextSetAllowsAntialiasing(CGContextRef, bool);
void CGContextBeginPath(CGContextRef);
bool CGContextIsPathEmpty(CGContextRef);
void CGContextMoveToPoint(CGContextRef, CGFloat x, CGFloat y);
void CGContextAddLineToPoint(CGContextRef, CGFloat x, CGFloat y);
void CGContextAddLines(CGContextRef, const CGPoint *points, size_t count);
void CGContextAddRect(CGContextRef, CGRect);
void CGContextAddPath(CGContextRef, CGPathRef);
void CGContextAddQuadCurveToPoint(CGContextRef, CGFloat cpx, CGFloat cpy, CGFloat x, CGFloat y);
void CGContextAddCurveToPoint(CGContextRef, CGFloat cp1x, CGFloat cp1y, CGFloat cp2x, CGFloat cp2y,
                              CGFloat x, CGFloat y);
void CGContextAddArc(CGContextRef, CGFloat x, CGFloat y, CGFloat radius, CGFloat start, CGFloat end, int clockwise);
void CGContextAddArcToPoint(CGContextRef, CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat radius);
void CGContextAddEllipseInRect(CGContextRef, CGRect);
void CGContextFillEllipseInRect(CGContextRef, CGRect);
void CGContextStrokeEllipseInRect(CGContextRef, CGRect);
void CGContextClosePath(CGContextRef);
void CGContextDrawPath(CGContextRef, CGPathDrawingMode);
void CGContextFillPath(CGContextRef);
void CGContextEOFillPath(CGContextRef);
void CGContextStrokePath(CGContextRef);
void CGContextStrokeRect(CGContextRef, CGRect);
void CGContextStrokeRectWithWidth(CGContextRef, CGRect, CGFloat width);
void CGContextStrokeLineSegments(CGContextRef, const CGPoint *points, size_t count);
void CGContextClip(CGContextRef);
void CGContextEOClip(CGContextRef);
void CGContextClipToRect(CGContextRef, CGRect);
void CGContextClipToRects(CGContextRef, const CGRect *rects, size_t count);
CGRect CGContextGetClipBoundingBox(CGContextRef);
void CGContextFillRect(CGContextRef, CGRect);
void CGContextClearRect(CGContextRef, CGRect);
void CGContextDrawImage(CGContextRef, CGRect, CGImageRef);
void CGContextDrawLinearGradient(CGContextRef, CGGradientRef, CGPoint start, CGPoint end,
                                 CGGradientDrawingOptions);
void CGContextDrawRadialGradient(CGContextRef, CGGradientRef, CGPoint startCenter, CGFloat startRadius,
                                 CGPoint endCenter, CGFloat endRadius, CGGradientDrawingOptions);
void CGContextFlush(CGContextRef);
void CGContextSynchronize(CGContextRef);

CGMutablePathRef CGPathCreateMutable(void);
CGMutablePathRef CGPathCreateMutableCopy(CGPathRef);
CGPathRef CGPathCreateCopy(CGPathRef);
CGPathRef CGPathCreateCopyByTransformingPath(CGPathRef, const CGAffineTransform *);
CGMutablePathRef CGPathCreateMutableCopyByTransformingPath(CGPathRef, const CGAffineTransform *);
CGPathRef CGPathCreateCopyByDashingPath(CGPathRef, const CGAffineTransform *, CGFloat,
                                        const CGFloat *, size_t);
CGPathRef CGPathCreateCopyByStrokingPath(CGPathRef, const CGAffineTransform *, CGFloat,
                                         CGLineCap, CGLineJoin, CGFloat);
CGPathRef CGPathCreateWithRect(CGRect, const CGAffineTransform *);
CGPathRef CGPathCreateWithEllipseInRect(CGRect, const CGAffineTransform *);
CGPathRef CGPathCreateWithRoundedRect(CGRect, CGFloat, CGFloat, const CGAffineTransform *);
CGPathRef CGPathRetain(CGPathRef);
void CGPathRelease(CGPathRef);
CFTypeID CGPathGetTypeID(void);
bool CGPathEqualToPath(CGPathRef, CGPathRef);
CGRect CGPathGetBoundingBox(CGPathRef);
CGRect CGPathGetPathBoundingBox(CGPathRef);
CGPoint CGPathGetCurrentPoint(CGPathRef);
bool CGPathIsEmpty(CGPathRef);
bool CGPathIsRect(CGPathRef, CGRect *);
void CGPathApply(CGPathRef, void *, CGPathApplierFunction);
bool CGPathContainsPoint(CGPathRef, const CGAffineTransform *, CGPoint, bool);
void CGPathMoveToPoint(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat);
void CGPathAddLineToPoint(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat);
void CGPathAddQuadCurveToPoint(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat, CGFloat, CGFloat);
void CGPathAddCurveToPoint(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat, CGFloat, CGFloat,
                           CGFloat, CGFloat);
void CGPathCloseSubpath(CGMutablePathRef);
void CGPathAddLines(CGMutablePathRef, const CGAffineTransform *, const CGPoint *, size_t);
void CGPathAddRect(CGMutablePathRef, const CGAffineTransform *, CGRect);
void CGPathAddRects(CGMutablePathRef, const CGAffineTransform *, const CGRect *, size_t);
void CGPathAddRoundedRect(CGMutablePathRef, const CGAffineTransform *, CGRect, CGFloat, CGFloat);
void CGPathAddArc(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat, CGFloat, CGFloat, CGFloat, bool);
void CGPathAddRelativeArc(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat, CGFloat, CGFloat, CGFloat);
void CGPathAddArcToPoint(CGMutablePathRef, const CGAffineTransform *, CGFloat, CGFloat, CGFloat, CGFloat, CGFloat);
void CGPathAddEllipseInRect(CGMutablePathRef, const CGAffineTransform *, CGRect);
void CGPathAddPath(CGMutablePathRef, const CGAffineTransform *, CGPathRef);
size_t CGPathGetNumberOfElements(CGPathRef);
size_t CGPathGetNumberOfPoints(CGPathRef);

CGImageRef CGImageCreate(size_t width, size_t height, size_t bitsPerComponent, size_t bitsPerPixel,
                         size_t bytesPerRow, CGColorSpaceRef, CGBitmapInfo, CGDataProviderRef,
                         const CGFloat *decode, bool shouldInterpolate, CGColorRenderingIntent);
CGImageRef CGImageCreateWithPNGDataProvider(CGDataProviderRef source, const CGFloat *decode,
                                           bool shouldInterpolate, CGColorRenderingIntent intent);
CGImageRef CGImageCreateCopy(CGImageRef);
CGImageRef CGImageCreateWithImageInRect(CGImageRef image, CGRect rect);
CGImageRef CGImageRetain(CGImageRef);
void CGImageRelease(CGImageRef);
size_t CGImageGetWidth(CGImageRef);
size_t CGImageGetHeight(CGImageRef);
size_t CGImageGetBitsPerComponent(CGImageRef);
size_t CGImageGetBitsPerPixel(CGImageRef);
size_t CGImageGetBytesPerRow(CGImageRef);
CGColorSpaceRef CGImageGetColorSpace(CGImageRef);
CGBitmapInfo CGImageGetBitmapInfo(CGImageRef);
CGImageAlphaInfo CGImageGetAlphaInfo(CGImageRef);
CGDataProviderRef CGImageGetDataProvider(CGImageRef);
const CGFloat *CGImageGetDecode(CGImageRef);
bool CGImageGetShouldInterpolate(CGImageRef);
CGColorRenderingIntent CGImageGetRenderingIntent(CGImageRef);
bool CGImageIsMask(CGImageRef);

#ifdef __cplusplus
}
#endif
