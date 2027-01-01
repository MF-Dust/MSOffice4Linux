// Mach-O guest exercising cf_extra bindings through CoreFoundation exports.
#include <CoreFoundation/CoreFoundation.h>
#include "cf_extra.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_TRUE(cond) do { if (!(cond)) { \
    fprintf(stderr, "ASSERT_FAIL line=%d\n", __LINE__); return __LINE__ > 0 ? __LINE__ : 1; } } while (0)

static CFIndex c_len(const char *s)
{
    CFIndex n = 0;
    while (s[n]) ++n;
    return n;
}

static CFStringRef s_utf8(const char *text)
{
    return CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
}

static Boolean s_equals(CFStringRef s, const char *expected)
{
    if (!s)
        return false;
    CFStringRef e = s_utf8(expected);
    Boolean ok = e && CFEqual(s, e);
    if (e) CFRelease(e);
    return ok;
}

static CFDataRef d_cstr(const char *text)
{
    CFIndex len = 0;
    while (text[len]) ++len;
    return CFDataCreate(NULL, (const UInt8 *)text, len);
}

static CFPropertyListRef parse_xml_cstr(const char *xml, CFOptionFlags opts, CFStringRef *err)
{
    CFDataRef d = d_cstr(xml);
    CFPropertyListRef p = d ? CFPropertyListCreateFromXMLData(NULL, d, opts, err) : NULL;
    if (d) CFRelease(d);
    return p;
}

static CFTypeRef dict_get(CFDictionaryRef d, const char *key)
{
    CFStringRef k = s_utf8(key);
    CFTypeRef v = k ? CFDictionaryGetValue(d, k) : NULL;
    if (k) CFRelease(k);
    return v;
}

static int expect_bad_plist(const char *xml)
{
    CFStringRef errstr = (CFStringRef)0x1111;
    CFPropertyListRef p = parse_xml_cstr(xml, kCFPropertyListImmutable, &errstr);
    if (p) { CFRelease(p); return 0; }
    if (errstr) {
        if (CFGetTypeID(errstr) != CFStringGetTypeID()) return 0;
        CFRelease(errstr);
    }
    CFDataRef d = d_cstr(xml);
    CFPropertyListFormat fmt = (CFPropertyListFormat)999;
    CFErrorRef err = (CFErrorRef)0x777;
    CFPropertyListRef p2 = d ? CFPropertyListCreateWithData(NULL, d, kCFPropertyListImmutable, &fmt, &err) : NULL;
    if (d) CFRelease(d);
    if (p2) { CFRelease(p2); return 0; }
    if (err != NULL || fmt != (CFPropertyListFormat)999)
        return 0;
    return 1;
}

static int test_url_escape(void)
{
    CFStringRef in = s_utf8("file:///tmp/a b?x=1&y=%#中😀");
    CFStringRef enc = CFURLCreateStringByAddingPercentEscapes(NULL, in, NULL, NULL, kCFStringEncodingUTF8);
    ASSERT_TRUE(enc && s_equals(enc, "file:///tmp/a%20b?x=1&y=%25%23%E4%B8%AD%F0%9F%98%80"));
    CFRelease(enc);

    CFStringRef leave = s_utf8(" ");
    CFStringRef force = s_utf8("?");
    CFStringRef in2 = s_utf8("a b?c%2F中");
    CFStringRef enc2 = CFURLCreateStringByAddingPercentEscapes(NULL, in2, leave, force, kCFStringEncodingUTF8);
    ASSERT_TRUE(enc2 && s_equals(enc2, "a b%3Fc%252F%E4%B8%AD"));
    CFRelease(enc2);

    UniChar emoji[2] = {0xd83d, 0xde00};
    CFStringRef pair = CFStringCreateWithCharacters(NULL, emoji, 2);
    CFStringRef enc_pair = CFURLCreateStringByAddingPercentEscapes(NULL, pair, NULL, NULL, kCFStringEncodingUTF8);
    ASSERT_TRUE(enc_pair && s_equals(enc_pair, "%F0%9F%98%80"));
    CFRelease(enc_pair);

    UniChar eacute[2] = {0x00e9, ' '};
    CFStringRef lat_in = CFStringCreateWithCharacters(NULL, eacute, 2);
    CFStringRef lat_out = CFURLCreateStringByAddingPercentEscapes(NULL, lat_in, NULL, NULL, kCFStringEncodingISOLatin1);
    ASSERT_TRUE(lat_out && s_equals(lat_out, "%E9%20"));
    CFRelease(lat_out);

    CFStringRef empty = s_utf8("");
    CFStringRef enc_empty = CFURLCreateStringByAddingPercentEscapes(NULL, empty, NULL, NULL, kCFStringEncodingUTF8);
    ASSERT_TRUE(enc_empty && CFEqual(enc_empty, empty));
    CFRelease(enc_empty);

    UniChar lone[1] = {0xd800};
    CFStringRef lone_s = CFStringCreateWithCharacters(NULL, lone, 1);
    if (lone_s) {
        CFStringRef bad = CFURLCreateStringByAddingPercentEscapes(NULL, lone_s, NULL, NULL, kCFStringEncodingUTF8);
        ASSERT_TRUE(bad == NULL);
        CFRelease(lone_s);
    }
    ASSERT_TRUE(CFURLCreateStringByAddingPercentEscapes(NULL, NULL, NULL, NULL, kCFStringEncodingUTF8) == NULL);

    CFRelease(lat_in);
    CFRelease(empty);
    CFRelease(pair);
    CFRelease(leave);
    CFRelease(force);
    CFRelease(in2);
    CFRelease(in);
    return 0;
}

