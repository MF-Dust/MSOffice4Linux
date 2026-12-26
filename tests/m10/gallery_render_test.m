#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>
#include <stdlib.h>

@interface M10LayerUpdatingImageView : NSImageView
@end

@implementation M10LayerUpdatingImageView
- (BOOL)wantsUpdateLayer {
    return YES;
}
@end

@interface M10TemplateItem : NSCollectionViewItem {
@public
    NSTextField *_titleField;
    BOOL _loadViewCalledBeforeSet;
}
- (void)applyTitle:(NSString *)title;
@end

@implementation M10TemplateItem
- (void)loadView {
    NSView *v = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 160, 120)] autorelease];
    _titleField = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 160, 24)];
    [_titleField setEditable:NO];
    [_titleField setStringValue:@""];
    [v addSubview:_titleField];
    [self setView:v];
}
- (void)applyTitle:(NSString *)title {
    _loadViewCalledBeforeSet = (_titleField != nil);
    [_titleField setStringValue:title ?: @""];
    [[self view] setAccessibilityTitle:title ?: @""];
}
- (void)dealloc {
    [_titleField release];
    [super dealloc];
}
@end

static int countDarkPixelsInRange(NSBitmapImageRep *rep, int x0, int x1, int y0, int y1) {
    int count = 0;
    int w = (int)[rep pixelsWide];
    int h = (int)[rep pixelsHigh];
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            NSColor *c = [[rep colorAtX:x y:y] colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
            if (c && [c alphaComponent] > 0.2 &&
                ([c redComponent] + [c greenComponent] + [c blueComponent]) / 3.0 < 0.6) {
                count++;
            }
        }
    }
    return count;
}

static int test_imageview_update_layer(void) {
    NSImage *img = [[[NSImage alloc] initWithSize:NSMakeSize(120, 80)] autorelease];
    [img lockFocus];
    [[NSColor colorWithCalibratedRed:0.15 green:0.45 blue:0.85 alpha:1.0] setFill];
    NSRectFill(NSMakeRect(0, 0, 120, 80));
    [img unlockFocus];

    NSWindow *win = [[[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 200, 140)
                                                 styleMask:NSWindowStyleMaskBorderless
                                                   backing:NSBackingStoreBuffered
                                                     defer:NO] autorelease];
    M10LayerUpdatingImageView *iv =
        [[[M10LayerUpdatingImageView alloc] initWithFrame:NSMakeRect(10, 10, 120, 80)] autorelease];
    [iv setWantsLayer:YES];
    [iv setImageScaling:NSImageScaleProportionallyUpOrDown];
    [iv setImage:img];
    [[win contentView] addSubview:iv];
    [iv displayIfNeeded];

    id contents = [[iv layer] contents];
    if (contents == nil || CFGetTypeID((CFTypeRef)contents) != CGImageGetTypeID()) {
        fprintf(stderr, "FAIL: imageview updateLayer left layer.contents=%p\n", contents);
        return 1;
    }
    CGImageRef cg = (CGImageRef)contents;
    if (CGImageGetWidth(cg) == 0 || CGImageGetHeight(cg) == 0) {
        fprintf(stderr, "FAIL: imageview updateLayer produced empty CGImage\n");
        return 1;
    }
    if (![[[iv layer] contentsGravity] isEqualToString:kCAGravityResizeAspect]) {
        fprintf(stderr, "FAIL: imageview contentsGravity=%s\n",
                [[[iv layer] contentsGravity] UTF8String]);
        return 1;
    }

    [iv setImage:nil];
    [iv displayIfNeeded];
    if ([[iv layer] contents] != nil) {
        fprintf(stderr, "FAIL: imageview updateLayer did not clear layer.contents on nil image\n");
        return 1;
    }

    printf("imageview_update_layer=PASS w=%zu h=%zu\n",
           CGImageGetWidth(cg), CGImageGetHeight(cg));
    return 0;
}

