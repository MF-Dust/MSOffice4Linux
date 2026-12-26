#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

// Regression test for Excel 2016 infinite tail-call loop:
// -[NSTextInputContext discardMarkedText] -> [_client unmarkText] -> -[NSTextInputContext discardMarkedText]
@interface ReentrantTextClient : NSView <NSTextInputClient>
@property (nonatomic, assign) int unmarkCalls;
@property (nonatomic, assign) BOOL reportMarked;
@property (nonatomic, strong) NSTextInputContext *ctx;
@end

@implementation ReentrantTextClient
- (void)unmarkText {
    _unmarkCalls++;
    if (_unmarkCalls > 16) {
        fprintf(stderr, "FAIL: infinite recursion in discardMarkedText <-> unmarkText\n");
        _exit(1);
    }
    [[self inputContext] discardMarkedText];
}
- (BOOL)hasMarkedText { return _reportMarked; }
- (NSRange)markedRange { return NSMakeRange(NSNotFound, 0); }
- (NSRange)selectedRange { return NSMakeRange(0, 0); }
- (void)setMarkedText:(id)string selectedRange:(NSRange)s replacementRange:(NSRange)r { (void)string; (void)s; (void)r; }
- (void)insertText:(id)string replacementRange:(NSRange)r { (void)string; (void)r; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actual { (void)range; (void)actual; return nil; }
- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual { (void)range; (void)actual; return NSZeroRect; }
- (NSUInteger)characterIndexForPoint:(NSPoint)point { (void)point; return 0; }
- (NSTextInputContext *)inputContext { return _ctx; }
@end

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        int fails = 0;

        // 1. Re-entrant discardMarkedText with hasMarkedText = NO (must not recurse or call unmarkText)
        ReentrantTextClient *client = [[[ReentrantTextClient alloc] initWithFrame:NSMakeRect(0, 0, 100, 30)] autorelease];
        NSTextInputContext *ctx = [[[NSTextInputContext alloc] initWithClient:client] autorelease];
        client.ctx = ctx;
        client.reportMarked = NO;
        [ctx discardMarkedText];
        printf("textinput_nomarked: unmarkCalls=%d\n", client.unmarkCalls);
        if (client.unmarkCalls != 0) {
            fprintf(stderr, "FAIL: unmarkText called when hasMarkedText=NO\n");
            fails++;
        }

        // 2. Re-entrant discardMarkedText with hasMarkedText = YES (must call unmarkText exactly once)
        client.reportMarked = YES;
        [ctx discardMarkedText];
        printf("textinput_marked_reentrant: unmarkCalls=%d\n", client.unmarkCalls);
        if (client.unmarkCalls != 1) {
            fprintf(stderr, "FAIL: expected unmarkCalls=1, got %d\n", client.unmarkCalls);
            fails++;
        }

        // 3. NSAlert modal button click dismissal via performClick / synthesized mouseDown+mouseUp
        NSAlert *alert = [[[NSAlert alloc] init] autorelease];
        [alert setMessageText:@"M10 Alert Test"];
        [alert addButtonWithTitle:@"OK"];
        NSButton *cancelBtn = [alert addButtonWithTitle:@"Cancel"];
        NSWindow *alertWin = [alert window];
        [alert layout];

        // Schedule mouseDown + mouseUp on Cancel button in NSModalPanelRunLoopMode
        // (and a safety timeout so a modal regression fails fast instead of hanging).
        NSButton *targetBtn = cancelBtn;
        NSTimer *clickTimer = [NSTimer timerWithTimeInterval:0.15 repeats:NO block:^(NSTimer *timer) {
            (void)timer;
            NSWindow *targetWin = [targetBtn window] ?: [NSApp modalWindow];
            NSRect b = [targetBtn bounds];
            NSPoint ptInWin = [targetBtn convertPoint:NSMakePoint(NSMidX(b), NSMidY(b)) toView:nil];
            NSEvent *down = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                               location:ptInWin
                                          modifierFlags:0
                                              timestamp:0
                                           windowNumber:[targetWin windowNumber]
                                                context:nil
                                            eventNumber:1
                                             clickCount:1
                                               pressure:1.0];
            NSEvent *up = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                             location:ptInWin
                                        modifierFlags:0
                                            timestamp:0.01
                                         windowNumber:[targetWin windowNumber]
                                              context:nil
                                          eventNumber:1
                                           clickCount:1
                                             pressure:0.0];
            [NSApp postEvent:down atStart:NO];
            [NSApp postEvent:up atStart:NO];
        }];
        NSTimer *wdTimer = [NSTimer timerWithTimeInterval:4.0 repeats:NO block:^(NSTimer *timer) {
            (void)timer;
            fprintf(stderr, "FAIL: NSAlert runModal timed out\n");
            [NSApp abortModal];
        }];
        [[NSRunLoop currentRunLoop] addTimer:clickTimer forMode:NSModalPanelRunLoopMode];
        [[NSRunLoop currentRunLoop] addTimer:wdTimer forMode:NSModalPanelRunLoopMode];

        NSModalResponse resp = [alert runModal];
        [clickTimer invalidate];
        [wdTimer invalidate];
        printf("nsalert_cancel_click: resp=%ld expected=%ld\n", (long)resp, (long)NSAlertSecondButtonReturn);
        if (resp != NSAlertSecondButtonReturn) {
            fprintf(stderr, "FAIL: NSAlert Cancel click returned %ld\n", (long)resp);
            fails++;
        }

        printf("fails=%d\n", fails);
        return fails == 0 ? 0 : 1;
    }
}
