#import <Foundation/Foundation.h>
#import <CoreImage/CoreImage.h>
#include <stdio.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

static void checkValue(const char *name, NSString *actual, NSString *expected)
{
    if (actual == nil || ![actual isKindOfClass:[NSString class]] || ![actual isEqualToString:expected]) {
        printf("FAIL %s is '%s' expected '%s'\n", name,
               actual ? [actual UTF8String] : "(nil)", [expected UTF8String]);
        failures++;
    } else {
        printf("PASS %s = %s\n", name, [actual UTF8String]);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        /* All 14 constants Office/Oimg resolves through QuartzCore's CoreImage re-export. */
        checkValue("kCIApplyOptionExtent", kCIApplyOptionExtent, @"extent");
        checkValue("kCIApplyOptionUserInfo", kCIApplyOptionUserInfo, @"userInfo");
        checkValue("kCIAttributeIdentity", kCIAttributeIdentity, @"CIAttributeIdentity");
        checkValue("kCIAttributeTypeInteger", kCIAttributeTypeInteger, @"CIAttributeTypeInteger");
        checkValue("kCIAttributeTypeCount", kCIAttributeTypeCount, @"CIAttributeTypeCount");
        checkValue("kCIAttributeTypeOpaqueColor", kCIAttributeTypeOpaqueColor, @"CIAttributeTypeOpaqueColor");
        checkValue("kCIAttributeTypeGradient", kCIAttributeTypeGradient, @"CIAttributeTypeGradient");
        checkValue("kCICategoryColorAdjustment", kCICategoryColorAdjustment, @"CICategoryColorAdjustment");
        checkValue("kCISamplerFilterMode", kCISamplerFilterMode, @"CISamplerFilterMode");
        checkValue("kCISamplerFilterNearest", kCISamplerFilterNearest, @"CISamplerFilterNearest");
        checkValue("kCISamplerFilterLinear", kCISamplerFilterLinear, @"CISamplerFilterLinear");
        checkValue("kCISamplerWrapMode", kCISamplerWrapMode, @"CISamplerWrapMode");
        checkValue("kCISamplerWrapBlack", kCISamplerWrapBlack, @"CISamplerWrapBlack");
        checkValue("kCISamplerWrapClamp", kCISamplerWrapClamp, @"CISamplerWrapClamp");
        CHECK([kCIApplyOptionExtent isNotEqualTo:kCIApplyOptionUserInfo], "apply options distinct");
        CHECK([kCISamplerFilterLinear isNotEqualTo:kCISamplerFilterNearest], "sampler filters distinct");
        CHECK([kCISamplerWrapBlack isNotEqualTo:kCISamplerWrapClamp], "sampler wraps distinct");
    }
    printf("COREIMAGE_CONSTANTS_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
