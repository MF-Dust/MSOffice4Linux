// Host ASan + UBSan + LSan stress test for cf_extra.cpp and CoreFoundation.
#include "cf_extra.h"

#include <libxml/parser.h>
#include <pthread.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace cf_extra;

static int external_entity_load_calls = 0;

static xmlParserInputPtr reject_external_loader(const char *url, const char *id, xmlParserCtxtPtr ctxt)
{
    (void)url; (void)id; (void)ctxt;
    ++external_entity_load_calls;
    return nullptr;
}

static void check(bool cond, int line)
{
    if (!cond) {
        std::fprintf(stderr, "HOST_STRESS_FAIL line=%d\n", line);
        std::exit(1);
    }
}
#define CHECK(cond) check((cond), __LINE__)

static CFStringRef str(const char *utf8)
{
    return CFStringCreateWithCString(nullptr, utf8, kCFStringEncodingUTF8);
}

static CFDataRef bytes_of(const std::string &s)
{
    return CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(s.data()), (CFIndex)s.size());
}

static CFDataRef xml_of_plist(CFPropertyListRef p)
{
    return CFPropertyListCreateXMLData(nullptr, p);
}

static CFPropertyListRef parse_plist_data(CFDataRef d, CFOptionFlags opts)
{
    CFPropertyListFormat fmt = (CFPropertyListFormat)0;
    CFErrorRef err = reinterpret_cast<CFErrorRef>(0x1234);
    CFPropertyListRef p = CFPropertyListCreateWithData(nullptr, d, opts, &fmt, &err);
    if (p) {
        CHECK(fmt == kCFPropertyListXMLFormat_v1_0);
        CHECK(err == nullptr);
    } else {
        CHECK(err == nullptr);
    }
    return p;
}

static void run_plist_roundtrip_iter(int iter)
{
    CFMutableDictionaryRef root = CFDictionaryCreateMutable(nullptr, 8,
                                                             &kCFTypeDictionaryKeyCallBacks,
                                                             &kCFTypeDictionaryValueCallBacks);
    CHECK(root != nullptr);
    CFStringRef k1 = str("键名");
    CFStringRef v1 = str("值 <&> \"quoted\" 😀");
    CFDictionarySetValue(root, k1, v1);
    CFRelease(k1);
    CFRelease(v1);

    int64_t big = 1000000007LL * iter - 12345LL;
    CFNumberRef ni = CFNumberCreate(nullptr, kCFNumberSInt64Type, &big);
    double dv = 1.0 / (iter + 1) + 0.125;
    CFNumberRef nd = CFNumberCreate(nullptr, kCFNumberFloat64Type, &dv);
    CFStringRef ki = str("int"), kd = str("real"), kb = str("bool"), kdata = str("bin"), kdate = str("date"), karr = str("arr");
    CFDictionarySetValue(root, ki, ni);
    CFDictionarySetValue(root, kd, nd);
    CFDictionarySetValue(root, kb, (iter & 1) ? kCFBooleanTrue : kCFBooleanFalse);
    CFRelease(ni);
    CFRelease(nd);
    CFRelease(ki);
    CFRelease(kd);
    CFRelease(kb);

    UInt8 raw[16];
    for (int j = 0; j < 16; ++j) raw[j] = (UInt8)((iter * 37 + j * 19) & 0xff);
    CFDataRef blob = CFDataCreate(nullptr, raw, 16);
    CFDataRef empty_blob = CFDataCreate(nullptr, nullptr, 0);
    CFDictionarySetValue(root, kdata, blob);
    CFDataRef empty_key_dummy = nullptr;
    (void)empty_key_dummy;
    CFStringRef kempty = str("empty");
    CFDictionarySetValue(root, kempty, empty_blob);
    CFDateRef dt = CFDateCreate(nullptr, 736259696.0 - iter);
    CFDictionarySetValue(root, kdate, dt);
    CFRelease(kdata);
    CFRelease(kdate);
    CFRelease(kempty);
    CFRelease(blob);
    CFRelease(empty_blob);
    CFRelease(dt);

    CFStringRef sa = str("nested");
    CFArrayRef arr = CFArrayCreate(nullptr, (const void *[]){sa, kCFBooleanTrue}, 2, &kCFTypeArrayCallBacks);
    CFDictionarySetValue(root, karr, arr);
    CFRelease(sa);
    CFRelease(arr);
    CFRelease(karr);

    for (CFOptionFlags opts = 0; opts <= 2; ++opts) {
        CFDataRef xml = xml_of_plist(root);
        CHECK(xml != nullptr);
        CFPropertyListRef parsed = parse_plist_data(xml, opts);
        CHECK(parsed != nullptr);
        CHECK(CFPropertyListIsValid(parsed, kCFPropertyListXMLFormat_v1_0));
        CHECK(CFEqual(parsed, root));

        CFDataRef xml2 = CFPropertyListCreateData(nullptr, parsed, kCFPropertyListXMLFormat_v1_0, 0, nullptr);
        CHECK(xml2 != nullptr);
        CFPropertyListRef parsed2 = parse_plist_data(xml2, kCFPropertyListImmutable);
        CHECK(parsed2 && CFEqual(parsed2, root));

        CFStringRef errstr = nullptr;
        CFPropertyListRef parsed3 = CFPropertyListCreateFromXMLData(nullptr, xml2, opts, &errstr);
        CHECK(parsed3 && errstr == nullptr && CFEqual(parsed3, root));

        CFRelease(parsed3);
        CFRelease(parsed2);
        CFRelease(xml2);
        CFRelease(parsed);
        CFRelease(xml);
    }
    CFRelease(root);
}

