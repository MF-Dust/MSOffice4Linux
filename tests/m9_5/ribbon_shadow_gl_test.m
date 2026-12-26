#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <math.h>
#include <stdio.h>

#ifndef GL_TEXTURE_STORAGE_HINT_APPLE
#define GL_TEXTURE_STORAGE_HINT_APPLE 0x85BC
#endif
#ifndef GL_STORAGE_SHARED_APPLE
#define GL_STORAGE_SHARED_APPLE 0x85BF
#endif

static int g_fails = 0;

static void expect_cond(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        g_fails++;
    } else {
        fprintf(stdout, "PASS: %s\n", msg);
    }
}

static int near_pt(NSPoint a, NSPoint b) {
    return fabs(a.x - b.x) < 1.5 && fabs(a.y - b.y) < 1.5;
}

@interface TrackProbeCell : NSCell
@property (assign) int startCount;
@property (assign) int contCount;
@property (assign) int stopCount;
@property (assign) NSPoint startPt;
@property (assign) NSPoint contPt;
@property (assign) NSPoint stopPt;
@end

@implementation TrackProbeCell
- (BOOL)startTrackingAt:(NSPoint)startPoint inView:(NSView *)controlView {
    (void)controlView;
    self.startCount++;
    self.startPt = startPoint;
    return YES;
}
- (BOOL)continueTracking:(NSPoint)lastPoint at:(NSPoint)currentPoint inView:(NSView *)controlView {
    (void)lastPoint; (void)controlView;
    self.contCount++;
    self.contPt = currentPoint;
    return YES;
}
- (void)stopTracking:(NSPoint)lastPoint at:(NSPoint)stopPoint inView:(NSView *)controlView mouseIsUp:(BOOL)flag {
    (void)lastPoint; (void)controlView; (void)flag;
    self.stopCount++;
    self.stopPt = stopPoint;
}
@end

@interface TrackProbeButtonCell : NSButtonCell
@property (assign) int startCount;
@property (assign) int contCount;
@property (assign) int stopCount;
@property (assign) NSPoint startPt;
@property (assign) NSPoint contPt;
@property (assign) NSPoint stopPt;
@end

@implementation TrackProbeButtonCell
- (BOOL)startTrackingAt:(NSPoint)startPoint inView:(NSView *)controlView {
    (void)controlView;
    self.startCount++;
    self.startPt = startPoint;
    return YES;
}
- (BOOL)continueTracking:(NSPoint)lastPoint at:(NSPoint)currentPoint inView:(NSView *)controlView {
    (void)lastPoint; (void)controlView;
    self.contCount++;
    self.contPt = currentPoint;
    return YES;
}
- (void)stopTracking:(NSPoint)lastPoint at:(NSPoint)stopPoint inView:(NSView *)controlView mouseIsUp:(BOOL)flag {
    (void)lastPoint; (void)controlView; (void)flag;
    self.stopCount++;
    self.stopPt = stopPoint;
}
@end

