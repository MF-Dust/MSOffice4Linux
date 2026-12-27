// Exercise both open(1) via Launch Services and the direct open_running sender.
// https://developer.apple.com/documentation/coreservices/kaeopendocuments
// https://developer.apple.com/documentation/appkit/nsapplicationdelegate/application(_:openfile:)
// https://developer.apple.com/documentation/appkit/nsapplication/runmodal(for:)
// https://developer.apple.com/documentation/foundation/nsappleeventmanager/seteventhandler(_:andselector:foreventclass:andeventid:)
#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void fail(const char *message)
{
    fprintf(stderr, "APPLICATION_OPEN_DOCUMENTS_TEST_FAIL: %s\n", message);
    exit(1);
}

@interface DocumentReceiver : NSObject <NSApplicationDelegate> {
    BOOL receivedArgument;
    BOOL receivedFile;
    NSTask *sender;
    NSString *document;
    BOOL direct;
    BOOL customHandler;
    NSPanel *panel;
    BOOL modalRequest;
    NSTimeInterval start;
}
- (instancetype)initWithCustomHandler:(BOOL)useHandler;
@end

@implementation DocumentReceiver
- (instancetype)initWithCustomHandler:(BOOL)useHandler
{
    self = [super init];
    if (self)
        customHandler = useHandler;
    return self;
}

- (void)trace:(const char *)step
{
    BOOL main = [NSThread isMainThread];
    if (!main)
        fail("expected delivery on the main thread");
    NSAppleEventDescriptor *event = [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
    const char *name = event ? "other" : "none";
    if ([event eventID] == kAEOpenApplication)
        name = "oapp";
    if ([event eventID] == kAEOpenDocuments)
        name = "odoc";
    printf("pid=%d t=%.3f %s main=%d modal=%d visible=%d event=%s\n", getpid(),
           [NSDate timeIntervalSinceReferenceDate] - start, step, main, [NSApp modalWindow] != nil,
           [panel isVisible], name);
}

- (NSURL *)documentURLFromEvent:(NSAppleEventDescriptor *)event
{
    NSAppleEventDescriptor *items = [event paramDescriptorForKeyword:keyDirectObject];
    if ([items descriptorType] != typeAEList || [items numberOfItems] != 1)
        fail("expected a list with one document");
    NSAppleEventDescriptor *item = [items descriptorAtIndex:1];
    NSString *text = [item stringValue];
    if ([item descriptorType] != typeUTF8Text ||
        ![text isEqualToString:[[NSURL fileURLWithPath:document] absoluteString]])
        fail("expected one file URL readable through stringValue");
    return [NSURL URLWithString:text];
}

- (void)readDocument:(NSString *)path
{
    if (receivedFile || ![path isEqualToString:document])
        fail("unexpected or duplicate document");
    NSString *contents = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL];
    NSString *expected = modalRequest ? @"first document\n" : @"second document\n";
    if (![contents isEqualToString:expected])
        fail("could not read the expected document");
    receivedFile = YES;
    if (panel)
        puts(modalRequest ? "read=1 ok" : "read=2 ok");
    else
        printf("pid=%d source=odoc\n", getpid());
}

- (void)applicationWillFinishLaunching:(NSNotification *)notification
{
    if (customHandler)
        [[NSAppleEventManager sharedAppleEventManager] setEventHandler:self
            andSelector:@selector(openDocuments:withReplyEvent:)
            forEventClass:kCoreEventClass andEventID:kAEOpenDocuments];
}

