// Minimal CoreText prototype surface backed by Fontconfig, FreeType, HarfBuzz and ICU.
// Host-only header; guest declarations live in tests/compat/coretext/include/CoreText/CoreText.h.
#pragma once
#include "include/CoreFoundation/CoreFoundation.h"
#include "include/CoreGraphics/CoreGraphics.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint16_t CGGlyph;

typedef const struct __CTFont *CTFontRef;
typedef const struct __CTLine *CTLineRef;
typedef const struct __CTRun *CTRunRef;
typedef const struct __CTFrame *CTFrameRef;
typedef const struct __CTFramesetter *CTFramesetterRef;
typedef const struct __CTParagraphStyle *CTParagraphStyleRef;

typedef const struct __CFAttributedString *CFAttributedStringRef;
typedef struct __CFAttributedString *CFMutableAttributedStringRef;

typedef uint32_t CTFontOrientation;
enum {
    kCTFontOrientationDefault = 0,
    kCTFontDefaultOrientation = 0,
    kCTFontOrientationHorizontal = 1,
    kCTFontHorizontalOrientation = 1,
    kCTFontOrientationVertical = 2,
    kCTFontVerticalOrientation = 2
};

typedef CFOptionFlags CTLineBoundsOptions;
enum {
    kCTLineBoundsExcludeTypographicLeading  = 1 << 0,
    kCTLineBoundsExcludeTypographicShifts   = 1 << 1,
    kCTLineBoundsUseHangingPunctuation      = 1 << 2,
    kCTLineBoundsUseGlyphPathBounds         = 1 << 3,
    kCTLineBoundsUseOpticalBounds           = 1 << 4,
    kCTLineBoundsIncludeLanguageExtents     = 1 << 5
};

typedef uint32_t CTRunStatus;
enum {
    kCTRunStatusNoStatus = 0,
    kCTRunStatusRightToLeft = (1 << 0),
    kCTRunStatusNonMonotonic = (1 << 1),
    kCTRunStatusHasNonIdentityMatrix = (1 << 2)
};

typedef uint8_t CTTextAlignment;
enum {
    kCTTextAlignmentLeft      = 0,
    kCTTextAlignmentRight     = 1,
    kCTTextAlignmentCenter    = 2,
    kCTTextAlignmentJustified = 3,
    kCTTextAlignmentNatural   = 4,
    kCTLeftTextAlignment      = 0,
    kCTRightTextAlignment     = 1,
    kCTCenterTextAlignment    = 2,
    kCTJustifiedTextAlignment = 3,
    kCTNaturalTextAlignment   = 4
};

typedef uint8_t CTLineBreakMode;
enum {
    kCTLineBreakByWordWrapping     = 0,
    kCTLineBreakByCharWrapping     = 1,
    kCTLineBreakByClipping         = 2,
    kCTLineBreakByTruncatingHead   = 3,
    kCTLineBreakByTruncatingTail   = 4,
    kCTLineBreakByTruncatingMiddle = 5
};

typedef uint32_t CTParagraphStyleSpecifier;
enum {
    kCTParagraphStyleSpecifierAlignment              = 0,
    kCTParagraphStyleSpecifierFirstLineHeadIndent    = 1,
    kCTParagraphStyleSpecifierHeadIndent             = 2,
    kCTParagraphStyleSpecifierTailIndent             = 3,
    kCTParagraphStyleSpecifierTabStops               = 4,
    kCTParagraphStyleSpecifierDefaultTabInterval     = 5,
    kCTParagraphStyleSpecifierLineBreakMode          = 6,
    kCTParagraphStyleSpecifierLineHeightMultiple     = 7,
    kCTParagraphStyleSpecifierMaximumLineHeight      = 8,
    kCTParagraphStyleSpecifierMinimumLineHeight      = 9,
    kCTParagraphStyleSpecifierLineSpacing            = 10,
    kCTParagraphStyleSpecifierParagraphSpacing       = 11,
    kCTParagraphStyleSpecifierParagraphSpacingBefore = 12,
    kCTParagraphStyleSpecifierBaseWritingDirection   = 13,
    kCTParagraphStyleSpecifierMaximumLineSpacing     = 14,
    kCTParagraphStyleSpecifierMinimumLineSpacing     = 15,
    kCTParagraphStyleSpecifierLineSpacingAdjustment  = 16,
    kCTParagraphStyleSpecifierLineBoundsOptions      = 17,
    kCTParagraphStyleSpecifierCount
};

typedef struct CTParagraphStyleSetting {
    CTParagraphStyleSpecifier spec;
    size_t valueSize;
    const void *value;
} CTParagraphStyleSetting;

