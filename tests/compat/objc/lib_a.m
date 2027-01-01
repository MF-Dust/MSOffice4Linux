#include "base_a.h"

int g_load_a = 0;
int g_load_cat_a = 0;
int g_ctor_a_ran = 0;
int g_ctor_a_saw_load = 0;
int g_load_a_saw_ctor = 0;
int g_root_alloc = 0;
int g_root_dealloc = 0;
int g_cookie = 12345;

int load_a_count(void) { return g_load_a; }
int load_cat_a_count(void) { return g_load_cat_a; }
int ctor_a_saw_load_flag(void) { return g_ctor_a_saw_load; }
int load_a_saw_ctor_already(void) { return g_load_a_saw_ctor; }
int root_dealloc_count(void) { return g_root_dealloc; }
int root_alloc_calls(void) { return g_root_alloc; }
void *expected_cookie_ptr(void) { return &g_cookie; }

@implementation Root
+ (id)alloc {
    ++g_root_alloc;
    return (id)guest_objc_alloc_instance((void *)self);
}
- (id)init { return self; }
- (id)retain { return (id)objc_retain(self); }
- (void)release { objc_release(self); }
- (id)autorelease { return (id)objc_autorelease(self); }
- (void)dealloc {
    ++g_root_dealloc;
    guest_objc_free_instance(self);
}
- (Class)class { return (Class)object_getClass(self); }
@end

@implementation BaseA
+ (int)classValue { return 42; }
- (int)compute:(int)x { return x + 10 + iv_base; }
- (void)setBaseVal:(int)v { iv_base = v; }
- (int)baseVal { return iv_base; }
- (int)categoryOverride { return 1; }
- (double)dval { return 3.25; }
- (float)fval { return 1.5f; }
- (long double)ldval { return 2.5L; }
- (double)add:(double)a and:(double)b { return a + b; }
- (long)sum5:(long)a b:(long)b c:(long)c d:(long)d e:(long)e {
    return a + b * 10 + c * 100 + d * 1000 + e * 10000;
}
- (long)sum7:(long)a b:(long)b c:(long)c d:(long)d e:(long)e f:(long)f g:(long)g {
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7;
}
- (void *)ptrVal { return &g_cookie; }
- (SEL)currentSel { return _cmd; }
- (id)selfObj { return self; }
- (struct Pair)pair { struct Pair p = {11, 22}; return p; }
- (struct Mix)mix { struct Mix m = {7.5, 99}; return m; }
- (struct Big)big {
    struct Big b = {1, 2, 3, 4, 5, 6};
    return b;
}
+ (void)load {
    ++g_load_a;
    g_load_a_saw_ctor = g_ctor_a_ran;
    rec_event(100);
}
@end

@implementation BaseA (ExtraA)
- (int)extraMethod { return 77; }
- (int)categoryOverride { return 2; }
@end

@interface BaseA (LoadCatA)
+ (void)load;
@end

@implementation BaseA (LoadCatA)
+ (void)load {
    ++g_load_cat_a;
    rec_event(101);
}
@end

__attribute__((constructor))
static void ctor_lib_a(void) {
    g_ctor_a_ran = 1;
    g_ctor_a_saw_load = (g_load_a == 1 && g_load_cat_a == 1) ? 1 : 0;
    rec_event(1000);
}
