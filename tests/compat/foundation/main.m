#import "fixture_bridge.h"

static int g_passed = 0;
static int g_failed = 0;

#define T_CHECK(cond) do { \
    if (!(cond)) { ok = 0; printf("CHECK_FAIL line %d: %s\n", __LINE__, #cond); } \
} while (0)

static int str_eq(const char *a, const char *b) {
    return a && b && strcmp(a, b) == 0;
}

static NSRange mk_range(NSUInteger loc, NSUInteger len) {
    NSRange r = { loc, len };
    return r;
}

static void finish_case(const char *name, int ok) {
    if (ok) {
        ++g_passed;
        printf("PASS foundation_%s\n", name);
    } else {
        ++g_failed;
        printf("FAIL foundation_%s\n", name);
    }
}

static void test_string_unicode(void) {
    int ok = 1;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSString *lit = @"方案 C：中文与 Office 2016";
    T_CHECK([lit length] == 20);
    T_CHECK([lit characterAtIndex:0] == 0x65B9); // 方
    T_CHECK([lit characterAtIndex:1] == 0x6848); // 案
    T_CHECK([lit characterAtIndex:5] == 0x4E2D); // 中
    T_CHECK(str_eq([lit UTF8String], "方案 C：中文与 Office 2016"));
    T_CHECK(str_eq([lit cStringUsingEncoding:NSUTF8StringEncoding], "方案 C：中文与 Office 2016"));
    T_CHECK([lit cStringUsingEncoding:NSASCIIStringEncoding] == 0);

    NSString *emoji = @"😀";
    T_CHECK([emoji length] == 2);
    T_CHECK([emoji characterAtIndex:0] == 0xD83D);
    T_CHECK([emoji characterAtIndex:1] == 0xDE00);
    T_CHECK(str_eq([emoji UTF8String], "😀"));

    NSString *decomp = @"e\u0301";
    T_CHECK([decomp length] == 2);
    T_CHECK([decomp characterAtIndex:0] == 0x65);
    T_CHECK([decomp characterAtIndex:1] == 0x0301);
    NSString *precomp = @"é";
    T_CHECK([precomp length] == 1);
    T_CHECK([precomp characterAtIndex:0] == 0x00E9);

    NSString *empty = @"";
    T_CHECK([empty length] == 0);
    T_CHECK([empty UTF8String] != 0 && [empty UTF8String][0] == 0);

    T_CHECK([@"apple" compare:@"banana"] == NSOrderedAscending);
    T_CHECK([@"apple" compare:@"apple"] == NSOrderedSame);
    T_CHECK([@"banana" compare:@"apple"] == NSOrderedDescending);
    T_CHECK([lit isEqualToString:[NSString stringWithString:lit]] == YES);
    T_CHECK([lit isEqualToString:@"other"] == NO);
    T_CHECK([lit isEqual:[NSString stringWithUTF8String:"方案 C：中文与 Office 2016"]] == YES);

    NSString *s = @"中文abcdef😀xyz";
    T_CHECK([s length] == 13);
    T_CHECK([[s substringFromIndex:2] isEqualToString:@"abcdef😀xyz"]);
    T_CHECK([[s substringToIndex:2] isEqualToString:@"中文"]);
    T_CHECK([[s substringWithRange:mk_range(2, 5)] isEqualToString:@"abcde"]);
    T_CHECK([[s substringWithRange:mk_range(8, 2)] isEqualToString:@"😀"]);
    T_CHECK([[s stringByAppendingString:@"!"] isEqualToString:@"中文abcdef😀xyz!"]);

    NSString *fromC = [NSString stringWithCString:"hello utf8 世界" encoding:NSUTF8StringEncoding];
    T_CHECK(fromC != nil && [fromC length] > 5);
    NSString *fromAsciiC = [NSString stringWithCString:"ASCII-ok" encoding:NSASCIIStringEncoding];
    T_CHECK(str_eq([fromAsciiC UTF8String], "ASCII-ok"));
    T_CHECK(str_eq([@"PlainASCII-123" cStringUsingEncoding:NSASCIIStringEncoding], "PlainASCII-123"));

    NSString *k1 = [NSString stringWithUTF8String:"hash-key"];
    T_CHECK([k1 hash] == [@"hash-key" hash]);
    T_CHECK([precomp hash] != [empty hash]);

    [pool drain];
    finish_case("string_unicode", ok);
}

static void test_cross_library(void) {
    int ok = 1;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    NSString *greeting = (NSString *)fa_make_literal_greeting();
    T_CHECK(fb_read_len_from_libB(greeting) == 20);
    T_CHECK(str_eq([greeting UTF8String], "方案 C：中文与 Office 2016"));
    T_CHECK(fb_read_len_from_libB(fa_make_literal_emoji()) == 2);

    NSString *ownedA = (NSString *)fa_new_owned_phrase(); // +1
    T_CHECK([ownedA length] == fb_read_len_from_libB(ownedA));
    NSString *joined = (NSString *)fb_append_from_libB(ownedA); // autoreleased in pool
    T_CHECK([joined isEqualToString:@"libA-owned-短语😀|B-side"]);
    T_CHECK(fb_compare_utf8_from_libB(ownedA, "zzz") == NSOrderedAscending);

    NSMutableArray *arr = [[NSMutableArray alloc] init];
    [arr addObject:ownedA]; // container retains
    [ownedA release];       // drop external ownership; arr must keep object alive
    NSString *back = (NSString *)fb_array_item_from_libB(arr, 0); // cross-lib borrow
    T_CHECK([back isEqualToString:@"libA-owned-短语😀"]);
    T_CHECK(str_eq([back UTF8String], "libA-owned-短语😀"));

    NSString *autoA = (NSString *)fa_make_autoreleased_phrase(); // autoreleased in pool
    T_CHECK(fb_read_len_from_libB(autoA) == [autoA length]);

    // Cross-library direct ObjC class reference TrackingString in libB.
    TrackingString *tb = (TrackingString *)fb_create_tracking_from_libB("cross-lib-subclass");
    T_CHECK(tb != nil);
    T_CHECK(strcmp(class_getName(object_getClass(tb)), "TrackingString") == 0);
    T_CHECK(strcmp(class_getName(class_getSuperclass(object_getClass(tb))), "NSString") == 0);
    T_CHECK([tb isEqualToString:@"cross-lib-subclass"]);
    [tb release];

    [arr release];
    [pool drain];
    finish_case("cross_library_objects", ok);
}

static void test_collections_ownership(void) {
    int ok = 1;
    unsigned long long a0 = guest_objc_alloc_total();
    unsigned long long f0 = guest_objc_free_total();
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    NSMutableArray *arr = [[NSMutableArray alloc] init];
    unsigned long td0 = fa_tracking_deallocs();
    TrackingString *t0 = (TrackingString *)fa_new_tracking_utf8("t0"); // +1
    [arr addObject:t0];   // refs 2
    [t0 release];         // refs 1 (held by array)
    T_CHECK(fa_tracking_deallocs() == td0);
    [arr addObject:[NSString stringWithUTF8String:"auto-held"]];
    T_CHECK([arr count] == 2);
    T_CHECK([[arr objectAtIndex:0] isEqualToString:@"t0"]);
    T_CHECK([[arr objectAtIndex:1] isEqualToString:@"auto-held"]);
    T_CHECK(fb_array_item_from_libB(arr, 1) == [arr objectAtIndex:1]);
    T_CHECK([arr containsObject:@"auto-held"] == YES);
    T_CHECK([arr containsObject:@"not-there"] == NO);
    [arr addObject:@"temp-last"];
    T_CHECK([arr count] == 3);
    [arr removeLastObject];
    T_CHECK([arr count] == 2);
    [arr release];
    T_CHECK(fa_tracking_deallocs() == td0 + 1); // t0 deallocated by array teardown

    id items[3] = { @"ia", @"ib", @"ic" };
    NSArray *imm = [NSArray arrayWithObjects:items count:3];
    T_CHECK([imm count] == 3 && [imm containsObject:@"ib"]);
    NSArray *immCopy = (NSArray *)[imm copy]; // +1
    T_CHECK([immCopy count] == 3 && [[immCopy objectAtIndex:2] isEqualToString:@"ic"]);
    [immCopy release];

    // Dictionary: key copy + value retain, observable destruction order.
    NSMutableDictionary *d = [[NSMutableDictionary alloc] init];
    TrackingString *k = (TrackingString *)fa_new_tracking_utf8("dynamic-key");     // +1
    TrackingString *v = (TrackingString *)fa_new_tracking_utf8("value-payload");   // +1
    unsigned long td_before = fa_tracking_deallocs();
    [d setObject:v forKey:k]; // key copied (+1 wrapper), value retained (refs 2)
    [k release];             // original key wrapper destroyed; copy lives in dict
    T_CHECK(fa_tracking_deallocs() == td_before + 1);
    [v release];             // drop external value ref; dict still holds value
    T_CHECK(fa_tracking_deallocs() == td_before + 1);
    T_CHECK([d count] == 1);

    NSString *lookupKey = [NSString stringWithUTF8String:"dynamic-key"];
    id got = [d objectForKey:lookupKey];
    T_CHECK(got == v);
    T_CHECK(fb_dict_value_utf8_from_libB(d, "dynamic-key") == v);
    T_CHECK([(NSString *)got isEqualToString:@"value-payload"]);

    // Replacing value releases old value, new value held.
    [d setObject:@"v2" forKey:[NSString stringWithUTF8String:"dynamic-key"]];
    T_CHECK(fa_tracking_deallocs() == td_before + 2); // original k and old value v destroyed
    T_CHECK([[d objectForKey:@"dynamic-key"] isEqualToString:@"v2"]);
    [d release];
    T_CHECK(fa_tracking_deallocs() == td_before + 2);

    // Nested containers (dictionary -> array and dictionary -> dictionary).
    NSMutableDictionary *outer = [NSMutableDictionary dictionary];
    id dkeys[1] = { @"dk" };
    id dvals[1] = { @"dv" };
    NSDictionary *innerD = [NSDictionary dictionaryWithObjects:dvals forKeys:dkeys count:1];
    NSArray *innerArr = [NSArray arrayWithObjects:items count:3];
    [outer setObject:innerArr forKey:@"arr"];
    [outer setObject:innerD forKey:@"dict"];
    T_CHECK([outer count] == 2);
    NSArray *gotArr = (NSArray *)[outer objectForKey:@"arr"];
    NSDictionary *gotD = (NSDictionary *)[outer objectForKey:@"dict"];
    T_CHECK([gotArr count] == 3 && [[gotArr objectAtIndex:2] isEqualToString:@"ic"]);
    T_CHECK([[gotD objectForKey:@"dk"] isEqualToString:@"dv"]);

    NSDictionary *libD = (NSDictionary *)fa_make_owned_dict(); // +1
    T_CHECK([[libD objectForKey:@"k-alpha"] isEqualToString:@"v-alpha"]);
    NSArray *la = (NSArray *)[libD objectForKey:@"k-nested-array"];
    T_CHECK([la count] == 3 && [[la objectAtIndex:2] isEqualToString:@"尾"]);
    [libD release];

    [pool drain];
    T_CHECK(guest_objc_alloc_total() - a0 == guest_objc_free_total() - f0);
    finish_case("collections_ownership", ok);
}

static void test_number_data_url(void) {
    int ok = 1;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    NSNumber *ni = [NSNumber numberWithInt:-42];
    T_CHECK([ni intValue] == -42 && [ni integerValue] == -42);
    NSNumber *nlg = [NSNumber numberWithInteger:1234567890123L];
    T_CHECK([nlg integerValue] == 1234567890123L);
    NSNumber *nt = [NSNumber numberWithBool:YES];
    NSNumber *nf = [NSNumber numberWithBool:NO];
    T_CHECK([nt boolValue] == 1 && [nf boolValue] == 0);
    T_CHECK([nt intValue] == 1 && [nf intValue] == 0);
    NSNumber *nd = [NSNumber numberWithDouble:3.141592653589793];
    double dv = [nd doubleValue];
    T_CHECK(dv > 3.14159265 && dv < 3.14159266);
    T_CHECK([nd floatValue] > 3.1415f && [nd floatValue] < 3.1416f);
    T_CHECK([ni isEqualToNumber:[NSNumber numberWithInt:-42]] == YES);
    T_CHECK([ni isEqualToNumber:nlg] == NO);

    const unsigned char raw[6] = {0x00, 0xFF, 0x00, 0x41, 0x7F, 0x00};
    NSData *data = [NSData dataWithBytes:raw length:6];
    T_CHECK(data != nil && [data length] == 6);
    const unsigned char *bp = (const unsigned char *)[data bytes];
    int bytes_ok = (bp != 0);
    if (bp)
        for (int i = 0; i < 6; ++i)
            if (bp[i] != raw[i]) bytes_ok = 0;
    T_CHECK(bytes_ok);
    NSData *data2 = [NSData dataWithBytes:raw length:6];
    NSData *emptyD = [NSData dataWithBytes:0 length:0];
    T_CHECK([data isEqualToData:data2] == YES);
    T_CHECK([emptyD length] == 0 && [data isEqualToData:emptyD] == NO);

    NSString *path = @"/tmp/中文 目录/文件 名😀.txt";
    NSURL *url = [NSURL fileURLWithPath:path];
    T_CHECK(url != nil);
    NSString *backPath = [url path];
    T_CHECK([backPath isEqualToString:path] && [backPath length] == [path length]);
    NSString *abs = [url absoluteString];
    T_CHECK(abs != nil && [abs length] > [path length]);
    const char *absC = [abs UTF8String];
    T_CHECK(absC != 0);
    if (absC) {
        T_CHECK(absC[0] == 'f' && absC[1] == 'i' && absC[2] == 'l' && absC[3] == 'e' && absC[4] == ':');
    }

    [pool drain];
    finish_case("number_data_url", ok);
}

static void test_cf_bridge_identity(void) {
    int ok = 1;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    CFStringRef cf = CFStringCreateWithCString(0, "桥接-bridge-42", K_CF_UTF8_ENCODING);
    T_CHECK(cf != 0 && CFGetTypeID(cf) == CFStringGetTypeID());
    unsigned long cf_len = (unsigned long)CFStringGetLength(cf);

    void *ns = guest_foundation_wrap_cf_object(cf); // +1 ObjC wrapper, retains cf
    T_CHECK(ns != 0);
    T_CHECK([(NSString *)ns length] == cf_len);
    T_CHECK([(NSString *)ns isEqualToString:@"桥接-bridge-42"]);
    T_CHECK(CFGetTypeID(ns) == 0); // NS wrapper itself is NOT a CF object (explicit bridge required)

    void *cf_back = guest_foundation_get_cf_object(ns); // +1 CF ref
    T_CHECK(cf_back == cf); // underlying CF object identity preserved CF -> NS -> CF
    T_CHECK(CFGetTypeID(cf_back) == CFStringGetTypeID());
    CFRelease(cf_back);

    void *ns2 = guest_foundation_wrap_cf_object(cf); // second wrapper of same CF object
    T_CHECK(ns2 != 0 && [(NSString *)ns2 isEqualToString:(NSString *)ns]);
    [(id)ns2 release];

    // Borrowed -cfObject accessor returns underlying CF pointer without +1 retain.
    T_CHECK([(NSString *)ns cfObject] == cf);

    // Constant string bridged to CF explicitly also yields a real CFStringRef.
    void *lit = (void *)@"常量桥接😀";
    void *lit_cf = guest_foundation_get_cf_object(lit);
    T_CHECK(lit_cf != 0 && CFGetTypeID(lit_cf) == CFStringGetTypeID());
    T_CHECK((long)CFStringGetLength((CFStringRef)lit_cf) == (long)[(NSString *)lit length]);
    CFRelease((CFTypeRef)lit_cf);

    [(id)ns release];
    CFRelease(cf);
    // After all references released, CF registry entry must be gone (no leaked CF object).
    T_CHECK(CFGetTypeID(cf) == 0);
    T_CHECK(guest_foundation_wrap_cf_object(0) == 0);
    T_CHECK(guest_foundation_get_cf_object(0) == 0);

    [pool drain];
    finish_case("cf_bridge_identity", ok);
}

static void test_lifecycle_pools(void) {
    int ok = 1;
    unsigned long long a0 = guest_objc_alloc_total();
    unsigned long long f0 = guest_objc_free_total();
    unsigned long td0 = fa_tracking_deallocs();

    NSAutoreleasePool *pOuter = [[NSAutoreleasePool alloc] init];
    TrackingString *ot = (TrackingString *)fa_new_tracking_utf8("outer-track");
    [ot autorelease]; // outer pool owns +0 transfer

    NSString *outerAuto = [NSString stringWithUTF8String:"outer-autoreleased"];

    NSAutoreleasePool *pInner = [[NSAutoreleasePool alloc] init];
    TrackingString *t1 = (TrackingString *)fa_new_tracking_utf8("inner-1");
    TrackingString *t2 = (TrackingString *)fa_new_tracking_utf8("inner-2");
    [t1 autorelease];
    [t2 autorelease];
    TrackingString *keep = (TrackingString *)fa_new_tracking_utf8("keep-across-inner");
    [keep retain];          // refs 2: one external +1, one autorelease -1 pending
    [keep autorelease];

    T_CHECK(fa_tracking_deallocs() - td0 == 0);
    [pInner drain]; // pops inner pool only; also releases NSAutoreleasePool instance itself
    T_CHECK(fa_tracking_deallocs() - td0 == 2); // t1, t2 destroyed; keep and ot survive
    T_CHECK(str_eq([keep UTF8String], "keep-across-inner"));
    T_CHECK(str_eq([ot UTF8String], "outer-track"));
    T_CHECK(str_eq([outerAuto UTF8String], "outer-autoreleased"));

    // Second nested pool released via -release instead of -drain.
    NSAutoreleasePool *pMid = [[NSAutoreleasePool alloc] init];
    TrackingString *tm = (TrackingString *)fa_new_tracking_utf8("mid-track");
    [tm autorelease];
    [pMid release];
    T_CHECK(fa_tracking_deallocs() - td0 == 3); // tm destroyed
    T_CHECK(str_eq([ot UTF8String], "outer-track"));

    [keep release]; // release external extra ref -> keep deallocs now
    T_CHECK(fa_tracking_deallocs() - td0 == 4);

    [pOuter drain]; // outer pool releases ot
    T_CHECK(fa_tracking_deallocs() - td0 == 5); // t1, t2, tm, keep, ot = 5 total
    T_CHECK(guest_objc_alloc_total() - a0 == guest_objc_free_total() - f0);

    finish_case("lifecycle_pools", ok);
}

static void test_invalid_args_safe(void) {
    int ok = 1;
    unsigned long long a0 = guest_objc_alloc_total();
    unsigned long long f0 = guest_objc_free_total();
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    // NULL C-string init: returns nil and releases the freshly allocated wrapper itself.
    id bad1 = [[NSString alloc] initWithUTF8String:0];
    T_CHECK(bad1 == nil);
    T_CHECK([NSString stringWithUTF8String:0] == nil);
    T_CHECK([NSString stringWithCString:0 encoding:NSUTF8StringEncoding] == nil);
    id bad2 = [[NSString alloc] initWithString:nil];
    T_CHECK(bad2 == nil);

    T_CHECK([NSData dataWithBytes:0 length:32] == nil); // NULL bytes with nonzero length rejected

    NSDictionary *d = [NSDictionary dictionary];
    T_CHECK([d objectForKey:nil] == nil);
    T_CHECK([@"abc" isEqualToString:nil] == NO);
    T_CHECK([@"中文" cStringUsingEncoding:NSASCIIStringEncoding] == 0);
    T_CHECK([@"abc" cStringUsingEncoding:999999] == 0);
    T_CHECK([@"abc" stringByAppendingString:(NSString *)0] == nil);

    // Nil receiver messaging safety.
    NSString *nilStr = nil;
    T_CHECK([nilStr length] == 0 && [nilStr UTF8String] == 0 && [nilStr characterAtIndex:5] == 0);
    NSArray *nilArr = nil;
    T_CHECK([nilArr count] == 0 && [nilArr objectAtIndex:0] == nil);

    [pool drain];
    T_CHECK(guest_objc_alloc_total() - a0 == guest_objc_free_total() - f0);
    finish_case("invalid_args_safe", ok);
}

static int run_negative_mode(const char *mode) {
    if (strcmp(mode, "neg_array_oob") == 0) {
        NSArray *a = [NSArray array];
        (void)[a objectAtIndex:0];
        printf("AFTER_OOB\n");
        return 0;
    }
    if (strcmp(mode, "neg_char_oob") == 0) {
        NSString *s = @"abc😀";
        (void)[s characterAtIndex:[s length]];
        printf("AFTER_OOB\n");
        return 0;
    }
    if (strcmp(mode, "neg_subrange_oob") == 0) {
        NSString *s = @"abc";
        (void)[s substringWithRange:mk_range(2, 2)];
        printf("AFTER_OOB\n");
        return 0;
    }
    if (strcmp(mode, "neg_subrange_wrap") == 0) {
        NSString *s = @"abc";
        (void)[s substringWithRange:mk_range(1, ~0UL)];
        printf("AFTER_OOB\n");
        return 0;
    }
    if (strcmp(mode, "neg_fromindex_oob") == 0) {
        NSString *s = @"abc";
        (void)[s substringFromIndex:[s length] + 1];
        printf("AFTER_OOB\n");
        return 0;
    }
    if (strcmp(mode, "neg_toindex_oob") == 0) {
        NSString *s = @"abc";
        (void)[s substringToIndex:[s length] + 1];
        printf("AFTER_OOB\n");
        return 0;
    }
    if (strcmp(mode, "neg_bad_selector") == 0) {
        NSString *s = @"abc";
        [(NSMutableArray *)s addObject:s];
        printf("AFTER_OOB\n");
        return 0;
    }
    return -1;
}

int main(int argc, char **argv) {
    if (argc >= 2) {
        int r = run_negative_mode(argv[1]);
        if (r >= 0)
            return r;
    }
    test_string_unicode();
    test_cross_library();
    test_collections_ownership();
    test_number_data_url();
    test_cf_bridge_identity();
    test_lifecycle_pools();
    test_invalid_args_safe();
    printf("FOUNDATION_GUEST_SUMMARY passed=%d failed=%d alloc=%llu free=%llu\n",
           g_passed, g_failed, guest_objc_alloc_total(), guest_objc_free_total());
    return (g_failed == 0 && g_passed == 7) ? 0 : 1;
}
