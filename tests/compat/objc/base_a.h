#pragma once
#include "objc_abi.h"

struct Pair { long a, b; };
struct Mix { double d; long x; };
struct Big { long a, b, c, d, e, f; };

@interface Root {
    Class isa;
}
+ (id)alloc;
- (id)init;
- (id)retain;
- (void)release;
- (id)autorelease;
- (void)dealloc;
- (Class)class;
@end

@interface BaseA : Root {
    int iv_base;
    void *vp_box;
}
+ (int)classValue;
- (int)compute:(int)x;
- (void)setBaseVal:(int)v;
- (int)baseVal;
- (int)categoryOverride;
- (double)dval;
- (float)fval;
- (long double)ldval;
- (double)add:(double)a and:(double)b;
- (long)sum5:(long)a b:(long)b c:(long)c d:(long)d e:(long)e;
- (long)sum7:(long)a b:(long)b c:(long)c d:(long)d e:(long)e f:(long)f g:(long)g;
- (void *)ptrVal;
- (SEL)currentSel;
- (id)selfObj;
- (struct Pair)pair;
- (struct Mix)mix;
- (struct Big)big;
@end

@interface BaseA (ExtraA)
- (int)extraMethod;
- (int)categoryOverride;
@end

// Cross-image C helpers exported by libA (event log and counters live in libA).
void rec_event(int e);
int event_count(void);
int event_at(int idx);
int count_event(int e);
void reset_event_stats_for_test(void);
int load_a_count(void);
int load_cat_a_count(void);
int ctor_a_saw_load_flag(void);
int load_a_saw_ctor_already(void);
int root_dealloc_count(void);
int root_alloc_calls(void);
void *expected_cookie_ptr(void);
