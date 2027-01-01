// Minimal x86_64 Core Foundation ABI for numbers, UUIDs, dates, time zones, collections, data, strings and file URLs.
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
typedef int8_t SInt8;
typedef int16_t SInt16;
typedef int32_t SInt32;
typedef int64_t SInt64;
typedef float Float32;
typedef double Float64;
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
typedef unsigned long CFHashCode;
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
typedef const struct __CFBoolean *CFBooleanRef;
typedef const struct __CFNumber *CFNumberRef;
typedef const struct __CFUUID *CFUUIDRef;
typedef const struct __CFDate *CFDateRef;
typedef const struct __CFTimeZone *CFTimeZoneRef;
typedef const struct __CFArray *CFArrayRef;
typedef struct __CFArray *CFMutableArrayRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFURL *CFURLRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef struct __CFDictionary *CFMutableDictionaryRef;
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
CFHashCode CFHash(CFTypeRef);
CFStringRef CFCopyDescription(CFTypeRef);

extern const CFAllocatorRef kCFAllocatorDefault;
extern const CFAllocatorRef kCFAllocatorSystemDefault;
extern const CFAllocatorRef kCFAllocatorMalloc;
extern const CFAllocatorRef kCFAllocatorNull;
CFAllocatorRef CFAllocatorGetDefault(void);
void *CFAllocatorAllocate(CFAllocatorRef, CFIndex size, CFOptionFlags hint);
void CFAllocatorDeallocate(CFAllocatorRef, void *);

extern const CFBooleanRef kCFBooleanTrue;
extern const CFBooleanRef kCFBooleanFalse;
CFTypeID CFBooleanGetTypeID(void);
Boolean CFBooleanGetValue(CFBooleanRef);

typedef CFIndex CFNumberType;
enum {
    kCFNumberSInt8Type = 1, kCFNumberSInt16Type = 2, kCFNumberSInt32Type = 3, kCFNumberSInt64Type = 4,
    kCFNumberFloat32Type = 5, kCFNumberFloat64Type = 6,
    kCFNumberCharType = 7, kCFNumberShortType = 8, kCFNumberIntType = 9,
    kCFNumberLongType = 10, kCFNumberLongLongType = 11,
    kCFNumberFloatType = 12, kCFNumberDoubleType = 13,
    kCFNumberCFIndexType = 14, kCFNumberNSIntegerType = 15, kCFNumberCGFloatType = 16,
    kCFNumberMaxType = kCFNumberCGFloatType,
};
extern const CFNumberRef kCFNumberPositiveInfinity;
extern const CFNumberRef kCFNumberNegativeInfinity;
extern const CFNumberRef kCFNumberNaN;
CFTypeID CFNumberGetTypeID(void);
CFNumberRef CFNumberCreate(CFAllocatorRef, CFNumberType, const void *value);
CFNumberType CFNumberGetType(CFNumberRef);
CFIndex CFNumberGetByteSize(CFNumberRef);
Boolean CFNumberIsFloatType(CFNumberRef);
Boolean CFNumberGetValue(CFNumberRef, CFNumberType, void *value);
CFComparisonResult CFNumberCompare(CFNumberRef, CFNumberRef, void *context);

typedef struct {
    UInt8 byte0, byte1, byte2, byte3, byte4, byte5, byte6, byte7;
    UInt8 byte8, byte9, byte10, byte11, byte12, byte13, byte14, byte15;
} CFUUIDBytes;
CFTypeID CFUUIDGetTypeID(void);
CFUUIDRef CFUUIDCreate(CFAllocatorRef);
CFUUIDRef CFUUIDCreateFromUUIDBytes(CFAllocatorRef, CFUUIDBytes);
CFUUIDRef CFUUIDGetConstantUUIDWithBytes(CFAllocatorRef, UInt8, UInt8, UInt8, UInt8, UInt8, UInt8, UInt8, UInt8,
                                         UInt8, UInt8, UInt8, UInt8, UInt8, UInt8, UInt8, UInt8);
CFUUIDBytes CFUUIDGetUUIDBytes(CFUUIDRef);
CFUUIDRef CFUUIDCreateFromString(CFAllocatorRef, CFStringRef);
CFStringRef CFUUIDCreateString(CFAllocatorRef, CFUUIDRef);

typedef double CFTimeInterval;
typedef CFTimeInterval CFAbsoluteTime;
extern const CFTimeInterval kCFAbsoluteTimeIntervalSince1970;
extern const CFTimeInterval kCFAbsoluteTimeIntervalSince1904;
CFAbsoluteTime CFAbsoluteTimeGetCurrent(void);
CFTypeID CFDateGetTypeID(void);
CFDateRef CFDateCreate(CFAllocatorRef, CFAbsoluteTime);
CFAbsoluteTime CFDateGetAbsoluteTime(CFDateRef);
CFTimeInterval CFDateGetTimeIntervalSinceDate(CFDateRef, CFDateRef);
CFComparisonResult CFDateCompare(CFDateRef, CFDateRef, void *context);