static int test_url_decode(void)
{
    CFStringRef orig = s_utf8("中文 a%20?&=😀");
    CFStringRef enc = CFURLCreateStringByAddingPercentEscapes(NULL, orig, NULL, NULL, kCFStringEncodingUTF8);
    CFStringRef none = s_utf8("");
    CFStringRef dec = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, enc, none, kCFStringEncodingUTF8);
    ASSERT_TRUE(dec && CFEqual(dec, orig));

    CFStringRef dec_in = s_utf8("%E4%B8%AD%20x");
    CFStringRef dec2 = CFURLCreateStringByReplacingPercentEscapes(NULL, dec_in, none);
    ASSERT_TRUE(dec2 && s_equals(dec2, "中 x"));

    CFStringRef literal = s_utf8("%20%2F");
    CFStringRef keep_null = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, literal, NULL, kCFStringEncodingUTF8);
    ASSERT_TRUE(keep_null && CFEqual(keep_null, literal));

    CFStringRef keep_pct = s_utf8("%");
    CFStringRef mixed_in = s_utf8("%20%25%3A");
    CFStringRef mixed = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, mixed_in, keep_pct, kCFStringEncodingUTF8);
    ASSERT_TRUE(mixed && s_equals(mixed, " %25:"));

    CFStringRef lower_in = s_utf8("%e4%b8%ad");
    CFStringRef lower = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, lower_in, none, kCFStringEncodingUTF8);
    ASSERT_TRUE(lower && s_equals(lower, "中"));

    UniChar eacute_out[2] = {0};
    CFStringRef lat_in = s_utf8("%E9%20");
    CFStringRef lat = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, lat_in, none,
                                                                             kCFStringEncodingISOLatin1);
    ASSERT_TRUE(lat && CFStringGetLength(lat) == 2);
    CFStringGetCharacters(lat, CFRangeMake(0, 2), eacute_out);
    ASSERT_TRUE(eacute_out[0] == 0x00e9 && eacute_out[1] == ' ');

    const char *bad_inputs[] = {"100%", "%2", "%GG", "%E4%B8", "%FF", "%ED%A0%80"};
    for (int i = 0; i < 6; ++i) {
        CFStringRef bi = s_utf8(bad_inputs[i]);
        CFStringRef out = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, bi, none, kCFStringEncodingUTF8);
        ASSERT_TRUE(out == NULL);
        CFRelease(bi);
    }

    CFRelease(lat);
    CFRelease(lat_in);
    CFRelease(lower);
    CFRelease(lower_in);
    CFRelease(mixed);
    CFRelease(keep_pct);
    CFRelease(mixed_in);
    CFRelease(keep_null);
    CFRelease(literal);
    CFRelease(dec2);
    CFRelease(dec_in);
    CFRelease(dec);
    CFRelease(none);
    CFRelease(enc);
    CFRelease(orig);
    return 0;
}

static int test_url_bytes_strict(void)
{
    CFURLRef base = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/tmp/base", c_len("/tmp/base"), true);
    ASSERT_TRUE(base != NULL);
    const char *rel_bytes = "sub/a%20b.txt";
    CFURLRef rel = CFURLCreateWithBytes(NULL, (const UInt8 *)rel_bytes, c_len(rel_bytes), kCFStringEncodingUTF8, base);
    ASSERT_TRUE(rel != NULL);
    Boolean is_abs = true;
    CFStringRef sp = CFURLCopyStrictPath(rel, &is_abs);
    ASSERT_TRUE(sp && !is_abs && s_equals(sp, "sub/a%20b.txt"));
    CFRelease(sp);

    CFURLRef abs_url = CFURLCopyAbsoluteURL(rel);
    ASSERT_TRUE(abs_url != NULL);
    UInt8 fsbuf[256];
    memset(fsbuf, 0, sizeof(fsbuf));
    ASSERT_TRUE(CFURLGetFileSystemRepresentation(abs_url, true, fsbuf, sizeof(fsbuf)));
    const char *want_path = "/tmp/base/sub/a b.txt";
    ASSERT_TRUE(strcmp((const char *)fsbuf, want_path) == 0);

    CFURLRef root_url = CFURLCreateWithBytes(NULL, (const UInt8 *)"file:///tmp/a%20b", c_len("file:///tmp/a%20b"), kCFStringEncodingUTF8, NULL);
    ASSERT_TRUE(root_url != NULL);
    is_abs = false;
    CFStringRef root_sp = CFURLCopyStrictPath(root_url, &is_abs);
    ASSERT_TRUE(root_sp && is_abs && s_equals(root_sp, "tmp/a%20b"));
    CFRelease(root_sp);

    CFURLRef file_root = CFURLCreateWithBytes(NULL, (const UInt8 *)"file:///", c_len("file:///"), kCFStringEncodingUTF8, NULL);
    if (file_root) {
        is_abs = false;
        CFStringRef slash_sp = CFURLCopyStrictPath(file_root, &is_abs);
        ASSERT_TRUE(slash_sp && is_abs && CFStringGetLength(slash_sp) == 0);
        CFRelease(slash_sp);
        CFRelease(file_root);
    }

    is_abs = true;
    CFStringRef bad_sp = CFURLCopyStrictPath(NULL, &is_abs);
    ASSERT_TRUE(bad_sp == NULL && is_abs == false);
    CFStringRef no_bool = CFURLCopyStrictPath(root_url, NULL);
    ASSERT_TRUE(no_bool && s_equals(no_bool, "tmp/a%20b"));
    CFRelease(no_bool);

    UInt8 invalid_utf8[1] = {0xff};
    ASSERT_TRUE(CFURLCreateWithBytes(NULL, invalid_utf8, 1, kCFStringEncodingUTF8, NULL) == NULL);
    ASSERT_TRUE(CFURLCreateWithBytes(NULL, (const UInt8 *)"/tmp", -1, kCFStringEncodingUTF8, NULL) == NULL);

    CFRelease(abs_url);
    CFRelease(root_url);
    CFRelease(rel);
    CFRelease(base);
    return 0;
}

