// Minimal x86_64 Core Foundation ABI for arrays, byte buffers, strings and file URLs.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t UInt8;
typedef UInt8 Str255[256];
typedef UInt8 *StringPtr;
typedef const UInt8 *ConstStr255Param;
typedef int32_t SInt32;
typedef uint8_t Boolean;
typedef uint16_t UniChar;
typedef uint32_t CFStringEncoding;
enum {
    kCFStringEncodingMacRoman = 0,
    kCFStringEncodingUnicode = 0x0100,
    kCFStringEncodingUTF16 = kCFStringEncodingUnicode,
    kCFStringEncodingISOLatin1 = 0x0201,
    kCFStringEncodingASCII = 0x0600,
    kCFStringEncodingUTF8 = 0x08000100,
    kCFStringEncodingUTF16BE = 0x10000100,
    kCFStringEncodingUTF16LE = 0x14000100,
};
typedef long CFIndex;
typedef CFIndex CFURLPathStyle;
enum { kCFURLPOSIXPathStyle, kCFURLHFSPathStyle, kCFURLWindowsPathStyle };
typedef unsigned long CFTypeID;
typedef unsigned long CFOptionFlags;
typedef CFOptionFlags CFStringCompareFlags;
enum {
    kCFCompareCaseInsensitive = 1,
    kCFCompareBackwards = 4,
    kCFCompareAnchored = 8,
    kCFCompareNonliteral = 16,
    kCFCompareLocalized = 32,
    kCFCompareNumerically = 64,
    kCFCompareDiacriticInsensitive = 128,
    kCFCompareWidthInsensitive = 256,
    kCFCompareForcedOrdering = 512,
};
typedef CFIndex CFComparisonResult;
enum { kCFCompareLessThan = -1, kCFCompareEqualTo = 0, kCFCompareGreaterThan = 1 };
enum { kCFNotFound = -1 };
typedef CFComparisonResult (*CFComparatorFunction)(const void *, const void *, void *context);
typedef const void *CFTypeRef;
typedef const struct __CFArray *CFArrayRef;
typedef struct __CFArray *CFMutableArrayRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFURL *CFURLRef;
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
Boolean CFEqual(CFTypeRef, CFTypeRef);
CFStringRef CFCopyDescription(CFTypeRef);

extern const CFAllocatorRef kCFAllocatorDefault;
extern const CFAllocatorRef kCFAllocatorSystemDefault;
extern const CFAllocatorRef kCFAllocatorMalloc;
extern const CFAllocatorRef kCFAllocatorNull;
CFAllocatorRef CFAllocatorGetDefault(void);
void *CFAllocatorAllocate(CFAllocatorRef, CFIndex size, CFOptionFlags hint);
void CFAllocatorDeallocate(CFAllocatorRef, void *);

typedef const void *(*CFArrayRetainCallBack)(CFAllocatorRef, const void *);
typedef void (*CFArrayReleaseCallBack)(CFAllocatorRef, const void *);
typedef CFStringRef (*CFArrayCopyDescriptionCallBack)(const void *);
typedef Boolean (*CFArrayEqualCallBack)(const void *, const void *);
typedef void (*CFArrayApplierFunction)(const void *value, void *context);
typedef struct {
    CFIndex version;
    CFArrayRetainCallBack retain;
    CFArrayReleaseCallBack release;
    CFArrayCopyDescriptionCallBack copyDescription;
    CFArrayEqualCallBack equal;
} CFArrayCallBacks;

extern const CFArrayCallBacks kCFTypeArrayCallBacks;
CFTypeID CFArrayGetTypeID(void);
CFArrayRef CFArrayCreate(CFAllocatorRef, const void **values, CFIndex count, const CFArrayCallBacks *);
CFArrayRef CFArrayCreateCopy(CFAllocatorRef, CFArrayRef);
CFMutableArrayRef CFArrayCreateMutable(CFAllocatorRef, CFIndex capacity, const CFArrayCallBacks *);
CFMutableArrayRef CFArrayCreateMutableCopy(CFAllocatorRef, CFIndex capacity, CFArrayRef);
CFIndex CFArrayGetCount(CFArrayRef);
const void *CFArrayGetValueAtIndex(CFArrayRef, CFIndex);
void CFArrayGetValues(CFArrayRef, CFRange, const void **values);
CFIndex CFArrayGetFirstIndexOfValue(CFArrayRef, CFRange, const void *);
Boolean CFArrayContainsValue(CFArrayRef, CFRange, const void *);
void CFArrayApplyFunction(CFArrayRef, CFRange, CFArrayApplierFunction, void *context);
CFIndex CFArrayBSearchValues(CFArrayRef, CFRange, const void *, CFComparatorFunction, void *context);
void CFArrayAppendValue(CFMutableArrayRef, const void *);
void CFArrayAppendArray(CFMutableArrayRef, CFArrayRef, CFRange);
void CFArrayInsertValueAtIndex(CFMutableArrayRef, CFIndex, const void *);
void CFArraySetValueAtIndex(CFMutableArrayRef, CFIndex, const void *);
void CFArrayRemoveValueAtIndex(CFMutableArrayRef, CFIndex);
void CFArrayRemoveAllValues(CFMutableArrayRef);
void CFArraySortValues(CFMutableArrayRef, CFRange, CFComparatorFunction, void *context);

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

CFTypeID CFStringGetTypeID(void);
CFStringEncoding CFStringGetSystemEncoding(void);
CFStringRef CFStringCreateWithCharacters(CFAllocatorRef, const UniChar *, CFIndex numChars);
CFStringRef CFStringCreateCopy(CFAllocatorRef, CFStringRef);
CFStringRef CFStringCreateWithSubstring(CFAllocatorRef, CFStringRef, CFRange);
CFStringRef CFStringCreateWithBytes(CFAllocatorRef, const UInt8 *bytes, CFIndex numBytes,
                                    CFStringEncoding, Boolean isExternalRepresentation);