- (void)openDocuments:(NSAppleEventDescriptor *)event withReplyEvent:(NSAppleEventDescriptor *)reply
{
    [self trace:modalRequest ? "handler-1" : "handler-2"];
    NSAppleEventDescriptor *current = [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
    if (!sender || [event eventClass] != kCoreEventClass || [event eventID] != kAEOpenDocuments ||
        [current eventClass] != kCoreEventClass || [current eventID] != kAEOpenDocuments)
        fail("unexpected event in the registered document handler");
    [self readDocument:[[self documentURLFromEvent:event] path]];
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)path
{
    if (customHandler)
        fail("document reached the delegate after registering a replacement handler");
    if (panel)
        [self trace:modalRequest ? "callback-1" : "callback-2"];
    NSAppleEventDescriptor *event = [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
    BOOL odoc = [event eventClass] == kCoreEventClass && [event eventID] == kAEOpenDocuments;
    if (!sender) {
        NSString *arg = [[[NSProcessInfo processInfo] arguments] objectAtIndex:1];
        if (panel || receivedArgument || odoc || ![path isEqualToString:arg])
            fail("unexpected command-line document");
        receivedArgument = YES;
        printf("pid=%d source=argv\n", getpid());
        return YES;
    }

    // A path queued during launch can reach the delegate outside its Apple Event.
    BOOL deferred = modalRequest && ![app modalWindow];
    if (!odoc && !deferred)
        fail("expected an open-documents event");
    if (direct && odoc)
        [self documentURLFromEvent:event];
    [self readDocument:path];
    return YES;
}

- (void)sendDocument
{
    if (modalRequest) {
        if ([NSApp modalWindow] != panel || ![panel isVisible])
            fail("first send requires a visible modal panel");
        [self trace:"send-1"];
    } else if (panel) {
        if ([NSApp modalWindow] || [panel isVisible])
            fail("second send requires a closed panel");
        [self trace:"send-2"];
    } else if (!receivedArgument) {
        fail("missing command-line document");
    }

    NSString *bundle = [[NSBundle mainBundle] bundlePath];
    NSString *name = modalRequest ? @"文档 #1.txt" : @"文档 #2.txt";
    [document release];
    document = [[[bundle stringByDeletingLastPathComponent] stringByAppendingPathComponent:name] copy];
    receivedFile = NO;
    [sender release];
    sender = [NSTask new];
    NSString *helper = [[[NSProcessInfo processInfo] environment] objectForKey:@"TEST_OPEN_RUNNING_HELPER"];
    direct = [helper length] > 0;
    if (customHandler && !direct)
        fail("--modal-handler requires TEST_OPEN_RUNNING_HELPER");
    [sender setLaunchPath:direct ? helper : @"/usr/bin/open"];
    [sender setArguments:direct ? @[bundle, document] : @[@"-a", bundle, document]];
    [sender launch];
    [self checkDelivery];
}

- (void)checkDelivery
{
    if ([sender isRunning]) {
        [self performSelector:_cmd withObject:nil afterDelay:0.05
                      inModes:@[NSDefaultRunLoopMode, NSModalPanelRunLoopMode]];
        return;
    }
    if ([sender terminationStatus] != 0)
        fail("document sender failed");
    if (modalRequest && [NSApp modalWindow] == panel) {
        // Keep pumping the modal loop briefly. Never wait for a callback that
        // might be deferred until applicationDidFinishLaunching: returns.
        [self trace:"sender-1-exited"];
        [NSApp performSelector:@selector(stopModal) withObject:nil afterDelay:0.25
                       inModes:@[NSModalPanelRunLoopMode]];
        return;
    }
    if (!receivedFile) {
        [self performSelector:_cmd withObject:nil afterDelay:0.05];
        return;
    }
    if (modalRequest) {
        // Require the first file before sending a distinct control document.
        modalRequest = NO;
        [self sendDocument];
        return;
    }
    if (panel)
        [self trace:"sender-2-exited"];
    puts("APPLICATION_OPEN_DOCUMENTS_TEST_OK");
    exit(0);
}

- (void)showPanel
{
    modalRequest = YES;
    [self performSelector:@selector(sendDocument) withObject:nil afterDelay:0
                  inModes:@[NSModalPanelRunLoopMode]];
    if ([NSApp runModalForWindow:panel] != NSModalResponseStop)
        fail("unexpected modal result");
    [panel orderOut:nil];
    [self trace:"panel-returned"];
    [self performSelector:@selector(checkDelivery) withObject:nil afterDelay:0];
}

- (void)timeout
{
    if ([sender isRunning])
        fail("document sender did not exit");
    fail(modalRequest ? "no callback for the file sent during the panel" :
                        "no document event in the original process");
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    [self performSelector:@selector(timeout) withObject:nil afterDelay:10
                  inModes:@[NSDefaultRunLoopMode, NSModalPanelRunLoopMode]];
    NSString *arg = [[NSProcessInfo processInfo] arguments][1];
    if ([arg hasSuffix:@"/Contents/Info.plist"]) {
        [self performSelector:@selector(sendDocument) withObject:nil afterDelay:0];
        return;
    }
    start = [NSDate timeIntervalSinceReferenceDate];
    panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(80, 90, 420, 140)
                  styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    [self trace:"did-finish-enter"];
    if (customHandler || [arg isEqualToString:@"--modal-launch"])
        [self showPanel];
    else
        [self performSelector:@selector(showPanel) withObject:nil afterDelay:0];
    [self trace:"did-finish-leave"];
}
@end

int main(int argc, char **argv)
{
    @autoreleasepool {
        setbuf(stdout, NULL);
        // A second instance started by Launch Services must never send another request.
        NSString *arg = argc == 2 ? [NSString stringWithUTF8String:argv[1]] : nil;
        if (![arg hasSuffix:@"/Contents/Info.plist"] && ![arg isEqualToString:@"--modal-launch"] &&
            ![arg isEqualToString:@"--modal-running"] && ![arg isEqualToString:@"--modal-handler"])
            fail("expected the initial document or a modal test option");
        [NSApplication sharedApplication];
        [NSApp setDelegate:[[DocumentReceiver alloc] initWithCustomHandler:[arg isEqualToString:@"--modal-handler"]]];
        [NSApp run];
    }
    return 1;
}
