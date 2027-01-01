#include "bindings.h"
#include "include/Accelerate/Accelerate.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace {
// Darwin x86_64 and Linux x86_64 use the same protection bits but different
// anonymous mapping flags. Only accept private anonymous mappings for now.
void *guest_mmap(void *addr, size_t len, int prot, int flags, int fd, int64_t offset) {
    constexpr int darwin_private_anon = 0x0002 | 0x1000;
    if (flags != darwin_private_anon || fd != -1 || offset != 0 ||
        (prot & ~(PROT_READ | PROT_WRITE))) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    return mmap(addr, len, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

int guest_madvise(void *addr, size_t len, int advice) {
    // Darwin's DONTNEED is a hint. Linux MADV_DONTNEED discards page contents.
    constexpr int darwin_dontneed = 4;
    auto page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
    auto start = reinterpret_cast<uintptr_t>(addr);
    if (advice != darwin_dontneed || len > UINTPTR_MAX - start) {
        errno = EINVAL;
        return -1;
    }
    if (!len)
        return 0;
    auto offset = start % page;
    return madvise(reinterpret_cast<void *>(start - offset), len + offset, MADV_COLD);
}

void *checked_copy(void *out, const void *in, size_t count, size_t capacity) {
    if (count > capacity)
        std::abort();
    return std::memcpy(out, in, count);
}

void *checked_fill(void *out, int value, size_t count, size_t capacity) {
    if (count > capacity)
        std::abort();
    return std::memset(out, value, count);
}

// Darwin Clang lowers large zero initializers to __bzero at -O2.
void guest_bzero(void *out, size_t count) {
    if (count)
        std::memset(out, 0, count);
}

[[noreturn]] void unexpected_lazy_bind() {
    std::fputs("macho-run: reached an unresolved lazy stub\n", stderr);
    std::abort();
}

uintptr_t guest_stack_guard() {
    static uintptr_t guard;
    if (getentropy(&guard, sizeof(guard)) != 0) {
        std::perror("macho-run: initializing stack guard");
        std::exit(126);
    }
    return reinterpret_cast<uintptr_t>(&guard);
}

// Resolve by install name AND exact Mach-O symbol. Never forward an arbitrary
// guest name to the host dynamic linker.
constexpr auto system_lib = "/usr/lib/libSystem.B.dylib";
constexpr auto accelerate = "/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate";
constexpr auto core_foundation = "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation";
constexpr auto graphics = "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics";
struct Binding {
    const char *library;
    const char *symbol;
    uintptr_t address;
};

#define BIND(lib, name, addr) {lib, name, reinterpret_cast<uintptr_t>(addr)}
#define SYSTEM(fn) BIND(system_lib, "_" #fn, &fn)
#define VIMAGE(fn) BIND(accelerate, "_" #fn, &fn)
#define CORE_FOUNDATION(fn) BIND(core_foundation, "_" #fn, &fn)
#define GRAPHICS(fn) BIND(graphics, "_" #fn, &fn)
const Binding bindings[] = {
    BIND(system_lib, "dyld_stub_binder", &unexpected_lazy_bind),
    {system_lib, "___stack_chk_guard", guest_stack_guard()},
    BIND(system_lib, "___stack_chk_fail", &std::abort),
    BIND(system_lib, "___memcpy_chk", &checked_copy),
    BIND(system_lib, "___memset_chk", &checked_fill),
    BIND(system_lib, "___bzero", &guest_bzero),
    BIND(system_lib, "_bzero", &guest_bzero),
    // Guest code must treat FILE as opaque and use the bound stdio calls.
    BIND(system_lib, "___stdoutp", &stdout),
    BIND(system_lib, "___stderrp", &stderr),
    BIND(system_lib, "_mmap", &guest_mmap),
    BIND(system_lib, "_madvise", &guest_madvise),
    SYSTEM(munmap), SYSTEM(malloc), SYSTEM(calloc), SYSTEM(free),
    SYSTEM(memcmp), SYSTEM(memcpy), SYSTEM(memset), SYSTEM(strcmp),
    SYSTEM(printf), SYSTEM(fprintf), SYSTEM(puts), SYSTEM(perror), SYSTEM(setvbuf),
    CORE_FOUNDATION(CFRetain), CORE_FOUNDATION(CFRelease),
    CORE_FOUNDATION(CFGetRetainCount), CORE_FOUNDATION(CFGetTypeID),
    CORE_FOUNDATION(CFEqual), CORE_FOUNDATION(CFCopyDescription),
    CORE_FOUNDATION(kCFBooleanTrue), CORE_FOUNDATION(kCFBooleanFalse),
    CORE_FOUNDATION(CFBooleanGetTypeID), CORE_FOUNDATION(CFBooleanGetValue),
    CORE_FOUNDATION(kCFNumberNaN), CORE_FOUNDATION(kCFNumberPositiveInfinity), CORE_FOUNDATION(kCFNumberNegativeInfinity),
    CORE_FOUNDATION(CFNumberGetTypeID), CORE_FOUNDATION(CFNumberCreate), CORE_FOUNDATION(CFNumberGetType),
    CORE_FOUNDATION(CFNumberGetByteSize), CORE_FOUNDATION(CFNumberIsFloatType), CORE_FOUNDATION(CFNumberGetValue),
    CORE_FOUNDATION(CFNumberCompare),
    CORE_FOUNDATION(CFUUIDGetTypeID), CORE_FOUNDATION(CFUUIDCreate), CORE_FOUNDATION(CFUUIDCreateFromUUIDBytes),
    CORE_FOUNDATION(CFUUIDGetConstantUUIDWithBytes), CORE_FOUNDATION(CFUUIDGetUUIDBytes),
    CORE_FOUNDATION(CFUUIDCreateFromString), CORE_FOUNDATION(CFUUIDCreateString),
    CORE_FOUNDATION(kCFAbsoluteTimeIntervalSince1970), CORE_FOUNDATION(kCFAbsoluteTimeIntervalSince1904),
    CORE_FOUNDATION(CFAbsoluteTimeGetCurrent), CORE_FOUNDATION(CFDateGetTypeID), CORE_FOUNDATION(CFDateCreate),
    CORE_FOUNDATION(CFDateGetAbsoluteTime), CORE_FOUNDATION(CFDateGetTimeIntervalSinceDate), CORE_FOUNDATION(CFDateCompare),
    CORE_FOUNDATION(CFTimeZoneGetTypeID), CORE_FOUNDATION(CFTimeZoneCopySystem),
    CORE_FOUNDATION(CFTimeZoneCopyDefault), CORE_FOUNDATION(CFTimeZoneCreateWithTimeIntervalFromGMT),
    CORE_FOUNDATION(CFTimeZoneCreateWithName), CORE_FOUNDATION(CFTimeZoneGetName),
    CORE_FOUNDATION(CFTimeZoneGetSecondsFromGMT), CORE_FOUNDATION(CFTimeZoneIsDaylightSavingTime),
    CORE_FOUNDATION(CFTimeZoneGetDaylightSavingTimeOffset), CORE_FOUNDATION(CFTimeZoneGetNextDaylightSavingTimeTransition),
    CORE_FOUNDATION(kCFTypeArrayCallBacks),
    CORE_FOUNDATION(CFArrayGetTypeID), CORE_FOUNDATION(CFArrayCreate), CORE_FOUNDATION(CFArrayCreateCopy),
    CORE_FOUNDATION(CFArrayCreateMutable), CORE_FOUNDATION(CFArrayCreateMutableCopy),
    CORE_FOUNDATION(CFArrayGetCount), CORE_FOUNDATION(CFArrayGetValueAtIndex), CORE_FOUNDATION(CFArrayGetValues),
    CORE_FOUNDATION(CFArrayGetFirstIndexOfValue), CORE_FOUNDATION(CFArrayContainsValue),
    CORE_FOUNDATION(CFArrayApplyFunction), CORE_FOUNDATION(CFArrayBSearchValues),
    CORE_FOUNDATION(CFArrayAppendValue), CORE_FOUNDATION(CFArrayAppendArray),
    CORE_FOUNDATION(CFArrayInsertValueAtIndex), CORE_FOUNDATION(CFArraySetValueAtIndex),
    CORE_FOUNDATION(CFArrayRemoveValueAtIndex), CORE_FOUNDATION(CFArrayRemoveAllValues),
    CORE_FOUNDATION(CFArraySortValues),
    CORE_FOUNDATION(CFHash), CORE_FOUNDATION(kCFTypeDictionaryKeyCallBacks),
    CORE_FOUNDATION(kCFTypeDictionaryValueCallBacks), CORE_FOUNDATION(kCFCopyStringDictionaryKeyCallBacks),
    CORE_FOUNDATION(CFDictionaryGetTypeID), CORE_FOUNDATION(CFDictionaryCreate),
    CORE_FOUNDATION(CFDictionaryCreateCopy), CORE_FOUNDATION(CFDictionaryCreateMutable),
    CORE_FOUNDATION(CFDictionaryCreateMutableCopy), CORE_FOUNDATION(CFDictionaryGetCount),
    CORE_FOUNDATION(CFDictionaryGetCountOfKey), CORE_FOUNDATION(CFDictionaryGetCountOfValue),
    CORE_FOUNDATION(CFDictionaryContainsKey), CORE_FOUNDATION(CFDictionaryContainsValue),
    CORE_FOUNDATION(CFDictionaryGetValue), CORE_FOUNDATION(CFDictionaryGetValueIfPresent),
    CORE_FOUNDATION(CFDictionaryGetKeysAndValues), CORE_FOUNDATION(CFDictionaryApplyFunction),
    CORE_FOUNDATION(CFDictionaryAddValue), CORE_FOUNDATION(CFDictionaryReplaceValue),
    CORE_FOUNDATION(CFDictionarySetValue), CORE_FOUNDATION(CFDictionaryRemoveValue),
    CORE_FOUNDATION(CFDictionaryRemoveAllValues),
    CORE_FOUNDATION(kCFAllocatorDefault), CORE_FOUNDATION(kCFAllocatorSystemDefault),
    CORE_FOUNDATION(kCFAllocatorMalloc), CORE_FOUNDATION(kCFAllocatorNull),
    CORE_FOUNDATION(CFAllocatorGetDefault), CORE_FOUNDATION(CFAllocatorAllocate),
    CORE_FOUNDATION(CFAllocatorDeallocate), CORE_FOUNDATION(CFDataGetTypeID),
    CORE_FOUNDATION(CFDataCreate), CORE_FOUNDATION(CFDataCreateCopy),
    CORE_FOUNDATION(CFDataCreateWithBytesNoCopy), CORE_FOUNDATION(CFDataGetLength),
    CORE_FOUNDATION(CFDataGetBytePtr), CORE_FOUNDATION(CFDataGetBytes),
    CORE_FOUNDATION(CFDataCreateMutable), CORE_FOUNDATION(CFDataCreateMutableCopy),
    CORE_FOUNDATION(CFDataGetMutableBytePtr), CORE_FOUNDATION(CFDataSetLength),
    CORE_FOUNDATION(CFDataIncreaseLength), CORE_FOUNDATION(CFDataAppendBytes),
    CORE_FOUNDATION(CFDataReplaceBytes), CORE_FOUNDATION(CFDataDeleteBytes),
    CORE_FOUNDATION(CFStringGetTypeID), CORE_FOUNDATION(CFStringCreateWithCharacters),
    CORE_FOUNDATION(CFStringGetSystemEncoding), CORE_FOUNDATION(CFStringCreateWithPascalString),
    CORE_FOUNDATION(CFStringCreateCopy), CORE_FOUNDATION(CFStringCreateWithSubstring),
    CORE_FOUNDATION(CFStringCreateWithBytes), CORE_FOUNDATION(CFStringCreateWithCString),
    CORE_FOUNDATION(CFStringCreateExternalRepresentation),
    CORE_FOUNDATION(CFStringCreateFromExternalRepresentation),
    CORE_FOUNDATION(CFStringCreateWithFileSystemRepresentation), CORE_FOUNDATION(CFStringGetLength),
    CORE_FOUNDATION(CFStringGetCharacterAtIndex), CORE_FOUNDATION(CFStringGetCharacters),
    CORE_FOUNDATION(CFStringGetCharactersPtr), CORE_FOUNDATION(CFStringGetBytes),
    CORE_FOUNDATION(CFStringGetIntValue), CORE_FOUNDATION(CFStringGetDoubleValue),
    CORE_FOUNDATION(CFStringCompare), CORE_FOUNDATION(CFStringCompareWithOptions),
    CORE_FOUNDATION(CFStringHasPrefix), CORE_FOUNDATION(CFStringHasSuffix),
    CORE_FOUNDATION(CFStringFindWithOptions), CORE_FOUNDATION(CFStringFind),
    CORE_FOUNDATION(CFStringCreateArrayWithFindResults),
    CORE_FOUNDATION(CFStringCreateArrayBySeparatingStrings), CORE_FOUNDATION(CFStringCreateByCombiningStrings),
    CORE_FOUNDATION(CFStringGetMaximumSizeForEncoding),
    CORE_FOUNDATION(CFStringGetPascalString),
    CORE_FOUNDATION(CFStringGetCStringPtr), CORE_FOUNDATION(CFStringGetCString),
    CORE_FOUNDATION(CFStringGetMaximumSizeOfFileSystemRepresentation),
    CORE_FOUNDATION(CFStringGetFileSystemRepresentation),
    CORE_FOUNDATION(CFURLGetTypeID), CORE_FOUNDATION(CFURLCreateFromFileSystemRepresentation),
    CORE_FOUNDATION(CFURLCreateFromFileSystemRepresentationRelativeToBase),
    CORE_FOUNDATION(CFURLCreateWithFileSystemPath), CORE_FOUNDATION(CFURLCreateWithFileSystemPathRelativeToBase),
    CORE_FOUNDATION(CFURLCreateWithString), CORE_FOUNDATION(CFURLCreateAbsoluteURLWithBytes),
    CORE_FOUNDATION(CFURLGetBaseURL), CORE_FOUNDATION(CFURLGetString), CORE_FOUNDATION(CFURLCopyScheme),
    CORE_FOUNDATION(CFURLCopyPath), CORE_FOUNDATION(CFURLHasDirectoryPath),
    CORE_FOUNDATION(CFURLCopyLastPathComponent), CORE_FOUNDATION(CFURLCopyPathExtension),
    CORE_FOUNDATION(CFURLCreateCopyAppendingPathComponent), CORE_FOUNDATION(CFURLCreateCopyDeletingLastPathComponent),
    CORE_FOUNDATION(CFURLCreateCopyAppendingPathExtension), CORE_FOUNDATION(CFURLCreateCopyDeletingPathExtension),
    CORE_FOUNDATION(CFURLCopyAbsoluteURL), CORE_FOUNDATION(CFURLCopyFileSystemPath),
    CORE_FOUNDATION(CFURLGetFileSystemRepresentation),
    GRAPHICS(kCGColorSpaceSRGB), GRAPHICS(kCGColorSpaceGenericRGB), GRAPHICS(kCGColorSpaceGenericGray),
    GRAPHICS(CGColorSpaceCreateDeviceGray), GRAPHICS(CGColorSpaceGetTypeID),
    GRAPHICS(CGColorSpaceCreateDeviceRGB), GRAPHICS(CGColorSpaceCreateWithName),
    GRAPHICS(CGColorSpaceRetain), GRAPHICS(CGColorSpaceRelease),
    GRAPHICS(CGColorSpaceGetModel), GRAPHICS(CGColorSpaceGetNumberOfComponents),
    GRAPHICS(kCGColorBlack), GRAPHICS(kCGColorWhite), GRAPHICS(kCGColorClear),
    GRAPHICS(CGColorGetConstantColor), GRAPHICS(CGColorCreate), GRAPHICS(CGColorCreateGenericGray),
    GRAPHICS(CGColorCreateGenericRGB), GRAPHICS(CGColorCreateSRGB),
    GRAPHICS(CGColorCreateCopy), GRAPHICS(CGColorCreateCopyWithAlpha),
    GRAPHICS(CGColorRetain), GRAPHICS(CGColorRelease), GRAPHICS(CGColorGetTypeID),
    GRAPHICS(CGColorGetColorSpace), GRAPHICS(CGColorGetNumberOfComponents),
    GRAPHICS(CGColorGetComponents), GRAPHICS(CGColorGetAlpha), GRAPHICS(CGColorEqualToColor),
    GRAPHICS(CGGradientCreateWithColorComponents), GRAPHICS(CGGradientRetain),
    GRAPHICS(CGGradientRelease), GRAPHICS(CGGradientGetTypeID),
    GRAPHICS(CGContextDrawLinearGradient), GRAPHICS(CGContextDrawRadialGradient),
    GRAPHICS(CGDataProviderCreateWithData), GRAPHICS(CGDataProviderRetain), GRAPHICS(CGDataProviderRelease),
    GRAPHICS(CGDataProviderCreateWithCFData), GRAPHICS(CGDataProviderCreateWithFilename),
    GRAPHICS(CGDataProviderCreateWithURL),
    GRAPHICS(CGDataProviderCreateSequential), GRAPHICS(CGDataProviderCopyData),
    GRAPHICS(CGDataConsumerCreate), GRAPHICS(CGDataConsumerCreateWithCFData),
    GRAPHICS(CGDataConsumerRetain), GRAPHICS(CGDataConsumerRelease), GRAPHICS(CGDataConsumerGetTypeID),
    GRAPHICS(CGBitmapContextCreate), GRAPHICS(CGBitmapContextCreateWithData),
    GRAPHICS(CGBitmapContextCreateImage), GRAPHICS(CGBitmapContextGetData),
    GRAPHICS(CGBitmapContextGetWidth), GRAPHICS(CGBitmapContextGetHeight),
    GRAPHICS(CGBitmapContextGetBitsPerComponent), GRAPHICS(CGBitmapContextGetBitsPerPixel),
    GRAPHICS(CGBitmapContextGetBytesPerRow), GRAPHICS(CGBitmapContextGetColorSpace),
    GRAPHICS(CGBitmapContextGetBitmapInfo), GRAPHICS(CGBitmapContextGetAlphaInfo),
    GRAPHICS(CGContextClearRect), GRAPHICS(CGContextDrawImage),
    GRAPHICS(CGContextFlush), GRAPHICS(CGContextSynchronize),
    GRAPHICS(CGPDFContextCreate), GRAPHICS(CGPDFContextBeginPage), GRAPHICS(CGPDFContextEndPage),
    GRAPHICS(CGPDFContextClose), GRAPHICS(CGContextRetain), GRAPHICS(CGContextRelease),
    GRAPHICS(CGContextGetTypeID), GRAPHICS(CGContextBeginPage), GRAPHICS(CGContextEndPage),
    GRAPHICS(CGContextSaveGState), GRAPHICS(CGContextRestoreGState), GRAPHICS(CGContextGetCTM),
    GRAPHICS(CGContextConcatCTM), GRAPHICS(CGContextTranslateCTM), GRAPHICS(CGContextScaleCTM),
    GRAPHICS(CGContextRotateCTM), GRAPHICS(CGContextSetAlpha),
    GRAPHICS(CGContextGetInterpolationQuality), GRAPHICS(CGContextSetInterpolationQuality),
    GRAPHICS(CGContextSetGrayFillColor),
    GRAPHICS(CGContextSetFillColorSpace), GRAPHICS(CGContextSetStrokeColorSpace),
    GRAPHICS(CGContextSetFillColor), GRAPHICS(CGContextSetStrokeColor),
    GRAPHICS(CGContextSetFillColorWithColor), GRAPHICS(CGContextSetStrokeColorWithColor),
    GRAPHICS(CGContextSetRGBFillColor), GRAPHICS(CGContextFillRect),
    GRAPHICS(CGContextSetGrayStrokeColor), GRAPHICS(CGContextSetRGBStrokeColor),
    GRAPHICS(CGContextSetLineWidth), GRAPHICS(CGContextSetLineCap), GRAPHICS(CGContextSetLineJoin),
    GRAPHICS(CGContextSetMiterLimit), GRAPHICS(CGContextSetLineDash),
    GRAPHICS(CGContextSetShouldAntialias), GRAPHICS(CGContextSetAllowsAntialiasing),
    GRAPHICS(CGContextBeginPath), GRAPHICS(CGContextIsPathEmpty), GRAPHICS(CGContextMoveToPoint),
    GRAPHICS(CGContextAddLineToPoint), GRAPHICS(CGContextAddLines), GRAPHICS(CGContextAddRect),
    GRAPHICS(CGContextAddPath),
    GRAPHICS(CGContextAddCurveToPoint), GRAPHICS(CGContextAddQuadCurveToPoint),
    GRAPHICS(CGContextAddArc), GRAPHICS(CGContextAddArcToPoint), GRAPHICS(CGContextAddEllipseInRect),
    GRAPHICS(CGContextFillEllipseInRect), GRAPHICS(CGContextStrokeEllipseInRect),
    GRAPHICS(CGContextClosePath), GRAPHICS(CGContextDrawPath), GRAPHICS(CGContextFillPath),
    GRAPHICS(CGContextEOFillPath), GRAPHICS(CGContextStrokePath), GRAPHICS(CGContextStrokeRect),
    GRAPHICS(CGContextStrokeRectWithWidth), GRAPHICS(CGContextStrokeLineSegments),
    GRAPHICS(CGContextClip), GRAPHICS(CGContextEOClip), GRAPHICS(CGContextClipToRect),
    GRAPHICS(CGContextClipToRects), GRAPHICS(CGContextGetClipBoundingBox),
    GRAPHICS(CGPathCreateMutable), GRAPHICS(CGPathCreateMutableCopy), GRAPHICS(CGPathCreateCopy),
    GRAPHICS(CGPathCreateCopyByTransformingPath), GRAPHICS(CGPathCreateMutableCopyByTransformingPath),
    GRAPHICS(CGPathCreateCopyByDashingPath), GRAPHICS(CGPathCreateCopyByStrokingPath),
    GRAPHICS(CGPathCreateWithRect), GRAPHICS(CGPathCreateWithEllipseInRect),
    GRAPHICS(CGPathCreateWithRoundedRect), GRAPHICS(CGPathRetain), GRAPHICS(CGPathRelease),
    GRAPHICS(CGPathGetTypeID), GRAPHICS(CGPathEqualToPath), GRAPHICS(CGPathGetBoundingBox),
    GRAPHICS(CGPathGetPathBoundingBox), GRAPHICS(CGPathGetCurrentPoint), GRAPHICS(CGPathIsEmpty),
    GRAPHICS(CGPathIsRect), GRAPHICS(CGPathApply), GRAPHICS(CGPathContainsPoint),
    GRAPHICS(CGPathMoveToPoint), GRAPHICS(CGPathAddLineToPoint), GRAPHICS(CGPathAddQuadCurveToPoint),
    GRAPHICS(CGPathAddCurveToPoint), GRAPHICS(CGPathCloseSubpath), GRAPHICS(CGPathAddLines),
    GRAPHICS(CGPathAddRect), GRAPHICS(CGPathAddRects), GRAPHICS(CGPathAddRoundedRect),
    GRAPHICS(CGPathAddArc), GRAPHICS(CGPathAddRelativeArc), GRAPHICS(CGPathAddArcToPoint),
    GRAPHICS(CGPathAddEllipseInRect), GRAPHICS(CGPathAddPath),
    GRAPHICS(CGPathGetNumberOfElements), GRAPHICS(CGPathGetNumberOfPoints),
    GRAPHICS(CGAffineTransformIdentity), GRAPHICS(CGAffineTransformMakeTranslation),
    GRAPHICS(CGAffineTransformMakeScale), GRAPHICS(CGAffineTransformMakeRotation),
    GRAPHICS(CGAffineTransformTranslate), GRAPHICS(CGAffineTransformScale),
    GRAPHICS(CGAffineTransformRotate), GRAPHICS(CGAffineTransformConcat),
    GRAPHICS(CGAffineTransformInvert), GRAPHICS(CGAffineTransformEqualToTransform),
    GRAPHICS(CGRectApplyAffineTransform), GRAPHICS(CGPointZero), GRAPHICS(CGSizeZero),
    GRAPHICS(CGRectZero), GRAPHICS(CGRectNull), GRAPHICS(CGRectInfinite),
    GRAPHICS(CGRectCreateDictionaryRepresentation), GRAPHICS(CGRectMakeWithDictionaryRepresentation),
    GRAPHICS(CGRectGetMinX), GRAPHICS(CGRectGetMidX), GRAPHICS(CGRectGetMaxX),
    GRAPHICS(CGRectGetMinY), GRAPHICS(CGRectGetMidY), GRAPHICS(CGRectGetMaxY),
    GRAPHICS(CGRectGetWidth), GRAPHICS(CGRectGetHeight),
    GRAPHICS(CGRectIsNull), GRAPHICS(CGRectIsEmpty), GRAPHICS(CGRectIsInfinite),
    GRAPHICS(CGRectEqualToRect), GRAPHICS(CGRectContainsPoint), GRAPHICS(CGRectContainsRect),
    GRAPHICS(CGRectIntersectsRect), GRAPHICS(CGRectStandardize), GRAPHICS(CGRectInset),
    GRAPHICS(CGRectOffset), GRAPHICS(CGRectIntegral), GRAPHICS(CGRectIntersection), GRAPHICS(CGRectUnion),
    GRAPHICS(CGImageCreate), GRAPHICS(CGImageCreateCopy), GRAPHICS(CGImageCreateWithImageInRect),
    GRAPHICS(CGImageCreateWithPNGDataProvider),
    GRAPHICS(CGImageRetain), GRAPHICS(CGImageRelease),
    GRAPHICS(CGImageGetWidth), GRAPHICS(CGImageGetHeight), GRAPHICS(CGImageGetBytesPerRow),
    GRAPHICS(CGImageGetBitsPerComponent), GRAPHICS(CGImageGetBitsPerPixel),
    GRAPHICS(CGImageGetColorSpace), GRAPHICS(CGImageGetDataProvider), GRAPHICS(CGImageGetBitmapInfo),
    GRAPHICS(CGImageGetAlphaInfo), GRAPHICS(CGImageGetDecode), GRAPHICS(CGImageIsMask),
    GRAPHICS(CGImageGetShouldInterpolate), GRAPHICS(CGImageGetRenderingIntent),
    VIMAGE(vImagePremultiplyData_RGBA8888),
    VIMAGE(vImageUnpremultiplyData_RGBA8888),
    VIMAGE(vImageVerticalReflect_ARGB8888),
    VIMAGE(vImagePermuteChannels_ARGB8888),
    VIMAGE(vImageHistogramCalculation_ARGB8888),
    VIMAGE(vImageBoxConvolve_ARGB8888),
    VIMAGE(vImageScale_ARGB8888),
    VIMAGE(vImageDilate_ARGBFFFF),
    VIMAGE(vImageConverter_CreateWithCGImageFormat),
    VIMAGE(vImageConvert_AnyToAny),
    VIMAGE(vImageConverter_Release),
    VIMAGE(vImageBuffer_InitWithCGImage),
};
} // namespace

bool provides_library(std::string_view library) {
    for (const auto &entry : bindings)
        if (library == entry.library)
            return true;
    return false;
}

uintptr_t resolve(std::string_view library, std::string_view symbol) {
    for (const auto &entry : bindings)
        if (library == entry.library && symbol == entry.symbol)
            return entry.address;
    return 0;
}

void list_exports() {
    for (const auto &entry : bindings)
        std::printf("%s\t%s\n", entry.library, entry.symbol);
}