CFDataRef CFStringCreateExternalRepresentation(CFAllocatorRef, CFStringRef, CFStringEncoding, UInt8 lossByte);
CFStringRef CFStringCreateFromExternalRepresentation(CFAllocatorRef, CFDataRef, CFStringEncoding);
CFStringRef CFStringCreateWithPascalString(CFAllocatorRef, ConstStr255Param, CFStringEncoding);
CFStringRef CFStringCreateWithCString(CFAllocatorRef, const char *, CFStringEncoding);
CFStringRef CFStringCreateWithFileSystemRepresentation(CFAllocatorRef, const char *);
CFIndex CFStringGetLength(CFStringRef);
UniChar CFStringGetCharacterAtIndex(CFStringRef, CFIndex);
void CFStringGetCharacters(CFStringRef, CFRange, UniChar *buffer);
const UniChar *CFStringGetCharactersPtr(CFStringRef);
SInt32 CFStringGetIntValue(CFStringRef);
double CFStringGetDoubleValue(CFStringRef);
CFComparisonResult CFStringCompare(CFStringRef, CFStringRef, CFStringCompareFlags options);
CFComparisonResult CFStringCompareWithOptions(CFStringRef, CFStringRef, CFRange rangeToCompare,
                                              CFStringCompareFlags options);
Boolean CFStringHasPrefix(CFStringRef, CFStringRef prefix);
Boolean CFStringHasSuffix(CFStringRef, CFStringRef suffix);
Boolean CFStringFindWithOptions(CFStringRef, CFStringRef substring, CFRange rangeToSearch,
                                CFStringCompareFlags options, CFRange *result);
CFRange CFStringFind(CFStringRef, CFStringRef substring, CFStringCompareFlags options);
// Each value is a borrowed const CFRange *, valid while the array owns it.
CFArrayRef CFStringCreateArrayWithFindResults(CFAllocatorRef, CFStringRef, CFStringRef substring,
                                             CFRange rangeToSearch, CFStringCompareFlags options);
CFArrayRef CFStringCreateArrayBySeparatingStrings(CFAllocatorRef, CFStringRef, CFStringRef separator);
CFStringRef CFStringCreateByCombiningStrings(CFAllocatorRef, CFArrayRef, CFStringRef separator);
CFIndex CFStringGetBytes(CFStringRef, CFRange, CFStringEncoding, UInt8 lossByte,
                         Boolean isExternalRepresentation, UInt8 *buffer,
                         CFIndex maxBufLen, CFIndex *usedBufLen);
CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding);
Boolean CFStringGetPascalString(CFStringRef, StringPtr buffer, CFIndex bufferSize, CFStringEncoding);
const char *CFStringGetCStringPtr(CFStringRef, CFStringEncoding);
Boolean CFStringGetCString(CFStringRef, char *buffer, CFIndex bufferSize, CFStringEncoding);
CFIndex CFStringGetMaximumSizeOfFileSystemRepresentation(CFStringRef);
Boolean CFStringGetFileSystemRepresentation(CFStringRef, char *buffer, CFIndex maxBufLen);

CFTypeID CFURLGetTypeID(void);
CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef, const UInt8 *, CFIndex length,
                                                Boolean isDirectory);
CFURLRef CFURLCreateFromFileSystemRepresentationRelativeToBase(CFAllocatorRef, const UInt8 *,
                                                              CFIndex length, Boolean isDirectory,
                                                              CFURLRef baseURL);
CFURLRef CFURLCreateWithFileSystemPath(CFAllocatorRef, CFStringRef, CFURLPathStyle, Boolean isDirectory);
CFURLRef CFURLCreateWithFileSystemPathRelativeToBase(CFAllocatorRef, CFStringRef, CFURLPathStyle,
                                                    Boolean isDirectory, CFURLRef baseURL);
CFURLRef CFURLCreateWithString(CFAllocatorRef, CFStringRef, CFURLRef baseURL);
CFURLRef CFURLCreateAbsoluteURLWithBytes(CFAllocatorRef, const UInt8 *, CFIndex, CFStringEncoding,
                                        CFURLRef baseURL, Boolean useCompatibilityMode);
CFURLRef CFURLGetBaseURL(CFURLRef);
CFStringRef CFURLGetString(CFURLRef);
CFStringRef CFURLCopyScheme(CFURLRef);
CFStringRef CFURLCopyPath(CFURLRef);
Boolean CFURLHasDirectoryPath(CFURLRef);
CFURLRef CFURLCopyAbsoluteURL(CFURLRef);
CFStringRef CFURLCopyLastPathComponent(CFURLRef);
CFStringRef CFURLCopyPathExtension(CFURLRef);
CFURLRef CFURLCreateCopyAppendingPathComponent(CFAllocatorRef, CFURLRef, CFStringRef, Boolean isDirectory);
CFURLRef CFURLCreateCopyDeletingLastPathComponent(CFAllocatorRef, CFURLRef);
CFURLRef CFURLCreateCopyAppendingPathExtension(CFAllocatorRef, CFURLRef, CFStringRef);
CFURLRef CFURLCreateCopyDeletingPathExtension(CFAllocatorRef, CFURLRef);
CFStringRef CFURLCopyFileSystemPath(CFURLRef, CFURLPathStyle);
Boolean CFURLGetFileSystemRepresentation(CFURLRef, Boolean resolveAgainstBase, UInt8 *buffer,
                                        CFIndex maxBufLen);

#ifdef __cplusplus
}
#endif
