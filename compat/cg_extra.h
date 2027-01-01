// D19 supplemental CoreGraphics exports. Host side only; never include from a
// Darwin guest. All public entry points have C linkage for bindings.cpp.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "include/CoreGraphics/CoreGraphics.h"

#ifdef __cplusplus
extern "C" {
#endif

// Apple CoreGraphics CGBlendMode values (verified against macOS SDK PyObjC
// metadata: SoftLight=8, HardLight=9, PlusDarker=26, PlusLighter=27).
typedef int32_t CGBlendMode;
enum {
    kCGBlendModeNormal = 0,
    kCGBlendModeMultiply = 1,
    kCGBlendModeScreen = 2,
    kCGBlendModeOverlay = 3,
    kCGBlendModeDarken = 4,
    kCGBlendModeLighten = 5,
    kCGBlendModeColorDodge = 6,
    kCGBlendModeColorBurn = 7,
    kCGBlendModeSoftLight = 8,
    kCGBlendModeHardLight = 9,
    kCGBlendModeDifference = 10,
    kCGBlendModeExclusion = 11,
    kCGBlendModeHue = 12,
    kCGBlendModeSaturation = 13,
    kCGBlendModeColor = 14,
    kCGBlendModeLuminosity = 15,
    kCGBlendModeClear = 16,
    kCGBlendModeCopy = 17,
    kCGBlendModeSourceIn = 18,
    kCGBlendModeSourceOut = 19,
    kCGBlendModeSourceAtop = 20,
    kCGBlendModeDestinationOver = 21,
    kCGBlendModeDestinationIn = 22,
    kCGBlendModeDestinationOut = 23,
    kCGBlendModeDestinationAtop = 24,
    kCGBlendModeXOR = 25,
    kCGBlendModePlusDarker = 26,
    kCGBlendModePlusLighter = 27,
};

typedef struct CG_LAYER *CGLayerRef;

CGImageRef CGImageCreateWithJPEGDataProvider(CGDataProviderRef source, const CGFloat *decode,
                                             bool shouldInterpolate, CGColorRenderingIntent intent);
CGImageRef CGImageMaskCreate(size_t width, size_t height, size_t bitsPerComponent,
                             size_t bitsPerPixel, size_t bytesPerRow, CGDataProviderRef provider,
                             const CGFloat decode[], bool shouldInterpolate);
CGImageRef CGImageCreateWithMask(CGImageRef image, CGImageRef mask);
CGImageRef CGImageCreateWithMaskingColors(CGImageRef image, const CGFloat components[]);

CGLayerRef CGLayerCreateWithContext(CGContextRef context, CGSize size, CFDictionaryRef auxiliaryInfo);
CGContextRef CGLayerGetContext(CGLayerRef layer);
void CGLayerRelease(CGLayerRef layer);
void CGContextDrawLayerAtPoint(CGContextRef context, CGPoint point, CGLayerRef layer);
void CGContextDrawLayerInRect(CGContextRef context, CGRect rect, CGLayerRef layer);

void CGContextSetBlendMode(CGContextRef context, CGBlendMode blendMode);
void CGContextReplacePathWithStrokedPath(CGContextRef context);
void CGContextBeginTransparencyLayer(CGContextRef context, CFDictionaryRef auxiliaryInfo);
void CGContextBeginTransparencyLayerWithRect(CGContextRef context, CGRect rect,
                                             CFDictionaryRef auxiliaryInfo);
void CGContextEndTransparencyLayer(CGContextRef context);

CGContextRef CGPDFContextCreateWithURL(CFURLRef url, const CGRect *mediaBox,
                                       CFDictionaryRef auxiliaryInfo);

// Pure C strict JPEG decoder (compat/cg_jpeg.c). Output is malloc-owned
// kCGBitmapByteOrder32Big | kCGImageAlphaNoneSkipLast bytes ([R,G,B,255]).
int cg_decode_jpeg_rgba(const uint8_t *data, size_t size, uint32_t *w, uint32_t *h,
                        uint8_t **out_rgba, size_t *out_stride);

// Host hooks called from weak references in coregraphics.c and cgcontext.c.
// Never exported into a Mach-O .tbd.
bool cg_extra_is_mask(CGImageRef image);
void cg_extra_restore_operator(CGContextRef context);

#ifdef __cplusplus
}
#endif
