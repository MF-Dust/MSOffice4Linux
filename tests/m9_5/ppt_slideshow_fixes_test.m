#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>

static int g_segment_calls = 0;

@interface TestSegmentedCell : NSSegmentedCell
@end

@implementation TestSegmentedCell
- (void)drawWithFrame:(NSRect)cellFrame inView:(NSView *)controlView {
    [super drawInteriorWithFrame:cellFrame inView:controlView];
}
- (void)drawSegment:(NSInteger)segment inFrame:(NSRect)frame withView:(NSView *)controlView {
    (void)segment;
    (void)frame;
    (void)controlView;
    g_segment_calls++;
}
@end

static int test_segmented_cell_draw_interior(void) {
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    g_segment_calls = 0;
    TestSegmentedCell *cell = [[[TestSegmentedCell alloc] init] autorelease];
    [cell setSegmentCount:3];
    [cell setSegmentStyle:NSSegmentStyleSmallSquare];
    for (NSInteger i = 0; i < 3; i++) {
        [cell setWidth:24.0 forSegment:i];
    }
    NSView *view = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 80, 24)] autorelease];
    [cell drawWithFrame:NSMakeRect(0, 0, 80, 24) inView:view];
    int ok = (g_segment_calls == 3);
    fprintf(stderr, "segmented_cell: drawSegment calls=%d (expected 3)\n", g_segment_calls);
    [pool drain];
    return ok ? 0 : 1;
}

static int g_doc_dealloc = 0;
static NSDocument *g_doc_to_release = nil;

@interface ClosingWC : NSWindowController
@end

@implementation ClosingWC
- (void)close {
    if (g_doc_to_release != nil) {
        NSDocument *d = g_doc_to_release;
        g_doc_to_release = nil;
        // Simulate a window controller tearing down and releasing the last strong ref
        // to its NSDocument before -[NSDocument close] calls removeDocument:self.
        [d release];
    }
    [super close];
}
@end

@interface TestCloseDoc : NSDocument
@end

@implementation TestCloseDoc
- (void)dealloc {
    g_doc_dealloc++;
    [super dealloc];
}
@end

static int test_nsdocument_close_lifetime(void) {
    g_doc_dealloc = 0;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    TestCloseDoc *doc = [[TestCloseDoc alloc] init];
    ClosingWC *wc = [[ClosingWC alloc] initWithWindow:nil];
    [doc addWindowController:wc];
    [wc release];
    g_doc_to_release = doc; // transfer ownership of our sole retain to ClosingWC -close
    [doc close];
    int alive_before_drain = (g_doc_dealloc == 0);
    [pool drain];
    int dealloc_after_drain = (g_doc_dealloc == 1);
    fprintf(stderr, "nsdocument_close: alive_before_drain=%d dealloc_after_drain=%d\n",
            alive_before_drain, dealloc_after_drain);
    return (alive_before_drain && dealloc_after_drain) ? 0 : 1;
}

static void render_glyph_F(uint32_t *buf, int W, int H, CGFloat ctmD, CGFloat tmD, CGFloat ctmTy, CGFloat y) {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(buf, W, H, 8, W * 4, cs,
                                             kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillRect(ctx, CGRectMake(0, 0, W, H));
    if (ctmD < 0) {
        CGContextTranslateCTM(ctx, 0, ctmTy);
        CGContextScaleCTM(ctx, 1, -1);
    }
    CGContextSetTextMatrix(ctx, CGAffineTransformMake(1, 0, 0, tmD, 0, 0));
    CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
    CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica"), 28, NULL);
    UniChar ch = 'F';
    CGGlyph glyph = 0;
    CTFontGetGlyphsForCharacters(font, &ch, &glyph, 1);
    CGPoint pos = CGPointMake(12, y);
    CTFontDrawGlyphs(font, &glyph, &pos, 1, ctx);
    CFRelease(font);
    CGContextRelease(ctx);
}

static int find_F_centroid_y(const uint32_t *buf, int W, int H, int *out_top, int *out_bot) {
    int top = -1, bot = -1;
    long sumY = 0, cnt = 0;
    for (int r = 0; r < H; r++) {
        for (int c = 0; c < W; c++) {
            const uint8_t *p = (const uint8_t *)&buf[r * W + c];
            if (p[0] < 180) {
                if (top < 0) top = r;
                bot = r;
                sumY += r;
                cnt++;
            }
        }
    }
    *out_top = top;
    *out_bot = bot;
    return cnt > 0 ? (int)(sumY / cnt) : -1;
}

static int test_o2context_glyph_y_flip(void) {
    const int W = 48, H = 64;
    uint32_t *buf_up = calloc(W * H, 4);
    uint32_t *buf_flip = calloc(W * H, 4);

    // Upright: CTM=+1, TM=+1 -> Trm.d = -1, baseline at device y = 64 - 32 = 32, glyph sits ABOVE 32.
    render_glyph_F(buf_up, W, H, 1.0, 1.0, 0.0, 32.0);
    // Flipped: CTM=-1 (ty=64), TM=+1 -> Trm.d = +1, baseline at device y = 32, glyph must sit BELOW 32, upside down.
    render_glyph_F(buf_flip, W, H, -1.0, 1.0, 64.0, 32.0);

    int up_top = -1, up_bot = -1, fl_top = -1, fl_bot = -1;
    int up_cy = find_F_centroid_y(buf_up, W, H, &up_top, &up_bot);
    int fl_cy = find_F_centroid_y(buf_flip, W, H, &fl_top, &fl_bot);
    free(buf_up);
    free(buf_flip);

    // Upright 'F' has its heavy top bar in the upper half (centroid closer to top).
    int up_rel_top = up_cy - up_top;
    int up_rel_bot = up_bot - up_cy;
    // Flipped 'F' must sit below baseline y=32 and have its heavy bar in the lower half (centroid closer to bottom).
    int fl_rel_top = fl_cy - fl_top;
    int fl_rel_bot = fl_bot - fl_cy;

    int ok = (up_top >= 0 && up_bot <= 33 && up_rel_top < up_rel_bot) &&
             (fl_top >= 31 && fl_bot < H && fl_rel_top > fl_rel_bot);
    fprintf(stderr, "glyph_y_flip: up=[%d..%d] cy=%d  flip=[%d..%d] cy=%d  ok=%d\n",
            up_top, up_bot, up_cy, fl_top, fl_bot, fl_cy, ok);
    return ok ? 0 : 1;
}

int main(void) {
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    int fails = 0;
    fails += test_segmented_cell_draw_interior();
    fails += test_nsdocument_close_lifetime();
    fails += test_o2context_glyph_y_flip();
    [pool drain];
    fprintf(stderr, "ppt_slideshow_fixes_test: %s (fails=%d)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
