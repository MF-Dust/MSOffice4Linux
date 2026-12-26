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

        // 4. Cell-less NSControl (e.g. NSScroller) must report NSViewNoIntrinsicMetric.
        NSControl *bareCtrl = [[NSControl alloc] initWithFrame:NSMakeRect(0, 0, 15, 200)];
        NSSize bareIC = [bareCtrl intrinsicContentSize];
        CHECK(bareIC.width == NSViewNoIntrinsicMetric && bareIC.height == NSViewNoIntrinsicMetric,
              "Cell-less NSControl intrinsicContentSize is (-1, -1)");

        // 5. Resizable window containing GravityAreas NSStackView with vHug=1000 must stay
        //    at user-resized height after display/fit cycle (not snap back via @748 center pin).
        NSWindow *rw = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 800, 464)
                                                   styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable
                                                     backing:NSBackingStoreBuffered
                                                       defer:NO];
        NSStackView *rstack = [[NSStackView alloc] initWithFrame:NSMakeRect(0, 0, 800, 464)];
        [rstack setTranslatesAutoresizingMaskIntoConstraints:NO];
        [rstack setOrientation:NSUserInterfaceLayoutOrientationVertical];
        [rstack setDistribution:NSStackViewDistributionGravityAreas];
        [rstack setSpacing:0];
        [rstack setHuggingPriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
        [rstack setHuggingPriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationVertical];
        NSView *rTop = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 96)];
        NSView *rMid = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 320)];
        NSView *rBot = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 23)];
        [rTop setTranslatesAutoresizingMaskIntoConstraints:NO];
        [rMid setTranslatesAutoresizingMaskIntoConstraints:NO];
        [rBot setTranslatesAutoresizingMaskIntoConstraints:NO];
        [[rTop.heightAnchor constraintEqualToConstant:96] setActive:YES];
        [[rMid.heightAnchor constraintGreaterThanOrEqualToConstant:320] setActive:YES];
        [[rBot.heightAnchor constraintEqualToConstant:23] setActive:YES];
        [rstack addView:rTop inGravity:NSStackViewGravityLeading];
        [rstack addView:rMid inGravity:NSStackViewGravityCenter];
        [rstack addView:rBot inGravity:NSStackViewGravityTrailing];
        NSView *rcv = [rw contentView];
        [rcv addSubview:rstack];
        [NSLayoutConstraint activateConstraints:@[
            [rstack.leadingAnchor constraintEqualToAnchor:rcv.leadingAnchor],
            [rstack.trailingAnchor constraintEqualToAnchor:rcv.trailingAnchor],
            [rstack.topAnchor constraintEqualToAnchor:rcv.topAnchor],
            [rstack.bottomAnchor constraintEqualToAnchor:rcv.bottomAnchor],
        ]];
        [rw orderFront:nil];
        [rw displayIfNeeded];
        [rw setFrame:NSMakeRect(100, 100, 800, 650) display:YES];
        [rw displayIfNeeded];
        [rw performSelector:@selector(_layoutAndDisplayIfNeeded)];
        printf("  resized window height=%.0f\n", [rw frame].size.height);
        CHECK([rw frame].size.height >= 649.0 && [rw frame].size.height <= 651.0,
              "GravityAreas NSStackView vHug=1000 does not snap resized window height back");
        [rw close];

        if (g_fails != 0) {
            fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
            return 1;
        }
        printf("ALL M9.5 NSStackView & NSStandardWindowButton CHECKS PASSED\n");
        return 0;
    }
}
