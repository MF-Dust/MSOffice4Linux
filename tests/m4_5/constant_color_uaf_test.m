/*
 * M4.5 guest unit test for named constant NSColor singleton ownership.
 *
 * Reproduces the Word split-view pattern:
 *   _splitterColor = [NSColor grayColor];     // unretained
 *   [_splitterColor release];                 // over-release
 *   // autorelease pool drains
 * Verifies all 15 named constant colors:
 *   - remain valid and equal after repeated unowned release calls and pool churn
 *   - return the same singleton pointer across calls
 *   - colorWithAlphaComponent: returns a normal releasable NSColor (not immortal)
 *   - isEqual: is symmetric with NSColor_CGColor
 */

#import <AppKit/AppKit.h>
#include <stdio.h>

static int g_checks = 0;
static int g_fails = 0;

static void expect(int cond, const char *name) {
    g_checks++;
    if (!cond) {
        printf("TEST_FAIL: %s\n", name);
        g_fails++;
    }
}

int main(void) {
    SEL names[] = {
        @selector(blackColor), @selector(whiteColor), @selector(grayColor),
        @selector(darkGrayColor), @selector(lightGrayColor), @selector(redColor),
        @selector(greenColor), @selector(blueColor), @selector(cyanColor),
        @selector(yellowColor), @selector(magentaColor), @selector(orangeColor),
        @selector(purpleColor), @selector(brownColor), @selector(clearColor)
    };
    const int count = (int)(sizeof(names) / sizeof(names[0]));

    NSColor *kept[count];
    NSString *desc[count];

    @autoreleasepool {
        for (int i = 0; i < count; i++) {
            NSColor *c = [NSColor performSelector: names[i]];
            kept[i] = c;
            desc[i] = [[c description] copy];
            // Simulate Word's unowned release inside an autorelease pool (e.g. nib loading).
            for (int r = 0; r < 5; r++) {
                [c release];
            }
            expect([c retain] == c, "retain returns self");
            expect([c autorelease] == c, "autorelease returns self");
            expect([c copy] == c, "copy returns self");
            expect([c retainCount] == NSUIntegerMax, "retainCount is NSUIntegerMax");
        }
    }

    // Churn allocator and autorelease pools thoroughly.
    for (int i = 0; i < 500; i++) {
        @autoreleasepool {
            (void)[NSColor colorWithDeviceRed: (i % 100) / 100.0 green: 0.5 blue: 0.25 alpha: 1.0];
            NSMutableData *pad = [NSMutableData dataWithLength: 64];
            (void)pad;
        }
    }

    for (int i = 0; i < count; i++) {
        NSColor *again = [NSColor performSelector: names[i]];
        expect(again == kept[i], "singleton identity preserved after unowned releases");
        expect([[kept[i] description] isEqualToString: desc[i]], "description intact after pool churn");
        [kept[i] release];
    }

    // Symmetry of isEqual: with regular NSColor_CGColor.
    @autoreleasepool {
        NSColor *g = [NSColor grayColor];
        NSColor *g2 = [NSColor colorWithCalibratedWhite: 0.5 alpha: 1.0];
        // Note: grayColor uses device gray space, match its CGColor directly.
        NSColor *g3 = [NSColor colorWithCGColor: [g CGColor]];
        expect([g isEqual: g3], "constant isEqual: regular");
        expect([g3 isEqual: g], "regular isEqual: constant");
        (void)g2;

        // colorWithAlphaComponent: must produce a normal releasable object, not an immortal singleton.
        NSColor *semi = [g colorWithAlphaComponent: 0.5];
        expect(semi != nil, "colorWithAlphaComponent non-nil");
        expect([semi retainCount] != NSUIntegerMax, "derived alpha color is not immortal");
        expect(fabs([semi alphaComponent] - 0.5) < 0.001, "derived alpha component matches");
    }

    // Word exact split-view sequence repeated 20 times in nested autorelease pools.
    for (int i = 0; i < 20; i++) {
        @autoreleasepool {
            NSColor *splitter = [NSColor grayColor];
            NSColor *newColor = [NSColor colorWithDeviceRed: 0.8 green: 0.8 blue: 0.8 alpha: 1.0];
            if (![splitter isEqual: newColor]) {
                [splitter release];
                splitter = [newColor copy];
            }
            [splitter release];
        }
    }
    expect(YES, "Word splitter release sequence completed 20 iterations");

    for (int i = 0; i < count; i++) [desc[i] release];

    printf("constant_color_uaf_test: checks=%d fails=%d\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
