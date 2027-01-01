#import "fixture_bridge.h"

static unsigned long g_tracking_deallocs = 0;

@implementation TrackingString
- (void)dealloc {
    ++g_tracking_deallocs;
    [super dealloc];
}
@end

unsigned long fa_tracking_deallocs(void) {
    return g_tracking_deallocs;
}

void *fa_new_tracking_utf8(const char *s) {
    return [[TrackingString alloc] initWithUTF8String:s];
}

void *fa_make_literal_greeting(void) {
    return @"方案 C：中文与 Office 2016";
}

void *fa_make_literal_emoji(void) {
    return @"😀";
}

void *fa_new_owned_phrase(void) {
    return [[NSString alloc] initWithUTF8String:"libA-owned-短语😀"];
}

void *fa_make_autoreleased_phrase(void) {
    return [NSString stringWithUTF8String:"libA-autoreleased-中文"];
}

void *fa_make_owned_array(void) {
    NSMutableArray *a = [[NSMutableArray alloc] init];
    [a addObject:@"first-in-libA"];
    [a addObject:[NSNumber numberWithInt:77]];
    [a addObject:@"尾"];
    return a; // +1 owned
}

void *fa_make_owned_dict(void) {
    NSMutableDictionary *md = [[NSMutableDictionary alloc] init];
    [md setObject:@"v-alpha" forKey:@"k-alpha"];
    id objs[3] = { @"n1", [NSNumber numberWithInt:9], @"尾" };
    NSArray *arr = [NSArray arrayWithObjects:objs count:3];
    [md setObject:arr forKey:@"k-nested-array"];
    return md; // +1 owned
}
