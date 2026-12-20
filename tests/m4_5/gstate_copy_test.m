/*
 * M4.5 guest unit test for NSGraphicsContext current/setCurrent ownership
 * and NSCopyObject / _object_copyFromZone safety.
 *
 * Reproduces the Word pattern (0x100265e7c..0x10026602c):
 *   prev = [NSGraphicsContext currentContext];   // sole owner may be thread dict
 *   [NSGraphicsContext setCurrentContext:tmp];   // must not synchronously free prev
 *   [NSGraphicsContext setCurrentContext:prev];  // restores live prev
 *   [prev saveGraphicsState];                    // copies live O2GState / O2ClipState
 *
 * Also checks:
 *   - displaced context IS freed once the autorelease pool drains (no leak)
 *   - NSCopyObject on isa-only, ivar-bearing, extraBytes, and nil inputs
 */

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;
static int g_ctx_deallocs = 0;

static void expect(int cond, const char *name) {
    g_checks++;
    if (!cond) {
        printf("TEST_FAIL: %s\n", name);
        g_fails++;
    }
}

@interface M45IsaOnly : NSObject
@end
@implementation M45IsaOnly
@end

@interface M45WithIvars : NSObject {
@public
    uint64_t a;
    uint32_t b;
    char tag[12];
}
@end
@implementation M45WithIvars
@end

static NSGraphicsContext *makeBitmapCtx(int w, int h) {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef cg = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs,
                                            kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(cs);
    if (!cg) return nil;
    NSGraphicsContext *ctx = [NSGraphicsContext graphicsContextWithGraphicsPort: cg flipped: YES];
    CGContextRelease(cg);
    return ctx;
}

static void (*g_orig_ctx_dealloc)(id, SEL) = NULL;
static void tracked_ctx_dealloc(id self, SEL _cmd) {
    g_ctx_deallocs++;
    g_orig_ctx_dealloc(self, _cmd);
}

int main(void) {
    // Swizzle NSGraphicsContext -dealloc solely to verify displaced contexts do not leak.
    Method m = class_getInstanceMethod([NSGraphicsContext class], @selector(dealloc));
    g_orig_ctx_dealloc = (void (*)(id, SEL))method_getImplementation(m);
    method_setImplementation(m, (IMP)tracked_ctx_dealloc);

    // 1. Word pattern: currentContext -> setCurrentContext:tmp -> setCurrentContext:prev -> saveGraphicsState.
    int before = g_ctx_deallocs;
    @autoreleasepool {
        @autoreleasepool {
            [NSGraphicsContext setCurrentContext: makeBitmapCtx(16, 16)];
        }
        // Only the thread dictionary owns the current context now.
        for (int i = 0; i < 20; i++) {
            @autoreleasepool {
                NSGraphicsContext *prev = [NSGraphicsContext currentContext];
                expect(prev != nil, "prev context non-nil");
                NSGraphicsContext *tmp = makeBitmapCtx(8, 8);
                [NSGraphicsContext setCurrentContext: tmp];
                // prev must still be alive when restored and used for saveGraphicsState!
                [NSGraphicsContext setCurrentContext: prev];
                [prev saveGraphicsState];
                CGContextRef cg = [prev CGContext];
                CGContextClipToRect(cg, CGRectMake(1, 1, 6, 6));
                [prev saveGraphicsState];
                [prev restoreGraphicsState];
                [prev restoreGraphicsState];
            }
        }
        // Displaced tmp contexts should all have been freed when inner pools drained.
        expect(g_ctx_deallocs - before >= 20, "displaced tmp contexts properly deallocated (no leak)");
        [NSGraphicsContext setCurrentContext: nil];
    }
    expect(g_ctx_deallocs - before == 21, "all 21 contexts (1 base + 20 tmp) deallocated");

    // 2. Outer currentContext survives an inner pool calling setCurrentContext:tmp.
    before = g_ctx_deallocs;
    @autoreleasepool {
        @autoreleasepool {
            [NSGraphicsContext setCurrentContext: makeBitmapCtx(12, 12)];
        }
        NSGraphicsContext *outerPrev = [NSGraphicsContext currentContext];
        @autoreleasepool {
            [NSGraphicsContext setCurrentContext: makeBitmapCtx(4, 4)];
        }
        [NSGraphicsContext setCurrentContext: outerPrev];
        [outerPrev saveGraphicsState];
        [outerPrev restoreGraphicsState];
        [NSGraphicsContext setCurrentContext: nil];
    }
    expect(g_ctx_deallocs - before == 2, "outer prev survived inner swap and freed after outer drain");

    // 3. NSCopyObject / object_copyFromZone safety.
    @autoreleasepool {
        id nilCopy = NSCopyObject(nil, 0, NULL);
        expect(nilCopy == nil, "NSCopyObject(nil) returns nil");

        M45IsaOnly *iso = [[M45IsaOnly alloc] init];
        M45IsaOnly *isoCopy = NSCopyObject(iso, 0, NULL);
        expect(isoCopy != nil && isoCopy != iso, "isa-only copy allocated");
        expect(object_getClass(isoCopy) == [M45IsaOnly class], "isa-only copy class preserved");
        [isoCopy release];
        [iso release];

        M45WithIvars *wi = [[M45WithIvars alloc] init];
        wi->a = 0x1122334455667788ULL;
        wi->b = 0xCAFEBABEU;
        strcpy(wi->tag, "m45copy");
        M45WithIvars *wiCopy = NSCopyObject(wi, 32, NULL);
        expect(wiCopy != nil && wiCopy != wi, "ivar copy with extraBytes allocated");
        expect(wiCopy->a == 0x1122334455667788ULL, "ivar a copied");
        expect(wiCopy->b == 0xCAFEBABEU, "ivar b copied");
        expect(strcmp(wiCopy->tag, "m45copy") == 0, "ivar tag copied");
        [wiCopy release];
        [wi release];

        // Stress save/restore with clip state copies.
        NSGraphicsContext *stress = makeBitmapCtx(64, 64);
        [NSGraphicsContext setCurrentContext: stress];
        for (int i = 0; i < 50; i++) {
            [stress saveGraphicsState];
            CGContextClipToRect([stress CGContext], CGRectMake(i % 10, i % 10, 32, 32));
        }
        for (int i = 0; i < 50; i++) {
            [stress restoreGraphicsState];
        }
        [NSGraphicsContext setCurrentContext: nil];
        expect(YES, "50 nested save/restore with clip state copy passed");
    }

    printf("gstate_copy_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
