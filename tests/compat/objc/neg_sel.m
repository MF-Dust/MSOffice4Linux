#include "base_a.h"

// Declared but intentionally never implemented anywhere in loaded images.
@interface BaseA (UnimplementedProbe)
- (int)missingD14Selector:(int)x;
@end

int main(void) {
    id b = [[BaseA alloc] init];
    printf("before unknown selector\n");
    int v = [b missingD14Selector:5]; // must abort with diagnostic, never fake a return
    printf("SHOULD_NOT_REACH %d\n", v);
    return 99;
}