static void test_cell_tracking_coords(void) {
    NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 400, 300)
                                                styleMask:NSWindowStyleMaskTitled
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    NSView *cv = [[NSView alloc] initWithFrame:NSMakeRect(120, 150, 80, 30)];
    [[win contentView] addSubview:cv];

    NSPoint winDown = NSMakePoint(145, 162);
    NSPoint winDrag = NSMakePoint(155, 166);
    NSPoint winUp   = NSMakePoint(160, 168);
    NSPoint expDown = NSMakePoint(25, 12);
    NSPoint expDrag = NSMakePoint(35, 16);
    NSPoint expUp   = NSMakePoint(40, 18);

    NSTimeInterval t = [[NSProcessInfo processInfo] systemUptime];
    NSInteger wn = [win windowNumber];

    // 1. NSCell
    NSEvent *dn = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                     location:winDown modifierFlags:0 timestamp:t
                                 windowNumber:wn context:nil eventNumber:1 clickCount:1 pressure:1.0];
    NSEvent *dr = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                     location:winDrag modifierFlags:0 timestamp:t+0.01
                                 windowNumber:wn context:nil eventNumber:2 clickCount:1 pressure:1.0];
    NSEvent *up = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                     location:winUp modifierFlags:0 timestamp:t+0.02
                                 windowNumber:wn context:nil eventNumber:3 clickCount:1 pressure:0.0];
    [NSApp postEvent:up atStart:NO];
    [NSApp postEvent:dr atStart:YES];

    TrackProbeCell *cell = [[TrackProbeCell alloc] initTextCell:@"Tab"];
    BOOL ok = [cell trackMouse:dn inRect:[cv bounds] ofView:cv untilMouseUp:YES];
    expect_cond(ok, "NSCell trackMouse returns YES on mouse up inside view");
    expect_cond(cell.startCount == 1 && near_pt(cell.startPt, expDown),
          "NSCell startTrackingAt receives controlView-local coordinates");
    expect_cond(cell.contCount >= 1 && near_pt(cell.contPt, expDrag),
          "NSCell continueTracking receives controlView-local coordinates");
    expect_cond(cell.stopCount == 1 && near_pt(cell.stopPt, expUp),
          "NSCell stopTracking receives controlView-local coordinates");

    // 2. NSButtonCell
    NSEvent *dn2 = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                      location:winDown modifierFlags:0 timestamp:t+0.1
                                  windowNumber:wn context:nil eventNumber:4 clickCount:1 pressure:1.0];
    NSEvent *dr2 = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                      location:winDrag modifierFlags:0 timestamp:t+0.11
                                  windowNumber:wn context:nil eventNumber:5 clickCount:1 pressure:1.0];
    NSEvent *up2 = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                      location:winUp modifierFlags:0 timestamp:t+0.12
                                  windowNumber:wn context:nil eventNumber:6 clickCount:1 pressure:0.0];
    [NSApp postEvent:up2 atStart:NO];
    [NSApp postEvent:dr2 atStart:YES];

    TrackProbeButtonCell *bcell = [[TrackProbeButtonCell alloc] initTextCell:@"Insert"];
    BOOL bok = [bcell trackMouse:dn2 inRect:[cv bounds] ofView:cv untilMouseUp:YES];
    expect_cond(bok, "NSButtonCell trackMouse returns YES on mouse up inside view");
    expect_cond(bcell.startCount == 1 && near_pt(bcell.startPt, expDown),
          "NSButtonCell startTrackingAt receives controlView-local coordinates");
    expect_cond(bcell.contCount >= 1 && near_pt(bcell.contPt, expDrag),
          "NSButtonCell continueTracking receives controlView-local coordinates");
    expect_cond(bcell.stopCount == 1 && near_pt(bcell.stopPt, expUp),
          "NSButtonCell stopTracking receives controlView-local coordinates");

    [win close];
}

static void test_transparency_shadow_alpha(void) {
    int w = 200, h = 160;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs,
        kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst);
    expect_cond(ctx != NULL, "NoneSkipFirst bitmap context created");
    if (!ctx) { CGColorSpaceRelease(cs); return; }

    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillRect(ctx, CGRectMake(0, 0, w, h));

    CGFloat rgba[4] = {0, 0, 0, 0.25f};
    CGColorRef sc = CGColorCreate(cs, rgba);
    CGContextSaveGState(ctx);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, 0), 8.0, sc);
    CGContextBeginTransparencyLayer(ctx, NULL);
    CGContextSetRGBFillColor(ctx, 0.2, 0.6, 0.9, 1.0);
    CGContextFillRect(ctx, CGRectMake(50, 40, 100, 80));
    CGContextEndTransparencyLayer(ctx);
    CGContextRestoreGState(ctx);

    unsigned char *px = (unsigned char *)CGBitmapContextGetData(ctx);
    // Corner (2,2) must stay white (not opaque black from dropped alpha!)
    unsigned char *c = px + (2 * w + 2) * 4;
    // Shadow edge just outside rect (46, 80) must be slightly darker than white
    unsigned char *e = px + (80 * w + 46) * 4;
    printf("shadow_alpha corner=(%u,%u,%u) edge=(%u,%u,%u)\n", c[2], c[1], c[0], e[2], e[1], e[0]);
    expect_cond(c[0] == 255 && c[1] == 255 && c[2] == 255,
          "NoneSkipFirst transparency shadow keeps transparent corner white");
    expect_cond(e[0] > 180 && e[0] < 255 && e[1] > 180 && e[1] < 255,
          "NoneSkipFirst transparency shadow renders soft non-black shadow edge");

    CGColorRelease(sc);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
}

static void test_opengl_storage_hint(void) {
    CGLPixelFormatAttribute attrs[] = {
        kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
        kCGLPFAAlphaSize, (CGLPixelFormatAttribute)8,
        kCGLPFADepthSize, (CGLPixelFormatAttribute)24,
        (CGLPixelFormatAttribute)0
    };
    CGLPixelFormatObj pf = NULL;
    GLint npix = 0;
    CGLError err = CGLChoosePixelFormat(attrs, &pf, &npix);
    if (err != kCGLNoError || !pf) {
        fprintf(stdout, "SKIP: no GL pixel format (err=%d)\n", err);
        return;
    }
    CGLContextObj gl = NULL;
    err = CGLCreateContext(pf, NULL, &gl);
    CGLDestroyPixelFormat(pf);
    if (err != kCGLNoError || !gl) {
        fprintf(stdout, "SKIP: no GL context (err=%d)\n", err);
        return;
    }
    CGLSetCurrentContext(gl);
    // Drain any prior error
    while (glGetError() != GL_NO_ERROR) {}
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_STORAGE_HINT_APPLE, GL_STORAGE_SHARED_APPLE);
    GLenum glErr = glGetError();
    printf("glTexParameteri(GL_TEXTURE_STORAGE_HINT_APPLE) glErr=0x%x\n", glErr);
    expect_cond(glErr == GL_NO_ERROR, "GL_TEXTURE_STORAGE_HINT_APPLE does not raise GL_INVALID_ENUM");
    glDeleteTextures(1, &tex);
    CGLSetCurrentContext(NULL);
    CGLDestroyContext(gl);
}

