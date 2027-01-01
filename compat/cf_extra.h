// Self-contained CoreFoundation supplements: URL percent coding, character
// sets and XML property lists. Types below are defined locally because the
// shared public CoreFoundation.h does not declare them yet.
#pragma once
#include "include/CoreFoundation/CoreFoundation.h"

#ifndef CF_EXTRA_SUPPLEMENT_TYPES
#define CF_EXTRA_SUPPLEMENT_TYPES
#ifdef __cplusplus
extern "C" {
#endif

typedef const void *CFPropertyListRef;
typedef const struct __CFError *CFErrorRef;
typedef const struct __CFCharacterSet *CFCharacterSetRef;
typedef uint32_t UTF32Char;

typedef enum CFCharacterSetPredefinedSet {
    kCFCharacterSetControl = 1,
    kCFCharacterSetWhitespace = 2,
    kCFCharacterSetWhitespaceAndNewline = 3,
    kCFCharacterSetDecimalDigit = 4,
    kCFCharacterSetLetter = 5,
    kCFCharacterSetLowercaseLetter = 6,
    kCFCharacterSetUppercaseLetter = 7,
    kCFCharacterSetNonBase = 8,
    kCFCharacterSetDecomposable = 9,
    kCFCharacterSetAlphaNumeric = 10,
    kCFCharacterSetPunctuation = 11,
    kCFCharacterSetCapitalizedLetter = 13,
    kCFCharacterSetSymbol = 14,
    kCFCharacterSetNewline = 15,
    kCFCharacterSetIllegal = 12
} CFCharacterSetPredefinedSet;

typedef enum CFPropertyListFormat {
    kCFPropertyListOpenStepFormat = 1,
    kCFPropertyListXMLFormat_v1_0 = 100,
    kCFPropertyListBinaryFormat_v1_0 = 200
} CFPropertyListFormat;

typedef enum CFPropertyListMutabilityOptions {
    kCFPropertyListImmutable = 0,
    kCFPropertyListMutableContainers = 1,
    kCFPropertyListMutableContainersAndLeaves = 2
} CFPropertyListMutabilityOptions;

#ifdef __cplusplus
} // extern "C"
#endif
#endif // CF_EXTRA_SUPPLEMENT_TYPES

#ifdef __cplusplus
namespace cf_extra {
extern "C" {
#endif

CFStringRef CFURLCreateStringByAddingPercentEscapes(CFAllocatorRef allocator, CFStringRef originalString,
                                                   CFStringRef charactersToLeaveUnescaped,
                                                   CFStringRef legalURLCharactersToBeEscaped,
                                                   CFStringEncoding encoding);
CFStringRef CFURLCreateStringByReplacingPercentEscapesUsingEncoding(CFAllocatorRef allocator,
                                                                   CFStringRef origString,
                                                                   CFStringRef charsToLeaveEscaped,
                                                                   CFStringEncoding encoding);
CFStringRef CFURLCreateStringByReplacingPercentEscapes(CFAllocatorRef allocator, CFStringRef originalString,
                                                      CFStringRef charactersToLeaveEscaped);
CFURLRef CFURLCreateWithBytes(CFAllocatorRef allocator, const UInt8 *URLBytes, CFIndex length,
                              CFStringEncoding encoding, CFURLRef baseURL);
CFStringRef CFURLCopyStrictPath(CFURLRef anURL, Boolean *isAbsolute);

CFTypeID CFCharacterSetGetTypeID(void);
CFCharacterSetRef CFCharacterSetCreateWithCharactersInString(CFAllocatorRef alloc, CFStringRef theString);
Boolean CFCharacterSetIsCharacterMember(CFCharacterSetRef theSet, UniChar theChar);
Boolean CFCharacterSetIsLongCharacterMember(CFCharacterSetRef theSet, UTF32Char theChar);
CFCharacterSetRef CFCharacterSetCreateInvertedSet(CFAllocatorRef alloc, CFCharacterSetRef theSet);
CFCharacterSetRef CFCharacterSetGetPredefined(CFCharacterSetPredefinedSet theSetIdentifier);
Boolean CFStringFindCharacterFromSet(CFStringRef theString, CFCharacterSetRef theSet, CFRange rangeToSearch,
                                     CFStringCompareFlags searchOptions, CFRange *result);

CFPropertyListRef CFPropertyListCreateWithData(CFAllocatorRef allocator, CFDataRef data, CFOptionFlags options,
                                              CFPropertyListFormat *format, CFErrorRef *error);
CFPropertyListRef CFPropertyListCreateFromXMLData(CFAllocatorRef allocator, CFDataRef xmlData,
                                                  CFOptionFlags mutabilityOption, CFStringRef *errorString);
CFDataRef CFPropertyListCreateXMLData(CFAllocatorRef allocator, CFPropertyListRef propertyList);
CFDataRef CFPropertyListCreateData(CFAllocatorRef allocator, CFPropertyListRef propertyList,
                                  CFPropertyListFormat format, CFOptionFlags options, CFErrorRef *error);
Boolean CFPropertyListIsValid(CFPropertyListRef plist, CFPropertyListFormat format);

#ifdef __cplusplus
} // extern "C"
} // namespace cf_extra
#endif
