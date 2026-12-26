#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Onyx2D/O2argb8u.h>
#include <mach/mach_time.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static mach_timebase_info_data_t g_tb;

static double now_ms(void) {
    if (g_tb.denom == 0) mach_timebase_info(&g_tb);
    uint64_t t = mach_absolute_time();
    return (double)t * (double)g_tb.numer / (double)g_tb.denom / 1e6;
}

static int cmp_double(const void *a, const void *b) {
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da > db) - (da < db);
}

static void report_metric(const char *name, double *samples, int n, int warm) {
    int count = n - warm;
    if (count <= 0) return;
    double *s = malloc(sizeof(double) * (size_t)count);
    double sum = 0;
    for (int i = 0; i < count; i++) {
        s[i] = samples[warm + i];
        sum += s[i];
    }
    qsort(s, (size_t)count, sizeof(double), cmp_double);
    double avg = sum / count;
    double p50 = s[count / 2];
    int p95_idx = (int)floor((double)(count - 1) * 0.95);
    double p95 = s[p95_idx];
    double mx = s[count - 1];
    printf("BENCH\t%s\tavg=%.3f\tp50=%.3f\tp95=%.3f\tmax=%.3f\tn=%d\n",
           name, avg, p50, p95, mx, count);
    free(s);
}

@interface M10PTestView : NSView {
@public
    NSImage *_bg;
    NSImage *_thumb;
    NSAttributedString *_line;
    NSString *_typed;
    int _mode; // 0 = full, 1 = cursor blink, 2 = hover, 3 = textbox typing
    int _tick;
}
@end

@implementation M10PTestView
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)dirtyRect {
    NSRect b = [self bounds];
    if (_mode == 1) {
        [[NSColor whiteColor] setFill];
        NSRectFill(dirtyRect);
        if (_tick & 1) {
            [[NSColor blackColor] setFill];
            NSRectFill(NSMakeRect(120, 120, 2, 20));
        }
        return;
    }
    if (_mode == 2) {
        [[NSColor colorWithCalibratedWhite:(_tick & 1) ? 0.90 : 0.96 alpha:1.0] setFill];
        NSRectFill(dirtyRect);
        [_line drawInRect:NSMakeRect(104, 88, 180, 24)];
        return;
    }
    if (_mode == 3) {
        [[NSColor whiteColor] setFill];
        NSRectFill(dirtyRect);
        NSString *s = _typed ?: @"Hello";
        NSDictionary *attrs = @{
            NSFontAttributeName: [NSFont systemFontOfSize:14.0],
            NSForegroundColorAttributeName: [NSColor blackColor],
        };
        [s drawAtPoint:NSMakePoint(100, 120) withAttributes:attrs];
        return;
    }
    // Full frame: background + thumbnails + text lines
    [[NSColor colorWithCalibratedWhite:0.97 alpha:1.0] setFill];
    NSRectFill(b);
    if (_bg) {
        [_bg drawInRect:NSMakeRect(0, 0, b.size.width, 110)
               fromRect:NSZeroRect
              operation:NSCompositeSourceOver
               fraction:1.0];
    }
    if (_thumb) {
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 4; c++) {
                [_thumb drawInRect:NSMakeRect(40 + c * 290, 130 + r * 185, 240, 135)
                          fromRect:NSZeroRect
                         operation:NSCompositeSourceOver
                          fraction:0.92];
                [_line drawInRect:NSMakeRect(40 + c * 290, 270 + r * 185, 240, 22)];
            }
        }
    }
}
@end

static NSImage *makeSampleImage(int w, int h, BOOL alpha) {
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:NULL
                      pixelsWide:w
                      pixelsHigh:h
                   bitsPerSample:8
                 samplesPerPixel:4
                        hasAlpha:YES
                        isPlanar:NO
                  colorSpaceName:NSCalibratedRGBColorSpace
                     bytesPerRow:0
                    bitsPerPixel:0] autorelease];
    unsigned char *p = [rep bitmapData];
    NSInteger bpr = [rep bytesPerRow];
    for (int y = 0; y < h; y++) {
        unsigned char *row = p + y * bpr;
        for (int x = 0; x < w; x++) {
            row[x * 4 + 0] = (unsigned char)((x * 255) / (w > 1 ? w - 1 : 1));
            row[x * 4 + 1] = (unsigned char)((y * 255) / (h > 1 ? h - 1 : 1));
            row[x * 4 + 2] = (unsigned char)(((x ^ y) * 3) & 0xff);
            row[x * 4 + 3] = alpha ? (unsigned char)(180 + ((x + y) & 63)) : 255;
        }
    }
    NSImage *img = [[[NSImage alloc] initWithSize:NSMakeSize(w, h)] autorelease];
    [img addRepresentation:rep];
    return img;
}