static void measure_glyph_y(int flipped, CGAffineTransform tm, int *outMinY, int *outMaxY) {
    int w = 80, h = 80;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs,
        kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillRect(ctx, CGRectMake(0, 0, w, h));
    if (flipped) {
        CGContextTranslateCTM(ctx, 0, h);
        CGContextScaleCTM(ctx, 1, -1);
    }
    CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
    CTFontRef font = CTFontCreateWithName(CFSTR("Times New Roman"), 48.0, NULL);
    if (!font) font = CTFontCreateWithName(CFSTR("Helvetica"), 48.0, NULL);
    CGGlyph g = 0; UniChar ch = 'F';
    CTFontGetGlyphsForCharacters(font, &ch, &g, 1);
    CGFontRef cgf = CTFontCopyGraphicsFont(font, NULL);
    CGContextSetFont(ctx, cgf);
    CGContextSetFontSize(ctx, 48.0);
    CGContextSetTextMatrix(ctx, tm);
    CGPoint pos = CGPointZero;
    CGContextShowGlyphsAtPositions(ctx, &g, &pos, 1);

    unsigned char *px = (unsigned char *)CGBitmapContextGetData(ctx);
    int min_y = h, max_y = -1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (px[(y * w + x) * 4] < 128) {
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    *outMinY = min_y;
    *outMaxY = max_y;
    CGFontRelease(cgf);
    CFRelease(font);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
}

static void test_flipped_italic_glyph(void) {
    int nMin = 0, nMax = 0, pMin = 0, pMax = 0, mMin = 0, mMax = 0;
    measure_glyph_y(1, CGAffineTransformMake(1, 0,  0.00, 1, 20, 20), &nMin, &nMax);
    measure_glyph_y(1, CGAffineTransformMake(1, 0,  0.25, 1, 20, 20), &pMin, &pMax);
    measure_glyph_y(1, CGAffineTransformMake(1, 0, -0.25, 1, 20, 20), &mMin, &mMax);
    printf("flipped_italic normal=[%d..%d] c+0.25=[%d..%d] c-0.25=[%d..%d]\n",
           nMin, nMax, pMin, pMax, mMin, mMax);
    expect_cond(abs(pMin - nMin) <= 2 && abs(pMax - nMax) <= 2,
                "Flipped synthetic italic (c=+0.25) matches normal vertical bounds");
    expect_cond(abs(mMin - nMin) <= 2 && abs(mMax - nMax) <= 2,
                "Flipped synthetic italic (c=-0.25) matches normal vertical bounds");
}

static void test_client_side_resize_flag(void) {
    NSUInteger hiddenStyle = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                             NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable |
                             NSWindowStyleMaskFullSizeContentView;
    NSWindow *hw = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 600, 400)
                                               styleMask:hiddenStyle
                                                 backing:NSBackingStoreBuffered
                                                   defer:NO];
    [hw setTitlebarAppearsTransparent:YES];
    [hw setTitleVisibility:NSWindowTitleHidden];
    SEL sel = NSSelectorFromString(@"_usesClientSideResize");
    expect_cond([hw respondsToSelector:sel], "NSWindow implements _usesClientSideResize");
    BOOL uses = ((BOOL(*)(id, SEL))objc_msgSend)(hw, sel);
    expect_cond(uses, "Hidden-titlebar resizable window enables client-side resize");
    [hw close];
}

@interface RecordingTitleButtonCell : NSButtonCell
@property (nonatomic, assign) NSRect lastTitleFrame;
@property (nonatomic, assign) BOOL drewTitle;
@end

@implementation RecordingTitleButtonCell
- (NSRect)drawTitle:(NSAttributedString *)title withFrame:(NSRect)frame inView:(NSView *)controlView {
    (void)title; (void)controlView;
    self.lastTitleFrame = frame;
    self.drewTitle = YES;
    return frame;
}
- (void)drawBezelWithFrame:(NSRect)frame inView:(NSView *)controlView {
    (void)frame; (void)controlView;
}
@end

