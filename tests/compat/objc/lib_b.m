#include "sub_b.h"

int g_load_b = 0;
int g_load_cat_b = 0;
int g_init_root = 0;
int g_init_sub = 0;
int g_sub_dealloc = 0;
int g_ctor_b_saw_load = 0;

int load_b_count(void) { return g_load_b; }
int load_cat_b_count(void) { return g_load_cat_b; }
int init_root_count(void) { return g_init_root; }
int init_sub_count(void) { return g_init_sub; }
int sub_dealloc_count(void) { return g_sub_dealloc; }
int ctor_b_saw_load_flag(void) { return g_ctor_b_saw_load; }

@implementation BaseA (CatFromB)
- (int)catFromB { return 88; }
@end

@implementation SubB
- (int)compute:(int)x { return [super compute:x] * 2 + 1; }
- (void)setSubExtra:(int)v { sub_extra = v; }
- (int)subExtraPlusBase { return sub_extra + iv_base; }
- (int)subOnly { return 99; }
- (struct Big)big {
    struct Big b = [super big];
    b.a += 1000;
    return b;
}
- (void)dealloc {
    ++g_sub_dealloc;
    [super dealloc];
}
+ (void)load {
    ++g_load_b;
    rec_event(200);
}
@end

@implementation SubB (SubExtraB)
- (int)subCatMethod { return 888; }
@end

@interface SubB (LoadCatB)
+ (void)load;
@end

@implementation SubB (LoadCatB)
+ (void)load {
    ++g_load_cat_b;
    rec_event(201);
}
@end

@interface InitRoot : Root
- (int)initVal;
@end

@implementation InitRoot
- (int)initVal { return 77; }
+ (void)initialize {
    ++g_init_root;
    rec_event(400);
}
@end

@interface InitSub : InitRoot
@end

@implementation InitSub
+ (void)initialize {
    ++g_init_sub;
    rec_event(401);
}
@end

@interface InitGrandChild : InitSub
@end

@implementation InitGrandChild
@end

__attribute__((constructor))
static void ctor_lib_b(void) {
    g_ctor_b_saw_load = (g_load_b == 1 && g_load_cat_b == 1) ? 1 : 0;
    rec_event(2000);
}
