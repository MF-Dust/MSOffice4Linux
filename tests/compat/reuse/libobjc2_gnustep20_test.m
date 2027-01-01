/* Compile/link probe for -fobjc-runtime=gnustep-2.0 against bundled libobjc2 1.7. */
#include <stdio.h>
#include <objc/objc.h>
#include <objc/message.h>

@interface GS20Obj {
    Class isa;
    int v;
}
+ (id)alloc;
- (id)init;
- (int)value;
@end

@implementation GS20Obj
+ (id)alloc { return (id)0; }
- (id)init { self->v = 9; return self; }
- (int)value { return self->v; }
@end

int main(void) {
    id o = [[GS20Obj alloc] init];
    int v = [o value];
    printf("gs20 value=%d\n", v);
    return 0;
}