static void test_button_cell_opaque_and_nil_image_title_rect(void) {
    NSBezelStyle nonOpaqueStyles[] = {
        NSSmallSquareBezelStyle,
        NSRoundedBezelStyle,
        NSRoundRectBezelStyle,
        NSInlineBezelStyle,
        NSCircularBezelStyle,
        NSRoundedDisclosureBezelStyle,
    };
    for (size_t i = 0; i < sizeof(nonOpaqueStyles) / sizeof(nonOpaqueStyles[0]); i++) {
        NSButtonCell *c = [[NSButtonCell alloc] initTextCell:@"Tab"];
        [c setBordered:YES];
        [c setTransparent:NO];
        [c setBezelStyle:nonOpaqueStyles[i]];
        expect_cond(![c isOpaque], "NSButtonCell bezel style is not opaque");
        [c release];
    }

    // Nil-image NSImageLeft / NSImageRight buttons must not lose 4px to a phantom image gap.
    NSImageRep *bm = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
        pixelsWide:120 pixelsHigh:30 bitsPerSample:8 samplesPerPixel:4
        hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace
        bytesPerRow:120 * 4 bitsPerPixel:32];
    NSGraphicsContext *ctx = [NSGraphicsContext graphicsContextWithBitmapImageRep:(NSBitmapImageRep *)bm];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:ctx];

    NSCellImagePosition positions[] = { NSImageLeft, NSImageRight };
    for (int i = 0; i < 2; i++) {
        NSButton *btn = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 100, 25)];
        RecordingTitleButtonCell *cell = [[RecordingTitleButtonCell alloc] initTextCell:@"Slide Show"];
        [cell setBordered:YES];
        [cell setBezelStyle:NSSmallSquareBezelStyle];
        [cell setImage:nil];
        [cell setImagePosition:positions[i]];
        [btn setCell:cell];
        [cell drawInteriorWithFrame:NSMakeRect(0, 0, 100, 25) inView:btn];
        // Bordered frame is inset by (2, 2) -> width 96; titleRect must keep full width 96 (not 92).
        expect_cond(cell.drewTitle && fabs(cell.lastTitleFrame.size.width - 96.0) < 0.01,
                    "Nil-image NSImageLeft/NSImageRight button keeps full titleRect width");
        [cell release];
        [btn release];
    }
    [NSGraphicsContext restoreGraphicsState];
    [bm release];
}

@interface TestNotifObserver : NSObject
@property (nonatomic, assign) int count;
@property (nonatomic, assign) NSNotificationCenter *center;
@property (nonatomic, assign) BOOL removeSelfOnFire;
@end

@implementation TestNotifObserver
- (void)onNote:(NSNotification *)n {
    (void)n;
    self.count++;
    if (self.removeSelfOnFire)
        [self.center removeObserver:self];
}
@end