static int test_charset_basic(void)
{
    UniChar units[5] = {0x4e2d, 'a', 0xd83d, 0xde00, 'a'};
    CFStringRef s = CFStringCreateWithCharacters(NULL, units, 5);
    CFCharacterSetRef set = CFCharacterSetCreateWithCharactersInString(NULL, s);
    ASSERT_TRUE(set != NULL);
    ASSERT_TRUE(CFGetTypeID(set) == CFCharacterSetGetTypeID());
    ASSERT_TRUE(CFCharacterSetGetTypeID() != CFStringGetTypeID());
    ASSERT_TRUE(CFGetRetainCount(set) == 1);
    CFRetain(set);
    ASSERT_TRUE(CFGetRetainCount(set) == 2);
    CFRelease(set);
    ASSERT_TRUE(CFGetRetainCount(set) == 1);

    ASSERT_TRUE(CFCharacterSetIsCharacterMember(set, 'a') == true);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(set, 'b') == false);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(set, 0x4e2d) == true);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(set, 0x1f600) == true);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(set, 0x1f601) == false);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(set, 0x110000) == false);

    CFCharacterSetRef inv = CFCharacterSetCreateInvertedSet(NULL, set);
    ASSERT_TRUE(inv != NULL);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(inv, 'b') == true);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(inv, 'a') == false);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(inv, 0x4e2d) == false);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(inv, 0x1f600) == false);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(inv, 0x1f601) == true);

    CFCharacterSetRef inv2 = CFCharacterSetCreateInvertedSet(NULL, inv);
    ASSERT_TRUE(inv2 != NULL);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(inv2, 0x1f600) == true);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(inv2, 'b') == false);

    ASSERT_TRUE(CFCharacterSetIsCharacterMember(NULL, 'a') == false);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember((CFCharacterSetRef)(uintptr_t)0x12345, 'a') == false);
    ASSERT_TRUE(CFCharacterSetIsLongCharacterMember(NULL, 0x1f600) == false);
    ASSERT_TRUE(CFCharacterSetCreateInvertedSet(NULL, (CFCharacterSetRef)(uintptr_t)0x12345) == NULL);
    ASSERT_TRUE(CFCharacterSetCreateWithCharactersInString(NULL, (CFStringRef)NULL) == NULL);
    ASSERT_TRUE(CFCharacterSetCreateWithCharactersInString(NULL, (CFStringRef)set) == NULL);

    CFRelease(inv2);
    CFRelease(inv);
    CFRelease(set);
    CFRelease(s);
    return 0;
}