// Attribute and frame string constants (initialized by an ELF constructor so
// bindings.cpp's static table binds addresses that already hold CFString objects).
extern CFStringRef kCTFontAttributeName;
extern CFStringRef kCTForegroundColorAttributeName;
extern CFStringRef kCTForegroundColorFromContextAttributeName;
extern CFStringRef kCTBackgroundColorAttributeName;
extern CFStringRef kCTParagraphStyleAttributeName;
extern CFStringRef kCTKernAttributeName;
extern CFStringRef kCTTrackingAttributeName;
extern CFStringRef kCTUnderlineStyleAttributeName;
extern CFStringRef kCTLigatureAttributeName;
extern CFStringRef kCTLanguageAttributeName;

// CFAttributedString (CoreFoundation install name, CF_ATTR_STRING kind).
CFTypeID CFAttributedStringGetTypeID(void);
CFAttributedStringRef CFAttributedStringCreate(CFAllocatorRef alloc, CFStringRef str, CFDictionaryRef attributes);
CFAttributedStringRef CFAttributedStringCreateWithSubstring(CFAllocatorRef alloc, CFAttributedStringRef aStr, CFRange range);
CFAttributedStringRef CFAttributedStringCreateCopy(CFAllocatorRef alloc, CFAttributedStringRef aStr);
CFStringRef CFAttributedStringGetString(CFAttributedStringRef aStr);
CFIndex CFAttributedStringGetLength(CFAttributedStringRef aStr);
CFDictionaryRef CFAttributedStringGetAttributes(CFAttributedStringRef aStr, CFIndex loc, CFRange *effectiveRange);
CFTypeRef CFAttributedStringGetAttribute(CFAttributedStringRef aStr, CFIndex loc, CFStringRef attrName, CFRange *effectiveRange);
CFDictionaryRef CFAttributedStringGetAttributesAndLongestEffectiveRange(CFAttributedStringRef aStr, CFIndex loc, CFRange inRange, CFRange *longestEffectiveRange);
CFTypeRef CFAttributedStringGetAttributeAndLongestEffectiveRange(CFAttributedStringRef aStr, CFIndex loc, CFStringRef attrName, CFRange inRange, CFRange *longestEffectiveRange);
CFMutableAttributedStringRef CFAttributedStringCreateMutable(CFAllocatorRef alloc, CFIndex maxLength);
CFMutableAttributedStringRef CFAttributedStringCreateMutableCopy(CFAllocatorRef alloc, CFIndex maxLength, CFAttributedStringRef aStr);
void CFAttributedStringReplaceString(CFMutableAttributedStringRef aStr, CFRange range, CFStringRef replacement);
void CFAttributedStringSetAttributes(CFMutableAttributedStringRef aStr, CFRange range, CFDictionaryRef replacement, Boolean clearOtherAttributes);
void CFAttributedStringSetAttribute(CFMutableAttributedStringRef aStr, CFRange range, CFStringRef attrName, CFTypeRef value);
void CFAttributedStringAddAttribute(CFMutableAttributedStringRef aStr, CFRange range, CFStringRef attrName, CFTypeRef value);
void CFAttributedStringRemoveAttribute(CFMutableAttributedStringRef aStr, CFRange range, CFStringRef attrName);

// CTFont
uint32_t CTGetCoreTextVersion(void);
CFTypeID CTFontGetTypeID(void);
CTFontRef CTFontCreateWithName(CFStringRef name, CGFloat size, const CGAffineTransform *matrix);
CGFloat CTFontGetSize(CTFontRef self);
CGAffineTransform CTFontGetMatrix(CTFontRef font);
CGFloat CTFontGetAscent(CTFontRef self);
CGFloat CTFontGetDescent(CTFontRef self);
CGFloat CTFontGetLeading(CTFontRef self);
unsigned int CTFontGetUnitsPerEm(CTFontRef font);
CFIndex CTFontGetGlyphCount(CTFontRef font);
CGRect CTFontGetBoundingBox(CTFontRef self);
CGFloat CTFontGetUnderlinePosition(CTFontRef self);
CGFloat CTFontGetUnderlineThickness(CTFontRef self);
CGFloat CTFontGetXHeight(CTFontRef self);
CGFloat CTFontGetCapHeight(CTFontRef self);
CFStringRef CTFontCopyFamilyName(CTFontRef font);
CFStringRef CTFontCopyPostScriptName(CTFontRef font);
CFStringRef CTFontCopyFullName(CTFontRef self);
CFStringRef CTFontCopyDisplayName(CTFontRef font);
bool CTFontGetGlyphsForCharacters(CTFontRef font, const UniChar *characters, CGGlyph *glyphs, CFIndex count);
double CTFontGetAdvancesForGlyphs(CTFontRef font, CTFontOrientation orientation, const CGGlyph *glyphs, CGSize *advances, CFIndex count);
CGRect CTFontGetBoundingRectsForGlyphs(CTFontRef font, CTFontOrientation orientation, const CGGlyph *glyphs, CGRect *boundingRects, CFIndex count);

