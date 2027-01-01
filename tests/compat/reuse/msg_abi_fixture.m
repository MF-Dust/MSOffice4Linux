/* Same source compiled under Apple vs GNU ObjC runtimes to compare msgSend vs msg_lookup ABI. */
@interface MsgFixture {
    Class isa;
    int value;
}
- (void)setValue:(int)v;
- (int)value;
- (int)addValue:(int)delta;
@end

@implementation MsgFixture
- (void)setValue:(int)v { self->value = v; }
- (int)value { return self->value; }
- (int)addValue:(int)delta { self->value += delta; return self->value; }
@end

int send_fixture_message(MsgFixture *o) {
    [o setValue:40];
    return [o addValue:2];
}
