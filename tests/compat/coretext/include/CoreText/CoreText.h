// Minimal CoreText header for the D20 guest tests. Signatures and enum values match
// the local SDK CoreText.framework/Headers/{CTFont,CTRun,CTLine,CTFrame,CTFrameSetter,CTParagraphStyle,CTStringAttributes}.h.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFAttributedString.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint16_t CGGlyph;

typedef const struct __CTFont *CTFontRef;
typedef const struct __CTLine *CTLineRef;
typedef const struct __CTRun *CTRunRef;
typedef struct __CTFrame *CTFrameRef;
typedef struct __CTFramesetter *CTFramesetterRef;
typedef const struct __CTParagraphStyle *CTParagraphStyleRef;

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
    kCTParagraphStyleSpecifierLineBoundsOptions      = 17,
    kCTParagraphStyleSpecifierCount                  = 18
};

typedef struct CTParagraphStyleSetting {
    CTParagraphStyleSpecifier spec;
    size_t valueSize;
    const void *value;
} CTParagraphStyleSetting;

extern const CFStringRef kCTFontAttributeName;
extern const CFStringRef kCTForegroundColorAttributeName;
extern const CFStringRef kCTForegroundColorFromContextAttributeName;
extern const CFStringRef kCTBackgroundColorAttributeName;
extern const CFStringRef kCTParagraphStyleAttributeName;
extern const CFStringRef kCTKernAttributeName;
extern const CFStringRef kCTTrackingAttributeName;
extern const CFStringRef kCTUnderlineStyleAttributeName;
extern const CFStringRef kCTLigatureAttributeName;
extern const CFStringRef kCTLanguageAttributeName;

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

CFTypeID CTParagraphStyleGetTypeID(void);
CTParagraphStyleRef CTParagraphStyleCreate(const CTParagraphStyleSetting *settings, size_t settingCount);
bool CTParagraphStyleGetValueForSpecifier(CTParagraphStyleRef paragraphStyle, CTParagraphStyleSpecifier spec, size_t valueBufferSize, void *valueBuffer);
CTParagraphStyleRef CTParagraphStyleCreateCopy(CTParagraphStyleRef paragraphStyle);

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
