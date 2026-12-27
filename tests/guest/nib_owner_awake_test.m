// Apple's Resource Programming Guide, "Nib Files", describes a best effort to
// awaken File's Owner last on macOS. The order of other objects is unspecified.
// https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/LoadingResources/CocoaNibs/CocoaNibs.html
#import <AppKit/AppKit.h>
#include <stdio.h>

@interface Choices : NSObject <NSCoding> {
@public
    NSMatrix *matrix;
    unsigned wakes;
}
@end

@implementation Choices
- (id)initWithCoder:(NSCoder *)coder { return [super init]; }
- (void)encodeWithCoder:(NSCoder *)coder {}
- (void)awakeFromNib {
    ++wakes;
    [matrix release];
    matrix = [[NSMatrix alloc] initWithFrame:NSMakeRect(0, 0, 80, 40)
                                      mode:NSRadioModeMatrix
                                 cellClass:[NSButtonCell class]
                              numberOfRows:2 numberOfColumns:1];
}
- (void)dealloc {
    [matrix release];
    [super dealloc];
}
@end

@interface ChoiceOwner : NSObject {
@public
    Choices *choices;
    unsigned wakes, actions;
}
- (void)setChoices:(Choices *)value;
@end

@implementation ChoiceOwner
- (void)setChoices:(Choices *)value { choices = value; }
- (void)awakeFromNib {
    ++wakes;
    if (choices && choices->matrix) {
        NSCell *cell = [choices->matrix cellAtRow:1 column:0];
        [cell setTarget:self];
        [cell setAction:@selector(chose:)];
    }
}
- (void)chose:(NSMatrix *)sender {
    if (sender == choices->matrix && [sender selectedRow] == 1)
        ++actions;
}
@end

// Encode a small keyed nib in memory, with the owner placeholder decoded
// before the object connected to its outlet. No external nib is needed.
@interface OwnerPlaceholder : NSObject <NSCoding> @end
@implementation OwnerPlaceholder
- (void)encodeWithCoder:(NSCoder *)coder {
    [coder encodeObject:@"ChoiceOwner" forKey:@"NSClassName"];
}
- (id)initWithCoder:(NSCoder *)coder { return [super init]; }
@end

@interface ChoiceArchive : NSObject <NSCoding> @end
@implementation ChoiceArchive
- (void)encodeWithCoder:(NSCoder *)coder {
    id root = [[OwnerPlaceholder new] autorelease];
    Choices *choices = [[Choices new] autorelease];
    NSNibOutletConnector *outlet = [[NSNibOutletConnector new] autorelease];
    [outlet setSource:root];
    [outlet setDestination:choices];
    [outlet setLabel:@"choices"];
    [coder encodeObject:root forKey:@"NSRoot"];
    [coder encodeObject:@[outlet] forKey:@"NSConnections"];
    [coder encodeObject:@[choices] forKey:@"NSObjectsKeys"];
    [coder encodeObject:@[root] forKey:@"NSObjectsValues"];
}
- (id)initWithCoder:(NSCoder *)coder { return [super init]; }
@end

static NSNib *makeNib(void) {
    NSMutableData *data = [NSMutableData data];
    NSKeyedArchiver *coder = [[NSKeyedArchiver alloc] initForWritingWithMutableData:data];
    [coder setClassName:@"NSIBObjectData" forClass:[ChoiceArchive class]];
    [coder setClassName:@"NSCustomObject" forClass:[OwnerPlaceholder class]];
    [coder encodeObject:[[ChoiceArchive new] autorelease] forKey:@"IB.objectdata"];
    [coder finishEncoding];
    [coder release];
    return [[[NSNib alloc] initWithNibData:data bundle:nil] autorelease];
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSNib *nib = makeNib();
        ChoiceOwner *owner = [[ChoiceOwner new] autorelease];
        NSArray *top = nil;
        if (![nib instantiateWithOwner:owner topLevelObjects:&top] ||
            !owner->choices || ![top containsObject:owner->choices]) {
            puts("FAIL nib instantiation or outlet connection");
            return 1;
        }
        Choices *first = owner->choices;
        [first->matrix selectCellAtRow:1 column:0];
        BOOL sent = [first->matrix sendAction];
        BOOL ok = owner->wakes == 1 && first->wakes == 1 && sent && owner->actions == 1;
        printf("owner=%u choices=%u sent=%d actions=%u\n",
               owner->wakes, first->wakes, sent, owner->actions);

        // A new instantiation must not awaken the previous graph again.
        NSArray *other = nil;
        BOOL loaded = [nib instantiateWithOwner:nil topLevelObjects:&other];
        Choices *second = [other firstObject];
        BOOL fresh = loaded && [second isKindOfClass:[Choices class]] &&
                     second != first && second->wakes == 1 &&
                     first->wakes == 1 && owner->wakes == 1;
        printf("%s nib owner last, action dispatch and ownerless reuse (fresh=%d)\n",
               ok && fresh ? "PASS" : "FAIL", fresh);
        return ok && fresh ? 0 : 1;
    }
}
