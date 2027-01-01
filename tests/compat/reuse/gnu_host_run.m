/* Host GNU libobjc.so.4 execution probe without SDK or system objc headers.
 * Forward-declares only the few GNU runtime entry points it uses. */
#include <stdio.h>

typedef void (*fn_t)(void);
extern void *objc_get_class(const char *name);
extern id class_createInstance(void *cls, unsigned int extraBytes);
extern id object_dispose(id obj);
extern void *sel_registerName(const char *name);
extern fn_t objc_msg_lookup(id receiver, void *op);

@interface GNUFixture {
    Class isa;
    int value;
}
+ (id)alloc;
- (id)init;
- (void)setValue:(int)v;
- (int)value;
- (int)addValue:(int)d;
- (void)dealloc;
@end

static int gnu_dealloc_count = 0;

@implementation GNUFixture
+ (id)alloc { return class_createInstance((void *)self, 0); }
- (id)init { self->value = 5; return self; }
- (void)setValue:(int)v { self->value = v; }
- (int)value { return self->value; }
- (int)addValue:(int)d { self->value += d; return self->value; }
- (void)dealloc { gnu_dealloc_count++; object_dispose((id)self); }
@end

int main(void) {
    void *cls = objc_get_class("GNUFixture");
    GNUFixture *obj = [GNUFixture alloc];
    obj = [obj init];
    [obj setValue:40];
    int v1 = [obj addValue:2];
    void *sel_val = sel_registerName("value");
    fn_t imp_val = objc_msg_lookup((id)obj, sel_val);
    int v2 = ((int (*)(id, void *))imp_val)((id)obj, sel_val);
    printf("gnu_cls_nonnull=%d\n", cls != 0);
    printf("gnu_msg_value=%d\n", v1);
    printf("gnu_lookup_value=%d\n", v2);
    fflush(stdout);
    void *sel_dealloc = sel_registerName("dealloc");
    ((void (*)(id, void *))objc_msg_lookup((id)obj, sel_dealloc))((id)obj, sel_dealloc);
    printf("gnu_dealloc_count=%d\n", gnu_dealloc_count);
    fflush(stdout);
    return (cls && v1 == 42 && v2 == 42 && gnu_dealloc_count == 1) ? 0 : 1;
}
