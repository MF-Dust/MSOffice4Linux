#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_fails++; } \
    else { printf("PASS: %s\n", msg); } \
} while (0)

int main(void) {
    // 1. CGDisplayGetDrawingContext symbol must resolve and return NULL when uncaptured.
    CGContextRef ctx = CGDisplayGetDrawingContext(CGMainDisplayID());
    CHECK(ctx == NULL, "CGDisplayGetDrawingContext returns NULL cleanly");

    // 2. CGPathIsEmpty(NULL) must return true without dereferencing NULL.
    CHECK(CGPathIsEmpty(NULL) == true, "CGPathIsEmpty(NULL) returns true");

    // 3. CGPathContainsPoint(NULL, ...) must return false without si_addr=0x8 crash.
    CHECK(CGPathContainsPoint(NULL, NULL, CGPointMake(10, 10), false) == false,
          "CGPathContainsPoint(NULL, ...) returns false (eo=false)");
    CHECK(CGPathContainsPoint(NULL, NULL, CGPointMake(10, 10), true) == false,
          "CGPathContainsPoint(NULL, ...) returns false (eo=true)");

    // 4. Non-NULL path still behaves accurately.
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathAddRect(path, NULL, CGRectMake(0, 0, 100, 100));
    CHECK(CGPathIsEmpty(path) == false, "CGPathIsEmpty(rect) returns false");
    CHECK(CGPathContainsPoint(path, NULL, CGPointMake(50, 50), false) == true,
          "CGPathContainsPoint(rect, inside) returns true");
    CHECK(CGPathContainsPoint(path, NULL, CGPointMake(200, 200), false) == false,
          "CGPathContainsPoint(rect, outside) returns false");
    CGPathRelease(path);

    if (g_fails != 0) {
        fprintf(stderr, "TOTAL FAILS: %d\n", g_fails);
        return 1;
    }
    printf("ALL M9.5 COREGRAPHICS/ONYX2D CHECKS PASSED\n");
    return 0;
}
