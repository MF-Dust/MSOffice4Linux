#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        CHECK(kCGPDFContextAllowsCopying != NULL && CFGetTypeID(kCGPDFContextAllowsCopying) == CFStringGetTypeID(),
              "kCGPDFContextAllowsCopying is CFString");
        CHECK(kCGPDFContextAllowsPrinting != NULL && CFGetTypeID(kCGPDFContextAllowsPrinting) == CFStringGetTypeID(),
              "kCGPDFContextAllowsPrinting is CFString");
        CHECK(CFStringCompare(kCGPDFContextAllowsCopying, CFSTR("kCGPDFContextAllowsCopying"), 0) == kCFCompareEqualTo,
              "kCGPDFContextAllowsCopying value");
        CHECK(CFStringCompare(kCGPDFContextAllowsPrinting, CFSTR("kCGPDFContextAllowsPrinting"), 0) == kCFCompareEqualTo,
              "kCGPDFContextAllowsPrinting value");
        CHECK(!CFEqual(kCGPDFContextAllowsCopying, kCGPDFContextAllowsPrinting), "copying/printing keys distinct");

        /* Passing the keys in the auxiliary dictionary must not crash CGPDFContextCreate. */
        CFMutableDataRef data = CFDataCreateMutable(kCFAllocatorDefault, 0);
        CGDataConsumerRef consumer = CGDataConsumerCreateWithCFData(data);
        CGRect box = CGRectMake(0, 0, 100, 100);
        const void *keys[2] = { kCGPDFContextAllowsCopying, kCGPDFContextAllowsPrinting };
        const void *vals[2] = { kCFBooleanFalse, kCFBooleanTrue };
        CFDictionaryRef info = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 2,
                                                   &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CGContextRef ctx = CGPDFContextCreate(consumer, &box, info);
        CHECK(ctx != NULL, "CGPDFContextCreate with AllowsCopying/AllowsPrinting options");
        if (ctx) {
            CGPDFContextBeginPage(ctx, NULL);
            CGContextSetRGBFillColor(ctx, 1, 0, 0, 1);
            CGContextFillRect(ctx, CGRectMake(0, 0, 10, 10));
            CGPDFContextEndPage(ctx);
            CGPDFContextClose(ctx);
            CGContextRelease(ctx);
            CHECK(CFDataGetLength(data) > 0, "PDF data written");
        }
        CFRelease(info);
        CGDataConsumerRelease(consumer);
        CFRelease(data);
    }
    printf("COREGRAPHICS_PDF_KEYS_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
