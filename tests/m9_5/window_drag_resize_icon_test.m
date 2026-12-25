#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#include <stdio.h>

@interface NSWindow (PrivateResizeTest)
- (int) _resizeDirectionAtWindowPoint: (NSPoint) point;
- (BOOL) _hasInvisibleTitlebarForStyleMask: (NSUInteger) styleMask;
@end

@interface TestFlippedIconView : NSView
@property (nonatomic, retain) NSImage *img;
@property (nonatomic) int mode;
@end

@implementation TestFlippedIconView
- (BOOL) isFlipped { return YES; }
- (void) drawRect: (NSRect) r {
    [[NSColor whiteColor] setFill];
    NSRectFill(r);
    if (self.mode == 0) {
        NSButtonCell *bc = [[[NSButtonCell alloc] init] autorelease];
        [bc setBordered: NO];
        [bc setImage: self.img];
        [bc setImagePosition: NSImageOnly];
        [bc drawImage: self.img withFrame: NSMakeRect(0, 0, 16, 16) inView: self];
    } else if (self.mode == 1) {
        NSSegmentedCell *sc = [[[NSSegmentedCell alloc] init] autorelease];
        [sc setSegmentCount: 1];
        [sc setSegmentStyle: NSSegmentStyleSmallSquare];
        [sc setWidth: 16 forSegment: 0];
        [sc setImage: self.img forSegment: 0];
        [sc drawWithFrame: NSMakeRect(0, 0, 16, 16) inView: self];
    } else if (self.mode == 2) {
        [self.img drawInRect: NSMakeRect(0, 0, 16, 16)
                    fromRect: NSZeroRect
                   operation: NSCompositeSourceOver
                    fraction: 1.0
              respectFlipped: YES
                       hints: nil];
    } else if (self.mode == 3) {
        [self.img drawInRect: NSMakeRect(0, 0, 16, 16)
                    fromRect: NSZeroRect
                   operation: NSCompositeSourceOver
                    fraction: 1.0];
    } else if (self.mode == 4) {
        [self.img drawInRect: NSMakeRect(0, 0, 16, 16)
                    fromRect: NSZeroRect
                   operation: NSCompositeSourceOver
                    fraction: 1.0
              respectFlipped: NO
                       hints: nil];
    }
}
@end

static NSImage *makeTopRedBottomBlueImage(void) {
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes: NULL pixelsWide: 16 pixelsHigh: 16
        bitsPerSample: 8 samplesPerPixel: 4 hasAlpha: YES isPlanar: NO
        colorSpaceName: NSDeviceRGBColorSpace bytesPerRow: 64 bitsPerPixel: 32] autorelease];
    unsigned char *p = [rep bitmapData];
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            unsigned char *px = p + y * 64 + x * 4;
            if (y < 8) { px[0] = 255; px[1] = 0; px[2] = 0; px[3] = 255; }
            else       { px[0] = 0;   px[1] = 0; px[2] = 255; px[3] = 255; }
        }
    }
    NSImage *img = [[[NSImage alloc] initWithSize: NSMakeSize(16, 16)] autorelease];
    [img addRepresentation: rep];
    return img;
}

static int check_icon_mode(const char *name, int mode, NSImage *img, int expect_upright) {
    TestFlippedIconView *v = [[[TestFlippedIconView alloc] initWithFrame: NSMakeRect(0, 0, 16, 16)] autorelease];
    v.img = img;
    v.mode = mode;
    NSBitmapImageRep *out = [v bitmapImageRepForCachingDisplayInRect: NSMakeRect(0, 0, 16, 16)];
    [v cacheDisplayInRect: NSMakeRect(0, 0, 16, 16) toBitmapImageRep: out];
    unsigned char *d = [out bitmapData];
    unsigned char *top = d + 2 * [out bytesPerRow] + 8 * 4;
    unsigned char *bot = d + 13 * [out bytesPerRow] + 8 * 4;
    int upright = (top[0] > 200 && bot[2] > 200);
    int flipped = (top[2] > 200 && bot[0] > 200);
    int ok = expect_upright ? upright : flipped;
    fprintf(stderr, "icon %-24s top=(%u,%u,%u) bot=(%u,%u,%u) ok=%d\n",
            name, top[0], top[1], top[2], bot[0], bot[1], bot[2], ok);
    return ok ? 0 : 1;
}

