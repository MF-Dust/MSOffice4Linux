#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];

        // 1. NSStandardWindowButtonCell must report non-collapsed traffic light size (14x16, not 4x14).
        NSButton *closeBtn = [NSWindow standardWindowButton:NSWindowCloseButton
                                              forStyleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable];
        CHECK(closeBtn != nil, "standardWindowButton: returns close button");
        NSSize btnSize = [[closeBtn cell] cellSize];
        CHECK(btnSize.width >= 12.0 && btnSize.height >= 12.0,
              "NSStandardWindowButtonCell cellSize >= 12x12 (not crushed to 4x14)");
        CHECK(closeBtn.intrinsicContentSize.width >= 12.0,
              "NSStandardWindowButton intrinsicContentSize.width >= 12");

        // 2. NSStackView with huggingPriority=1000 stretches cross-axis child & closes gravity-area gap.
        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 800, 500)
                                                    styleMask:NSWindowStyleMaskTitled
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        NSStackView *stack = [[NSStackView alloc] initWithFrame:NSMakeRect(0, 0, 800, 500)];
        [stack setTranslatesAutoresizingMaskIntoConstraints:NO];
        [stack setOrientation:NSUserInterfaceLayoutOrientationVertical];
        [stack setAlignment:NSLayoutAttributeCenterX];
        [stack setDistribution:NSStackViewDistributionGravityAreas];
        [stack setHuggingPriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
        [stack setHuggingPriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationVertical];

        NSView *topView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 80)];
        NSView *midView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
        NSView *botView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 24)];
        [topView setTranslatesAutoresizingMaskIntoConstraints:NO];
        [midView setTranslatesAutoresizingMaskIntoConstraints:NO];
        [botView setTranslatesAutoresizingMaskIntoConstraints:NO];
        [[topView.heightAnchor constraintEqualToConstant:80] setActive:YES];
        [[topView.widthAnchor constraintEqualToConstant:300] setActive:NO];
        NSLayoutConstraint *midPrefW = [midView.widthAnchor constraintEqualToConstant:350];
        [midPrefW setPriority:NSLayoutPriorityDefaultLow]; // 250 — beaten by stack hugH=1000
        [midPrefW setActive:YES];
        [[botView.heightAnchor constraintEqualToConstant:24] setActive:YES];

        [stack addView:topView inGravity:NSStackViewGravityTop];
        [stack addView:midView inGravity:NSStackViewGravityCenter];
        [stack addView:botView inGravity:NSStackViewGravityBottom];

        NSView *cv = [win contentView];
        [cv addSubview:stack];
        [NSLayoutConstraint activateConstraints:@[
            [stack.leadingAnchor constraintEqualToAnchor:cv.leadingAnchor],
            [stack.trailingAnchor constraintEqualToAnchor:cv.trailingAnchor],
            [stack.topAnchor constraintEqualToAnchor:cv.topAnchor],
            [stack.bottomAnchor constraintEqualToAnchor:cv.bottomAnchor],
        ]];
        [cv layoutSubtreeIfNeeded];

        printf("  top=%s mid=%s bot=%s\n",
               [NSStringFromRect(topView.frame) UTF8String],
               [NSStringFromRect(midView.frame) UTF8String],
               [NSStringFromRect(botView.frame) UTF8String]);
        CHECK(topView.frame.size.width > 790.0, "NSStackView hugH=1000 stretches top view to full width");
        CHECK(midView.frame.size.width > 790.0, "NSStackView hugH=1000 beats child width@250");
        CHECK(botView.frame.size.width > 790.0, "NSStackView hugH=1000 stretches bottom view to full width");
        CHECK(midView.frame.size.height >= 379.0 && midView.frame.size.height <= 381.0,
              "NSStackView hugV=1000 closes gravity gap (mid fills 380px with default spacing=8)");

        // 3. Default huggingPriority=250 must still respect child's width@250.
        NSStackView *hugStack = [[NSStackView alloc] initWithFrame:NSMakeRect(0, 0, 800, 100)];
        [hugStack setTranslatesAutoresizingMaskIntoConstraints:NO];
        [hugStack setOrientation:NSUserInterfaceLayoutOrientationVertical];
        [hugStack setAlignment:NSLayoutAttributeCenterX];
        NSView *child = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 200, 40)];
        [child setTranslatesAutoresizingMaskIntoConstraints:NO];
        NSLayoutConstraint *cw = [child.widthAnchor constraintEqualToConstant:200];
        [cw setPriority:NSLayoutPriorityDefaultLow];
        [cw setActive:YES];
        [[child.heightAnchor constraintEqualToConstant:40] setActive:YES];
        [hugStack addView:child inGravity:NSStackViewGravityTop];
        [cv addSubview:hugStack];
        [NSLayoutConstraint activateConstraints:@[
            [hugStack.leadingAnchor constraintEqualToAnchor:cv.leadingAnchor],
            [hugStack.trailingAnchor constraintEqualToAnchor:cv.trailingAnchor],
            [hugStack.topAnchor constraintEqualToAnchor:cv.topAnchor],
            [hugStack.heightAnchor constraintEqualToConstant:100],
        ]];
        [cv layoutSubtreeIfNeeded];
        printf("  default-hug child=%s\n", [NSStringFromRect(child.frame) UTF8String]);
        CHECK(child.frame.size.width < 250.0, "NSStackView default hugH=250 preserves child hugging width@250");

        if (g_fails != 0) {
            fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
            return 1;
        }
        printf("ALL M9.5 NSStackView & NSStandardWindowButton CHECKS PASSED\n");
        return 0;
    }
}
