#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <stdio.h>

@interface NSApplication (M9Private)
- (BOOL)_openFileNames:(NSArray *)openFiles;
@end

@interface M9MockDocController : NSDocumentController
@property (nonatomic, assign) BOOL cancelNext;
@property (nonatomic, assign) NSInteger openCalls;
@property (nonatomic, copy) NSURL *lastURL;
@end

@implementation M9MockDocController
- (id)makeDocumentWithContentsOfURL:(NSURL *)url ofType:(NSString *)typeName error:(NSError **)outError {
    (void)typeName;
    self.openCalls++;
    self.lastURL = url;
    if (self.cancelNext) {
        if (outError)
            *outError = [NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError userInfo:nil];
        return nil;
    }
    return nil;
}
- (NSString *)typeForContentsOfURL:(NSURL *)url error:(NSError **)outError {
    (void)url; (void)outError;
    return @"org.openxmlformats.spreadsheetml.sheet";
}
@end

@interface M9MockDelegate : NSObject <NSApplicationDelegate>
@property (nonatomic, retain) NSMutableArray *openedFiles;
@end
@implementation M9MockDelegate
- (instancetype)init { self = [super init]; if (self) _openedFiles = [[NSMutableArray alloc] init]; return self; }
- (void)dealloc { [_openedFiles release]; [super dealloc]; }
- (BOOL)application:(NSApplication *)sender openFile:(NSString *)filename {
    (void)sender;
    [_openedFiles addObject:filename];
    return YES;
}
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        M9MockDelegate *del = [[M9MockDelegate alloc] init];
        [app setDelegate:del];
        BOOL r1 = [app _openFileNames:@[@"/tmp/a.xlsx"]];
        if (!r1 || [del.openedFiles count] != 1 || ![del.openedFiles[0] isEqualToString:@"/tmp/a.xlsx"]) {
            fprintf(stderr, "FAIL: delegate application:openFile: dispatch failed\n");
            return 1;
        }
        [app setDelegate:nil];
        [del release];

        M9MockDocController *dc = [[M9MockDocController alloc] init];
        dc.cancelNext = YES;
        __block NSError *gotErr = nil;
        __block NSDocument *gotDoc = (id)0x1;
        [dc openDocumentWithContentsOfURL:[NSURL fileURLWithPath:@"/tmp/cn_formula.xlsx"]
                                  display:YES
                        completionHandler:^(NSDocument *doc, BOOL already, NSError *err) {
                            (void)already;
                            gotDoc = doc;
                            gotErr = [err retain];
                        }];
        if (dc.openCalls != 1 || gotDoc != nil || gotErr == nil ||
            ![[gotErr domain] isEqualToString:NSCocoaErrorDomain] ||
            [gotErr code] != NSUserCancelledError) {
            fprintf(stderr, "FAIL: NSUserCancelledError (3072) propagation failed (calls=%ld doc=%p err=%s)\n",
                    (long)dc.openCalls, gotDoc, gotErr ? [[gotErr description] UTF8String] : "nil");
            return 2;
        }
        [gotErr release];
        [dc release];
        printf("PASS: appkit_launch_doc_open_test\n");
    }
    return 0;
}
