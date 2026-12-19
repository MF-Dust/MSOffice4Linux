#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>
#import <Security/Security.h>
#include <string.h>
#include <stdlib.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

static void test_corefoundation(void)
{
    @autoreleasepool {
        CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, "hello CF", kCFStringEncodingUTF8);
        CHECK(s != NULL && CFStringGetLength(s) == 8, "CoreFoundation CFString");
        if (s) CFRelease(s);

        const void *vals[3] = { CFSTR("a"), CFSTR("b"), CFSTR("c") };
        CFArrayRef arr = CFArrayCreate(kCFAllocatorDefault, vals, 3, &kCFTypeArrayCallBacks);
        CHECK(arr != NULL && CFArrayGetCount(arr) == 3, "CoreFoundation CFArray");
        if (arr) CFRelease(arr);

        CFMutableDictionaryRef dict = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(dict, CFSTR("key"), CFSTR("value"));
        CFStringRef got = CFDictionaryGetValue(dict, CFSTR("key"));
        CHECK(got != NULL && CFStringCompare(got, CFSTR("value"), 0) == kCFCompareEqualTo,
              "CoreFoundation CFDictionary");
        CFRelease(dict);

        CFURLRef url = CFURLCreateWithString(kCFAllocatorDefault, CFSTR("file:///tmp/m0"), NULL);
        CHECK(url != NULL, "CoreFoundation CFURL");
        if (url) CFRelease(url);
    }
}