static void test_notification_center_indexed_and_string_fit_cache(void) {
    NSNotificationCenter *nc = [[NSNotificationCenter alloc] init];
    NSMutableArray *noise = [NSMutableArray array];
    for (int i = 0; i < 400; i++) {
        TestNotifObserver *o = [[TestNotifObserver alloc] init];
        [nc addObserver:o selector:@selector(onNote:)
                   name:[NSString stringWithFormat:@"NoiseNote_%d", i] object:nil];
        [noise addObject:o];
        [o release];
    }

    TestNotifObserver *named = [[TestNotifObserver alloc] init];
    named.center = nc;
    TestNotifObserver *objOnly = [[TestNotifObserver alloc] init];
    TestNotifObserver *wild = [[TestNotifObserver alloc] init];
    TestNotifObserver *oneShot = [[TestNotifObserver alloc] init];
    oneShot.center = nc;
    oneShot.removeSelfOnFire = YES;
    NSObject *senderA = [[NSObject alloc] init];
    NSObject *senderB = [[NSObject alloc] init];

    [nc addObserver:named selector:@selector(onNote:) name:@"Target" object:nil];
    [nc addObserver:objOnly selector:@selector(onNote:) name:@"Target" object:senderA];
    [nc addObserver:wild selector:@selector(onNote:) name:nil object:nil];
    [nc addObserver:oneShot selector:@selector(onNote:) name:@"Target" object:nil];

    __block int blockHits = 0;
    id tok = [nc addObserverForName:@"Target" object:senderA queue:nil usingBlock:^(NSNotification *n) {
        (void)n;
        blockHits++;
    }];

    [nc postNotificationName:@"Target" object:senderA];
    [nc postNotificationName:@"Target" object:senderB];
    expect_cond(named.count == 2, "Named observer receives both posts");
    expect_cond(objOnly.count == 1, "Object-filtered observer receives only matching sender");
    expect_cond(wild.count == 2, "Wildcard name observer receives both posts");
    expect_cond(oneShot.count == 1, "Self-removing observer fires once");
    expect_cond(blockHits == 1, "Block observer receives matching sender");

    [nc removeObserver:tok];
    [nc removeObserver:objOnly name:@"Target" object:senderA];
    [nc removeObserver:wild];
    [nc postNotificationName:@"Target" object:senderA];
    expect_cond(named.count == 3 && objOnly.count == 1 && wild.count == 2 && blockHits == 1,
                "Removed observers stop receiving notifications");

    for (TestNotifObserver *o in noise)
        [nc removeObserver:o];
    [nc removeObserver:named];
    [senderA release];
    [senderB release];
    [named release];
    [objOnly release];
    [wild release];
    [oneShot release];
    [nc release];

    // NSStringDrawer fit-cache must key on copied content and maxSize.
    NSFont *font = [NSFont systemFontOfSize:13.0];
    NSMutableAttributedString *ms = [[NSMutableAttributedString alloc]
        initWithString:@"Hello World" attributes:@{NSFontAttributeName: font}];
    NSRect r1 = [ms boundingRectWithSize:NSMakeSize(200, 100)
                                 options:NSStringDrawingUsesLineFragmentOrigin];
    [[ms mutableString] setString:@"Hello World Hello World Hello World"];
    NSRect r2 = [ms boundingRectWithSize:NSMakeSize(200, 100)
                                 options:NSStringDrawingUsesLineFragmentOrigin];
    NSRect r3 = [ms boundingRectWithSize:NSMakeSize(200, 100)
                                 options:NSStringDrawingUsesLineFragmentOrigin];
    NSRect rNarrow = [ms boundingRectWithSize:NSMakeSize(70, 100)
                                      options:NSStringDrawingUsesLineFragmentOrigin];
    expect_cond(r2.size.width > r1.size.width, "Mutating NSMutableAttributedString does not hit stale fitCache entry");
    expect_cond(NSEqualRects(r2, r3), "Repeated fitCache lookup returns identical bounds");
    expect_cond(rNarrow.size.height > r2.size.height, "Different maxSize produces distinct fitCache entry");
    [ms release];
}

@interface ContextMenuWillOpenDelegate : NSObject <NSMenuDelegate> {
@public
    NSMutableArray<NSString *> *events;
    BOOL cancelInWillOpen;
    int addedItems;
}
@end

@implementation ContextMenuWillOpenDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
    (void)menu;
    [events addObject:@"needsUpdate"];
}
- (void)menuWillOpen:(NSMenu *)menu {
    [events addObject:@"willOpen"];
    [menu addItemWithTitle:@"Copy" action:NULL keyEquivalent:@""];
    [menu addItemWithTitle:@"Paste" action:NULL keyEquivalent:@""];
    addedItems = (int)[menu numberOfItems];
    if (cancelInWillOpen)
        [menu cancelTracking];
}
- (void)menuDidClose:(NSMenu *)menu {
    (void)menu;
    [events addObject:@"didClose"];
}
@end

static void test_context_menu_will_open_populates_empty_menu(void) {
    NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 300, 200)
                                                styleMask:NSWindowStyleMaskTitled
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    NSView *cv = [win contentView];
    ContextMenuWillOpenDelegate *del = [[ContextMenuWillOpenDelegate alloc] init];
    del->events = [NSMutableArray array];
    del->cancelInWillOpen = YES;

    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Context"];
    [menu setDelegate:del];
    NSMutableArray<NSString *> *order = del->events;
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
    id o1 = [nc addObserverForName:NSMenuDidBeginTrackingNotification object:menu queue:nil
                        usingBlock:^(NSNotification *n){ (void)n; [order addObject:@"begin"]; }];
    id o2 = [nc addObserverForName:NSMenuDidEndTrackingNotification object:menu queue:nil
                        usingBlock:^(NSNotification *n){ (void)n; [order addObject:@"end"]; }];

    NSEvent *ev = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown
                                     location:NSMakePoint(40, 40)
                                modifierFlags:0
                                    timestamp:1.0
                                 windowNumber:[win windowNumber]
                                      context:nil
                                  eventNumber:1
                                   clickCount:1
                                     pressure:1.0];
    [NSMenu popUpContextMenu:menu withEvent:ev forView:cv];

    [nc removeObserver:o1];
    [nc removeObserver:o2];

    expect_cond(del->addedItems == 2,
                "popUpContextMenu calls menuWillOpen: even when menu starts empty");
    expect_cond([order isEqualToArray:@[@"begin", @"needsUpdate", @"willOpen", @"end"]],
                "popUpContextMenu preserves begin->needsUpdate->willOpen->end order on cancel");
    [menu release];
    [del release];
    [win close];
    [win release];
}

