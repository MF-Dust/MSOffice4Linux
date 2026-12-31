// Public x86_64 C ABI for images, data sources, destinations and drawing.
#pragma once
#include "../CoreFoundation/CoreFoundation.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CGDataProvider *CGDataProviderRef;
typedef struct CGDataConsumer *CGDataConsumerRef;
typedef struct CGContext *CGContextRef;
typedef struct CGImage *CGImageRef;
typedef void (*CGBitmapContextReleaseDataCallback)(void *releaseInfo, void *data);
typedef void (*CGDataProviderReleaseDataCallback)(void *info, const void *data, size_t size);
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
    kCGColorSpaceModelRGB = 1,
};
typedef int32_t CGPathDrawingMode;
enum { kCGPathFill, kCGPathEOFill, kCGPathStroke, kCGPathFillStroke, kCGPathEOFillStroke };
typedef int32_t CGLineCap;
enum { kCGLineCapButt, kCGLineCapRound, kCGLineCapSquare };
typedef int32_t CGLineJoin;
enum { kCGLineJoinMiter, kCGLineJoinRound, kCGLineJoinBevel };
typedef double CGFloat;
typedef struct CGPoint { CGFloat x, y; } CGPoint;
typedef struct CGSize { CGFloat width, height; } CGSize;
typedef struct CGRect { CGPoint origin; CGSize size; } CGRect;
typedef struct CGAffineTransform { CGFloat a, b, c, d, tx, ty; } CGAffineTransform;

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

extern const CGAffineTransform CGAffineTransformIdentity;
extern const CGRect CGRectZero;
extern const CGRect CGRectNull;
bool CGRectIsNull(CGRect);
bool CGRectIsEmpty(CGRect);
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
CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void);
CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef);
CGColorSpaceRef CGColorSpaceRetain(CGColorSpaceRef);
void CGColorSpaceRelease(CGColorSpaceRef);
CGColorSpaceModel CGColorSpaceGetModel(CGColorSpaceRef);
size_t CGColorSpaceGetNumberOfComponents(CGColorSpaceRef);

CGDataProviderRef CGDataProviderCreateWithData(void *info, const void *data, size_t size,
                                               CGDataProviderReleaseDataCallback releaseData);
CGDataProviderRef CGDataProviderCreateWithCFData(CFDataRef);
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
void CGContextFlush(CGContextRef);
void CGContextSynchronize(CGContextRef);

CGImageRef CGImageCreate(size_t width, size_t height, size_t bitsPerComponent, size_t bitsPerPixel,
                         size_t bytesPerRow, CGColorSpaceRef, CGBitmapInfo, CGDataProviderRef,
                         const CGFloat *decode, bool shouldInterpolate, CGColorRenderingIntent);
CGImageRef CGImageCreateCopy(CGImageRef);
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