static void test_coregraphics(void)
{
    const size_t w = 64, h = 64;
    unsigned char *buf = calloc(w * h * 4, 1);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(buf, w, h, 8, w * 4, cs,
                                             kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CHECK(ctx != NULL, "CoreGraphics CGBitmapContextCreate");
    if (ctx) {
        CGContextSetRGBFillColor(ctx, 1.0, 0.0, 0.0, 1.0);
        CGContextFillRect(ctx, CGRectMake(0, 0, 32, 64));
        CGContextSetRGBFillColor(ctx, 0.0, 0.0, 1.0, 1.0);
        CGContextFillRect(ctx, CGRectMake(32, 0, 32, 64));
        CGContextFlush(ctx);
        unsigned char *p = buf + (10 * w + 10) * 4;
        CHECK(p[0] > 200 && p[1] < 40 && p[2] < 40, "CoreGraphics fill red pixel");
        unsigned char *q = buf + (10 * w + 50) * 4;
        CHECK(q[2] > 200 && q[0] < 40 && q[1] < 40, "CoreGraphics fill blue pixel");

        CGMutablePathRef path = CGPathCreateMutable();
        CGPathAddRect(path, NULL, CGRectMake(4, 4, 10, 10));
        CHECK(CGPathContainsPoint(path, NULL, CGPointMake(5, 5), false), "CoreGraphics CGPath");
        CGPathRelease(path);

        CGImageRef img = CGBitmapContextCreateImage(ctx);
        CHECK(img != NULL && CGImageGetWidth(img) == w && CGImageGetHeight(img) == h,
              "CoreGraphics CGImage");
        if (img) CGImageRelease(img);
        CGContextRelease(ctx);
    }
    if (cs) CGColorSpaceRelease(cs);
    free(buf);
}

static void test_coretext(void)
{
    @autoreleasepool {
        CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica"), 24.0, NULL);
        CHECK(font != NULL, "CoreText CTFontCreateWithName");
        if (font) {
            CFStringRef ps = CTFontCopyPostScriptName(font);
            if (ps) {
                char buf[128];
                CFStringGetCString(ps, buf, sizeof(buf), kCFStringEncodingUTF8);
                printf("INFO CTFont PostScriptName=%s\n", buf);
                CFRelease(ps);
            }
            CHECK(CTFontGetAscent(font) > 0 || CTFontGetDescent(font) > 0, "CoreText font metrics");

            CFStringRef text = CFSTR("Hello CoreText");
            const void *keys[1] = { kCTFontAttributeName };
            const void *vals[1] = { font };
            CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 1,
                &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            CFAttributedStringRef as = CFAttributedStringCreate(kCFAllocatorDefault, text, attrs);
            CTLineRef line = CTLineCreateWithAttributedString(as);
            CHECK(line != NULL && CTLineGetGlyphCount(line) > 0, "CoreText CTLine glyphs");
            if (line) {
                CGFloat width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
                printf("INFO CTLine width=%.2f\n", (double)width);
                CHECK(width > 0, "CoreText CTLine typographic width");

                unsigned char *buf = calloc(200 * 80 * 4, 1);
                CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
                CGContextRef ctx = CGBitmapContextCreate(buf, 200, 80, 8, 200 * 4, cs,
                    kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
                if (ctx) {
                    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
                    CGContextFillRect(ctx, CGRectMake(0, 0, 200, 80));
                    CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
                    CGContextSetTextPosition(ctx, 10, 30);
                    CTLineDraw(line, ctx);
                    CGContextFlush(ctx);
                    int nonwhite = 0;
                    for (int i = 0; i < 200 * 80 * 4; i += 4)
                        if (buf[i] < 200) nonwhite++;
                    printf("INFO CTLineDraw dark pixels=%d\n", nonwhite);
                    CHECK(nonwhite > 0, "CoreText CTLineDraw rasterizes");
                    CGContextRelease(ctx);
                }
                if (cs) CGColorSpaceRelease(cs);
                free(buf);
                CFRelease(line);
            }
            if (as) CFRelease(as);
            if (attrs) CFRelease(attrs);
            CFRelease(font);
        }
    }
}

static void test_quartzcore(void)
{
    @autoreleasepool {
        CALayer *layer = [CALayer layer];
        CHECK(layer != nil, "QuartzCore CALayer");
        layer.bounds = CGRectMake(0, 0, 100, 50);
        layer.position = CGPointMake(50, 25);
        layer.backgroundColor = [[NSColor redColor] CGColor];
        CALayer *sub = [CALayer layer];
        sub.frame = CGRectMake(10, 10, 20, 20);
        [layer addSublayer:sub];
        CHECK(layer.sublayers.count == 1, "QuartzCore addSublayer");

        [CATransaction begin];
        [CATransaction setAnimationDuration:0.25];
        CABasicAnimation *anim = [CABasicAnimation animationWithKeyPath:@"opacity"];
        anim.fromValue = @1.0;
        anim.toValue = @0.0;
        anim.duration = 0.25;
        [layer addAnimation:anim forKey:@"fade"];
        [CATransaction commit];
        CHECK([layer animationForKey:@"fade"] != nil, "QuartzCore CABasicAnimation/CATransaction");

        unsigned char *buf = calloc(100 * 50 * 4, 1);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(buf, 100, 50, 8, 100 * 4, cs,
            kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
        if (ctx) {
            [layer drawInContext:ctx];
            CGContextFlush(ctx);
            printf("INFO CALayer drawInContext pixel0=%u,%u,%u,%u\n", buf[0], buf[1], buf[2], buf[3]);
            CGContextRelease(ctx);
        }
        if (cs) CGColorSpaceRelease(cs);
        free(buf);
        [layer display];
        CHECK(layer.contents != nil, "QuartzCore CALayer display contents");
    }
}

static void test_security(void)
{
    unsigned char rnd[16];
    memset(rnd, 0, sizeof(rnd));
    OSStatus st = SecRandomCopyBytes(kSecRandomDefault, sizeof(rnd), rnd);
    int nonzero = 0;
    for (size_t i = 0; i < sizeof(rnd); i++) nonzero += rnd[i] != 0;
    printf("INFO SecRandomCopyBytes status=%d nonzero=%d\n", (int)st, nonzero);
    CHECK(st == errSecSuccess && nonzero > 0, "Security SecRandomCopyBytes");

    NSMutableDictionary *add = [NSMutableDictionary dictionary];
    [add setObject:(__bridge id)kSecClassGenericPassword forKey:(__bridge id)kSecClass];
    [add setObject:@"org.darlingoffice.m0" forKey:(__bridge id)kSecAttrService];
    [add setObject:@"m0account" forKey:(__bridge id)kSecAttrAccount];
    [add setObject:[@"secret" dataUsingEncoding:NSUTF8StringEncoding] forKey:(__bridge id)kSecValueData];
    OSStatus addStatus = SecItemAdd((__bridge CFDictionaryRef)add, NULL);
    printf("INFO SecItemAdd status=%d\n", (int)addStatus);

    NSDictionary *query = @{
        (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
        (__bridge id)kSecAttrService: @"org.darlingoffice.m0",
        (__bridge id)kSecAttrAccount: @"m0account",
        (__bridge id)kSecReturnData: @YES,
    };
    CFTypeRef result = NULL;
    OSStatus copyStatus = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
    printf("INFO SecItemCopyMatching status=%d\n", (int)copyStatus);
    CHECK(copyStatus == errSecSuccess && result != NULL, "Security SecItemAdd/CopyMatching");
    if (result) CFRelease(result);

    NSDictionary *del = @{
        (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
        (__bridge id)kSecAttrService: @"org.darlingoffice.m0",
        (__bridge id)kSecAttrAccount: @"m0account",
    };
    OSStatus delStatus = SecItemDelete((__bridge CFDictionaryRef)del);
    printf("INFO SecItemDelete status=%d\n", (int)delStatus);
}

int main(void)
{
    test_corefoundation();
    test_coregraphics();
    test_coretext();
    test_quartzcore();
    test_security();
    printf("FRAMEWORK_SMOKE_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
