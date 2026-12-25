#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <objc/runtime.h>
#include <stdio.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

int main(void) {
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    NSBundle *bundle = [NSBundle bundleWithPath:@"/Applications/Microsoft PowerPoint.app"];
    if (!bundle) {
        printf("SKIP: PowerPoint bundle not present\n");
        [pool drain];
        return 0;
    }

    Class catCls = NSClassFromString(@"NSAssetCatalog");
    id catalog = catCls ? [catCls performSelector:@selector(catalogForBundle:) withObject:bundle] : nil;
    CHECK(catalog != nil, "NSAssetCatalog loaded PowerPoint Assets.car");

    NSArray *names = @[@"ssbtnlt", @"sshvrlt", @"ssclklt", @"ssbtnup", @"ssbtnrt", @"ssbtnlsr"];
    for (NSString *name in names) {
        NSImage *img = [catalog performSelector:@selector(imageNamed:) withObject:name];
        NSArray *reps = img ? [img representations] : nil;
        int has32 = 0, has64 = 0, validCG = 1;
        for (NSImageRep *rep in reps) {
            if ([rep pixelsWide] == 32 && [rep pixelsHigh] == 32) has32 = 1;
            if ([rep pixelsWide] == 64 && [rep pixelsHigh] == 64) has64 = 1;
            NSRect rect = NSZeroRect;
            if ([rep CGImageForProposedRect:&rect context:nil hints:nil] == NULL)
                validCG = 0;
        }
        char msg[128];
        snprintf(msg, sizeof(msg), "LZVN icon '%s' decodes @1x(32) & @2x(64) with valid CGImage", [name UTF8String]);
        CHECK(img != nil && has32 && has64 && validCG, msg);
    }

    [pool drain];
    if (g_fails != 0) {
        fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
        return 1;
    }
    printf("ALL ASSETCATALOG LZVN CHECKS PASSED\n");
    return 0;
}
