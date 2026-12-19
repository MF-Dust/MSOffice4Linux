#import <Foundation/Foundation.h>
#include <objc/runtime.h>
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    @autoreleasepool {
        Class atom = objc_getClass("__NSAtom");
        CHECK(atom != Nil, "__NSAtom class is registered");
        id sentinel = (id)1;
        CHECK(object_getClass(sentinel) == atom, "tagged pointer slot 0 resolves to __NSAtom");
        CHECK([sentinel class] == atom, "[sentinel class] is __NSAtom");
        CHECK([sentinel isKindOfClass:atom], "sentinel isKindOfClass:__NSAtom");
        CHECK([sentinel isKindOfClass:[NSObject class]], "sentinel isKindOfClass:NSObject");
        CHECK(![sentinel isKindOfClass:[NSString class]], "sentinel isKindOfClass:NSString is false");
        CHECK([sentinel retain] == sentinel, "tagged pointer retain returns self");
        [sentinel release];
        CHECK([sentinel autorelease] == sentinel, "tagged pointer autorelease returns self");
    }
    printf("TAGGED_POINTER_ATOM_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
