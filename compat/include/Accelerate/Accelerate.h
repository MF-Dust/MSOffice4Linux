// Minimal public C ABI for the vImage operations used by Office.
#pragma once
#include "../CoreGraphics/CoreGraphics.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long vImagePixelCount;
typedef uint32_t vImage_Flags;
typedef long vImage_Error;
typedef uint8_t Pixel_8888[4];
typedef struct vImage_Buffer {
    void *data;
    vImagePixelCount height, width;
    size_t rowBytes;
} vImage_Buffer;

enum {
    kvImageNoFlags = 0,
    kvImageLeaveAlphaUnchanged = 1,
    kvImageCopyInPlace = 2,
    kvImageBackgroundColorFill = 4,
    kvImageEdgeExtend = 8,
    kvImageDoNotTile = 16,
    kvImageHighQualityResampling = 32,
    kvImageTruncateKernel = 64,
    kvImageGetTempBufferSize = 128,
    kvImagePrintDiagnosticsToConsole = 256,
    kvImageNoAllocate = 512,
    kvImageNoError = 0,
    kvImageRoiLargerThanInputBuffer = -21766,
    kvImageInvalidKernelSize = -21767,
    kvImageInvalidEdgeStyle = -21768,
    kvImageInvalidOffset_X = -21769,
    kvImageInvalidOffset_Y = -21770,
    kvImageMemoryAllocationError = -21771,
    kvImageNullPointerArgument = -21772,
    kvImageInvalidParameter = -21773,
    kvImageUnknownFlagsBit = -21775,
    kvImageInvalidRowBytes = -21777,
    kvImageInvalidImageFormat = -21778,
    kvImageOutOfPlaceOperationRequired = -21780,
    kvImageInvalidImageObject = -21781,
    kvImageUnsupportedConversion = -21783,
};

typedef struct vImage_CGImageFormat {
    uint32_t bitsPerComponent, bitsPerPixel;
    CGColorSpaceRef colorSpace;
    CGBitmapInfo bitmapInfo;
    uint32_t version;
    const CGFloat *decode;
    CGColorRenderingIntent renderingIntent;
} vImage_CGImageFormat;
typedef struct vImageConverter *vImageConverterRef;

vImage_Error vImageBuffer_InitWithCGImage(vImage_Buffer *, vImage_CGImageFormat *,
                                          const CGFloat *backgroundColor, CGImageRef, vImage_Flags);
vImageConverterRef vImageConverter_CreateWithCGImageFormat(const vImage_CGImageFormat *src,
                                                          const vImage_CGImageFormat *dst,
                                                          const CGFloat *backgroundColor,
                                                          vImage_Flags flags, vImage_Error *error);
vImage_Error vImageConvert_AnyToAny(vImageConverterRef, const vImage_Buffer *, const vImage_Buffer *,
                                    void *tempBuffer, vImage_Flags);
void vImageConverter_Release(vImageConverterRef);

vImage_Error vImagePremultiplyData_RGBA8888(const vImage_Buffer *, const vImage_Buffer *, vImage_Flags);
vImage_Error vImageUnpremultiplyData_RGBA8888(const vImage_Buffer *, const vImage_Buffer *, vImage_Flags);
vImage_Error vImageVerticalReflect_ARGB8888(const vImage_Buffer *, const vImage_Buffer *, vImage_Flags);
vImage_Error vImageScale_ARGB8888(const vImage_Buffer *, const vImage_Buffer *, void *tempBuffer, vImage_Flags);
vImage_Error vImagePermuteChannels_ARGB8888(const vImage_Buffer *, const vImage_Buffer *,
                                           const uint8_t map[4], vImage_Flags);
vImage_Error vImageHistogramCalculation_ARGB8888(const vImage_Buffer *, vImagePixelCount *[4], vImage_Flags);
vImage_Error vImageBoxConvolve_ARGB8888(const vImage_Buffer *, const vImage_Buffer *, void *tempBuffer,
                                       vImagePixelCount left, vImagePixelCount top,
                                       uint32_t height, uint32_t width, const Pixel_8888 background,
                                       vImage_Flags);
vImage_Error vImageDilate_ARGBFFFF(const vImage_Buffer *, const vImage_Buffer *,
                                 vImagePixelCount, vImagePixelCount, const float *,
                                 vImagePixelCount, vImagePixelCount, vImage_Flags);
#ifdef __cplusplus
}
#endif
