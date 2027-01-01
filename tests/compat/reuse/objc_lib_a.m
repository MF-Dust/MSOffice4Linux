/* Self-contained ObjC Mach-O library A for D14 structural checks. */
@class NSString;

@protocol D9LibProto
- (int)protoValue;
@end

@interface D9RootA <D9LibProto> {
    Class isa;
    int value;
}
- (id)init;
- (void)setValue:(int)v;
- (int)value;
- (int)protoValue;
@end

@interface D9RootA (CategoryA)
- (int)categoryValue;
@end

static NSString *g_literalA = (NSString *)0;

@implementation D9RootA
- (id)init { self->value = 1; return self; }
- (void)setValue:(int)v { self->value = v; }
- (int)value { return self->value; }
- (int)protoValue { return self->value + 3; }
@end

@implementation D9RootA (CategoryA)
- (int)categoryValue { return 11; }
@end

NSString *get_literal_a(void) { (void)g_literalA; return (NSString *)@"literal-from-libA-常量"; }