static void run_url_charset_iter(int iter)
{
    (void)iter;
    CFStringRef in = str("路径 /dir with space?q=中&emoji=😀#frag%25");
    for (CFStringEncoding enc : {kCFStringEncodingUTF8, kCFStringEncodingISOLatin1, kCFStringEncodingASCII}) {
        CFStringRef enc_s = CFURLCreateStringByAddingPercentEscapes(nullptr, in, nullptr, nullptr, enc);
        if (enc == kCFStringEncodingUTF8) {
            CHECK(enc_s != nullptr);
            CFStringRef all = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(nullptr, enc_s, nullptr, enc);
            CHECK(all != nullptr); // charsToLeaveEscaped NULL -> identity copy
            CFRelease(all);
            CFStringRef empty = str("");
            all = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(nullptr, enc_s, empty, enc);
            CHECK(all && CFEqual(all, in));
            CFRelease(all);
            CFRelease(empty);
        } else {
            // Non-ASCII input in Latin-1/ASCII may be escaped in Latin-1 or fail cleanly.
            if (enc_s) {
                CFStringRef empty = str("");
                CFStringRef dec = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(nullptr, enc_s, empty, enc);
                if (dec) CFRelease(dec);
                CFRelease(empty);
                CFRelease(enc_s);
            }
        }
    }
    CFRelease(in);

    UniChar units[7] = {U'a', 0x4e2d, 0xd83d, 0xde00, U' ', U'\n', U'a'};
    CFStringRef s = CFStringCreateWithCharacters(nullptr, units, 7);
    CFCharacterSetRef cs = CFCharacterSetCreateWithCharactersInString(nullptr, s);
    CFCharacterSetRef inv = CFCharacterSetCreateInvertedSet(nullptr, cs);
    CHECK(cs && inv);
    for (int c = 0; c < 256; ++c) {
        bool m1 = CFCharacterSetIsCharacterMember(cs, (UniChar)c);
        bool m2 = CFCharacterSetIsCharacterMember(inv, (UniChar)c);
        CHECK(m1 != m2);
    }
    CFRange r;
    CHECK(CFStringFindCharacterFromSet(s, cs, CFRangeMake(0, 7), 0, &r));
    r = CFRangeMake(55, 66);
    CHECK(!CFStringFindCharacterFromSet(s, inv, CFRangeMake(0, 7), 0, &r));
    CHECK(r.location == 55 && r.length == 66);
    CFStringRef other_s = str("?");
    CHECK(CFStringFindCharacterFromSet(other_s, inv, CFRangeMake(0, 1), 0, &r));
    CFRelease(other_s);
    CFRelease(inv);
    CFRelease(cs);
    CFRelease(s);

    // Predefined sets (ICU cached tables) + string find exercise.
    CFCharacterSetRef predef[5] = {
        CFCharacterSetGetPredefined(kCFCharacterSetLetter),
        CFCharacterSetGetPredefined(kCFCharacterSetDecimalDigit),
        CFCharacterSetGetPredefined(kCFCharacterSetAlphaNumeric),
        CFCharacterSetGetPredefined(kCFCharacterSetWhitespace),
        CFCharacterSetGetPredefined(kCFCharacterSetWhitespaceAndNewline),
    };
    for (int i = 0; i < 5; ++i) {
        CHECK(predef[i] != nullptr);
        CFCharacterSetRef pinv = CFCharacterSetCreateInvertedSet(nullptr, predef[i]);
        CHECK(pinv != nullptr);
        CFStringRef t = str("abc123 中😀\n\t!");
        CFRange rr = CFRangeMake(99, 99);
        Boolean found = CFStringFindCharacterFromSet(t, predef[i], CFRangeMake(0, CFStringGetLength(t)), 0, &rr);
        Boolean found_inv = CFStringFindCharacterFromSet(t, pinv, CFRangeMake(0, CFStringGetLength(t)), 0, nullptr);
        CHECK(found || found_inv);
        CFRelease(pinv);
        CFRelease(t);
    }
}

