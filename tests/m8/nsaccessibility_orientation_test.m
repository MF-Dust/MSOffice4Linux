#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <stdio.h>

@interface DummyObserver : NSObject
@end
@implementation DummyObserver
- (void)observeValueForKeyPath:(NSString *)kp ofObject:(id)obj change:(NSDictionary *)chg context:(void *)ctx {
    (void)kp; (void)obj; (void)chg; (void)ctx;
}
@end

static int check_elem(const char *label, id elem) {
    if (![elem respondsToSelector:@selector(setAccessibilityOrientation:)] ||
        ![elem respondsToSelector:@selector(accessibilityOrientation)]) {
        fprintf(stderr, "FAIL: %s missing orientation selector\n", label);
        return 1;
    }
    if ([elem accessibilityOrientation] != NSAccessibilityOrientationUnknown) {
        fprintf(stderr, "FAIL: %s default orientation != Unknown\n", label);
        return 2;
    }
    [elem setAccessibilityOrientation:NSAccessibilityOrientationHorizontal];
    if ([elem accessibilityOrientation] != NSAccessibilityOrientationHorizontal) {
        fprintf(stderr, "FAIL: %s orientation round-trip failed\n", label);
        return 3;
    }
    [elem accessibilitySetValue:@(NSAccessibilityOrientationVertical)
                   forAttribute:NSAccessibilityOrientationAttribute];
    if ([[elem accessibilityAttributeValue:NSAccessibilityOrientationAttribute] integerValue] != NSAccessibilityOrientationVertical) {
        fprintf(stderr, "FAIL: %s legacy orientation round-trip failed\n", label);
        return 4;
    }

    [elem setAccessibilityHorizontalUnits:NSAccessibilityUnitsInches];
    [elem setAccessibilityVerticalUnits:NSAccessibilityUnitsCentimeters];
    if ([elem accessibilityHorizontalUnits] != NSAccessibilityUnitsInches ||
        [elem accessibilityVerticalUnits] != NSAccessibilityUnitsCentimeters) {
        fprintf(stderr, "FAIL: %s units round-trip failed\n", label);
        return 5;
    }
    if ([[elem accessibilityAttributeValue:NSAccessibilityHorizontalUnitsAttribute] integerValue] != NSAccessibilityUnitsInches ||
        [[elem accessibilityAttributeValue:NSAccessibilityVerticalUnitsAttribute] integerValue] != NSAccessibilityUnitsCentimeters) {
        fprintf(stderr, "FAIL: %s legacy units round-trip failed\n", label);
        return 6;
    }
    return 0;
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
        DummyObserver *obs = [[DummyObserver alloc] init];
        [view addObserver:obs forKeyPath:@"frame" options:0 context:NULL];
        if (check_elem("NSKVONotifying_NSView", view) != 0) return 1;
        [view removeObserver:obs forKeyPath:@"frame"];
        [obs release];
        [view release];

        NSAccessibilityElement *ae = [[NSAccessibilityElement alloc] init];
        if (check_elem("NSAccessibilityElement", ae) != 0) return 2;
        [ae release];

        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 100, 100)
                                                    styleMask:NSTitledWindowMask
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        if (check_elem("NSWindow", win) != 0) return 3;
        [win release];

        printf("PASS: nsaccessibility_orientation_test\n");
    }
    return 0;
}