static int test_collectionview_eager_item_view(void) {
    NSCollectionView *cv =
        [[[NSCollectionView alloc] initWithFrame:NSMakeRect(0, 0, 400, 300)] autorelease];
    [cv registerClass:[M10TemplateItem class] forItemWithIdentifier:@"tmpl"];

    M10TemplateItem *item =
        (M10TemplateItem *)[cv makeItemWithIdentifier:@"tmpl"
                                         forIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]];
    if (!item || ![item isKindOfClass:[M10TemplateItem class]]) {
        fprintf(stderr, "FAIL: makeItemWithIdentifier returned %p\n", item);
        return 1;
    }
    [item applyTitle:@"Archway"];
    if (!item->_loadViewCalledBeforeSet || item->_titleField == nil) {
        fprintf(stderr, "FAIL: item view was not loaded before returning from makeItemWithIdentifier\n");
        return 1;
    }
    NSString *got = [item->_titleField stringValue];
    if (![got isEqualToString:@"Archway"]) {
        fprintf(stderr, "FAIL: titleField stringValue='%s' expected='Archway'\n", [got UTF8String]);
        return 1;
    }

    printf("collectionview_eager_item_view=PASS title=%s\n", [got UTF8String]);
    return 0;
}

static int test_centered_single_line_draw(NSTextAlignment align, const char *label, int minX, int maxX) {
    int W = 76, H = 24;
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:NULL
                      pixelsWide:W
                      pixelsHigh:H
                   bitsPerSample:8
                 samplesPerPixel:4
                        hasAlpha:YES
                        isPlanar:NO
                  colorSpaceName:NSCalibratedRGBColorSpace
                     bytesPerRow:0
                    bitsPerPixel:0] autorelease];
    NSGraphicsContext *ctx = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    NSGraphicsContext *flippedCtx =
        [NSGraphicsContext graphicsContextWithGraphicsPort:[ctx graphicsPort] flipped:YES];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:flippedCtx];

    [[NSColor whiteColor] setFill];
    NSRectFill(NSMakeRect(0, 0, W, H));

    NSMutableParagraphStyle *ps = [[[NSParagraphStyle defaultParagraphStyle] mutableCopy] autorelease];
    [ps setAlignment:align];
    NSFont *font = [NSFont systemFontOfSize:13.0];
    NSDictionary *attrs = @{
        NSFontAttributeName: font,
        NSForegroundColorAttributeName: [NSColor blackColor],
        NSParagraphStyleAttributeName: ps,
    };
    NSAttributedString *as = [[[NSAttributedString alloc] initWithString:@"Cancel" attributes:attrs] autorelease];
    // Matches CocoaUI -[NSAttributedString drawVerticallyCenteredInRect:]
    CGFloat cap = MAX([font xHeight], [font capHeight]);
    NSRect drawRect = NSMakeRect(0, (H + cap) * 0.5, W, H);
    [as drawWithRect:drawRect options:0];

    [NSGraphicsContext restoreGraphicsState];

    int total = countDarkPixelsInRange(rep, 0, W, 0, H);
    int inBand = countDarkPixelsInRange(rep, minX, maxX, 0, H);
    if (total < 15 || inBand < total * 8 / 10) {
        fprintf(stderr, "FAIL: %s total=%d inBand[%d..%d]=%d\n", label, total, minX, maxX, inBand);
        return 1;
    }
    printf("%s=PASS total=%d inBand=%d\n", label, total, inBand);
    return 0;
}

static int test_openpanel_validate_visible_columns(void) {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    if (![panel respondsToSelector:@selector(validateVisibleColumns)]) {
        fprintf(stderr, "FAIL: NSOpenPanel does not respond to validateVisibleColumns\n");
        return 1;
    }
    [panel setDirectoryURL:[NSURL fileURLWithPath:@"/tmp" isDirectory:YES]];
    [panel validateVisibleColumns];
    NSSavePanel *save = [NSSavePanel savePanel];
    if (![save respondsToSelector:@selector(validateVisibleColumns)]) {
        fprintf(stderr, "FAIL: NSSavePanel does not respond to validateVisibleColumns\n");
        return 1;
    }
    [save validateVisibleColumns];
    printf("openpanel_validate_visible_columns=PASS\n");
    return 0;
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        int fails = 0;
        fails += test_imageview_update_layer();
        fails += test_collectionview_eager_item_view();
        fails += test_centered_single_line_draw(NSCenterTextAlignment, "button_title_center", 12, 66);
        fails += test_centered_single_line_draw(NSRightTextAlignment, "button_title_right", 28, 76);
        fails += test_openpanel_validate_visible_columns();
        if (fails) {
            fprintf(stderr, "GALLERY_RENDER_TEST FAIL (%d)\n", fails);
            return 1;
        }
        printf("GALLERY_RENDER_TEST PASS\n");
        return 0;
    }
}
