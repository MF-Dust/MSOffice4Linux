// Minimal x86_64 Core Foundation ABI for byte buffers.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t UInt8;
typedef long CFIndex;
typedef unsigned long CFTypeID;
typedef unsigned long CFOptionFlags;
typedef const void *CFTypeRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFData *CFDataRef;
typedef struct __CFData *CFMutableDataRef;
typedef struct {
    CFIndex location, length;
} CFRange;

static inline CFRange CFRangeMake(CFIndex location, CFIndex length)
{
    CFRange range = {location, length};
    return range;
}

CFTypeRef CFRetain(CFTypeRef);
void CFRelease(CFTypeRef);
CFIndex CFGetRetainCount(CFTypeRef);
CFTypeID CFGetTypeID(CFTypeRef);

extern const CFAllocatorRef kCFAllocatorDefault;
extern const CFAllocatorRef kCFAllocatorSystemDefault;
extern const CFAllocatorRef kCFAllocatorMalloc;
extern const CFAllocatorRef kCFAllocatorNull;
CFAllocatorRef CFAllocatorGetDefault(void);
void *CFAllocatorAllocate(CFAllocatorRef, CFIndex size, CFOptionFlags hint);
void CFAllocatorDeallocate(CFAllocatorRef, void *);

CFTypeID CFDataGetTypeID(void);
CFDataRef CFDataCreate(CFAllocatorRef, const UInt8 *bytes, CFIndex length);
CFDataRef CFDataCreateCopy(CFAllocatorRef, CFDataRef);
CFDataRef CFDataCreateWithBytesNoCopy(CFAllocatorRef, const UInt8 *bytes, CFIndex length,
                                      CFAllocatorRef bytesDeallocator);
CFIndex CFDataGetLength(CFDataRef);
const UInt8 *CFDataGetBytePtr(CFDataRef);
void CFDataGetBytes(CFDataRef, CFRange, UInt8 *buffer);

CFMutableDataRef CFDataCreateMutable(CFAllocatorRef, CFIndex capacity);
CFMutableDataRef CFDataCreateMutableCopy(CFAllocatorRef, CFIndex capacity, CFDataRef);
UInt8 *CFDataGetMutableBytePtr(CFMutableDataRef);
void CFDataSetLength(CFMutableDataRef, CFIndex length);
void CFDataIncreaseLength(CFMutableDataRef, CFIndex extraLength);
void CFDataAppendBytes(CFMutableDataRef, const UInt8 *bytes, CFIndex length);
void CFDataReplaceBytes(CFMutableDataRef, CFRange, const UInt8 *newBytes, CFIndex newLength);
void CFDataDeleteBytes(CFMutableDataRef, CFRange);

#ifdef __cplusplus
}
#endif
