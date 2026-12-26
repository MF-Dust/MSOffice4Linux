#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

// Verifies fast, clean exit via -[NSApplication terminate:] and that
// NSApplicationWillTerminateNotification is posted before exiting with rc=0.
static double g_t0 = 0;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

@interface ExitDelegate : NSObject <NSApplicationDelegate>
@end

@implementation ExitDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    (void)note;
    g_t0 = now_ms();
    dispatch_async(dispatch_get_main_queue(), ^{
        [NSApp terminate:nil];
    });
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    (void)sender;
    return NSTerminateNow;
}
- (void)applicationWillTerminate:(NSNotification *)note {
    (void)note;
    double dt = now_ms() - g_t0;
    printf("clean_exit: willTerminate elapsed=%.2fms fails=0\n", dt);
    fflush(stdout);
}
@end

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        ExitDelegate *del = [[[ExitDelegate alloc] init] autorelease];
        [NSApp setDelegate:del];
        [NSApp run];
        return 1; // unreachable when terminate: exits cleanly
    }
}