static int test_charset_predef(void)
{
    CFCharacterSetRef letter = CFCharacterSetGetPredefined(kCFCharacterSetLetter);
    ASSERT_TRUE(letter != NULL);
    ASSERT_TRUE(CFGetTypeID(letter) == CFCharacterSetGetTypeID());
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(letter, 'A'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(letter, 'z'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(letter, 0x4e2d));
    ASSERT_TRUE(!CFCharacterSetIsCharacterMember(letter, '5'));
    ASSERT_TRUE(!CFCharacterSetIsCharacterMember(letter, ' '));

    CFCharacterSetRef digit = CFCharacterSetGetPredefined(kCFCharacterSetDecimalDigit);
    ASSERT_TRUE(digit != NULL);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(digit, '0'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(digit, '9'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(digit, 0x0661));
    ASSERT_TRUE(!CFCharacterSetIsCharacterMember(digit, 'a'));

    CFCharacterSetRef alnum = CFCharacterSetGetPredefined(kCFCharacterSetAlphaNumeric);
    ASSERT_TRUE(alnum != NULL);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(alnum, 'a'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(alnum, '7'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(alnum, 0x4e2d));
    ASSERT_TRUE(!CFCharacterSetIsCharacterMember(alnum, ':'));

    CFCharacterSetRef ws = CFCharacterSetGetPredefined(kCFCharacterSetWhitespace);
    ASSERT_TRUE(ws != NULL);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(ws, ' '));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(ws, '\t'));
    ASSERT_TRUE(!CFCharacterSetIsCharacterMember(ws, '\n'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(ws, 0x00a0));

    CFCharacterSetRef wsn = CFCharacterSetGetPredefined(kCFCharacterSetWhitespaceAndNewline);
    ASSERT_TRUE(wsn != NULL);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(wsn, ' '));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(wsn, '\n'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(wsn, '\r'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(wsn, 0x2028));

    CFCharacterSetRef lower = CFCharacterSetGetPredefined(kCFCharacterSetLowercaseLetter);
    CFCharacterSetRef upper = CFCharacterSetGetPredefined(kCFCharacterSetUppercaseLetter);
    ASSERT_TRUE(lower && upper);
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(lower, 'a') && !CFCharacterSetIsCharacterMember(lower, 'A'));
    ASSERT_TRUE(CFCharacterSetIsCharacterMember(upper, 'A') && !CFCharacterSetIsCharacterMember(upper, 'a'));

    ASSERT_TRUE(CFCharacterSetGetPredefined(kCFCharacterSetLetter) == letter);
    ASSERT_TRUE(CFCharacterSetGetPredefined(kCFCharacterSetIllegal) == NULL);
    ASSERT_TRUE(CFCharacterSetGetPredefined((CFCharacterSetPredefinedSet)0) == NULL);
    ASSERT_TRUE(CFCharacterSetGetPredefined((CFCharacterSetPredefinedSet)99) == NULL);
    CFRelease(letter);
    return 0;
}

static int test_charset_find(void)
{
    UniChar text_units[5] = {'x', 0xd83d, 0xde00, 'y', 'z'};
    CFStringRef text = CFStringCreateWithCharacters(NULL, text_units, 5);
    UniChar emoji_units[2] = {0xd83d, 0xde00};
    CFStringRef emoji_s = CFStringCreateWithCharacters(NULL, emoji_units, 2);
    CFCharacterSetRef emoji_set = CFCharacterSetCreateWithCharactersInString(NULL, emoji_s);
    ASSERT_TRUE(text && emoji_set);

    CFRange r = {-9, -9};
    ASSERT_TRUE(CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(0, 5), 0, &r));
    ASSERT_TRUE(r.location == 1 && r.length == 2);

    r = CFRangeMake(-9, -9);
    ASSERT_TRUE(CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(0, 5), kCFCompareBackwards, &r));
    ASSERT_TRUE(r.location == 1 && r.length == 2);

    r = CFRangeMake(777, 888);
    ASSERT_TRUE(!CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(3, 2), 0, &r));
    ASSERT_TRUE(r.location == 777 && r.length == 888);
    ASSERT_TRUE(!CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(0, 0), 0, &r));
    ASSERT_TRUE(r.location == 777 && r.length == 888);

    ASSERT_TRUE(!CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(0, 5), kCFCompareAnchored, &r));
    ASSERT_TRUE(r.location == 777 && r.length == 888);
    ASSERT_TRUE(CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(1, 4), kCFCompareAnchored, &r));
    ASSERT_TRUE(r.location == 1 && r.length == 2);
    ASSERT_TRUE(CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(0, 3),
                                             kCFCompareBackwards | kCFCompareAnchored, &r));
    ASSERT_TRUE(r.location == 1 && r.length == 2);

    ASSERT_TRUE(CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(1, 4), 0, NULL));

    CFStringRef letter_set_s = s_utf8("yz");
    CFCharacterSetRef letter_set = CFCharacterSetCreateWithCharactersInString(NULL, letter_set_s);
    ASSERT_TRUE(CFStringFindCharacterFromSet(text, letter_set, CFRangeMake(0, 5), kCFCompareBackwards, &r));
    ASSERT_TRUE(r.location == 4 && r.length == 1);
    ASSERT_TRUE(CFStringFindCharacterFromSet(text, letter_set, CFRangeMake(0, 4), kCFCompareBackwards, &r));
    ASSERT_TRUE(r.location == 3 && r.length == 1);

    r = CFRangeMake(55, 66);
    ASSERT_TRUE(!CFStringFindCharacterFromSet(text, NULL, CFRangeMake(0, 5), 0, &r));
    ASSERT_TRUE(!CFStringFindCharacterFromSet(NULL, emoji_set, CFRangeMake(0, 5), 0, &r));
    ASSERT_TRUE(!CFStringFindCharacterFromSet(text, emoji_set, CFRangeMake(4, 3), 0, &r));
    ASSERT_TRUE(r.location == 55 && r.length == 66);

    CFRelease(letter_set);
    CFRelease(letter_set_s);
    CFRelease(emoji_set);
    CFRelease(emoji_s);
    CFRelease(text);
    return 0;
}

static CFMutableDictionaryRef build_sample_dict(void)
{
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0,
                                                          &kCFTypeDictionaryKeyCallBacks,
                                                          &kCFTypeDictionaryValueCallBacks);
    CFStringRef keys[10];
    for (int i = 0; i < 10; ++i) keys[i] = NULL;
    keys[0] = s_utf8("名称");
    keys[1] = s_utf8("count");
    keys[2] = s_utf8("pi");
    keys[3] = s_utf8("neg");
    keys[4] = s_utf8("flagT");
    keys[5] = s_utf8("flagF");
    keys[6] = s_utf8("data");
    keys[7] = s_utf8("emptyData");
    keys[8] = s_utf8("date");
    keys[9] = s_utf8("arr");

    CFStringRef v_name = s_utf8("测试值 & <标签> \"引号\"");
    int64_t big = 1234567890123LL;
    CFNumberRef n_big = CFNumberCreate(NULL, kCFNumberSInt64Type, &big);
    double pi = 3.141592653589793;
    CFNumberRef n_pi = CFNumberCreate(NULL, kCFNumberFloat64Type, &pi);
    int32_t neg = -42;
    CFNumberRef n_neg = CFNumberCreate(NULL, kCFNumberIntType, &neg);
    UInt8 raw[7] = {0x00, 0x01, 0xff, 0x80, 0x7f, 0x00, 0xab};
    CFDataRef d_raw = CFDataCreate(NULL, raw, 7);
    CFDataRef d_empty = CFDataCreate(NULL, NULL, 0);
    CFDateRef dt = CFDateCreate(NULL, 736259696.0);
    CFStringRef one = s_utf8("one");
    int32_t seven = 7;
    CFNumberRef n7 = CFNumberCreate(NULL, kCFNumberSInt32Type, &seven);
    const void *av[2] = {one, n7};
    CFArrayRef arr = CFArrayCreate(NULL, av, 2, &kCFTypeArrayCallBacks);

    CFDictionarySetValue(d, keys[0], v_name);
    CFDictionarySetValue(d, keys[1], n_big);
    CFDictionarySetValue(d, keys[2], n_pi);
    CFDictionarySetValue(d, keys[3], n_neg);
    CFDictionarySetValue(d, keys[4], kCFBooleanTrue);
    CFDictionarySetValue(d, keys[5], kCFBooleanFalse);
    CFDictionarySetValue(d, keys[6], d_raw);
    CFDictionarySetValue(d, keys[7], d_empty);
    CFDictionarySetValue(d, keys[8], dt);
    CFDictionarySetValue(d, keys[9], arr);

    for (int i = 0; i < 10; ++i) CFRelease(keys[i]);
    CFRelease(v_name);
    CFRelease(n_big);
    CFRelease(n_pi);
    CFRelease(n_neg);
    CFRelease(d_raw);
    CFRelease(d_empty);
    CFRelease(dt);
    CFRelease(one);
    CFRelease(n7);
    CFRelease(arr);
    return d;
}

