// EWMH section 5.7 defines the modal, taskbar and pager hints. Check
// the X11 backend's policy both with a document and after closing it.
// Set HOLD_MODAL=1 to allow time for external focus and task list checks.
#import <AppKit/AppKit.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <stdlib.h>

@interface NSWindow (Platform)
- (id)platformWindow;
@end
@interface NSObject (NativeWindow)
- (unsigned long)nativeWindowID;
@end

static Display *display;
static int failures;
#define CHECK(expr) do { if (!(expr)) { printf("FAIL %s\n", #expr); failures++; } } while (0)

static BOOL hasAtom(Window window, const char *property, const char *name)
{
    Atom type, expected = XInternAtom(display, name, False);
    int format;
    unsigned long count, remaining;
    unsigned char *data = NULL;
    BOOL found = NO;
    int rc = XGetWindowProperty(display, window, XInternAtom(display, property, False),
                                0, 64, False, XA_ATOM, &type, &format, &count, &remaining, &data);
    CHECK(rc == Success && type == XA_ATOM && format == 32 && remaining == 0);
    if (rc == Success && type == XA_ATOM && format == 32) {
        for (unsigned long i = 0; i < count; i++)
            if (((Atom *)data)[i] == expected)
                found = YES;
    }
    if (data)
        XFree(data);
    return found;
}

@interface ModalTest : NSObject <NSApplicationDelegate> {
    NSWindow *doc;
    NSOpenPanel *panel;
    BOOL closeDoc;
    NSTimeInterval delay;
}
@end

@implementation ModalTest
- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    doc = [[NSWindow alloc] initWithContentRect:NSMakeRect(110, 140, 500, 320)
                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                      backing:NSBackingStoreBuffered defer:NO];
    [doc setTitle:@"ModalTest-document"];
    [doc setReleasedWhenClosed:NO];
    [doc makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    delay = getenv("HOLD_MODAL") ? 1.8 : 0.2;
    [self performSelector:@selector(showPanel) withObject:nil afterDelay:delay];
}

- (void)showPanel
{
    if (closeDoc)
        [doc close];
    CHECK([doc isVisible] == !closeDoc);
    printf("SHOW closed=%d visible=%d main=%d key=%d active=%d\n", closeDoc, [doc isVisible],
           [NSApp mainWindow] == doc, [NSApp keyWindow] == doc, [NSApp isActive]);
    panel = [NSOpenPanel openPanel];
    [self performSelector:@selector(checkPanel) withObject:nil afterDelay:delay
                  inModes:@[NSModalPanelRunLoopMode]];
    NSInteger result = [panel runModal];
    printf("CANCEL result=%ld visible=%d doc=%d\n", (long)result, [panel isVisible], [doc isVisible]);
    CHECK(result == NSModalResponseCancel);
    CHECK(![panel isVisible] && [NSApp modalWindow] == nil);
    CHECK([doc isVisible] == !closeDoc);
    if (!closeDoc) {
        closeDoc = YES;
        [self performSelector:@selector(showPanel) withObject:nil afterDelay:delay];
    } else {
        printf("MODAL_TASKBAR_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
        XCloseDisplay(display);
        exit(failures != 0);
    }
}

- (void)checkPanel
{
    CHECK([NSApp modalWindow] == panel && [panel isVisible]);
    Window xid = [[panel platformWindow] nativeWindowID];
    Window owner = None, document = [[doc platformWindow] nativeWindowID];
    BOOL transient = XGetTransientForHint(display, xid, &owner) != 0;
    BOOL skipTaskbar = hasAtom(xid, "_NET_WM_STATE", "_NET_WM_STATE_SKIP_TASKBAR");
    BOOL skipPager = hasAtom(xid, "_NET_WM_STATE", "_NET_WM_STATE_SKIP_PAGER");
    printf("PANEL id=%lu parent=%lu document=%lu skipTaskbar=%d skipPager=%d active=%d\n",
           xid, owner, document, skipTaskbar, skipPager, [NSApp isActive]);
    CHECK(hasAtom(xid, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DIALOG"));
    CHECK(hasAtom(xid, "_NET_WM_STATE", "_NET_WM_STATE_MODAL"));
    CHECK(closeDoc ? !transient : (transient && owner == document));
    CHECK(skipTaskbar == !closeDoc);
    CHECK(skipPager == !closeDoc);
    [panel cancel:nil];
}
@end

int main(void)
{
    @autoreleasepool {
        setbuf(stdout, NULL);
        display = XOpenDisplay(NULL);
        if (!display)
            return 2;
        [NSApplication sharedApplication];
        [NSApp setDelegate:[ModalTest new]];
        [NSApp run];
    }
    return 1;
}