static void test_autolayout_kiwi_merge(void) {
    NSView *root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 400, 100)];
    NSMutableArray<NSView *> *items = [NSMutableArray array];
    for (int i = 0; i < 8; i++) {
        NSView *v = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 20, 20)];
        [v setTranslatesAutoresizingMaskIntoConstraints:NO];
        [root addSubview:v];
        [items addObject:v];
        [v release];
    }
    NSMutableArray<NSLayoutConstraint *> *cs = [NSMutableArray array];
    for (int i = 0; i < 8; i++) {
        [cs addObject:[NSLayoutConstraint constraintWithItem:items[i] attribute:NSLayoutAttributeHeight
                                                   relatedBy:NSLayoutRelationEqual
                                                      toItem:nil attribute:NSLayoutAttributeNotAnAttribute
                                                  multiplier:1.0 constant:24.0]];
        [cs addObject:[NSLayoutConstraint constraintWithItem:items[i] attribute:NSLayoutAttributeTop
                                                   relatedBy:NSLayoutRelationEqual
                                                      toItem:root attribute:NSLayoutAttributeTop
                                                  multiplier:1.0 constant:10.0]];
        if (i == 0) {
            [cs addObject:[NSLayoutConstraint constraintWithItem:items[i] attribute:NSLayoutAttributeLeft
                                                       relatedBy:NSLayoutRelationEqual
                                                          toItem:root attribute:NSLayoutAttributeLeft
                                                      multiplier:1.0 constant:0.0]];
        } else {
            [cs addObject:[NSLayoutConstraint constraintWithItem:items[i] attribute:NSLayoutAttributeLeft
                                                       relatedBy:NSLayoutRelationEqual
                                                          toItem:items[i - 1] attribute:NSLayoutAttributeRight
                                                      multiplier:1.0 constant:0.0]];
            [cs addObject:[NSLayoutConstraint constraintWithItem:items[i] attribute:NSLayoutAttributeWidth
                                                       relatedBy:NSLayoutRelationEqual
                                                          toItem:items[0] attribute:NSLayoutAttributeWidth
                                                      multiplier:1.0 constant:0.0]];
        }
    }
    [cs addObject:[NSLayoutConstraint constraintWithItem:items[7] attribute:NSLayoutAttributeRight
                                               relatedBy:NSLayoutRelationEqual
                                                  toItem:root attribute:NSLayoutAttributeRight
                                              multiplier:1.0 constant:0.0]];
    [root addConstraints:cs];
    [root layoutSubtreeIfNeeded];
    BOOL ok = YES;
    for (int i = 0; i < 8; i++) {
        NSRect f = [items[i] frame];
        if (fabs(f.origin.x - i * 50.0) > 0.5 || fabs(f.size.width - 50.0) > 0.5 || fabs(f.size.height - 24.0) > 0.5)
            ok = NO;
    }
    expect_cond(ok, "AutoLayout chain solves accurately with kiwi O(m+n) Row merge");
    [root release];
}

static void test_nsmutabledata_append_growth_and_zero_tail(void) {
    NSMutableData *d = [[NSMutableData alloc] init];
    unsigned char chunk[8192];
    memset(chunk, 0x5a, sizeof(chunk));
    const int iters = 1280; // 10 MiB
    double t0 = [[NSProcessInfo processInfo] systemUptime];
    for (int i = 0; i < iters; i++)
        [d appendBytes:chunk length:sizeof(chunk)];
    double dt_ms = ([[NSProcessInfo processInfo] systemUptime] - t0) * 1000.0;
    const unsigned char *bytes = [d bytes];
    BOOL contentOk = ([d length] == (NSUInteger)(iters * (int)sizeof(chunk)) &&
                      bytes[0] == 0x5a &&
                      bytes[(NSUInteger)(iters * (int)sizeof(chunk)) - 1] == 0x5a);
    [d setLength:[d length] + 128];
    const unsigned char *bytes2 = [d bytes];
    BOOL zerosOk = YES;
    for (NSUInteger i = (NSUInteger)(iters * (int)sizeof(chunk)); i < [d length]; i++) {
        if (bytes2[i] != 0) { zerosOk = NO; break; }
    }
    expect_cond(contentOk && zerosOk && dt_ms < 250.0,
                "NSConcreteMutableData 10MiB appendBytes grows exponentially and zeroes tail on setLength:");
    [d release];
}

@interface PartialLayerTestView : NSView
@property (nonatomic) NSRect paintRect;
@property (nonatomic) NSColor *paintColor;
@end