static int test_window_resize_and_discard(void) {
    int fails = 0;
    NSUInteger officeStyle = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                             NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable |
                             NSWindowStyleMaskTexturedBackground | NSWindowStyleMaskFullSizeContentView;
    NSWindow *win = [[[NSWindow alloc] initWithContentRect: NSMakeRect(100, 100, 640, 400)
                                                 styleMask: officeStyle
                                                   backing: NSBackingStoreBuffered
                                                     defer: NO] autorelease];
    [win setTitlebarAppearsTransparent: YES];
    [win setMinSize: NSMakeSize(300, 200)];
    NSView *sub = [[[NSView alloc] initWithFrame: [[win contentView] bounds]] autorelease];
    [sub setAutoresizingMask: NSViewWidthSizable | NSViewHeightSizable];
    [[win contentView] addSubview: sub];

    if (![win _hasInvisibleTitlebarForStyleMask: officeStyle]) {
        fprintf(stderr, "FAIL: expected hidden titlebar\n");
        fails++;
    }
    NSSize f = [win frame].size;
    // Check all 8 directions + interior
    struct { double x, y; int expect; const char *label; } cases[] = {
        { 2, f.height - 2, 0, "TL" },
        { f.width / 2, f.height - 2, 1, "T" },
        { f.width - 2, f.height - 2, 2, "TR" },
        { f.width - 2, f.height / 2, 3, "R" },
        { f.width - 2, 2, 4, "BR" },
        { f.width / 2, 2, 5, "B" },
        { 2, 2, 6, "BL" },
        { 2, f.height / 2, 7, "L" },
        { f.width / 2, f.height / 2, -1, "CENTER" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int got = [win _resizeDirectionAtWindowPoint: NSMakePoint(cases[i].x, cases[i].y)];
        if (got != cases[i].expect) {
            fprintf(stderr, "FAIL: edge %s got=%d expect=%d\n", cases[i].label, got, cases[i].expect);
            fails++;
        }
    }

    // Non-resizable window must return -1 even on edges
    NSWindow *fixed = [[[NSWindow alloc] initWithContentRect: NSMakeRect(100, 100, 400, 300)
                                                   styleMask: NSWindowStyleMaskBorderless
                                                     backing: NSBackingStoreBuffered
                                                       defer: NO] autorelease];
    if ([fixed _resizeDirectionAtWindowPoint: NSMakePoint(1, 1)] != -1) {
        fprintf(stderr, "FAIL: non-resizable window returned resize dir\n");
        fails++;
    }

    // Programmatic move & resize must sync frame and autoresizing subview
    [win setFrameOrigin: NSMakePoint(180, 160)];
    [win setFrame: NSMakeRect(180, 160, 820, 520) display: YES];
    NSRect nf = [win frame];
    if (nf.origin.x != 180 || nf.origin.y != 160 || nf.size.width != 820 || nf.size.height != 520) {
        fprintf(stderr, "FAIL: setFrame got (%.0f,%.0f %.0fx%.0f)\n",
                nf.origin.x, nf.origin.y, nf.size.width, nf.size.height);
        fails++;
    }
    if ([sub frame].size.width != [[win contentView] bounds].size.width ||
        [sub frame].size.height != [[win contentView] bounds].size.height) {
        fprintf(stderr, "FAIL: subview did not resize with contentView\n");
        fails++;
    }

    // discardEventsMatchingMask:beforeEvent: must succeed without throwing
    [win discardEventsMatchingMask: NSAnyEventMask beforeEvent: nil];

    // Modal window performClose: must abort modal and close on the first click
    NSWindow *modalWin = [[[NSWindow alloc] initWithContentRect: NSMakeRect(200, 200, 320, 200)
                                                      styleMask: NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                        backing: NSBackingStoreBuffered
                                                          defer: NO] autorelease];
    [modalWin setReleasedWhenClosed: NO];
    NSModalSession session = [NSApp beginModalSessionForWindow: modalWin];
    if ([NSApp modalWindow] != modalWin || ![modalWin isVisible]) {
        fprintf(stderr, "FAIL: modal window did not become modal/visible\n");
        fails++;
    }
    [modalWin performClose: nil];
    if ([modalWin isVisible]) {
        fprintf(stderr, "FAIL: modal window remained visible after 1st performClose:\n");
        fails++;
    }
    [NSApp endModalSession: session];

    fprintf(stderr, "window_resize_and_discard: fails=%d\n", fails);
    return fails;
}

int main(void) {
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    int fails = 0;
    NSImage *img = makeTopRedBottomBlueImage();
    fails += check_icon_mode("NSButtonCell", 0, img, 1);
    fails += check_icon_mode("NSSegmentedCell", 1, img, 1);
    fails += check_icon_mode("respectFlipped=YES", 2, img, 1);
    fails += check_icon_mode("draw4 plain flipped", 3, img, 1);
    fails += check_icon_mode("respectFlipped=NO", 4, img, 0);
    fails += test_window_resize_and_discard();
    [pool drain];
    fprintf(stderr, "window_drag_resize_icon_test: %s (fails=%d)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
