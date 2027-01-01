#pragma once
#include "base_a.h"

@interface SubB : BaseA {
    int sub_extra;
}
- (void)setSubExtra:(int)v;
- (int)subExtraPlusBase;
- (int)subOnly;
- (struct Big)big;
@end

@interface SubB (SubExtraB)
- (int)subCatMethod;
@end

@interface BaseA (CatFromB)
- (int)catFromB;
@end

// Counters exported by libB for tests.
int load_b_count(void);
int load_cat_b_count(void);
int init_root_count(void);
int init_sub_count(void);
int sub_dealloc_count(void);
int ctor_b_saw_load_flag(void);
