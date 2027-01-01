/* libobjc2 native gnustep runtime message + lifecycle test (run in isolated subprocess). */
#include <stdio.h>
#include <objc/objc.h>
#include <objc/runtime.h>
#include <objc/message.h>

static int dealloc_calls = 0;
static int plus_load_calls = 0;

@protocol L2Proto
- (int)protoMethod;
@end

@interface L2Fixture {
    Class isa;
    int value;
}
+ (id)alloc;
- (id)init;
- (void)setValue:(int)v;
- (int)value;
- (int)addValue:(int)d;
- (int)protoMethod;
- (void)dealloc;
@end

@interface L2Fixture (L2Category)
- (int)catMethod;
@end

@implementation L2Fixture
+ (void)load { plus_load_calls++; }
+ (id)alloc { return class_createInstance(self, 0); }
- (id)init { self->value = 0; return self; }
- (void)setValue:(int)v { self->value = v; }
- (int)value { return self->value; }
- (int)addValue:(int)d { self->value += d; return self->value; }
- (int)protoMethod { return self->value * 2; }
- (void)dealloc { dealloc_calls++; object_dispose(self); }
@end

@implementation L2Fixture (L2Category)
- (int)catMethod { return 7; }
@end

int main(void) {
    Class cls = objc_getClass("L2Fixture");
    id obj = [L2Fixture alloc];
    obj = [obj init];
    [obj setValue:40];
    int v1 = [obj addValue:2];
    int vm = ((int (*)(id, SEL))objc_msgSend)(obj, sel_registerName("value"));
    ((void (*)(id, SEL, int))objc_msgSend)(obj, sel_registerName("setValue:"), 50);
    int vset = ((int (*)(id, SEL))objc_msgSend)(obj, sel_registerName("value"));
    int vcat = ((int (*)(id, SEL))objc_msgSend)(obj, sel_registerName("catMethod"));
    int vproto = [obj protoMethod];
    int has_pmethod = class_getInstanceMethod(cls, sel_registerName("protoMethod")) != NULL;

    id obj2 = class_createInstance(cls, 0);
    obj2 = ((id (*)(id, SEL))objc_msgSend)(obj2, sel_registerName("init"));
    ((void (*)(id, SEL, int))objc_msgSend)(obj2, sel_registerName("setValue:"), 77);
    int v2 = [obj2 value];
    object_dispose(obj2); /* runtime API disposal (no -dealloc message) */

    [obj dealloc]; /* explicit dealloc increments dealloc_calls then object_dispose */

    printf("l2_cls_nonnull=%d\n", cls != NULL);
    printf("l2_msg_v1=%d\n", v1);
    printf("l2_msgsend_value_before=%d\n", vm);
    printf("l2_msgsend_value_after=%d\n", vset);
    printf("l2_cat_value=%d\n", vcat);
    printf("l2_proto_value=%d\n", vproto);
    printf("l2_proto_method_found=%d\n", has_pmethod);
    printf("l2_obj2_value=%d\n", v2);
    printf("l2_plus_load_calls=%d\n", plus_load_calls);
    printf("l2_dealloc_calls=%d\n", dealloc_calls);
    fflush(stdout);

    int ok = (cls && v1 == 42 && vm == 42 && vset == 50 && vcat == 7 && vproto == 100 &&
              has_pmethod && v2 == 77 && dealloc_calls == 1);
    printf("RESULT=%s\n", ok ? "PASS" : "FAIL");
    fflush(stdout);
    return ok ? 0 : 1;
}
