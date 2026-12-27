// Send one local file URL to an existing guest process, without launching an app.
// https://developer.apple.com/documentation/coreservices/kaeopendocuments
// https://developer.apple.com/documentation/coreservices/1442994-aesendmessage
#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static OSStatus sendDocument(pid_t pid, NSURL *url)
{
    // Darling AppKit accepts UTF-8 URL text in odoc. This also lets receivers
    // that use -stringValue read the URL without a file-to-text coercion.
    NSData *text = [[url absoluteString] dataUsingEncoding:NSUTF8StringEncoding];
    if (![text length])
        return paramErr;

    AEAddressDesc address = {typeNull, NULL};
    AppleEvent event = {typeNull, NULL}, reply = {typeNull, NULL};
    AEDescList items = {typeNull, NULL};
    OSStatus status = AECreateDesc(typeKernelProcessID, &pid, sizeof(pid), &address);
    if (!status)
        status = AECreateAppleEvent(kCoreEventClass, kAEOpenDocuments, &address,
                                    kAutoGenerateReturnID, kAnyTransactionID, &event);
    if (!status)
        status = AECreateList(NULL, 0, false, &items);
    if (!status)
        status = AEPutPtr(&items, 0, typeUTF8Text, [text bytes], [text length]);
    if (!status)
        status = AEPutParamDesc(&event, keyDirectObject, &items);
    if (!status)
        status = AESendMessage(&event, &reply, kAENoReply | kAECanInteract, kAEDefaultTimeout);
    AEDisposeDesc(&reply);
    AEDisposeDesc(&items);
    AEDisposeDesc(&event);
    AEDisposeDesc(&address);
    return status;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc != 3) {
            fprintf(stderr, "Usage: open_running /path/to/App.app /path/to/document\n");
            return 2;
        }
        NSString *path = [NSString stringWithUTF8String:argv[2]];
        struct stat info;
        if (![path isAbsolutePath] || stat(argv[2], &info) != 0 ||
            !S_ISREG(info.st_mode) || access(argv[2], R_OK) != 0) {
            fprintf(stderr, "Expected an absolute path to a readable file in the guest.\n");
            return 2;
        }
        NSBundle *bundle = [NSBundle bundleWithPath:[NSString stringWithUTF8String:argv[1]]];
        NSString *identifier = [bundle bundleIdentifier];
        if (![identifier length]) {
            fprintf(stderr, "Cannot identify the application bundle.\n");
            return 1;
        }

        NSRunningApplication *target = nil;
        for (NSRunningApplication *app in [NSRunningApplication runningApplicationsWithBundleIdentifier:identifier]) {
            if ([app isTerminated] || ![[[app bundleURL] path] isEqualToString:[bundle bundlePath]])
                continue;
            if (target) {
                fprintf(stderr, "Multiple instances of this application are running in the prefix. No request sent.\n");
                return 1;
            }
            target = app;
        }
        pid_t pid = [target processIdentifier];
        if (pid <= 0 || [target isTerminated]) {
            fprintf(stderr, "No running instance in this prefix. Omit --open-running to launch the application.\n");
            return 1;
        }
        OSStatus status = sendDocument(pid, [NSURL fileURLWithPath:path]);
        if (status) {
            fprintf(stderr, "Could not send the document request (OSStatus %d).\n", (int)status);
            return 1;
        }
        printf("Sent document request to guest PID %d.\n", pid);
        return 0;
    }
}
