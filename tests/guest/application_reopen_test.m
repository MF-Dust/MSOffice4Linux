// NSApplicationDelegate applicationShouldHandleReopen:hasVisibleWindows:
// https://developer.apple.com/documentation/appkit/nsapplicationdelegate/applicationshouldhandlereopen(_:hasvisiblewindows:)
#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { printf("FAIL line %d: %s\n", __LINE__, #expr); failures++; } } while (0)

// Xvfb runs without a window manager. Supply the documented state of a
// miniaturized window so the test doesn't depend on an iconification request.
@interface MiniaturizedWindow : NSWindow
@end
@implementation MiniaturizedWindow
- (BOOL)isVisible { return NO; }
- (BOOL)isMiniaturized { return YES; }
@end

@interface ReopenTest : NSObject <NSApplicationDelegate> {
    BOOL allowReopen, reportedVisible;
    int requests, untitled;
}
@end

@implementation ReopenTest
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)flag
{
    requests++;
    reportedVisible = flag;
    return allowReopen;
}

- (BOOL)applicationOpenUntitledFile:(NSApplication *)app
{
    untitled++;
    return YES;
}

- (void)checkReopen:(const char *)label visible:(BOOL)visible allow:(BOOL)allow
{
    pid_t pid = getpid();
    AEDesc target = {0};
    AppleEvent event = {0};
    requests = untitled = 0;
    allowReopen = allow;
    CHECK(AECreateDesc(typeKernelProcessID, &pid, sizeof(pid), &target) == noErr);
    CHECK(AECreateAppleEvent(kCoreEventClass, kAEReopenApplication, &target,
                             kAutoGenerateReturnID, kAnyTransactionID, &event) == noErr);
    CHECK(AESendMessage(&event, NULL, kAENoReply, kAEDefaultTimeout) == noErr);
    AEDisposeDesc(&event);
    AEDisposeDesc(&target);
    printf("%s requests=%d visible=%d untitled=%d\n", label, requests, reportedVisible, untitled);
    CHECK(requests == 1);
    CHECK(reportedVisible == visible);
    CHECK(untitled == (allow && !visible));
}

- (void)runChecks
{
    NSRect frame = NSMakeRect(80, 90, 300, 200);
    NSWindow *doc = [[NSWindow alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskTitled
                                                 backing:NSBackingStoreBuffered defer:NO];
    [doc setReleasedWhenClosed:NO];
    [doc makeKeyAndOrderFront:nil];
    CHECK([doc isVisible]);
    [self checkReopen:"document" visible:YES allow:YES];
    [doc close];
    CHECK(![doc isVisible]);
    [self checkReopen:"closed" visible:NO allow:YES];
    [self checkReopen:"veto" visible:NO allow:NO];

    NSPanel *panel = [[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskTitled
                                                 backing:NSBackingStoreBuffered defer:NO];
    [panel orderFront:nil];
    CHECK([panel isVisible]);
    [self checkReopen:"panel only" visible:NO allow:YES];
    [panel orderOut:nil];

    NSWindow *mini = [[MiniaturizedWindow alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:YES];
    CHECK([[NSApp windows] containsObject:mini]);
    [self checkReopen:"miniaturized" visible:YES allow:YES];
    printf("APPLICATION_REOPEN_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    exit(failures != 0);
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    [self performSelector:@selector(runChecks) withObject:nil afterDelay:0];
}
@end

int main(void)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setDelegate:[ReopenTest new]];
        [NSApp run];
    }
    return 1;
}
