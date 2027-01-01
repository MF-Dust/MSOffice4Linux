/* Apple ObjC ABI (-fobjc-runtime=macosx-10.15) experiment linked against libobjc2 1.7.
 * Runs in an isolated subprocess (ulimit -c 0, timeout, stdin /dev/null) because
 * libobjc2's runtime loader does not natively consume Apple __objc_classlist metadata.
 */
#include <stdio.h>
#include <objc/objc.h>
#include <objc/runtime.h>
#include <objc/message.h>


static int dealloc_calls = 0;

@interface AFix {
    Class isa;
    int value;
}
+ (id)alloc;
- (id)init;
- (void)setValue:(int)v;
- (int)value;
- (void)dealloc;
@end

@implementation AFix
+ (id)alloc { return class_createInstance(self, 0); }
- (id)init { self->value = 3; return self; }
- (void)setValue:(int)v { self->value = v; }
- (int)value { return self->value; }
- (void)dealloc { dealloc_calls++; object_dispose(self); }
@end

extern char OBJC_CLASS_$_AFix; /* symbol address is the _class_t object itself */

static SEL sel(const char *s) { return (SEL)sel_registerName(s); }

int main(void) {
    void *cls_lookup = objc_getClass("AFix");
    Class cls_direct = (Class)(void *)&OBJC_CLASS_$_AFix;
    printf("cls_lookup_ptr=%p\n", cls_lookup);
    printf("cls_direct_ptr=%p\n", (void *)cls_direct);
    fflush(stdout);

    void *o1 = ((void *(*)(Class, SEL))objc_msgSend)((Class)cls_lookup, sel("alloc"));
    printf("lookup_alloc_obj=%p\n", o1);
    fflush(stdout);
    int v1 = 0;
    if (o1) {
        ((void *(*)(void *, SEL))objc_msgSend)(o1, sel("init"));
        ((void (*)(void *, SEL, int))objc_msgSend)(o1, sel("setValue:"), 41);
        v1 = ((int (*)(void *, SEL))objc_msgSend)(o1, sel("value"));
    }
    printf("lookup_value=%d\n", v1);
    fflush(stdout);

    /* Now send directly to the image's OBJC_CLASS_$_AFix static class struct,
     * as a guest binary referencing _OBJC_CLASS_$_OwnClass would do. */
    const char *cname = cls_direct ? class_getName(cls_direct) : NULL;
    printf("direct_class_getName=%s\n", cname ? cname : "(null)");
    fflush(stdout);
    void *o2 = ((void *(*)(Class, SEL))objc_msgSend)(cls_direct, sel("alloc"));
    printf("direct_alloc_obj=%p\n", o2);
    fflush(stdout);
    int v2 = -1;
    if (o2) {
        ((void *(*)(void *, SEL))objc_msgSend)(o2, sel("init"));
        ((void (*)(void *, SEL, int))objc_msgSend)(o2, sel("setValue:"), 42);
        v2 = ((int (*)(void *, SEL))objc_msgSend)(o2, sel("value"));
    }
    printf("direct_value=%d\n", v2);
    fflush(stdout);
    if (o2) {
        ((void (*)(void *, SEL))objc_msgSend)(o2, sel("dealloc"));
    }
    printf("dealloc_calls=%d\n", dealloc_calls);
    printf("survived_direct_msgsend=1\n");
    fflush(stdout);
    return 0;
}
