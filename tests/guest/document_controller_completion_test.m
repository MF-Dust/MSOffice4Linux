#import <AppKit/AppKit.h>
#include <stdio.h>

@interface CompletionDocument : NSDocument {
    NSData *_contents;
    NSUInteger _showCount;
}
- (NSData *)contents;
- (NSUInteger)showCount;
@end

@implementation CompletionDocument
- (BOOL)readFromURL:(NSURL *)url ofType:(NSString *)type error:(NSError **)error {
    NSData *data = [NSData dataWithContentsOfURL:url options:0 error:error];
    if (data == nil)
        return NO;
    if ([data isEqual:[@"cancel this open\n" dataUsingEncoding:NSUTF8StringEncoding]]) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError userInfo:nil];
        return NO;
    }
    _contents = data;
    return YES;
}

- (NSData *)contents { return _contents; }
- (NSUInteger)showCount { return _showCount; }
- (void)showWindows { _showCount++; }
@end

@interface CompletionController : NSDocumentController
@end

@implementation CompletionController
- (Class)documentClassForType:(NSString *)type {
    return [CompletionDocument class];
}
@end

static BOOL expectResult(BOOL condition, const char *message) {
    if (!condition)
        fprintf(stderr, "FAIL: %s\n", message);
    return condition;
}

static BOOL openDocument(CompletionController *controller, NSURL *url, BOOL display,
                         void (^verifyCompletion)(NSDocument *, BOOL, NSError *)) {
    __block NSUInteger calls = 0;
    __block BOOL onMainThread = NO;
    [controller openDocumentWithContentsOfURL:url display:display
                          completionHandler:^(NSDocument *document, BOOL alreadyOpen, NSError *error) {
        calls++;
        onMainThread = [NSThread isMainThread];
        verifyCompletion(document, alreadyOpen, error);
    }];
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:3.0];
    while (calls == 0 && [deadline timeIntervalSinceNow] > 0)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    return expectResult(calls == 1 && onMainThread, "one completion on the main thread");
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSString *unique = [[NSProcessInfo processInfo] globallyUniqueString];
        NSURL *directory = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES]
            URLByAppendingPathComponent:unique isDirectory:YES];
        NSFileManager *files = [NSFileManager defaultManager];
        if (!expectResult([files createDirectoryAtURL:directory withIntermediateDirectories:NO
                                    attributes:nil error:NULL], "create fixture directory"))
            return 1;

        NSURL *valid = [directory URLByAppendingPathComponent:@"valid.controllertest"];
        NSURL *cancelled = [directory URLByAppendingPathComponent:@"cancelled.controllertest"];
        NSURL *missing = [directory URLByAppendingPathComponent:@"missing.controllertest"];
        NSData *contents = [@"document contents\n" dataUsingEncoding:NSUTF8StringEncoding];
        NSData *cancellation = [@"cancel this open\n" dataUsingEncoding:NSUTF8StringEncoding];
        __block BOOL passed = expectResult([contents writeToURL:valid atomically:YES] &&
                                    [cancellation writeToURL:cancelled atomically:YES], "write fixtures");
        CompletionController *controller = [CompletionController new];
        __block CompletionDocument *opened = nil;

        if (passed) {
            BOOL completed = openDocument(controller, valid, NO, ^(NSDocument *document, BOOL alreadyOpen, NSError *error) {
                opened = [document isKindOfClass:[CompletionDocument class]] ? (CompletionDocument *)document : nil;
                passed &= expectResult(opened != nil && !alreadyOpen && error == nil &&
                                [[opened contents] isEqual:contents] && [opened showCount] == 0 &&
                                [controller documentForURL:valid] == opened, "open and register a document without showing it");
            });
            passed &= completed;
        }
        if (passed) {
            BOOL completed = openDocument(controller, valid, YES, ^(NSDocument *document, BOOL alreadyOpen, NSError *error) {
                passed &= expectResult(document == opened && alreadyOpen && error == nil &&
                                [opened showCount] == 1, "reuse the registered document and show it");
            });
            passed &= completed;
        }
        if (passed) {
            BOOL completed = openDocument(controller, cancelled, NO, ^(NSDocument *document, BOOL alreadyOpen, NSError *error) {
                passed &= expectResult(document == nil && !alreadyOpen && [[error domain] isEqual:NSCocoaErrorDomain] &&
                                [error code] == NSUserCancelledError &&
                                [controller documentForURL:cancelled] == nil, "preserve the reader's cancellation error");
            });
            passed &= completed;
        }
        if (passed) {
            BOOL completed = openDocument(controller, missing, NO, ^(NSDocument *document, BOOL alreadyOpen, NSError *error) {
                passed &= expectResult(document == nil && !alreadyOpen && [[error domain] isEqual:NSCocoaErrorDomain] &&
                                [error code] == NSFileReadNoSuchFileError, "report a missing document");
            });
            passed &= completed;
        }

        [opened close];
        passed &= expectResult([files removeItemAtURL:directory error:NULL], "remove fixtures");
        if (passed)
            puts("PASS: document controller completion results");
        return passed ? 0 : 1;
    }
}