static void bench_o2_text(void) {
    const int W = 1024, H = 512;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, W, H, 8, W * 4, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGColorSpaceRelease(cs);

    NSDictionary *attrs = @{
        (id)kCTFontAttributeName: (id)CTFontCreateWithName(CFSTR("Helvetica"), 14.0, NULL),
        NSForegroundColorAttributeName: [NSColor colorWithCalibratedRed:0.1 green:0.1 blue:0.15 alpha:1.0],
    };
    NSDictionary *cjkAttrs = @{
        (id)kCTFontAttributeName: (id)CTFontCreateWithName(CFSTR("DengXian"), 14.0, NULL),
        NSForegroundColorAttributeName: [NSColor colorWithCalibratedRed:0.1 green:0.1 blue:0.15 alpha:1.0],
    };
    NSAttributedString *asEn = [[[NSAttributedString alloc]
        initWithString:@"DarlingOffice M10-P Benchmark: Quick brown fox jumps over 1234567890."
            attributes:attrs] autorelease];
    NSAttributedString *asCn = [[[NSAttributedString alloc]
        initWithString:@"中文混排性能基准测试：微软办公套件流畅度优化验证 2026！"
            attributes:cjkAttrs] autorelease];
    CTLineRef lineEn = CTLineCreateWithAttributedString((CFAttributedStringRef)asEn);
    CTLineRef lineCn = CTLineCreateWithAttributedString((CFAttributedStringRef)asCn);

    // Normal text runs
    double t[45];
    for (int i = 0; i < 45; i++) {
        double t0 = now_ms();
        CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
        CGContextFillRect(ctx, CGRectMake(0, 0, W, H));
        for (int row = 0; row < 20; row++) {
            CGContextSetTextPosition(ctx, 16, 20 + row * 24);
            CTLineDraw((row & 1) ? lineCn : lineEn, ctx);
        }
        t[i] = now_ms() - t0;
    }
    report_metric("o2_text_20lines", t, 45, 5);

    // Rotated / sheared text runs (italic/transform cache check)
    for (int i = 0; i < 45; i++) {
        double t0 = now_ms();
        CGContextSaveGState(ctx);
        CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
        CGContextFillRect(ctx, CGRectMake(0, 0, W, H));
        CGAffineTransform m = CGAffineTransformMake(1.0, 0.0, 0.22, 1.0, 0.0, 0.0);
        CGContextSetTextMatrix(ctx, m);
        for (int row = 0; row < 12; row++) {
            CGContextSetTextPosition(ctx, 24, 24 + row * 28);
            CTLineDraw(lineEn, ctx);
        }
        CGContextRestoreGState(ctx);
        t[i] = now_ms() - t0;
    }
    report_metric("o2_text_sheared_12lines", t, 45, 5);

    CFRelease(lineEn);
    CFRelease(lineCn);
    CGContextRelease(ctx);
}

static void bench_o2_image_and_blend(void) {
    const int W = 1280, H = 720;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, W, H, 8, W * 4, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGColorSpaceRelease(cs);

    NSImage *thumb = makeSampleImage(352, 198, YES);
    NSRect pr = NSMakeRect(0, 0, 352, 198);
    CGImageRef cgThumb = [thumb CGImageForProposedRect:&pr context:nil hints:nil];
    CGImageRetain(cgThumb);

    double t[45];
    for (int i = 0; i < 45; i++) {
        double t0 = now_ms();
        CGContextSetRGBFillColor(ctx, 0.96, 0.96, 0.97, 1.0);
        CGContextFillRect(ctx, CGRectMake(0, 0, W, H));
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 4; c++) {
                CGContextDrawImage(ctx, CGRectMake(20 + c * 310, 20 + r * 230, 280, 158), cgThumb);
            }
        }
        t[i] = now_ms() - t0;
    }
    report_metric("o2_image_12x_scaled_alpha", t, 45, 5);

    // Direct O2BlendSpanNormal_8888 microbench
    const int LEN = 1280;
    O2argb8u *src = malloc(sizeof(O2argb8u) * LEN);
    O2argb8u *dst = malloc(sizeof(O2argb8u) * LEN);
    for (int i = 0; i < LEN; i++) {
        src[i].a = (uint8_t)(100 + (i & 127));
        src[i].r = (uint8_t)(i & 255);
        src[i].g = (uint8_t)((i * 3) & 255);
        src[i].b = (uint8_t)((i * 7) & 255);
        dst[i].a = 255;
        dst[i].r = 220;
        dst[i].g = 210;
        dst[i].b = 200;
    }
    double tb[45];
    for (int i = 0; i < 45; i++) {
        double t0 = now_ms();
        for (int row = 0; row < 400; row++) {
            O2BlendSpanNormal_8888(src, dst, LEN);
        }
        tb[i] = now_ms() - t0;
    }
    report_metric("o2_blend_span_normal_400x1280", tb, 45, 5);
    free(src);
    free(dst);
    CGImageRelease(cgThumb);
    CGContextRelease(ctx);
}

