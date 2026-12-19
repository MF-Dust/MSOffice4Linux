#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

@interface M0View : NSView
@end

@implementation M0View
- (void)drawRect:(NSRect)r
{
    [[NSColor redColor] setFill];
    NSRectFill(r);
    [[NSColor blueColor] setStroke];
    NSBezierPath *p = [NSBezierPath bezierPathWithRect:NSInsetRect(r, 8, 8)];
    [p setLineWidth:2.0];
    [p stroke];
}
@end

@interface M0Delegate : NSObject
@property (nonatomic, strong) NSWindow *window;
@property (nonatomic, strong) M0View *view;
@end

@implementation M0Delegate
- (void)finish:(NSTimer *)timer
{
    (void)timer;
    [NSApp terminate:nil];
}

- (void)check:(NSTimer *)timer
{
    (void)timer;
    NSRect f = [self.window frame];
    printf("WINDOW_FRAME %.1f %.1f %.1f %.1f\n", f.origin.x, f.origin.y, f.size.width, f.size.height);
    CHECK([self.window isVisible], "NSWindow isVisible");
    CHECK(self.window.contentView == self.view, "NSWindow contentView");
    CHECK(f.size.width == 320 && f.size.height == 240, "NSWindow frame size");
    NSScreen *screen = [NSScreen mainScreen];
    CHECK(screen != nil, "NSScreen mainScreen");
    if (screen) {
        NSRect sf = [screen frame];
        printf("SCREEN_FRAME %.1f %.1f %.1f %.1f\n", sf.origin.x, sf.origin.y, sf.size.width, sf.size.height);
    }
    CHECK([NSColor redColor] != nil && [NSColor blueColor] != nil, "NSColor");
    CHECK([NSFont systemFontOfSize:12] != nil, "NSFont systemFontOfSize");
    CHECK([NSImage alloc] != nil, "NSImage alloc");
    [self.view display];
    printf("APPKIT_WINDOW_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    fflush(stdout);
    if (getenv("M0_HOLD") != NULL)
        [NSTimer scheduledTimerWithTimeInterval:5.0 target:self selector:@selector(finish:) userInfo:nil repeats:NO];
    else
        [NSApp terminate:nil];
}
@end

int main(void)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

        M0Delegate *delegate = [M0Delegate new];
        NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 320, 240)
                                                 styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                            NSWindowStyleMaskResizable)
                                                   backing:NSBackingStoreBuffered
                                                     defer:NO];
        [w setTitle:@"M0 AppKit Test"];
        M0View *v = [[M0View alloc] initWithFrame:NSMakeRect(0, 0, 320, 240)];
        [w setContentView:v];
        [w makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        delegate.window = w;
        delegate.view = v;
        [NSTimer scheduledTimerWithTimeInterval:0.6 target:delegate selector:@selector(check:) userInfo:nil repeats:NO];
        [NSApp run];
    }
    return failures ? 1 : 0;
}
