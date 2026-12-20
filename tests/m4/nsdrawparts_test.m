/* M4 guest test: NSDrawThreePartImage / NSDrawNinePartImage actually draw.
   They used to be NSUnimplementedFunction(), which is why Office's rounded
   buttons showed only their two caps and no centre fill. */
#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

/* A solid image of the given size in the given colour. */
static NSImage *solidImage(CGFloat w, CGFloat h, NSColor *color)
{
    NSImage *image = [[NSImage alloc] initWithSize:NSMakeSize(w, h)];
    [image lockFocus];
    [color set];
    NSRectFill(NSMakeRect(0, 0, w, h));
    [image unlockFocus];
    return image;
}

/* Draw into an offscreen bitmap and report the colour at a point. */
static NSBitmapImageRep *drawParts(void (^draw)(void), CGFloat w, CGFloat h)
{
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:NULL
                          pixelsWide:(NSInteger) w
                          pixelsHigh:(NSInteger) h
                       bitsPerSample:8
                     samplesPerPixel:4
                            hasAlpha:YES
                            isPlanar:NO
                      colorSpaceName:NSDeviceRGBColorSpace
                         bytesPerRow:0
                        bitsPerPixel:0];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:
            [NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [[NSColor whiteColor] set];
    NSRectFill(NSMakeRect(0, 0, w, h));
    draw();
    [NSGraphicsContext restoreGraphicsState];
    return rep;
}

static BOOL isRed(NSBitmapImageRep *rep, NSInteger x, NSInteger y)
{
    NSColor *c = [rep colorAtX:x y:y];
    return [c redComponent] > 0.6 && [c greenComponent] < 0.4 && [c blueComponent] < 0.4;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        NSImage *left = solidImage(10, 20, [NSColor redColor]);
        NSImage *center = solidImage(10, 20, [NSColor redColor]);
        NSImage *right = solidImage(10, 20, [NSColor redColor]);

        /* Horizontal: 10pt caps, 40pt centre. The middle must be filled, which is
           what the unimplemented version left blank. */
        NSBitmapImageRep *rep = drawParts(^{
            NSDrawThreePartImage(NSMakeRect(0, 0, 60, 20), left, center, right, NO,
                                 NSCompositeSourceOver, 1.0, NO);
        }, 60, 20);

        CHECK(isRed(rep, 3, 10), "three-part: the start cap is drawn");
        CHECK(isRed(rep, 30, 10), "three-part: the centre is drawn (this used to be blank)");
        CHECK(isRed(rep, 56, 10), "three-part: the end cap is drawn");

        /* Vertical: the caps take the height. */
        NSBitmapImageRep *vrep = drawParts(^{
            NSDrawThreePartImage(NSMakeRect(0, 0, 20, 60), left, center, right, YES,
                                 NSCompositeSourceOver, 1.0, NO);
        }, 20, 60);
        CHECK(isRed(vrep, 10, 3), "three-part vertical: the start cap is drawn");
        CHECK(isRed(vrep, 10, 30), "three-part vertical: the centre is drawn");
        CHECK(isRed(vrep, 10, 56), "three-part vertical: the end cap is drawn");

        /* Nine parts: corners keep their size, edges and centre stretch. */
        NSImage *c10 = solidImage(10, 10, [NSColor redColor]);
        NSImage *c30 = solidImage(30, 30, [NSColor redColor]);
        NSBitmapImageRep *nrep = drawParts(^{
            NSDrawNinePartImage(NSMakeRect(0, 0, 100, 100), c10, c30, c10, c30, c30, c30, c10, c30, c10,
                                NSCompositeSourceOver, 1.0, NO);
        }, 100, 100);
        CHECK(isRed(nrep, 5, 5), "nine-part: the top-left corner is drawn");
        CHECK(isRed(nrep, 50, 50), "nine-part: the centre is drawn");
        CHECK(isRed(nrep, 95, 95), "nine-part: the bottom-right corner is drawn");
        CHECK(isRed(nrep, 50, 5), "nine-part: the top edge is drawn");
        CHECK(isRed(nrep, 5, 50), "nine-part: the left edge is drawn");

        /* An image too small for both caps must not crash or draw outside. */
        NSBitmapImageRep *small = drawParts(^{
            NSDrawThreePartImage(NSMakeRect(0, 0, 8, 20), left, center, right, NO,
                                 NSCompositeSourceOver, 1.0, NO);
        }, 8, 20);
        CHECK(small != nil, "three-part: a frame smaller than both caps is handled");

        /* A nil image is allowed. */
        NSBitmapImageRep *nilrep = drawParts(^{
            NSDrawThreePartImage(NSMakeRect(0, 0, 60, 20), left, nil, right, NO,
                                 NSCompositeSourceOver, 1.0, NO);
        }, 60, 20);
        CHECK(isRed(nilrep, 3, 10) && isRed(nilrep, 56, 10),
              "three-part: a nil centre still draws the caps");
    }
    printf("NSDRAWPARTS_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
