#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)
#define CHECK_STR(sym, expected) do { \
    CFStringRef _s = (sym); \
    char _buf[256]; \
    int _ok = _s != NULL && CFGetTypeID(_s) == CFStringGetTypeID() && CFStringGetCString(_s, _buf, sizeof(_buf), kCFStringEncodingUTF8) && strcmp(_buf, expected) == 0; \
    CHECK(_ok, #sym " value"); \
    if (!_ok && _s != NULL && CFGetTypeID(_s) == CFStringGetTypeID()) { \
        CFStringGetCString(_s, _buf, sizeof(_buf), kCFStringEncodingUTF8); printf("INFO %s got '%s' expected '%s'\n", #sym, _buf, expected); \
    } \
} while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK_STR(kCMTextMarkupAttribute_Alignment, "CMWritingDirectionAlignment");
    CHECK_STR(kCMTextMarkupAttribute_ForegroundColorARGB, "CMForegroundColorARGB");
    CHECK_STR(kCMTextMarkupAttribute_BackgroundColorARGB, "CMBackgroundColorARGB");
    CHECK_STR(kCMTextMarkupAttribute_CharacterBackgroundColorARGB, "CMCharacterBackgroundColorARGB");
    CHECK_STR(kCMTextMarkupAttribute_BoldStyle, "CMBoldStyle");
    CHECK_STR(kCMTextMarkupAttribute_ItalicStyle, "CMItalicStyle");
    CHECK_STR(kCMTextMarkupAttribute_UnderlineStyle, "CMUnderlineStyle");
    CHECK_STR(kCMTextMarkupAttribute_FontFamilyName, "CMFontFamilyName");
    CHECK_STR(kCMTextMarkupAttribute_GenericFontFamilyName, "CMGenericFontFamilyName");
    CHECK_STR(kCMTextMarkupAttribute_BaseFontSizePercentageRelativeToVideoHeight, "CMBaseFontSizePercentage");
    CHECK_STR(kCMTextMarkupAttribute_RelativeFontSize, "CMRelativeFontSize");
    CHECK_STR(kCMTextMarkupAttribute_VerticalLayout, "CMVerticalLayout");
    CHECK_STR(kCMTextMarkupAttribute_TextPositionPercentageRelativeToWritingDirection, "CMWritingDirectionTextPositionPercentage");
    CHECK_STR(kCMTextMarkupAttribute_OrthogonalLinePositionPercentageRelativeToWritingDirection, "CMWritingDirectionOrthogonalLinePositionPercentage");
    CHECK_STR(kCMTextMarkupAttribute_WritingDirectionSizePercentage, "CMWritingDirectionSizePercentage");
    CHECK_STR(kCMTextMarkupAttribute_CharacterEdgeStyle, "CMCharacterEdgeStyle");
    CHECK_STR(kCMTextMarkupAlignmentType_Start, "CMWDA_start");
    CHECK_STR(kCMTextMarkupAlignmentType_Middle, "CMWDA_middle");
    CHECK_STR(kCMTextMarkupAlignmentType_End, "CMWDA_end");
    CHECK_STR(kCMTextMarkupAlignmentType_Left, "CMWDA_left");
    CHECK_STR(kCMTextMarkupAlignmentType_Right, "CMWDA_right");
    CHECK_STR(kCMTextMarkupGenericFontName_Default, "CMGenericFontName_Default");
    CHECK_STR(kCMTextMarkupGenericFontName_Serif, "CMGenericFontName_Serif");
    CHECK_STR(kCMTextMarkupGenericFontName_SansSerif, "CMGenericFontName_SansSerif");
    CHECK_STR(kCMTextMarkupGenericFontName_Monospace, "CMGenericFontName_Monospace");
    CHECK_STR(kCMTextMarkupGenericFontName_ProportionalSerif, "CMGenericFontName_ProportionalSerif");
    CHECK_STR(kCMTextMarkupGenericFontName_ProportionalSansSerif, "CMGenericFontName_ProportionalSansSerif");
    CHECK_STR(kCMTextMarkupGenericFontName_MonospaceSerif, "CMGenericFontName_MonospaceSerif");
    CHECK_STR(kCMTextMarkupGenericFontName_MonospaceSansSerif, "CMGenericFontName_MonospaceSansSerif");
    CHECK_STR(kCMTextMarkupGenericFontName_Casual, "CMGenericFontName_Casual");
    CHECK_STR(kCMTextMarkupGenericFontName_Cursive, "CMGenericFontName_Cursive");
    CHECK_STR(kCMTextMarkupGenericFontName_Fantasy, "CMGenericFontName_Fantasy");
    CHECK_STR(kCMTextMarkupGenericFontName_SmallCapital, "CMGenericFontName_SmallCapital");
    CHECK_STR(kCMTextVerticalLayout_LeftToRight, "CMVerticalLayout_LeftToRight");
    CHECK_STR(kCMTextVerticalLayout_RightToLeft, "CMVerticalLayout_RightToLeft");
    CHECK_STR(kCMTextMarkupCharacterEdgeStyle_None, "CMCharacterEdgeStyle_None");
    CHECK_STR(kCMTextMarkupCharacterEdgeStyle_Raised, "CMCharacterEdgeStyle_Raised");
    CHECK_STR(kCMTextMarkupCharacterEdgeStyle_Depressed, "CMCharacterEdgeStyle_Depressed");
    CHECK_STR(kCMTextMarkupCharacterEdgeStyle_Uniform, "CMCharacterEdgeStyle_Uniform");
    CHECK_STR(kCMTextMarkupCharacterEdgeStyle_DropShadow, "CMCharacterEdgeStyle_DropShadow");
    printf("COREMEDIA_TEXTMARKUP_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