@implementation PartialLayerTestView
- (void)dealloc {
    [_paintColor release];
    [super dealloc];
}
- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    if (_paintColor != nil) {
        [_paintColor setFill];
        NSRectFill(_paintRect);
    }
}
@end

static void test_layer_pooled_zerocopy_partial_redisplay(void) {
    NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 200, 160)
                                                styleMask:NSWindowStyleMaskBorderless
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    PartialLayerTestView *v = [[PartialLayerTestView alloc] initWithFrame:NSMakeRect(0, 0, 200, 160)];
    [v setWantsLayer:YES];
    [win setContentView:v];

    // Frame 1: full red fill
    v.paintRect = NSMakeRect(0, 0, 200, 160);
    v.paintColor = [NSColor colorWithDeviceRed:1.0 green:0.0 blue:0.0 alpha:1.0];
    [v displayRect:NSMakeRect(0, 0, 200, 160)];

    // Frames 2..6: repeated partial green updates on right half (exercises pooled buffer + zero-copy handoff)
    BOOL ok = YES;
    for (int iter = 0; iter < 5; iter++) {
        v.paintRect = NSMakeRect(100, 0, 100, 160);
        v.paintColor = [NSColor colorWithDeviceRed:0.0 green:1.0 blue:0.0 alpha:1.0];
        [v displayRect:NSMakeRect(100, 0, 100, 160)];
        id contents = [[v layer] contents];
        if (contents == nil || CFGetTypeID((CFTypeRef)contents) != CGImageGetTypeID()) {
            ok = NO;
            break;
        }
        CGImageRef img = (CGImageRef)contents;
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        uint8_t sample[200 * 160 * 4];
        memset(sample, 0, sizeof(sample));
        CGContextRef check = CGBitmapContextCreate(
                sample, 200, 160, 8, 200 * 4, cs,
                kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
        CGContextDrawImage(check, CGRectMake(0, 0, 200, 160), img);
        CGContextRelease(check);
        CGColorSpaceRelease(cs);
        // Left side (x=40,y=80) must remain red (preserved from frame 1)
        const uint8_t *pLeft = sample + (80 * 200 + 40) * 4; // BGRA
        // Right side (x=150,y=80) must be green
        const uint8_t *pRight = sample + (80 * 200 + 150) * 4;
        if (!(pLeft[2] > 230 && pLeft[1] < 20 && pLeft[3] == 255 &&
              pRight[1] > 230 && pRight[2] < 20 && pRight[3] == 255)) {
            ok = NO;
            break;
        }
    }
    expect_cond(ok, "NSView pooled zero-copy layer preserves left half across repeated partial redisplays");
    [v release];
    [win release];
}

