/* Self-contained ObjC Mach-O library B referencing library A across dylib boundary. */
@protocol D9LibProto
- (int)protoValue;
@end

/* Mirror of A's public interface declaration (superclass interface must be complete). */
@interface D9RootA <D9LibProto> {
    Class isa;
    int value;
}
- (id)init;
- (void)setValue:(int)v;
- (int)value;
- (int)protoValue;
@end

@interface D9SubB : D9RootA
- (int)subValue;
@end

@implementation D9SubB
- (int)subValue { return [self value] + self->value + 100; }
@end

int cross_lib_message(D9RootA *obj) {
    return [obj value] + [obj protoValue];
}