static int check_sample_roundtrip(CFPropertyListRef parsed, CFPropertyListRef orig)
{
    if (!parsed || CFGetTypeID(parsed) != CFDictionaryGetTypeID())
        return 0;
    if (!CFEqual(parsed, orig))
        return 0;
    CFStringRef lookup_key = s_utf8("名称");
    CFTypeRef found = CFDictionaryGetValue((CFDictionaryRef)parsed, lookup_key);
    CFStringRef expected_v = s_utf8("测试值 & <标签> \"引号\"");
    int ok = found && CFEqual(found, expected_v);
    CFRelease(lookup_key);
    CFRelease(expected_v);
    return ok;
}

static int test_plist_roundtrip(void)
{
    CFPropertyListRef root = build_sample_dict();
    ASSERT_TRUE(root != NULL && CFDictionaryGetCount((CFDictionaryRef)root) == 10);
    ASSERT_TRUE(CFPropertyListIsValid(root, kCFPropertyListXMLFormat_v1_0));

    CFDataRef xml = CFPropertyListCreateXMLData(NULL, root);
    ASSERT_TRUE(xml != NULL);
    const char *head = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist";
    UInt8 got_head[64];
    CFIndex xlen = CFDataGetLength(xml);
    ASSERT_TRUE(xlen > 70);
    CFDataGetBytes(xml, CFRangeMake(0, (CFIndex)(sizeof(head) - 1)), got_head);
    ASSERT_TRUE(memcmp(got_head, head, sizeof(head) - 1) == 0);

    CFPropertyListFormat fmt = 0;
    CFErrorRef err = (CFErrorRef)0x5555;
    CFPropertyListRef p1 = CFPropertyListCreateWithData(NULL, xml, kCFPropertyListImmutable, &fmt, &err);
    ASSERT_TRUE(p1 != NULL && fmt == kCFPropertyListXMLFormat_v1_0 && err == NULL);
    ASSERT_TRUE(check_sample_roundtrip(p1, root));
    ASSERT_TRUE(CFPropertyListIsValid(p1, kCFPropertyListXMLFormat_v1_0));

    CFDataRef xml2 = CFPropertyListCreateData(NULL, root, kCFPropertyListXMLFormat_v1_0, 0, NULL);
    ASSERT_TRUE(xml2 != NULL);
    CFStringRef errstr = (CFStringRef)0x6666;
    CFPropertyListRef p2 = CFPropertyListCreateFromXMLData(NULL, xml2, kCFPropertyListImmutable, &errstr);
    ASSERT_TRUE(p2 != NULL && errstr == NULL);
    ASSERT_TRUE(check_sample_roundtrip(p2, root));

    CFErrorRef err2 = (CFErrorRef)0x1234;
    ASSERT_TRUE(CFPropertyListCreateData(NULL, root, kCFPropertyListBinaryFormat_v1_0, 0, &err2) == NULL);
    ASSERT_TRUE(err2 == NULL);
    ASSERT_TRUE(CFPropertyListCreateData(NULL, root, kCFPropertyListOpenStepFormat, 0, NULL) == NULL);

    CFTypeRef simple[5];
    simple[0] = s_utf8("顶层字符串 😀");
    int64_t nval = -987654321LL;
    simple[1] = CFNumberCreate(NULL, kCFNumberSInt64Type, &nval);
    simple[2] = CFDateCreate(NULL, 736259696.0);
    simple[3] = (CFTypeRef)kCFBooleanFalse;
    UInt8 ab[3] = {0, 0x80, 0xff};
    simple[4] = CFDataCreate(NULL, ab, 3);
    for (int i = 0; i < 5; ++i) {
        CFDataRef x = CFPropertyListCreateXMLData(NULL, simple[i]);
        ASSERT_TRUE(x != NULL);
        CFPropertyListRef back = CFPropertyListCreateFromXMLData(NULL, x, kCFPropertyListImmutable, NULL);
        ASSERT_TRUE(back != NULL && CFEqual(back, simple[i]));
        CFRelease(x);
        CFRelease(back);
    }
    CFRelease(simple[0]);
    CFRelease(simple[1]);
    CFRelease(simple[2]);
    CFRelease(simple[4]);

    CFPropertyListRef tzdate = parse_xml_cstr("<plist version=\"1.0\"><date>2024-05-01T14:34:56+02:00</date></plist>",
                                              kCFPropertyListImmutable, NULL);
    ASSERT_TRUE(tzdate && CFDateGetAbsoluteTime((CFDateRef)tzdate) == 736259696.0);
    CFRelease(tzdate);

    CFPropertyListRef fracdate = parse_xml_cstr("<plist version=\"1.0\"><date>2024-05-01T12:34:56.5Z</date></plist>",
                                                kCFPropertyListImmutable, NULL);
    ASSERT_TRUE(fracdate && CFDateGetAbsoluteTime((CFDateRef)fracdate) == 736259696.5);
    CFRelease(fracdate);

    CFRelease(xml2);
    CFRelease(p2);
    CFRelease(p1);
    CFRelease(xml);
    CFRelease(root);
    return 0;
}

