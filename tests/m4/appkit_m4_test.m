/* M4 guest test: AppKit APIs Office needed when it opens a document —
   NSControl's ignoresMultiClick, NSMatrix's addRowWithCells, and the
   NSDateFormatter nil-input handling used while laying out a document. */
#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        /* NSControl: ignoresMultiClick is a stored property (macOS 10.10+). */
        NSButton *button = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)];
        CHECK([button respondsToSelector:@selector(setIgnoresMultiClick:)],
              "NSControl responds to setIgnoresMultiClick:");
        CHECK([button respondsToSelector:@selector(ignoresMultiClick)],
              "NSControl responds to ignoresMultiClick");
        CHECK([button ignoresMultiClick] == NO, "ignoresMultiClick defaults to NO");
        [button setIgnoresMultiClick:YES];
        CHECK([button ignoresMultiClick] == YES, "ignoresMultiClick stores YES");
        [button setIgnoresMultiClick:NO];
        CHECK([button ignoresMultiClick] == NO, "ignoresMultiClick stores NO again");
        [button release];

        /* A subclass that overrides nothing must inherit the accessors. */
        Class controlClass = [NSControl class];
        CHECK([controlClass instancesRespondToSelector:@selector(setIgnoresMultiClick:)],
              "NSControl subclasses inherit setIgnoresMultiClick:");

        /* NSMatrix: addRowWithCells: (Office's FileUINavMatrix sends it). */
        NSMatrix *matrix = [[NSMatrix alloc] initWithFrame:NSMakeRect(0, 0, 100, 40)
                                                      mode:NSListModeMatrix
                                                 cellClass:[NSButtonCell class]
                                              numberOfRows:0
                                           numberOfColumns:2];
        CHECK([matrix respondsToSelector:@selector(addRowWithCells:)],
              "NSMatrix responds to addRowWithCells:");
        CHECK([matrix numberOfRows] == 0 && [matrix numberOfColumns] == 2,
              "matrix starts with no rows and two columns");

        NSButtonCell *c0 = [[NSButtonCell alloc] init];
        NSButtonCell *c1 = [[NSButtonCell alloc] init];
        [c0 setTitle:@"first"];
        [c1 setTitle:@"second"];
        [matrix addRowWithCells:[NSArray arrayWithObjects:c0, c1, nil]];
        CHECK([matrix numberOfRows] == 1, "addRowWithCells: adds one row");
        CHECK([[matrix cellAtRow:0 column:0] title] != nil &&
              [[[matrix cellAtRow:0 column:0] title] isEqualToString:@"first"],
              "addRowWithCells: installs the given first cell");
        CHECK([[[matrix cellAtRow:0 column:1] title] isEqualToString:@"second"],
              "addRowWithCells: installs the given second cell");

        /* A row with fewer cells than columns falls back to fresh cells. */
        [matrix addRowWithCells:[NSArray array]];
        CHECK([matrix numberOfRows] == 2, "addRowWithCells: with an empty array still adds a row");
        CHECK([matrix cellAtRow:1 column:0] != nil && [matrix cellAtRow:1 column:1] != nil,
              "the fallback row has a cell in every column");
        [c0 release];
        [c1 release];
        [matrix release];

        /* NSButton's border flag must not re-enter -updateTrackingAreas forever.
           Office's ribbon buttons override -updateTrackingAreas and set this flag
           from it; the setter used to ask for another update, which recursed
           until the stack ran out (a 128-frame crash inside malloc). */
        NSButton *tracked = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 20)];
        [tracked setBordered:YES];
        [tracked setShowsBorderOnlyWhileMouseInside:YES];
        CHECK([tracked respondsToSelector:@selector(setShowsBorderOnlyWhileMouseInside:)],
              "NSButton responds to setShowsBorderOnlyWhileMouseInside:");
        for (int i = 0; i < 200; i++)
            [tracked setShowsBorderOnlyWhileMouseInside:(i % 2) ? YES : NO];
        CHECK(1, "200 setShowsBorderOnlyWhileMouseInside: calls return (no recursion)");
        [tracked release];

        /* -updateTrackingAreas itself must return for a bordered button, which is
           the entry point Office's subclass calls through -super. */
        NSButton *sub = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 20)];
        [sub setBordered:YES];
        [sub updateTrackingAreas];
        CHECK(1, "updateTrackingAreas on a plain button returns");
        [sub release];

        /* NSControl carries the cell's base writing direction (Office sets it on its
           text fields; without it -[CUINSTextField setBaseWritingDirection:] was an
           unrecognized selector). */
        NSTextField *field = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 80, 20)];
        CHECK([field respondsToSelector:@selector(setBaseWritingDirection:)],
              "NSControl responds to setBaseWritingDirection:");
        [field setBaseWritingDirection:NSWritingDirectionRightToLeft];
        CHECK([field baseWritingDirection] == NSWritingDirectionRightToLeft,
              "baseWritingDirection round-trips through the cell");
        [field setBaseWritingDirection:NSWritingDirectionLeftToRight];
        CHECK([field baseWritingDirection] == NSWritingDirectionLeftToRight,
              "baseWritingDirection stores the other direction too");
        [field release];

        /* NSDateFormatter: a nil string has no date, and must not crash. */
        NSDateFormatter *fmt = [[NSDateFormatter alloc] init];
        [fmt setDateStyle:NSDateFormatterShortStyle];
        [fmt setTimeStyle:NSDateFormatterNoStyle];
        CHECK([fmt dateFromString:nil] == nil, "NSDateFormatter dateFromString:nil returns nil");
        CHECK([fmt dateFromString:@""] == nil, "NSDateFormatter dateFromString:@\"\" returns nil");
        /* The exact format depends on the locale, so parse with an explicit one. */
        [fmt setDateFormat:@"yyyy-MM-dd"];
        NSDate *parsed = [fmt dateFromString:@"2016-01-02"];
        CHECK(parsed != nil, "NSDateFormatter still parses with an explicit date format");
        [fmt release];
    }
    printf("APPKIT_M4_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
