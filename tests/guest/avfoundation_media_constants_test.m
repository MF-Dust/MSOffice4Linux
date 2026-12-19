#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>
#include <stdio.h>

static int failures = 0;
#define CHECK_STR(sym, expected) do { \
    id _s = (sym); \
    BOOL _ok = [_s isKindOfClass:[NSString class]] && [_s isEqualToString:expected]; \
    if (_ok) printf("PASS %s value\n", #sym); \
    else { printf("FAIL %s got %s expected %s\n", #sym, _s ? [[_s description] UTF8String] : "nil", expected); failures++; } \
} while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        CHECK_STR(AVMediaTypeSubtitle, @"sbtl");
        CHECK_STR(AVMediaTypeClosedCaption, @"clcp");
        CHECK_STR(AVMediaCharacteristicLegible, @"AVMediaCharacteristicLegible");
        CHECK_STR(AVMediaCharacteristicContainsOnlyForcedSubtitles, @"public.subtitles.forced-only");
        CHECK_STR(AVMediaCharacteristicVisual, @"AVMediaCharacteristicVisual");
        CHECK_STR(AVMediaCharacteristicAudible, @"AVMediaCharacteristicAudible");
    }
    printf("AVFOUNDATION_MEDIA_CONSTANTS_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