static void test_layer_pooled_text_rendering_across_repaints(void) {
    NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 340, 80)
                                                styleMask:NSWindowStyleMaskBorderless
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    NSView *cv = [win contentView];
    [cv setWantsLayer:YES];
    NSTextField *tf = [[NSTextField alloc] initWithFrame:NSMakeRect(10, 10, 295, 18)];
    [tf setBezeled:NO];
    [tf setDrawsBackground:NO];
    [tf setEditable:NO];
    [tf setFont:[NSFont systemFontOfSize:13.0]];
    [tf setTextColor:[NSColor textColor]];
    [tf setStringValue:@"Inspection Results"];
    [cv addSubview:tf];

    size_t firstNz = 0;
    BOOL ok = YES;
    for (int pass = 0; pass < 4; pass++) {
        // Use width < frame width on pass 1..2 to exercise pooled partial repaint path
        NSRect dirty = (pass == 0) ? NSMakeRect(0, 0, 295, 18) : NSMakeRect(0, 0, 283, 18);
        [tf displayRectIgnoringOpacity:dirty];
        id contents = [[tf layer] contents];
        if (contents == nil || CFGetTypeID((CFTypeRef)contents) != CGImageGetTypeID()) {
            ok = NO;
            break;
        }
        CGImageRef img = (CGImageRef)contents;
        size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        uint8_t *buf = calloc(w * h, 4);
        CGContextRef ctx = CGBitmapContextCreate(
                buf, w, h, 8, w * 4, cs,
                kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img);
        size_t nz = 0;
        for (size_t i = 0; i < w * h; i++)
            if (buf[i * 4 + 3] > 0) nz++;
        free(buf);
        CGContextRelease(ctx);
        CGColorSpaceRelease(cs);
        if (pass == 0)
            firstNz = nz;
        if (nz == 0 || nz != firstNz) {
            fprintf(stderr, "  pooled text pass=%d nz=%zu expected=%zu\n", pass, nz, firstNz);
            ok = NO;
            break;
        }
    }
    expect_cond(ok && firstNz > 100,
                "Layer-backed NSTextField keeps FreeType glyphs across pooled repaints (O2Context_builtin_FT)");
    expect_cond(fabs([NSEvent doubleClickInterval] - 0.5) < 0.01,
                "NSEvent default doubleClickInterval matches macOS (0.5s)");
    // Presenter View calls -[NSEvent context] on mouse events; must not raise DNRS.
    NSGraphicsContext *evCtx = [NSGraphicsContext currentContext];
    NSEvent *mouseEv = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                          location:NSMakePoint(10, 10)
                                     modifierFlags:0
                                         timestamp:0
                                      windowNumber:[win windowNumber]
                                           context:evCtx
                                       eventNumber:1
                                        clickCount:1
                                          pressure:1.0];
    NSEvent *mouseEvNil = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                             location:NSMakePoint(10, 10)
                                        modifierFlags:0
                                            timestamp:0
                                         windowNumber:[win windowNumber]
                                              context:nil
                                          eventNumber:2
                                           clickCount:1
                                             pressure:0.0];
    expect_cond([mouseEv respondsToSelector:@selector(context)] &&
                [mouseEv context] == evCtx &&
                [mouseEvNil context] == nil,
                "NSEvent implements -context (matches Presenter View mouse events)");

    // MacWorkspace -absolutePathForAppBundleWithIdentifier: must work without NSUnimplementedMethod.
    NSWorkspace *ws = [NSWorkspace sharedWorkspace];
    NSString *missingPath = [ws absolutePathForAppBundleWithIdentifier:@"com.nonexistent.darlingoffice.test"];
    expect_cond([ws respondsToSelector:@selector(absolutePathForAppBundleWithIdentifier:)] &&
                missingPath == nil,
                "NSWorkspace absolutePathForAppBundleWithIdentifier: returns nil cleanly for unknown ID");

    // CATextLayer drawing into a flipped CGContext (contentsAreFlipped == YES) must render upright ("L": bottom > top).
    {
        const int W = 40, H = 40;
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        uint8_t buf[W * H * 4];
        memset(buf, 0, sizeof(buf));
        CGContextRef ctx = CGBitmapContextCreate(buf, W, H, 8, W * 4, cs,
                                                 kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
        CGContextTranslateCTM(ctx, 0, H);
        CGContextScaleCTM(ctx, 1, -1); // match CALayer -display when contentsAreFlipped == YES
        CATextLayer *tl = [CATextLayer layer];
        tl.bounds = CGRectMake(0, 0, W, H);
        tl.string = @"L";
        tl.fontSize = 28.0;
        CGFloat black[4] = {0, 0, 0, 1};
        CGColorRef blackCol = CGColorCreate(cs, black);
        tl.foregroundColor = blackCol;
        [tl drawInContext:ctx];
        CGColorRelease(blackCol);
        CGContextRelease(ctx);
        CGColorSpaceRelease(cs);

        // Compare upper half vs lower half of the glyph's own ink bounding box (row 0 is visual top).
        int minY = H, maxY = -1;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (buf[(y * W + x) * 4 + 3] > 64) {
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }
        int midY = (minY + maxY) / 2;
        int topHalf = 0, botHalf = 0;
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                if (buf[(y * W + x) * 4 + 3] > 64) {
                    if (y < midY) topHalf++;
                    else if (y > midY) botHalf++;
                }
            }
        }
        if (!(botHalf > topHalf && topHalf > 0))
            fprintf(stderr, "  CATextLayer L minY=%d maxY=%d midY=%d top=%d bot=%d\n",
                    minY, maxY, midY, topHalf, botHalf);
        expect_cond(botHalf > topHalf && topHalf > 0,
                    "CATextLayer renders upright glyphs in flipped context (L bottom > top)");
    }
    [tf release];
    [win release];
}

int main(int argc, const char *argv[]) {
    (void)argc; (void)argv;
    @autoreleasepool {
        [NSApplication sharedApplication];
        test_cell_tracking_coords();
        test_transparency_shadow_alpha();
        test_opengl_storage_hint();
        test_flipped_italic_glyph();
        test_client_side_resize_flag();
        test_button_cell_opaque_and_nil_image_title_rect();
        test_notification_center_indexed_and_string_fit_cache();
        test_context_menu_will_open_populates_empty_menu();
        test_autolayout_kiwi_merge();
        test_nsmutabledata_append_growth_and_zero_tail();
        test_layer_pooled_zerocopy_partial_redisplay();
        test_layer_pooled_text_rendering_across_repaints();
    }
    printf("ribbon_shadow_gl_test: %s (fails=%d)\n", g_fails == 0 ? "PASS" : "FAIL", g_fails);
    return g_fails == 0 ? 0 : 1;
}
