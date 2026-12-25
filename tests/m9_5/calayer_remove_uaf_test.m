#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>

static int g_fails = 0;
static int g_deallocs = 0;
static int g_setctx_after_dealloc = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

@interface TrackedLayer : CALayer {
    BOOL _isDeallocated;
}
@end

@implementation TrackedLayer
- (void)_setContext:(id)ctx {
    if (_isDeallocated) {
        g_setctx_after_dealloc++;
    }
    [super _setContext:ctx];
}
- (void)dealloc {
    _isDeallocated = YES;
    g_deallocs++;
    [super dealloc];
}
@end

int main(void) {
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    // 1. Sole-owner superlayer removal (same pattern as ASTextureTiler -removeAllTiles):
    //    while ([[host sublayers] count] > 0) [[[host sublayers] firstObject] removeFromSuperlayer];
    CALayer *host = [[CALayer alloc] init];
    g_deallocs = 0;
    g_setctx_after_dealloc = 0;
    for (int i = 0; i < 64; i++) {
        TrackedLayer *tile = [[TrackedLayer alloc] init];
        TrackedLayer *child = [[TrackedLayer alloc] init];
        [tile addSublayer:child];
        [child release];
        [host addSublayer:tile];
        [tile release]; // host->_sublayers is now the sole owner of tile
    }

    int iterations = 0;
    int sublayers_alive_after_remove = 0;
    while ([[host sublayers] count] > 0) {
        CALayer *tile = [[host sublayers] firstObject];
        [tile setDelegate:nil];
        [tile removeFromSuperlayer];
        // Caller may still inspect/message a sole-owned layer immediately after
        // removeFromSuperlayer before the enclosing autorelease pool drains.
        if ([[tile sublayers] count] == 1)
            sublayers_alive_after_remove++;
        iterations++;
    }

    CHECK(iterations == 64, "removed all 64 sole-owner tiles");
    CHECK(sublayers_alive_after_remove == 64, "removed tiles stay valid until autorelease pool drain");
    CHECK(g_setctx_after_dealloc == 0, "no _setContext: sent after dealloc during removeFromSuperlayer");
    [host release];

    // 2. Removing a layer with no superlayer must still be safe.
    TrackedLayer *orphan = [[TrackedLayer alloc] init];
    [orphan removeFromSuperlayer];
    // 3. presentationLayer / modelLayer must be implemented (uncommitted -> nil, modelLayer -> self).
    CHECK([orphan presentationLayer] == nil, "uncommitted CALayer presentationLayer returns nil");
    CHECK([orphan modelLayer] == orphan, "CALayer modelLayer returns self");
    [orphan release];

    [pool drain];
    CHECK(g_deallocs == 129, "all 64 tiles, 64 children, and orphan cleanly deallocated on pool drain (no leak)");
    if (g_fails != 0) {
        fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
        return 1;
    }
    printf("ALL CALAYER REMOVEFROM-SUPERLAYER UAF CHECKS PASSED\n");
    return 0;
}
