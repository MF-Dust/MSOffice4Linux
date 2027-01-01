#include "sub_b.h"

@interface Root (InitValDecl)
- (int)initVal;
@end

@interface BaseA (MainCat)
- (int)catFromMain;
- (int)categoryOverride;
+ (void)load;
@end

@implementation BaseA (MainCat)
- (int)catFromMain { return 555; }
- (int)categoryOverride { return 33; }
+ (void)load { rec_event(301); }
@end

int g_ctor_main_saw_loads = 0;

__attribute__((constructor))
static void ctor_main_exec(void) {
    // Runs after main executable's +load (301) and after dylibs' initializers.
    g_ctor_main_saw_loads = (count_event(100) == 1 && count_event(101) == 1 &&
                             count_event(200) == 1 && count_event(201) == 1 &&
                             count_event(301) == 1) ? 1 : 0;
    rec_event(3000);
}

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #cond); } \
} while (0)

struct ObjCSuperCompat { void *receiver; void *super_class; };

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    // 1. +load order and count assertions (before any main-body ObjC messages).
    printf("STARTUP events n=%d vals=[", event_count());
    for (int i = 0; i < event_count(); ++i) printf("%d%s", event_at(i), i + 1 < event_count() ? "," : "");
    printf("] ctor_saw=%d load_saw=%d load_a=%d load_ca=%d load_b=%d load_cb=%d\n",
           ctor_a_saw_load_flag(), load_a_saw_ctor_already(), load_a_count(), load_cat_a_count(), load_b_count(), load_cat_b_count());
    static const int expected_events[8] = {100, 101, 1000, 200, 201, 2000, 301, 3000};
    CHECK(event_count() == 8);
    for (int i = 0; i < 8; ++i)
        CHECK(event_at(i) == expected_events[i]);
    for (int i = 0; i < 8; ++i)
        CHECK(count_event(expected_events[i]) == 1);
    CHECK(load_a_count() == 1 && load_cat_a_count() == 1);
    CHECK(load_b_count() == 1 && load_cat_b_count() == 1);
    CHECK(ctor_a_saw_load_flag() == 1 && load_a_saw_ctor_already() == 0);
    CHECK(ctor_b_saw_load_flag() == 1 && g_ctor_main_saw_loads == 1);

    // 2. Class lookup, unknown classes, metadata helpers.
    CHECK(objc_getClass("NoSuchClassD14XYZ") == 0);
    CHECK(objc_lookUpClass("NoSuchClassD14XYZ") == 0);
    CHECK(objc_getMetaClass("NoSuchClassD14XYZ") == 0);
    Class rootCls = objc_getClass("Root");
    Class baseCls = objc_getClass("BaseA");
    Class subCls = objc_getClass("SubB");
    CHECK(rootCls != 0 && baseCls != 0 && subCls != 0);
    CHECK(objc_lookUpClass("BaseA") == baseCls && objc_getRequiredClass("BaseA") == baseCls);
    CHECK(objc_getMetaClass("BaseA") == object_getClass(baseCls));
    CHECK(class_getSuperclass(subCls) == baseCls);
    CHECK(class_getSuperclass(baseCls) == rootCls);
    CHECK(class_getSuperclass(rootCls) == 0);
    CHECK(class_isMetaClass(object_getClass(subCls)));
    CHECK(!class_isMetaClass(subCls));
    CHECK(object_getClassName(subCls) && strcmp(object_getClassName(subCls), "SubB") == 0);
    CHECK(class_getInstanceSize(rootCls) >= 8);
    CHECK(class_getInstanceSize(subCls) > class_getInstanceSize(baseCls));
    printf("META instancesize root=%lu base=%lu sub=%lu\n",
           class_getInstanceSize(rootCls), class_getInstanceSize(baseCls), class_getInstanceSize(subCls));

    // 3. Cross-library class references & inheritance & super.
    id b = [[BaseA alloc] init];
    id s = [[SubB alloc] init];
    CHECK(b != 0 && s != 0);
    CHECK([b class] == baseCls && [s class] == subCls);
    [b setBaseVal:7];
    [s setBaseVal:7];
    [s setSubExtra:5];
    CHECK([b compute:3] == 20);
    CHECK([s compute:3] == 41); // SubB override: (3 + 10 + 7) * 2 + 1
    CHECK([s subOnly] == 99);
    CHECK([s baseVal] == 7); // inherited method on subclass receiver
    CHECK([s subExtraPlusBase] == 12); // non-fragile cross-dylib OBJC_IVAR_$_BaseA.iv_base
    CHECK([s compute:1] != [b compute:1]);

    // 4. Categories: new methods, cross-image categories, category override chain.
    CHECK([b extraMethod] == 77); // category in libA on libA class
    CHECK([s extraMethod] == 77); // inherited category method on libB subclass
    CHECK([b categoryOverride] == 33); // BaseA(1) -> libA ExtraA(2) -> main MainCat(33)
    CHECK([s categoryOverride] == 33);
    CHECK([b catFromB] == 88); // category in libB on libA class
    CHECK([b catFromMain] == 555); // category in main executable
    CHECK([s subCatMethod] == 888); // category in libB on libB subclass

    // Class methods via metaclass chain.
    CHECK([BaseA classValue] == 42);
    CHECK([SubB classValue] == 42);

    // Method / Ivar C APIs.
    void *sel_compute = sel_registerName("compute:");
    CHECK(sel_compute == sel_registerName("compute:") && sel_compute == sel_getUid("compute:"));
    CHECK(sel_compute != sel_registerName("init"));
    CHECK(sel_isEqual(sel_compute, sel_registerName("compute:")));
    CHECK(sel_getName(sel_compute) && strcmp(sel_getName(sel_compute), "compute:") == 0);
    void *m_compute = class_getInstanceMethod(subCls, sel_compute);
    CHECK(m_compute != 0 && method_getImplementation(m_compute) == class_getMethodImplementation(subCls, sel_compute));
    CHECK(method_getName(m_compute) == sel_compute);
    CHECK(method_getTypeEncoding(m_compute) && method_getTypeEncoding(m_compute)[0] == 'i');
    CHECK(class_getMethodImplementation(subCls, sel_registerName("totallyUnknownSel")) == 0);
    CHECK(class_respondsToSelector(b, sel_compute));
    CHECK(!class_respondsToSelector(b, sel_registerName("totallyUnknownSel")));
    void *m_classval = class_getClassMethod(subCls, sel_registerName("classValue"));
    CHECK(m_classval != 0);
    typedef int (*NoArgClassFn)(void *, void *);
    CHECK(((NoArgClassFn)method_getImplementation(m_classval))(subCls, sel_registerName("classValue")) == 42);
    unsigned int mcount = 0;
    void **mlist = class_copyMethodList(baseCls, &mcount);
    CHECK(mlist != 0 && mcount > 5);
    free(mlist);

    void *iv_base = class_getInstanceVariable(subCls, "iv_base"); // inherited lookup
    CHECK(iv_base != 0 && ivar_getOffset(iv_base) == 8);
    CHECK(ivar_getName(iv_base) && strcmp(ivar_getName(iv_base), "iv_base") == 0);
    void *iv_vp = class_getInstanceVariable(baseCls, "vp_box");
    CHECK(iv_vp != 0 && ivar_getOffset(iv_vp) > 8);
    object_setIvar(b, iv_vp, expected_cookie_ptr());
    CHECK(object_getIvar(b, iv_vp) == expected_cookie_ptr());

    // 5. Return types and argument ABI.
    CHECK([b dval] == 3.25);
    CHECK([b ldval] == 2.5L); // objc_msgSend_fpret non-nil
    {
        void *sel_ld = sel_registerName("ldval");
        typedef long double (*LdMsgFn)(void *, void *);
        CHECK(((LdMsgFn)(void *)objc_msgSend_fpret)(0, sel_ld) == 0.0L); // objc_msgSend_fpret nil (fldz)
    }
    CHECK([b fval] == 1.5f);
    CHECK([s dval] == 3.25 && [s fval] == 1.5f); // inherited floating returns on subclass
    CHECK([b add:1.25 and:2.5] == 3.75);
    CHECK([s add:10.5 and:-2.25] == 8.25);
    CHECK([b sum5:1 b:2 c:3 d:4 e:5] == 54321);
    CHECK([s sum5:2 b:4 c:6 d:8 e:10] == 108642);
    CHECK([b sum7:1 b:2 c:3 d:4 e:5 f:6 g:7] == 140); // 4 register + 3 stack args
    CHECK([s sum7:2 b:3 c:4 d:5 e:6 f:7 g:8] == 168);
    CHECK([b ptrVal] == expected_cookie_ptr());
    CHECK((void *)[b currentSel] == sel_registerName("currentSel")); // proves __objc_selrefs interned in place
    CHECK([b selfObj] == b);
    struct Pair p = [s pair];
    CHECK(p.a == 11 && p.b == 22);
    struct Mix mx = [s mix];
    CHECK(mx.d == 7.5 && mx.x == 99);
    struct Big bg = [b big];
    CHECK(bg.a == 1 && bg.b == 2 && bg.c == 3 && bg.d == 4 && bg.e == 5 && bg.f == 6);
    {
        void *sel_big = sel_registerName("big");
        typedef void (*StretMsgFn)(void *, void *, void *);
        struct Big d1;
        memset(&d1, 0, sizeof(d1));
        ((StretMsgFn)(void *)objc_msgSend_stret)(&d1, b, sel_big);
        CHECK(d1.a == 1 && d1.b == 2 && d1.c == 3 && d1.d == 4 && d1.e == 5 && d1.f == 6);
        struct Big d2;
        memset(&d2, 0, sizeof(d2));
        struct ObjCSuperCompat supS = {s, baseCls};
        ((StretMsgFn)(void *)objc_msgSendSuper_stret)(&d2, &supS, sel_big);
        CHECK(d2.a == 1 && d2.b == 2 && d2.c == 3 && d2.d == 4 && d2.e == 5 && d2.f == 6);
    }
    struct Big bg2 = [s big]; // SubB override calls [super big] via objc_msgSendSuper2_stret
    CHECK(bg2.a == 1001 && bg2.b == 2 && bg2.c == 3 && bg2.d == 4 && bg2.e == 5 && bg2.f == 6);

    // Direct calls through the bound libobjc message entry symbols (non-2 vs 2 super ABI).
    typedef int (*MsgIntFn)(void *, void *, int);
    CHECK(((MsgIntFn)(void *)objc_msgSend)(s, sel_compute, 3) == 41);
    struct ObjCSuperCompat sup1 = {s, baseCls}; // objc_msgSendSuper: class field IS search start
    CHECK(((MsgIntFn)(void *)objc_msgSendSuper)(&sup1, sel_compute, 3) == 20);
    struct ObjCSuperCompat sup2 = {s, subCls}; // objc_msgSendSuper2: starts at class->superclass
    CHECK(((MsgIntFn)(void *)objc_msgSendSuper2)(&sup2, sel_compute, 3) == 20);

    // 6. Messaging nil.
    id nilObj = 0;
    CHECK([nilObj compute:99] == 0);
    CHECK([nilObj dval] == 0.0);
    CHECK([nilObj fval] == 0.0f);
    CHECK([nilObj selfObj] == 0);
    CHECK([nilObj ptrVal] == 0);
    struct Pair np = [nilObj pair];
    CHECK(np.a == 0 && np.b == 0);
    CHECK(class_isMetaClass(nilObj) == false && object_getClass(nilObj) == 0);

    // Release Section A objects so global alloc/dealloc totals stay exact.
    int rd_before_ab = root_dealloc_count();
    int sd_before_ab = sub_dealloc_count();
    [b release];
    [s release];
    CHECK(root_dealloc_count() == rd_before_ab + 2);
    CHECK(sub_dealloc_count() == sd_before_ab + 1);

    // 7. +initialize once, superclass-before-subclass order, non-overriding subclass.
    CHECK(init_root_count() == 0 && init_sub_count() == 0);
    CHECK(event_count() == 8); // still only the 8 startup +load/ctor events
    Class isc = objc_getClass("InitSub");
    id is1 = [isc alloc];
    CHECK(is1 != 0);
    CHECK(init_root_count() == 1 && init_sub_count() == 1);
    CHECK(event_count() == 10 && event_at(8) == 400 && event_at(9) == 401);
    CHECK([(id)is1 initVal] == 77);
    CHECK([(id)is1 initVal] == 77);
    Class igc = objc_getClass("InitGrandChild");
    id gc = [igc alloc];
    CHECK(gc != 0 && [(id)gc initVal] == 77);
    CHECK(init_root_count() == 1 && init_sub_count() == 1 && event_count() == 10);
    [is1 release];
    [gc release];

    // 8. Lifecycle: MRC retain/release/autorelease + nested pools exact counts.
    unsigned long long a0 = guest_objc_alloc_total();
    unsigned long long f0 = guest_objc_free_total();
    int rd0 = root_dealloc_count();
    int sd0 = sub_dealloc_count();

    id t1 = [SubB alloc];
    CHECK([t1 retain] == t1); // refs 2
    [t1 release]; // refs 1
    CHECK(sub_dealloc_count() - sd0 == 0);
    [t1 setBaseVal:17];
    CHECK([t1 compute:1] == 57); // (1 + 10 + 17) * 2 + 1 = 57
    CHECK([t1 baseVal] == 17);
    [t1 release]; // refs 0 -> dealloc
    CHECK(sub_dealloc_count() - sd0 == 1 && root_dealloc_count() - rd0 == 1);

    // Nested autorelease pools: outer holds 2 objects, inner holds 2 objects.
    void *outer = objc_autoreleasePoolPush(0);
    id o1 = [SubB alloc];
    id o2 = [SubB alloc];
    [o1 setBaseVal:23];
    [o1 autorelease];
    objc_autorelease(o2);
    void *inner = objc_autoreleasePoolPush(0);
    id i1 = [SubB alloc];
    id i2 = [SubB alloc];
    [i1 autorelease];
    [i2 autorelease];
    CHECK(sub_dealloc_count() - sd0 == 1); // nothing from pools released yet
    objc_autoreleasePoolPop(inner);
    CHECK(sub_dealloc_count() - sd0 == 3 && root_dealloc_count() - rd0 == 3); // inner 2 freed
    CHECK([o1 baseVal] == 23 && [o1 compute:0] == 67); // outer object still alive and intact
    objc_autoreleasePoolPop(outer);
    CHECK(sub_dealloc_count() - sd0 == 5 && root_dealloc_count() - rd0 == 5); // outer 2 freed

    // Retain survives pool drain; explicit release afterwards deallocs once.
    void *pool2 = objc_autoreleasePoolPush(0);
    id kept = [SubB alloc];
    [kept retain]; // refs 2
    objc_autoreleaseReturnValue(kept); // in pool2
    objc_autoreleasePoolPop(pool2); // release -> refs 1, still alive
    CHECK(sub_dealloc_count() - sd0 == 5);
    [kept release]; // refs 0 -> dealloc
    CHECK(sub_dealloc_count() - sd0 == 6 && root_dealloc_count() - rd0 == 6);

    // Total Section C: 6 allocated, 6 deallocated, 6 runtime-freed, no double free.
    CHECK(guest_objc_alloc_total() - a0 == 6);
    CHECK(guest_objc_free_total() - f0 == 6);
    CHECK(guest_objc_alloc_total() == guest_objc_free_total());
    CHECK(root_alloc_calls() == root_dealloc_count());
    CHECK(init_root_count() == 1 && init_sub_count() == 1 && load_a_count() == 1);

    if (failures == 0) {
        printf("D14_GUEST_PASS\n");
        printf("GUEST_METRICS assertions=%d events=%d alloc_total=%llu free_total=%llu root_dealloc=%d sub_dealloc=%d\n",
               checks, event_count(), guest_objc_alloc_total(), guest_objc_free_total(),
               root_dealloc_count(), sub_dealloc_count());
        return 0;
    }
    printf("D14_GUEST_FAIL failures=%d checks=%d\n", failures, checks);
    return 1;
}