// CTRun
CFTypeID CTRunGetTypeID(void);
CFIndex CTRunGetGlyphCount(CTRunRef run);
CFDictionaryRef CTRunGetAttributes(CTRunRef run);
CTRunStatus CTRunGetStatus(CTRunRef run);
const CGGlyph *CTRunGetGlyphsPtr(CTRunRef run);
void CTRunGetGlyphs(CTRunRef run, CFRange range, CGGlyph *buffer);
const CGPoint *CTRunGetPositionsPtr(CTRunRef run);
void CTRunGetPositions(CTRunRef run, CFRange range, CGPoint *buffer);
const CGSize *CTRunGetAdvancesPtr(CTRunRef run);
void CTRunGetAdvances(CTRunRef run, CFRange range, CGSize *buffer);
const CFIndex *CTRunGetStringIndicesPtr(CTRunRef run);
void CTRunGetStringIndices(CTRunRef run, CFRange range, CFIndex *buffer);
CFRange CTRunGetStringRange(CTRunRef run);
double CTRunGetTypographicBounds(CTRunRef run, CFRange range, CGFloat *ascent, CGFloat *descent, CGFloat *leading);
CGAffineTransform CTRunGetTextMatrix(CTRunRef run);
void CTRunDraw(CTRunRef run, CGContextRef context, CFRange range);

// CTLine
CFTypeID CTLineGetTypeID(void);
CTLineRef CTLineCreateWithAttributedString(CFAttributedStringRef attrString);
CFIndex CTLineGetGlyphCount(CTLineRef line);
CFArrayRef CTLineGetGlyphRuns(CTLineRef line);
CFRange CTLineGetStringRange(CTLineRef line);
void CTLineDraw(CTLineRef line, CGContextRef context);
double CTLineGetTypographicBounds(CTLineRef line, CGFloat *ascent, CGFloat *descent, CGFloat *leading);
CGRect CTLineGetBoundsWithOptions(CTLineRef line, CTLineBoundsOptions options);
CGRect CTLineGetImageBounds(CTLineRef line, CGContextRef context);
CFIndex CTLineGetStringIndexForPosition(CTLineRef line, CGPoint position);
CGFloat CTLineGetOffsetForStringIndex(CTLineRef line, CFIndex charIndex, CGFloat *secondaryOffset);

// CTParagraphStyle
CFTypeID CTParagraphStyleGetTypeID(void);
CTParagraphStyleRef CTParagraphStyleCreate(const CTParagraphStyleSetting *settings, size_t settingCount);
bool CTParagraphStyleGetValueForSpecifier(CTParagraphStyleRef paragraphStyle, CTParagraphStyleSpecifier spec, size_t valueBufferSize, void *valueBuffer);
CTParagraphStyleRef CTParagraphStyleCreateCopy(CTParagraphStyleRef paragraphStyle);

// CTFramesetter / CTFrame
CFTypeID CTFramesetterGetTypeID(void);
CTFramesetterRef CTFramesetterCreateWithAttributedString(CFAttributedStringRef attrString);
CTFrameRef CTFramesetterCreateFrame(CTFramesetterRef framesetter, CFRange stringRange, CGPathRef path, CFDictionaryRef frameAttributes);
CGSize CTFramesetterSuggestFrameSizeWithConstraints(CTFramesetterRef framesetter, CFRange stringRange, CFDictionaryRef frameAttributes, CGSize constraints, CFRange *fitRange);
CFTypeID CTFrameGetTypeID(void);
CFRange CTFrameGetStringRange(CTFrameRef frame);
CFRange CTFrameGetVisibleStringRange(CTFrameRef frame);
CGPathRef CTFrameGetPath(CTFrameRef frame);
CFDictionaryRef CTFrameGetFrameAttributes(CTFrameRef frame);
CFArrayRef CTFrameGetLines(CTFrameRef frame);
void CTFrameGetLineOrigins(CTFrameRef frame, CFRange range, CGPoint *origins);
void CTFrameDraw(CTFrameRef frame, CGContextRef context);

#ifdef __cplusplus
}
#endif