CFTypeID CFTimeZoneGetTypeID(void);
CFTimeZoneRef CFTimeZoneCopySystem(void);
CFTimeZoneRef CFTimeZoneCopyDefault(void);
CFTimeZoneRef CFTimeZoneCreateWithTimeIntervalFromGMT(CFAllocatorRef, CFTimeInterval);
CFTimeZoneRef CFTimeZoneCreateWithName(CFAllocatorRef, CFStringRef name, Boolean tryAbbrev);
CFStringRef CFTimeZoneGetName(CFTimeZoneRef);
CFTimeInterval CFTimeZoneGetSecondsFromGMT(CFTimeZoneRef, CFAbsoluteTime);
Boolean CFTimeZoneIsDaylightSavingTime(CFTimeZoneRef, CFAbsoluteTime);
CFTimeInterval CFTimeZoneGetDaylightSavingTimeOffset(CFTimeZoneRef, CFAbsoluteTime);
CFAbsoluteTime CFTimeZoneGetNextDaylightSavingTimeTransition(CFTimeZoneRef, CFAbsoluteTime);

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

typedef const void *(*CFDictionaryRetainCallBack)(CFAllocatorRef, const void *);
typedef void (*CFDictionaryReleaseCallBack)(CFAllocatorRef, const void *);
typedef CFStringRef (*CFDictionaryCopyDescriptionCallBack)(const void *);
typedef Boolean (*CFDictionaryEqualCallBack)(const void *, const void *);
typedef CFHashCode (*CFDictionaryHashCallBack)(const void *);
typedef void (*CFDictionaryApplierFunction)(const void *key, const void *value, void *context);
typedef struct {
    CFIndex version;
    CFDictionaryRetainCallBack retain;
    CFDictionaryReleaseCallBack release;
    CFDictionaryCopyDescriptionCallBack copyDescription;
    CFDictionaryEqualCallBack equal;
    CFDictionaryHashCallBack hash;
} CFDictionaryKeyCallBacks;
typedef struct {
    CFIndex version;
    CFDictionaryRetainCallBack retain;
    CFDictionaryReleaseCallBack release;
    CFDictionaryCopyDescriptionCallBack copyDescription;
    CFDictionaryEqualCallBack equal;
} CFDictionaryValueCallBacks;

extern const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks;
extern const CFDictionaryKeyCallBacks kCFCopyStringDictionaryKeyCallBacks;
extern const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks;
CFTypeID CFDictionaryGetTypeID(void);
CFDictionaryRef CFDictionaryCreate(CFAllocatorRef, const void **keys, const void **values, CFIndex count,
                                   const CFDictionaryKeyCallBacks *, const CFDictionaryValueCallBacks *);
CFDictionaryRef CFDictionaryCreateCopy(CFAllocatorRef, CFDictionaryRef);
CFMutableDictionaryRef CFDictionaryCreateMutable(CFAllocatorRef, CFIndex capacity,
                                                 const CFDictionaryKeyCallBacks *, const CFDictionaryValueCallBacks *);
CFMutableDictionaryRef CFDictionaryCreateMutableCopy(CFAllocatorRef, CFIndex capacity, CFDictionaryRef);
CFIndex CFDictionaryGetCount(CFDictionaryRef);
CFIndex CFDictionaryGetCountOfKey(CFDictionaryRef, const void *key);
CFIndex CFDictionaryGetCountOfValue(CFDictionaryRef, const void *value);
Boolean CFDictionaryContainsKey(CFDictionaryRef, const void *key);
Boolean CFDictionaryContainsValue(CFDictionaryRef, const void *value);
const void *CFDictionaryGetValue(CFDictionaryRef, const void *key);
Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef, const void *key, const void **value);
void CFDictionaryGetKeysAndValues(CFDictionaryRef, const void **keys, const void **values);
void CFDictionaryApplyFunction(CFDictionaryRef, CFDictionaryApplierFunction, void *context);
void CFDictionaryAddValue(CFMutableDictionaryRef, const void *key, const void *value);
void CFDictionaryReplaceValue(CFMutableDictionaryRef, const void *key, const void *value);
void CFDictionarySetValue(CFMutableDictionaryRef, const void *key, const void *value);
void CFDictionaryRemoveValue(CFMutableDictionaryRef, const void *key);
void CFDictionaryRemoveAllValues(CFMutableDictionaryRef);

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
