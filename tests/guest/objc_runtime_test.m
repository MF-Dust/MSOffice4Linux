#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

@interface M0Base : NSObject {
    int _ival;
}
@property (nonatomic, assign) int ival;
- (int)add:(int)x;
@end

@implementation M0Base
@synthesize ival = _ival;
- (int)add:(int)x { return _ival + x; }
@end

static int dynamic_mul(id self, SEL _cmd, int x)
{
    (void)self;
    (void)_cmd;
    return x * 2;
}

int main(void)
{
    @autoreleasepool {
        Class cls = objc_getClass("M0Base");
        CHECK(cls != Nil && strcmp(class_getName(cls), "M0Base") == 0, "objc_getClass/class_getName");

        M0Base *o = [M0Base new];
        o.ival = 5;
        CHECK(o.ival == 5, "property access");
        CHECK([o add:3] == 8, "objc_msgSend method call");

        Class dyn = objc_allocateClassPair([NSObject class], "M0DynamicClass", 0);
        class_addMethod(dyn, @selector(mulByTwo:), (IMP)dynamic_mul, "i@:i");
        objc_registerClassPair(dyn);
        id inst = [[dyn alloc] init];
        int r = ((int (*)(id, SEL, int))objc_msgSend)(inst, @selector(mulByTwo:), 21);
        CHECK(r == 42, "objc_allocateClassPair/class_addMethod/objc_msgSend");

        static char key;
        objc_setAssociatedObject(o, &key, @"assoc", OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        CHECK([objc_getAssociatedObject(o, &key) isEqualToString:@"assoc"], "objc_setAssociatedObject");

        Method m = class_getInstanceMethod(cls, @selector(add:));
        CHECK(m != NULL, "class_getInstanceMethod");
        CHECK(class_respondsToSelector(cls, @selector(add:)), "class_respondsToSelector");

        [o setValue:@(9) forKey:@"ival"];
        CHECK([[o valueForKey:@"ival"] intValue] == 9, "KVC setValue/valueForKey");

        NSMethodSignature *sig = [o methodSignatureForSelector:@selector(add:)];
        NSInvocation *inv = sig ? [NSInvocation invocationWithMethodSignature:sig] : nil;
        int ret = 0;
        if (inv) {
            [inv setTarget:o];
            [inv setSelector:@selector(add:)];
            int arg = 4;
            [inv setArgument:&arg atIndex:2];
            [inv invoke];
            [inv getReturnValue:&ret];
        }
        CHECK(ret == 13, "NSInvocation/NSMethodSignature");

        id e = [NSException exceptionWithName:@"M0TestException" reason:@"test" userInfo:nil];
        BOOL caught = NO;
        @try {
            @throw e;
        } @catch (NSException *ex) {
            caught = [[ex name] isEqualToString:@"M0TestException"];
        }
        CHECK(caught, "Objective-C exceptions");
    }

    printf("OBJC_RUNTIME_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