static void bench_x11_window_interactions(void) {
    NSWindow *win = [[[NSWindow alloc] initWithContentRect:NSMakeRect(40, 40, 1280, 720)
                                                 styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskResizable)
                                                   backing:NSBackingStoreBuffered
                                                     defer:NO] autorelease];
    [win setTitle:@"M10P Bench"];
    M10PTestView *view = [[[M10PTestView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720)] autorelease];
    [view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    view->_bg = [makeSampleImage(1280, 110, NO) retain];
    view->_thumb = [makeSampleImage(352, 198, YES) retain];
    view->_line = [[[NSAttributedString alloc]
        initWithString:@"Template Card Title 模板标题"
            attributes:@{NSFontAttributeName: [NSFont systemFontOfSize:13.0],
                         NSForegroundColorAttributeName: [NSColor blackColor]}] retain];
    [win setContentView:view];
    [win makeKeyAndOrderFront:nil];
    [win display];

    double t[45];

    // 1. Small dirty rect (cursor blink 16x24)
    view->_mode = 1;
    for (int i = 0; i < 45; i++) {
        view->_tick = i;
        double t0 = now_ms();
        [view setNeedsDisplayInRect:NSMakeRect(114, 118, 16, 24)];
        [win displayIfNeeded];
        [win flushWindowIfNeeded];
        t[i] = now_ms() - t0;
    }
    report_metric("x11_cursor_blink_16x24", t, 45, 5);

    // 2. Hover dirty rect (200x40)
    view->_mode = 2;
    for (int i = 0; i < 45; i++) {
        view->_tick = i;
        double t0 = now_ms();
        [view setNeedsDisplayInRect:NSMakeRect(96, 80, 200, 40)];
        [win displayIfNeeded];
        [win flushWindowIfNeeded];
        t[i] = now_ms() - t0;
    }
    report_metric("x11_hover_dirty_200x40", t, 45, 5);

    // 3. Full window redraw + upload (scroll/page flip proxy)
    view->_mode = 0;
    for (int i = 0; i < 45; i++) {
        view->_tick = i;
        double t0 = now_ms();
        [view setNeedsDisplay:YES];
        [win displayIfNeeded];
        [win flushWindowIfNeeded];
        t[i] = now_ms() - t0;
    }
    report_metric("x11_full_window_1280x720", t, 45, 5);

    // 4. Textbox typing burst (300x36 dirty)
    view->_mode = 3;
    NSMutableString *buf = [NSMutableString stringWithString:@"Start "];
    for (int i = 0; i < 45; i++) {
        [buf appendString:@"a"];
        view->_typed = buf;
        double t0 = now_ms();
        [view setNeedsDisplayInRect:NSMakeRect(96, 112, 320, 36)];
        [win displayIfNeeded];
        [win flushWindowIfNeeded];
        t[i] = now_ms() - t0;
    }
    report_metric("x11_textbox_typing_320x36", t, 45, 5);

    // 5. Window resize burst
    view->_mode = 0;
    double tr[30];
    for (int i = 0; i < 30; i++) {
        CGFloat w = 1100 + (i % 6) * 40;
        CGFloat h = 640 + (i % 4) * 30;
        double t0 = now_ms();
        [win setFrame:NSMakeRect(40, 40, w, h) display:YES];
        tr[i] = now_ms() - t0;
    }
    report_metric("x11_resize_burst", tr, 30, 5);

    [view->_bg release];
    [view->_thumb release];
    [view->_line release];
    [win close];
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        bench_o2_text();
        bench_o2_image_and_blend();
        bench_x11_window_interactions();
        return 0;
    }
}