static void run_negative_stress_iter(int iter)
{
    // Malformed and adversarial XML variants, all must fail cleanly with *error == NULL.
    std::string base = "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>a</key><string>hello &amp; bye</string><key>b</key><data>AAECAw==</data><key>c</key><date>2024-05-01T12:34:56Z</date></dict></plist>";
    // Deterministic byte corruption at various positions.
    for (int k = 0; k < 3; ++k) {
        std::string mutated = base;
        size_t pos = (size_t)((iter * 31 + k * 97) % mutated.size());
        mutated[pos] = (char)('<' + ((iter + k) % 60));
        CFDataRef d = bytes_of(mutated);
        CFPropertyListRef p = parse_plist_data(d, kCFPropertyListImmutable);
        if (p) {
            CHECK(CFPropertyListIsValid(p, kCFPropertyListXMLFormat_v1_0));
            CFRelease(p);
        }
        CFRelease(d);
    }
    // Base64 mutations: random characters inserted into <data> must never corrupt heap.
    std::string b64bad = "<plist version=\"1.0\"><data>QUJDRA==</data></plist>";
    size_t bpos = b64bad.find("QUJDRA==");
    b64bad[bpos + (size_t)(iter % 8)] = (char)('A' + (iter % 26));
    CFDataRef d = bytes_of(b64bad);
    CFPropertyListRef p = parse_plist_data(d, kCFPropertyListImmutable);
    if (p) CFRelease(p);
    CFRelease(d);

    // Percent-decoding invalid hex / truncated UTF-8 sequences.
    const char *pct_cases[] = {"%", "%%", "%A", "%GG", "%C0%80", "%E0%80%80", "%F4%90%80%80", "%ED%A0%80", "%%%20", "%20%ZZ"};
    CFStringRef none = str("");
    for (const char *pc : pct_cases) {
        CFStringRef ps = str(pc);
        CFStringRef dec = CFURLCreateStringByReplacingPercentEscapesUsingEncoding(nullptr, ps, none, kCFStringEncodingUTF8);
        if (dec) {
            CFRelease(dec);
        } else {
            // If decode rejected invalid input, re-encoding result cannot crash either.
            CFStringRef re = CFURLCreateStringByAddingPercentEscapes(nullptr, ps, nullptr, nullptr, kCFStringEncodingUTF8);
            if (re) CFRelease(re);
        }
        CFRelease(ps);
    }
    CFRelease(none);

    // Plist containing unsupported objects and non-XML chars fails serialization cleanly.
    CFMutableArrayRef bad_arr = CFArrayCreateMutable(nullptr, 2, &kCFTypeArrayCallBacks);
    UniChar bad_u[1] = {0x0001};
    CFStringRef bad_s = CFStringCreateWithCharacters(nullptr, bad_u, 1);
    CHECK(bad_arr && bad_s);
    CFArrayAppendValue(bad_arr, bad_s);
    CHECK(CFPropertyListCreateXMLData(nullptr, bad_arr) == nullptr);
    CHECK(CFPropertyListIsValid(bad_arr, kCFPropertyListXMLFormat_v1_0)); // type-valid, but XML char-invalid
    CFArrayRemoveAllValues(bad_arr);
    CFRelease(bad_arr);
    CFRelease(bad_s);
}

static void *predef_worker(void *arg)
{
    (void)arg;
    for (int i = 0; i < 200; ++i) {
        CFCharacterSetRef s = CFCharacterSetGetPredefined(kCFCharacterSetLetter);
        if (!s || !CFCharacterSetIsCharacterMember(s, 'A'))
            return (void *)1;
    }
    return nullptr;
}

int main(void)
{
    xmlSetExternalEntityLoader(reject_external_loader);
    xmlInitParser();

    // Exercise predefined lazy init concurrently from 4 host threads.
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i)
        CHECK(pthread_create(&threads[i], nullptr, predef_worker, nullptr) == 0);
    for (int i = 0; i < 4; ++i) {
        void *ret = nullptr;
        CHECK(pthread_join(threads[i], &ret) == 0 && ret == nullptr);
    }

    for (int iter = 0; iter < 600; ++iter) {
        run_plist_roundtrip_iter(iter);
        run_url_charset_iter(iter);
        run_negative_stress_iter(iter);
    }

    // Specific external entity document: rejected before any external loader call.
    const char *xxe = "<?xml version=\"1.0\"?><!DOCTYPE plist [<!ENTITY x SYSTEM \"file:///etc/passwd\">]><plist version=\"1.0\"><string>&x;</string></plist>";
    CFDataRef xd = bytes_of(xxe);
    CFStringRef errstr = nullptr;
    CFPropertyListRef xp = CFPropertyListCreateFromXMLData(nullptr, xd, 0, &errstr);
    CHECK(xp == nullptr);
    if (errstr) {
        CHECK(CFGetTypeID(errstr) == CFStringGetTypeID());
        CFRelease(errstr);
    }
    CFRelease(xd);

    // External DTD via SYSTEM file URI: never loaded because no DTDLOAD and NONET + loader.
    const char *extdtd = "<?xml version=\"1.0\"?><!DOCTYPE plist SYSTEM \"file:///etc/passwd\"><plist version=\"1.0\"><string>ok</string></plist>";
    CFDataRef ed = bytes_of(extdtd);
    CFPropertyListRef ep = CFPropertyListCreateFromXMLData(nullptr, ed, 0, nullptr);
    CHECK(ep != nullptr);
    CFRelease(ep);
    CFRelease(ed);

    CHECK(external_entity_load_calls == 0);
    std::printf("HOST_STRESS_OK iterations=600 external_entity_loads=%d\n", external_entity_load_calls);
    xmlCleanupParser();
    return 0;
}