static int test_plist_mutability(void)
{
    const char *xml =
        "<plist version=\"1.0\"><dict>"
        "<key>a</key><integer>1</integer>"
        "<key>arr</key><array><string>x</string></array>"
        "<key>blob</key><data>AAAA</data>"
        "</dict></plist>";
    CFPropertyListRef imm_p = parse_xml_cstr(xml, kCFPropertyListImmutable, NULL);
    CFPropertyListRef mcont_p = parse_xml_cstr(xml, kCFPropertyListMutableContainers, NULL);
    CFPropertyListRef mleaf_p = parse_xml_cstr(xml, kCFPropertyListMutableContainersAndLeaves, NULL);
    ASSERT_TRUE(imm_p && mcont_p && mleaf_p);

    CFStringRef extra_key = s_utf8("added");
    CFStringRef extra_val = s_utf8("v");

    ASSERT_TRUE(CFDictionaryGetCount((CFDictionaryRef)imm_p) == 3);
    CFDictionarySetValue((CFMutableDictionaryRef)imm_p, extra_key, extra_val);
    ASSERT_TRUE(CFDictionaryGetCount((CFDictionaryRef)imm_p) == 3);

    ASSERT_TRUE(CFDictionaryGetCount((CFDictionaryRef)mcont_p) == 3);
    CFDictionarySetValue((CFMutableDictionaryRef)mcont_p, extra_key, extra_val);
    ASSERT_TRUE(CFDictionaryGetCount((CFDictionaryRef)mcont_p) == 4);

    ASSERT_TRUE(CFDictionaryGetCount((CFDictionaryRef)mleaf_p) == 3);
    CFDictionarySetValue((CFMutableDictionaryRef)mleaf_p, extra_key, extra_val);
    ASSERT_TRUE(CFDictionaryGetCount((CFDictionaryRef)mleaf_p) == 4);

    CFArrayRef arr_imm = (CFArrayRef)dict_get((CFDictionaryRef)imm_p, "arr");
    CFArrayRef arr_mc = (CFArrayRef)dict_get((CFDictionaryRef)mcont_p, "arr");
    ASSERT_TRUE(CFArrayGetCount(arr_imm) == 1 && CFArrayGetCount(arr_mc) == 1);
    CFArrayAppendValue((CFMutableArrayRef)arr_imm, extra_val);
    CFArrayAppendValue((CFMutableArrayRef)arr_mc, extra_val);
    ASSERT_TRUE(CFArrayGetCount(arr_imm) == 1 && CFArrayGetCount(arr_mc) == 2);

    CFDataRef blob_imm = (CFDataRef)dict_get((CFDictionaryRef)imm_p, "blob");
    CFDataRef blob_ml = (CFDataRef)dict_get((CFDictionaryRef)mleaf_p, "blob");
    ASSERT_TRUE(CFDataGetLength(blob_imm) == 3 && CFDataGetLength(blob_ml) == 3);
    UInt8 z = 0;
    CFDataAppendBytes((CFMutableDataRef)blob_imm, &z, 1);
    CFDataAppendBytes((CFMutableDataRef)blob_ml, &z, 1);
    ASSERT_TRUE(CFDataGetLength(blob_imm) == 3 && CFDataGetLength(blob_ml) == 4);

    CFRelease(extra_key);
    CFRelease(extra_val);
    CFRelease(imm_p);
    CFRelease(mcont_p);
    CFRelease(mleaf_p);
    return 0;
}

static int test_plist_valid(void)
{
    CFStringRef sk = s_utf8("k");
    const void *keys[1] = {sk};
    int32_t one = 1;
    CFNumberRef nv = CFNumberCreate(NULL, kCFNumberIntType, &one);
    const void *vals[1] = {nv};
    CFDictionaryRef ok_dict = CFDictionaryCreate(NULL, keys, vals, 1,
                                                  &kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks);
    ASSERT_TRUE(ok_dict);
    ASSERT_TRUE(CFPropertyListIsValid(ok_dict, kCFPropertyListXMLFormat_v1_0));
    ASSERT_TRUE(CFPropertyListIsValid(ok_dict, kCFPropertyListBinaryFormat_v1_0));
    ASSERT_TRUE(!CFPropertyListIsValid(ok_dict, kCFPropertyListOpenStepFormat));
    ASSERT_TRUE(!CFPropertyListIsValid(ok_dict, (CFPropertyListFormat)999));
    ASSERT_TRUE(CFPropertyListIsValid(sk, kCFPropertyListOpenStepFormat));

    CFNumberRef badkey = CFNumberCreate(NULL, kCFNumberIntType, &one);
    CFMutableDictionaryRef bad_d = CFDictionaryCreateMutable(NULL, 2,
                                                              &kCFTypeDictionaryKeyCallBacks,
                                                              &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(bad_d, badkey, sk);
    ASSERT_TRUE(!CFPropertyListIsValid(bad_d, kCFPropertyListXMLFormat_v1_0));
    ASSERT_TRUE(CFPropertyListCreateXMLData(NULL, bad_d) == NULL);

    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/tmp/x", c_len("/tmp/x"), false);
    const void *uvals[1] = {url};
    CFArrayRef url_arr = CFArrayCreate(NULL, uvals, 1, &kCFTypeArrayCallBacks);
    ASSERT_TRUE(!CFPropertyListIsValid(url_arr, kCFPropertyListXMLFormat_v1_0));
    ASSERT_TRUE(CFPropertyListCreateXMLData(NULL, url_arr) == NULL);

    CFMutableArrayRef cyc = CFArrayCreateMutable(NULL, 1, &kCFTypeArrayCallBacks);
    CFArrayAppendValue(cyc, cyc);
    ASSERT_TRUE(!CFPropertyListIsValid(cyc, kCFPropertyListXMLFormat_v1_0));
    ASSERT_TRUE(CFPropertyListCreateXMLData(NULL, cyc) == NULL);
    CFArrayRemoveAllValues(cyc);
    CFRelease(cyc);

    ASSERT_TRUE(!CFPropertyListIsValid(NULL, kCFPropertyListXMLFormat_v1_0));

    CFRelease(url_arr);
    CFRelease(url);
    CFRelease(bad_d);
    CFRelease(badkey);
    CFRelease(ok_dict);
    CFRelease(nv);
    CFRelease(sk);
    return 0;
}

static int test_plist_negative(void)
{
    const char *bad_list[] = {
        "<plist version=\"1.0\"><dict>",
        "not xml at all",
        "<?xml version=\"1.0\"?><!DOCTYPE plist [<!ENTITY xxe SYSTEM \"file:///etc/passwd\">]><plist version=\"1.0\"><string>&xxe;</string></plist>",
        "<plist version=\"1.0\"><dict><string>无key值</string></dict></plist>",
        "<plist version=\"1.0\"><dict><string>notkey</string><integer>1</integer></dict></plist>",
        "<plist version=\"1.0\"><dict><key>k</key></dict></plist>",
        "<plist version=\"1.0\"><string>a</string><string>b</string></plist>",
        "<plist version=\"2.0\"><string>a</string></plist>",
        "<plist><string>no version</string></plist>",
        "<foo>bar</foo>",
        "<plist version=\"1.0\"><uid>5</uid></plist>",
        "<plist version=\"1.0\"><data>!!!!</data></plist>",
        "<plist version=\"1.0\"><data>ABC</data></plist>",
        "<plist version=\"1.0\"><data>A===</data></plist>",
        "<plist version=\"1.0\"><data>AA=A</data></plist>",
        "<plist version=\"1.0\"><data>AB==</data></plist>",
        "<plist version=\"1.0\"><date>2024-02-30T00:00:00Z</date></plist>",
        "<plist version=\"1.0\"><date>2024-13-01T00:00:00Z</date></plist>",
        "<plist version=\"1.0\"><date>not-a-date</date></plist>",
        "<plist version=\"1.0\"><integer>12abc</integer></plist>",
        "<plist version=\"1.0\"><integer>999999999999999999999999</integer></plist>",
        "<plist version=\"1.0\"><real>nan</real></plist>",
        "<plist version=\"1.0\"><real>inf</real></plist>",
        "<plist version=\"1.0\"><real>0x10</real></plist>",
        "<plist version=\"1.0\"><string>a<foo/></string></plist>",
        "<plist version=\"1.0\"><dict>garbage text<key>a</key><true/></dict></plist>",
        "<plist version=\"1.0\"><true>not empty</true></plist>",
        "<plist version=\"1.0\"><string>&#0;</string></plist>",
    };
    int nbad = (int)(sizeof(bad_list) / sizeof(bad_list[0]));
    for (int i = 0; i < nbad; ++i) {
        if (!expect_bad_plist(bad_list[i])) {
            fprintf(stderr, "negative case %d unexpectedly succeeded: %s\n", i, bad_list[i]);
            return __LINE__;
        }
    }

    // External DTD referencing local file must not be loaded or read.
    CFPropertyListRef ext_dtd = parse_xml_cstr(
        "<?xml version=\"1.0\"?><!DOCTYPE plist SYSTEM \"file:///nonexistent_q_plist_dtd\">"
        "<plist version=\"1.0\"><string>ok</string></plist>", kCFPropertyListImmutable, NULL);
    ASSERT_TRUE(ext_dtd && s_equals((CFStringRef)ext_dtd, "ok"));
    CFRelease(ext_dtd);

    // Wrong CF handle type for CFData parameter returns NULL cleanly.
    CFStringRef not_data = s_utf8("abc");
    ASSERT_TRUE(CFPropertyListCreateFromXMLData(NULL, (CFDataRef)not_data, 0, NULL) == NULL);
    ASSERT_TRUE(CFPropertyListCreateWithData(NULL, (CFDataRef)not_data, 0, NULL, NULL) == NULL);
    ASSERT_TRUE(CFPropertyListCreateWithData(NULL, NULL, 0, NULL, NULL) == NULL);
    CFDataRef good_xml = d_cstr("<plist version=\"1.0\"><string>x</string></plist>");
    ASSERT_TRUE(CFPropertyListCreateWithData(NULL, good_xml, 99, NULL, NULL) == NULL);
    CFRelease(good_xml);
    CFRelease(not_data);

    // Deep nesting beyond limit 100 is rejected cleanly.
    size_t cap = 4096;
    char *deep = (char *)malloc(cap);
    ASSERT_TRUE(deep != NULL);
    const char *pfx = "<plist version=\"1.0\">";
    size_t pos = sizeof(pfx) - 1;
    memcpy(deep, pfx, pos);
    for (int i = 0; i < 120; ++i) { memcpy(deep + pos, "<array>", 7); pos += 7; }
    memcpy(deep + pos, "<string>x</string>", 18); pos += 18;
    for (int i = 0; i < 120; ++i) { memcpy(deep + pos, "</array>", 8); pos += 8; }
    memcpy(deep + pos, "</plist>", 9); pos += 9;
    deep[pos] = 0;
    ASSERT_TRUE(parse_xml_cstr(deep, kCFPropertyListImmutable, NULL) == NULL);
    free(deep);

    // Invalid XML 1.0 characters and non-finite reals are refused by serializer.
    UniChar nul_str[3] = {'a', 0, 'b'};
    CFStringRef embedded_nul = CFStringCreateWithCharacters(NULL, nul_str, 3);
    ASSERT_TRUE(embedded_nul != NULL);
    ASSERT_TRUE(CFPropertyListCreateXMLData(NULL, embedded_nul) == NULL);
    UniChar ctrl_str[1] = {0x01};
    CFStringRef ctrl_s = CFStringCreateWithCharacters(NULL, ctrl_str, 1);
    if (ctrl_s) {
        ASSERT_TRUE(CFPropertyListCreateXMLData(NULL, ctrl_s) == NULL);
        CFRelease(ctrl_s);
    }
    CFErrorRef err = (CFErrorRef)0x999;
    ASSERT_TRUE(CFPropertyListCreateData(NULL, kCFNumberNaN, kCFPropertyListXMLFormat_v1_0, 0, &err) == NULL);
    ASSERT_TRUE(err == NULL);
    CFRelease(embedded_nul);
    return 0;
}

static int test_plist_stress(void)
{
    CFPropertyListRef sample = build_sample_dict();
    ASSERT_TRUE(sample != NULL);
    for (int i = 0; i < 200; ++i) {
        CFDataRef d = CFPropertyListCreateData(NULL, sample, kCFPropertyListXMLFormat_v1_0, 0, NULL);
        ASSERT_TRUE(d != NULL);
        CFPropertyListFormat fmt = 0;
        CFErrorRef err = NULL;
        CFPropertyListRef back = CFPropertyListCreateWithData(NULL, d, (CFOptionFlags)(i % 3), &fmt, &err);
        ASSERT_TRUE(back != NULL && fmt == kCFPropertyListXMLFormat_v1_0 && err == NULL);
        ASSERT_TRUE(CFEqual(back, sample));

        UniChar cs_units[3] = {(UniChar)('a' + (i % 26)), 0x4e2d, ' '};
        CFStringRef cs_s = CFStringCreateWithCharacters(NULL, cs_units, 3);
        CFCharacterSetRef cs = CFCharacterSetCreateWithCharactersInString(NULL, cs_s);
        ASSERT_TRUE(cs != NULL);
        CFCharacterSetRef inv = CFCharacterSetCreateInvertedSet(NULL, cs);
        ASSERT_TRUE(inv != NULL);
        CFRange found;
        ASSERT_TRUE(CFStringFindCharacterFromSet((CFStringRef)dict_get((CFDictionaryRef)back, "arr"), cs,
                                                 CFRangeMake(0, 0), 0, &found) == false);

        CFStringRef e = CFURLCreateStringByAddingPercentEscapes(NULL, (CFStringRef)dict_get((CFDictionaryRef)back, "名称"),
                                                               NULL, NULL, kCFStringEncodingUTF8);
        ASSERT_TRUE(e != NULL);
        CFStringRef all = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(NULL, e, NULL, kCFStringEncodingUTF8);
        ASSERT_TRUE(all != NULL);

        CFRelease(all);
        CFRelease(e);
        CFRelease(inv);
        CFRelease(cs);
        CFRelease(cs_s);
        CFRelease(back);
        CFRelease(d);
    }
    CFRelease(sample);
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (argc != 2) {
        fprintf(stderr, "expected one mode argument\n");
        return 2;
    }
    struct mode_entry { const char *name; int (*fn)(void); };
    static const struct mode_entry modes[] = {
        {"url_escape", test_url_escape},
        {"url_decode", test_url_decode},
        {"url_bytes_strict", test_url_bytes_strict},
        {"charset_basic", test_charset_basic},
        {"charset_predef", test_charset_predef},
        {"charset_find", test_charset_find},
        {"plist_roundtrip", test_plist_roundtrip},
        {"plist_mutability", test_plist_mutability},
        {"plist_valid", test_plist_valid},
        {"plist_negative", test_plist_negative},
        {"plist_stress", test_plist_stress},
    };
    const int n = (int)(sizeof(modes) / sizeof(modes[0]));
    for (int i = 0; i < n; ++i) {
        if (strcmp(argv[1], modes[i].name) == 0) {
            int rc = modes[i].fn();
            if (rc != 0) {
                fprintf(stderr, "mode %s failed rc=%d\n", modes[i].name, rc);
                return rc;
            }
            printf("CASE_OK %s\n", modes[i].name);
            return 0;
        }
    }
    fprintf(stderr, "unknown mode\n");
    return 2;
}
