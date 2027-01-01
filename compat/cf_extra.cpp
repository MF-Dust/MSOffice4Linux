#include "cf_extra.h"
extern "C" {
#include "cf_internal.h"
}

#include <libxml/parser.h>
#include <libxml/tree.h>
#include <unicode/uchar.h>
#include <unicode/unorm2.h>
#include <unicode/utypes.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <inttypes.h>
#include <locale.h>
#include <memory>
#include <new>
#include <pthread.h>
#include <string>
#include <utility>
#include <vector>

namespace {
// Custom private registry kind using an unoccupied value inside the C++ enum
// range. cf_object.c compares obj->kind as an integer and returns it from
// CFGetTypeID; CFEqual/CFHash fall back to identity for this kind.
// Value 29 is one past CG_LAYER (28) and inside the C++ enum value domain
// [0, 31], so C++ enum casts/UBSan are valid and no named cf_kind collides.
constexpr enum cf_kind kind_char_set = (enum cf_kind)29;

using Range = std::pair<uint32_t, uint32_t>;

struct char_set_object {
    struct cf_object base;
    std::vector<Range> *ranges;
};

struct CFRef {
    CFTypeRef p = nullptr;
    CFRef() = default;
    explicit CFRef(CFTypeRef v) : p(v) {}
    ~CFRef() { if (p) CFRelease(p); }
    CFRef(const CFRef &) = delete;
    CFRef &operator=(const CFRef &) = delete;
    CFRef(CFRef &&o) noexcept : p(o.p) { o.p = nullptr; }
    CFRef &operator=(CFRef &&o) noexcept {
        if (this != &o) {
            if (p) CFRelease(p);
            p = o.p;
            o.p = nullptr;
        }
        return *this;
    }
    void reset(CFTypeRef v = nullptr) {
        if (p) CFRelease(p);
        p = v;
    }
    CFTypeRef release() {
        CFTypeRef v = p;
        p = nullptr;
        return v;
    }
    explicit operator bool() const { return p != nullptr; }
};

struct XmlDocGuard {
    xmlDocPtr p = nullptr;
    ~XmlDocGuard() { if (p) xmlFreeDoc(p); }
};

struct XmlCharGuard {
    xmlChar *p = nullptr;
    ~XmlCharGuard() { if (p) xmlFree(p); }
};

struct CLocaleGuard {
    locale_t loc;
    locale_t prev;
    CLocaleGuard() : loc(newlocale(LC_NUMERIC_MASK, "C", (locale_t)0)), prev(loc ? uselocale(loc) : (locale_t)0) {}
    ~CLocaleGuard() {
        if (loc) {
            uselocale(prev);
            freelocale(loc);
        }
    }
};

static CFStringRef as_string(CFTypeRef s)
{
    return cf_lookup(s, CF_STRING, false) ? (CFStringRef)s : nullptr;
}

static char_set_object *as_char_set(CFCharacterSetRef s)
{
    return (char_set_object *)cf_lookup(s, kind_char_set, false);
}

static void finalize_char_set(void *ptr)
{
    auto *obj = (char_set_object *)ptr;
    delete obj->ranges;
    obj->ranges = nullptr;
}

static bool intervals_contain(const std::vector<Range> &v, uint32_t cp)
{
    size_t lo = 0, hi = v.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (v[mid].second < cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < v.size() && v[lo].first <= cp;
}

static bool char_set_member(char_set_object *set, uint32_t cp)
{
    return set && cp <= 0x10ffff && intervals_contain(*set->ranges, cp);
}

static char_set_object *create_char_set(CFAllocatorRef alloc, std::vector<Range> &&ranges)
{
    void *mem = CFAllocatorAllocate(alloc, sizeof(char_set_object), 0);
    if (!mem)
        return nullptr;
    auto *obj = new (mem) char_set_object();
    obj->ranges = new (std::nothrow) std::vector<Range>(std::move(ranges));
    if (!obj->ranges) {
        obj->~char_set_object();
        CFAllocatorDeallocate(alloc, mem);
        return nullptr;
    }
    cf_publish(&obj->base, kind_char_set, finalize_char_set);
    return obj;
}

static std::vector<Range> make_inverted(const std::vector<Range> &src)
{
    std::vector<Range> out;
    uint64_t next = 0;
    for (const Range &r : src) {
        if (r.first > next)
            out.emplace_back((uint32_t)next, r.first - 1);
        next = (uint64_t)r.second + 1;
        if (next > 0x10ffffULL)
            break;
    }
    if (next <= 0x10ffffULL)
        out.emplace_back((uint32_t)next, 0x10ffff);
    return out;
}

// --- URL percent coding ---

static bool is_url_legal_char(UniChar ch)
{
    if (ch >= 'a' && ch <= 'z') return true;
    if (ch >= 'A' && ch <= 'Z') return true;
    if (ch >= '0' && ch <= '9') return true;
    // Exact VALID set from CF's sURLValidCharacters table (RFC 2396 legal set).
    return ch < 128 && std::strchr("!$&'()*+,-./:;=?@_~", (char)ch) != nullptr;
}

static bool string_has_unit(CFStringRef s, UniChar ch)
{
    const UniChar *u = CFStringGetCharactersPtr(s);
    CFIndex n = CFStringGetLength(s);
    for (CFIndex i = 0; i < n; ++i)
        if (u[i] == ch)
            return true;
    return false;
}

static uint32_t decode_unit_at(const UniChar *u, CFIndex n, CFIndex &i)
{
    uint32_t c = u[i];
    if (c >= 0xd800 && c <= 0xdbff && i + 1 < n && u[i + 1] >= 0xdc00 && u[i + 1] <= 0xdfff) {
        c = 0x10000 + ((c - 0xd800) << 10) + (u[i + 1] - 0xdc00);
        i += 2;
    } else {
        ++i;
    }
    return c;
}

static bool string_has_code_point(CFStringRef s, uint32_t cp)
{
    const UniChar *u = CFStringGetCharactersPtr(s);
    CFIndex n = CFStringGetLength(s), i = 0;
    while (i < n)
        if (decode_unit_at(u, n, i) == cp)
            return true;
    return false;
}

static void append_code_point_units(std::vector<UniChar> &out, uint32_t cp)
{
    if (cp <= 0xffff) {
        out.push_back((UniChar)cp);
    } else {
        cp -= 0x10000;
        out.push_back((UniChar)(0xd800 + (cp >> 10)));
        out.push_back((UniChar)(0xdc00 + (cp & 0x3ff)));
    }
}

static bool encode_units(const UniChar *units, CFIndex count, CFStringEncoding encoding,
                         UInt8 *buf, CFIndex cap, CFIndex &used)
{
    switch (encoding) {
    case kCFStringEncodingUTF16:
    case kCFStringEncodingUTF16BE:
    case kCFStringEncodingUTF16LE:
    case kCFStringEncodingUTF8:
    case kCFStringEncodingASCII:
    case kCFStringEncodingISOLatin1:
    case kCFStringEncodingMacRoman:
        break;
    default:
        return false;
    }
    CFRef tmp(CFStringCreateWithCharacters(nullptr, units, count));
    if (!tmp)
        return false;
    CFIndex consumed = CFStringGetBytes((CFStringRef)tmp.p, CFRangeMake(0, count), encoding, 0,
                                        false, buf, cap, &used);
    return consumed == count && used > 0;
}

static void append_hex_escape(std::vector<UniChar> &out, UInt8 byte)
{
    static const char hex[] = "0123456789ABCDEF";
    out.push_back('%');
    out.push_back((UniChar)hex[byte >> 4]);
    out.push_back((UniChar)hex[byte & 15]);
}

// Strict RFC 3629 UTF-8 decoding of percent-escape byte runs. Returns false on
// any invalid, overlong or surrogate sequence or truncated tail.
static bool decode_utf8_strict(const std::vector<UInt8> &in, std::vector<uint32_t> &scalars,
                              std::vector<size_t> &byte_offsets)
{
    size_t i = 0;
    while (i < in.size()) {
        byte_offsets.push_back(i);
        UInt8 b0 = in[i];
        uint32_t cp;
        size_t len;
        if (b0 < 0x80) { cp = b0; len = 1; }
        else if ((b0 & 0xe0) == 0xc0) { cp = b0 & 0x1f; len = 2; if (b0 < 0xc2) return false; }
        else if ((b0 & 0xf0) == 0xe0) { cp = b0 & 0x0f; len = 3; }
        else if ((b0 & 0xf8) == 0xf0) { cp = b0 & 0x07; len = 4; if (b0 > 0xf4) return false; }
        else return false;
        if (i + len > in.size())
            return false;
        for (size_t j = 1; j < len; ++j) {
            UInt8 bj = in[i + j];
            if ((bj & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (bj & 0x3f);
        }
        if ((len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff)
            return false;
        scalars.push_back(cp);
        i += len;
    }
    byte_offsets.push_back(in.size());
    return true;
}

// --- XML Property List helpers ---

static bool xml_char_allowed(uint32_t cp)
{
    return cp == 0x9 || cp == 0xa || cp == 0xd ||
           (cp >= 0x20 && cp <= 0xd7ff) || (cp >= 0xe000 && cp <= 0xfffd) ||
           (cp >= 0x10000 && cp <= 0x10ffff);
}

static void append_utf8(std::string &out, uint32_t cp)
{
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xc0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3f)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xe0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back((char)(0x80 | (cp & 0x3f)));
    } else {
        out.push_back((char)(0xf0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back((char)(0x80 | (cp & 0x3f)));
    }
}

static bool append_escaped_xml_string(CFStringRef s, std::string &out)
{
    const UniChar *u = CFStringGetCharactersPtr(s);
    CFIndex n = CFStringGetLength(s), i = 0;
    while (i < n) {
        uint32_t cp = u[i];
        if (cp >= 0xd800 && cp <= 0xdbff && i + 1 < n && u[i + 1] >= 0xdc00 && u[i + 1] <= 0xdfff) {
            cp = 0x10000 + ((cp - 0xd800) << 10) + (u[i + 1] - 0xdc00);
            i += 2;
        } else {
            ++i;
        }
        if (!xml_char_allowed(cp))
            return false;
        switch (cp) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: append_utf8(out, cp); break;
        }
    }
    return true;
}

static const char b64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void base64_encode(const UInt8 *bytes, CFIndex length, std::string &out)
{
    for (CFIndex i = 0; i < length; i += 3) {
        uint32_t v = (uint32_t)bytes[i] << 16;
        if (i + 1 < length) v |= (uint32_t)bytes[i + 1] << 8;
        if (i + 2 < length) v |= (uint32_t)bytes[i + 2];
        out.push_back(b64_chars[(v >> 18) & 63]);
        out.push_back(b64_chars[(v >> 12) & 63]);
        out.push_back(i + 1 < length ? b64_chars[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < length ? b64_chars[v & 63] : '=');
    }
}

static int b64_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool base64_decode(const std::string &text, std::vector<UInt8> &out)
{
    std::string clean;
    clean.reserve(text.size());
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        clean.push_back(c);
    }
    if (clean.empty())
        return true;
    if (clean.size() % 4 != 0)
        return false;
    for (size_t i = 0; i < clean.size(); i += 4) {
        bool last = i + 4 == clean.size();
        int a = b64_value(clean[i]), b = b64_value(clean[i + 1]);
        if (a < 0 || b < 0)
            return false;
        char c2 = clean[i + 2], c3 = clean[i + 3];
        if (c2 == '=') {
            if (c3 != '=' || !last || (b & 0x0f) != 0)
                return false;
            out.push_back((UInt8)((a << 2) | (b >> 4)));
        } else {
            int c = b64_value(c2);
            if (c < 0)
                return false;
            out.push_back((UInt8)((a << 2) | (b >> 4)));
            if (c3 == '=') {
                if (!last || (c & 0x03) != 0)
                    return false;
                out.push_back((UInt8)((b << 4) | (c >> 2)));
            } else {
                int d = b64_value(c3);
                if (d < 0)
                    return false;
                out.push_back((UInt8)((b << 4) | (c >> 2)));
                out.push_back((UInt8)((c << 6) | d));
            }
        }
    }
    return true;
}

static bool is_ascii_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static std::string trim_ascii(const std::string &s)
{
    size_t b = 0, e = s.size();
    while (b < e && is_ascii_space(s[b])) ++b;
    while (e > b && is_ascii_space(s[e - 1])) --e;
    return s.substr(b, e - b);
}

static bool parse_fixed_digits(const std::string &s, size_t pos, size_t count, int &out)
{
    int v = 0;
    for (size_t i = 0; i < count; ++i) {
        char c = s[pos + i];
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}

static bool parse_plist_date(const std::string &raw, double &abs_time)
{
    std::string s = trim_ascii(raw);
    if (s.size() < 20 || s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':')
        return false;
    int year, month, day, hour, minute, second;
    if (!parse_fixed_digits(s, 0, 4, year) || !parse_fixed_digits(s, 5, 2, month) ||
        !parse_fixed_digits(s, 8, 2, day) || !parse_fixed_digits(s, 11, 2, hour) ||
        !parse_fixed_digits(s, 14, 2, minute) || !parse_fixed_digits(s, 17, 2, second))
        return false;
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 59)
        return false;
    size_t pos = 19;
    double frac = 0;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        size_t start = pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9')
            ++pos;
        if (pos == start)
            return false;
        size_t take = (pos - start) < 9 ? (pos - start) : 9;
        int64_t num = 0;
        double div = 1;
        for (size_t i = 0; i < take; ++i) {
            num = num * 10 + (s[start + i] - '0');
            div *= 10;
        }
        frac = (double)num / div;
    }
    int tz_offset = 0;
    if (pos < s.size() && s[pos] == 'Z') {
        if (pos + 1 != s.size())
            return false;
    } else if (pos + 6 == s.size() && (s[pos] == '+' || s[pos] == '-') && s[pos + 3] == ':') {
        int th, tm;
        if (!parse_fixed_digits(s, pos + 1, 2, th) || !parse_fixed_digits(s, pos + 4, 2, tm) || th > 23 || tm > 59)
            return false;
        tz_offset = th * 3600 + tm * 60;
        if (s[pos] == '-')
            tz_offset = -tz_offset;
    } else {
        return false;
    }
    struct tm t = {};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min = minute;
    t.tm_sec = second;
    time_t epoch = timegm(&t);
    if (t.tm_year != year - 1900 || t.tm_mon != month - 1 || t.tm_mday != day ||
        t.tm_hour != hour || t.tm_min != minute || t.tm_sec != second)
        return false;
    abs_time = (double)epoch - (double)tz_offset + frac - kCFAbsoluteTimeIntervalSince1970;
    return std::isfinite(abs_time);
}

static bool element_children(xmlNode *parent, std::vector<xmlNode *> &out)
{
    for (xmlNode *c = parent->children; c; c = c->next) {
        if (c->type == XML_ELEMENT_NODE) {
            if (c->ns && c->ns->href && c->ns->href[0])
                return false;
            out.push_back(c);
        } else if (c->type == XML_TEXT_NODE || c->type == XML_CDATA_SECTION_NODE) {
            for (xmlChar *p = c->content; p && *p; ++p)
                if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
                    return false;
        } else if (c->type != XML_COMMENT_NODE && c->type != XML_PI_NODE) {
            return false;
        }
    }
    return true;
}

static bool text_of_element(xmlNode *node, std::string &out)
{
    out.clear();
    for (xmlNode *c = node->children; c; c = c->next) {
        if (c->type != XML_TEXT_NODE && c->type != XML_CDATA_SECTION_NODE)
            return false;
        if (c->content)
            out += (const char *)c->content;
    }
    return true;
}

static bool is_elem(xmlNode *node, const char *name)
{
    return node && node->type == XML_ELEMENT_NODE &&
           xmlStrcmp(node->name, BAD_CAST name) == 0 &&
           (!node->ns || !node->ns->href || !node->ns->href[0]);
}

static bool is_decimal_real_syntax(const std::string &s)
{
    size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    size_t digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++digits; }
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++digits; }
    }
    if (!digits)
        return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        size_t exp_start = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        if (i == exp_start)
            return false;
    }
    return i == s.size();
}

static CFTypeRef parse_plist_value(xmlNode *node, CFAllocatorRef alloc, CFOptionFlags options,
                                  int depth, std::string &reason)
{
    if (depth > 100) {
        reason = "property list nesting depth exceeds 100";
        return nullptr;
    }
    if (!node || node->type != XML_ELEMENT_NODE || (node->ns && node->ns->href && node->ns->href[0])) {
        reason = "unexpected XML node in property list";
        return nullptr;
    }
    const bool mut_cont = options != kCFPropertyListImmutable;
    const bool mut_leaves = options == kCFPropertyListMutableContainersAndLeaves;
    const char *name = (const char *)node->name;

    if (std::strcmp(name, "string") == 0) {
        std::string text;
        if (!text_of_element(node, text)) {
            reason = "string contains non-text content";
            return nullptr;
        }
        return CFStringCreateWithBytes(alloc, (const UInt8 *)text.data(), (CFIndex)text.size(),
                                       kCFStringEncodingUTF8, false);
    }
    if (std::strcmp(name, "integer") == 0) {
        std::string raw, s;
        if (!text_of_element(node, raw)) {
            reason = "integer contains non-text content";
            return nullptr;
        }
        s = trim_ascii(raw);
        size_t i = 0;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        size_t first_digit = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        if (i != s.size() || i == first_digit) {
            reason = "invalid integer value";
            return nullptr;
        }
        errno = 0;
        char *end = nullptr;
        long long v = std::strtoll(s.c_str(), &end, 10);
        if (errno == ERANGE || !end || *end != 0) {
            reason = "integer out of range";
            return nullptr;
        }
        int64_t v64 = (int64_t)v;
        return CFNumberCreate(alloc, kCFNumberSInt64Type, &v64);
    }
    if (std::strcmp(name, "real") == 0) {
        std::string raw;
        if (!text_of_element(node, raw)) {
            reason = "real contains non-text content";
            return nullptr;
        }
        std::string s = trim_ascii(raw);
        if (!is_decimal_real_syntax(s)) {
            reason = "invalid real syntax";
            return nullptr;
        }
        CLocaleGuard locale;
        char *end = nullptr;
        double d = std::strtod(s.c_str(), &end);
        if (!end || *end != 0 || !std::isfinite(d)) {
            reason = "real out of range or non-finite";
            return nullptr;
        }
        return CFNumberCreate(alloc, kCFNumberFloat64Type, &d);
    }
    if (std::strcmp(name, "true") == 0 || std::strcmp(name, "false") == 0) {
        std::vector<xmlNode *> children;
        if (!element_children(node, children) || !children.empty()) {
            reason = "boolean element has content";
            return nullptr;
        }
        bool is_true = std::strcmp(name, "true") == 0;
        return (CFTypeRef)CFRetain(is_true ? kCFBooleanTrue : kCFBooleanFalse);
    }
    if (std::strcmp(name, "data") == 0) {
        std::string text;
        if (!text_of_element(node, text)) {
            reason = "data contains non-text content";
            return nullptr;
        }
        std::vector<UInt8> bytes;
        if (!base64_decode(text, bytes)) {
            reason = "invalid base64 data";
            return nullptr;
        }
        if (mut_leaves) {
            CFMutableDataRef m = CFDataCreateMutable(alloc, 0);
            if (!m)
                return nullptr;
            if (!bytes.empty())
                CFDataAppendBytes(m, bytes.data(), (CFIndex)bytes.size());
            if (CFDataGetLength(m) != (CFIndex)bytes.size()) {
                CFRelease(m);
                return nullptr;
            }
            return m;
        }
        return CFDataCreate(alloc, bytes.empty() ? nullptr : bytes.data(), (CFIndex)bytes.size());
    }
    if (std::strcmp(name, "date") == 0) {
        std::string text;
        if (!text_of_element(node, text)) {
            reason = "date contains non-text content";
            return nullptr;
        }
        double abs_time = 0;
        if (!parse_plist_date(text, abs_time)) {
            reason = "invalid ISO-8601 date";
            return nullptr;
        }
        return CFDateCreate(alloc, abs_time);
    }
    if (std::strcmp(name, "array") == 0) {
        std::vector<xmlNode *> children;
        if (!element_children(node, children)) {
            reason = "array has invalid child content";
            return nullptr;
        }
        CFMutableArrayRef arr = CFArrayCreateMutable(alloc, (CFIndex)children.size(), &kCFTypeArrayCallBacks);
        if (!arr)
            return nullptr;
        bool ok = true;
        for (xmlNode *child : children) {
            CFRef item(parse_plist_value(child, alloc, options, depth + 1, reason));
            if (!item) { ok = false; break; }
            CFIndex before = CFArrayGetCount(arr);
            CFArrayAppendValue(arr, item.p);
            if (CFArrayGetCount(arr) != before + 1) { ok = false; break; }
        }
        if (!ok) {
            CFRelease(arr);
            return nullptr;
        }
        if (mut_cont)
            return arr;
        CFArrayRef immutable = CFArrayCreateCopy(alloc, arr);
        CFRelease(arr);
        return immutable;
    }
    if (std::strcmp(name, "dict") == 0) {
        std::vector<xmlNode *> children;
        if (!element_children(node, children) || children.size() % 2 != 0) {
            reason = "dict has odd or invalid child sequence";
            return nullptr;
        }
        CFMutableDictionaryRef d = CFDictionaryCreateMutable(alloc, (CFIndex)(children.size() / 2),
                                                              &kCFTypeDictionaryKeyCallBacks,
                                                              &kCFTypeDictionaryValueCallBacks);
        if (!d)
            return nullptr;
        bool ok = true;
        for (size_t i = 0; ok && i < children.size(); i += 2) {
            if (!is_elem(children[i], "key")) {
                reason = "dict entry without a key element";
                ok = false;
                break;
            }
            std::string key_text;
            if (!text_of_element(children[i], key_text)) {
                reason = "key contains non-text content";
                ok = false;
                break;
            }
            CFRef key(CFStringCreateWithBytes(alloc, (const UInt8 *)key_text.data(),
                                              (CFIndex)key_text.size(), kCFStringEncodingUTF8, false));
            CFRef val(parse_plist_value(children[i + 1], alloc, options, depth + 1, reason));
            if (!key || !val) {
                if (reason.empty())
                    reason = "failed to construct dict entry";
                ok = false;
                break;
            }
            CFDictionarySetValue(d, key.p, val.p);
            if (!CFDictionaryGetValue(d, key.p))
                ok = false;
        }
        if (!ok) {
            CFRelease(d);
            return nullptr;
        }
        if (mut_cont)
            return d;
        CFDictionaryRef immutable = CFDictionaryCreateCopy(alloc, d);
        CFRelease(d);
        return immutable;
    }
    reason = "unsupported property list element tag";
    return nullptr;
}

static bool contains_ci_entity_decl(const UInt8 *bytes, CFIndex length)
{
    static const char needle[] = "<!entity";
    const size_t nlen = sizeof(needle) - 1;
    for (CFIndex i = 0; i + (CFIndex)nlen <= length; ++i) {
        size_t j = 0;
        for (; j < nlen; ++j) {
            char c = (char)bytes[i + j];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != needle[j]) break;
        }
        if (j == nlen)
            return true;
    }
    return false;
}

static CFPropertyListRef parse_xml_plist(CFAllocatorRef alloc, const UInt8 *bytes, CFIndex size,
                                        CFOptionFlags options, std::string &reason)
{
    reason.clear();
    if (!bytes || size <= 0 || size > 64 * 1024 * 1024) {
        reason = "empty or oversized XML input";
        return nullptr;
    }
    if (std::memchr(bytes, 0, (size_t)size)) {
        reason = "embedded NUL byte in XML";
        return nullptr;
    }
    if (contains_ci_entity_decl(bytes, size)) {
        reason = "ENTITY declarations are forbidden";
        return nullptr;
    }
    XmlDocGuard doc{xmlReadMemory((const char *)bytes, (int)size, nullptr, nullptr,
                                  XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING)};
    if (!doc.p) {
        reason = "malformed XML";
        return nullptr;
    }
    if (doc.p->intSubset && doc.p->intSubset->children) {
        reason = "internal DTD subset declarations are forbidden";
        return nullptr;
    }
    xmlNode *root = xmlDocGetRootElement(doc.p);
    if (!is_elem(root, "plist")) {
        reason = "root element is not plist";
        return nullptr;
    }
    XmlCharGuard version{xmlGetProp(root, BAD_CAST "version")};
    if (!version.p || xmlStrcmp(version.p, BAD_CAST "1.0") != 0) {
        reason = "plist version must be 1.0";
        return nullptr;
    }
    std::vector<xmlNode *> top;
    if (!element_children(root, top) || top.size() != 1) {
        reason = "plist must wrap exactly one value";
        return nullptr;
    }
    CFTypeRef value = parse_plist_value(top[0], alloc, options, 1, reason);
    if (!value && reason.empty())
        reason = "failed to parse property list value";
    return (CFPropertyListRef)value;
}

static bool valid_mutability(CFOptionFlags options)
{
    return options == kCFPropertyListImmutable || options == kCFPropertyListMutableContainers ||
           options == kCFPropertyListMutableContainersAndLeaves;
}

static bool is_valid_plist_rec(CFTypeRef value, CFPropertyListFormat format,
                               std::vector<CFTypeRef> &stack)
{
    if (!value || stack.size() >= 100)
        return false;
    if (cf_lookup(value, CF_STRING, false) || cf_lookup(value, CF_DATA, false))
        return true;
    if (format != kCFPropertyListOpenStepFormat &&
        (cf_lookup(value, CF_BOOLEAN, false) || cf_lookup(value, CF_NUMBER, false) ||
         cf_lookup(value, CF_DATE, false)))
        return true;

    bool is_array = cf_lookup(value, CF_ARRAY, false) != nullptr;
    bool is_dict = !is_array && cf_lookup(value, CF_DICTIONARY, false) != nullptr;
    if (!is_array && !is_dict)
        return false;
    if (std::find(stack.begin(), stack.end(), value) != stack.end())
        return false;
    stack.push_back(value);

    bool ok = true;
    if (is_array) {
        CFIndex count = CFArrayGetCount((CFArrayRef)value);
        for (CFIndex i = 0; ok && i < count; ++i)
            ok = is_valid_plist_rec(CFArrayGetValueAtIndex((CFArrayRef)value, i), format, stack);
    } else {
        CFIndex count = CFDictionaryGetCount((CFDictionaryRef)value);
        std::vector<const void *> keys((size_t)count), vals((size_t)count);
        if (count) {
            CFDictionaryGetKeysAndValues((CFDictionaryRef)value, keys.data(), vals.data());
            for (CFIndex i = 0; ok && i < count; ++i)
                ok = keys[i] && vals[i] && as_string(keys[i]) &&
                     is_valid_plist_rec(vals[i], format, stack);
        }
    }
    stack.pop_back();
    return ok;
}

static bool serialize_plist_value(CFTypeRef value, std::string &out, int depth,
                                  std::vector<CFTypeRef> &stack)
{
    if (!value || depth > 100)
        return false;
    std::string pad((size_t)depth * 2, ' ');
    std::string child_pad = pad + "  ";

    if (as_string(value)) {
        out += pad + "<string>";
        if (!append_escaped_xml_string((CFStringRef)value, out))
            return false;
        out += "</string>\n";
        return true;
    }
    if (cf_lookup(value, CF_DATA, false)) {
        out += pad + "<data>";
        CFIndex length = CFDataGetLength((CFDataRef)value);
        base64_encode(CFDataGetBytePtr((CFDataRef)value), length, out);
        out += "</data>\n";
        return true;
    }
    if (cf_lookup(value, CF_BOOLEAN, false)) {
        out += pad;
        out += CFBooleanGetValue((CFBooleanRef)value) ? "<true/>\n" : "<false/>\n";
        return true;
    }
    if (cf_lookup(value, CF_NUMBER, false)) {
        char num[64];
        const char *tag;
        if (CFNumberIsFloatType((CFNumberRef)value)) {
            double d = 0;
            if (!CFNumberGetValue((CFNumberRef)value, kCFNumberFloat64Type, &d) || !std::isfinite(d))
                return false;
            CLocaleGuard locale;
            std::snprintf(num, sizeof(num), "%.17g", d);
            tag = "real";
        } else {
            int64_t v = 0;
            if (!CFNumberGetValue((CFNumberRef)value, kCFNumberSInt64Type, &v))
                return false;
            std::snprintf(num, sizeof(num), "%" PRId64, v);
            tag = "integer";
        }
        out += pad + "<";
        out += tag;
        out += ">";
        out += num;
        out += "</";
        out += tag;
        out += ">\n";
        return true;
    }
    if (cf_lookup(value, CF_DATE, false)) {
        double t = CFDateGetAbsoluteTime((CFDateRef)value);
        if (!std::isfinite(t))
            return false;
        double unix_t = t + kCFAbsoluteTimeIntervalSince1970;
        if (unix_t < -62135596800.0 || unix_t >= 253402300800.0)
            return false;
        time_t secs = (time_t)std::floor(unix_t);
        struct tm tmv;
        if (!gmtime_r(&secs, &tmv))
            return false;
        char datebuf[64];
        std::snprintf(datebuf, sizeof(datebuf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                      tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                      tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
        out += pad + "<date>";
        out += datebuf;
        out += "</date>\n";
        return true;
    }

    bool is_array = cf_lookup(value, CF_ARRAY, false) != nullptr;
    bool is_dict = !is_array && cf_lookup(value, CF_DICTIONARY, false) != nullptr;
    if (!is_array && !is_dict)
        return false;
    if (std::find(stack.begin(), stack.end(), value) != stack.end())
        return false;
    stack.push_back(value);

    bool ok = true;
    if (is_array) {
        out += pad + "<array>\n";
        CFIndex count = CFArrayGetCount((CFArrayRef)value);
        for (CFIndex i = 0; ok && i < count; ++i)
            ok = serialize_plist_value(CFArrayGetValueAtIndex((CFArrayRef)value, i), out, depth + 1, stack);
        out += pad + "</array>\n";
    } else {
        out += pad + "<dict>\n";
        CFIndex count = CFDictionaryGetCount((CFDictionaryRef)value);
        std::vector<const void *> keys((size_t)count), vals((size_t)count);
        if (count)
            CFDictionaryGetKeysAndValues((CFDictionaryRef)value, keys.data(), vals.data());
        for (CFIndex i = 0; ok && i < count; ++i) {
            if (!as_string(keys[i])) { ok = false; break; }
            out += child_pad + "<key>";
            if (!append_escaped_xml_string((CFStringRef)keys[i], out)) { ok = false; break; }
            out += "</key>\n";
            ok = serialize_plist_value(vals[i], out, depth + 1, stack);
        }
        out += pad + "</dict>\n";
    }
    stack.pop_back();
    return ok;
}

static bool predefined_predicate(CFCharacterSetPredefinedSet id, uint32_t cp, const UNormalizer2 *nfd)
{
    int8_t cat = u_charType((UChar32)cp);
    uint32_t mask = U_GET_GC_MASK((UChar32)cp);
    switch (id) {
    case kCFCharacterSetControl:
        return cat == U_CONTROL_CHAR || cat == U_FORMAT_CHAR;
    case kCFCharacterSetWhitespace:
        return cat == U_SPACE_SEPARATOR || cp == 0x9;
    case kCFCharacterSetWhitespaceAndNewline:
        return (mask & U_GC_Z_MASK) != 0 || (cp >= 0xa && cp <= 0xd) || cp == 0x85;
    case kCFCharacterSetDecimalDigit:
        return cat == U_DECIMAL_DIGIT_NUMBER;
    case kCFCharacterSetLetter:
        return (mask & (U_GC_L_MASK | U_GC_M_MASK)) != 0;
    case kCFCharacterSetLowercaseLetter:
        return cat == U_LOWERCASE_LETTER;
    case kCFCharacterSetUppercaseLetter:
        return cat == U_UPPERCASE_LETTER || cat == U_TITLECASE_LETTER;
    case kCFCharacterSetNonBase:
        return (mask & U_GC_M_MASK) != 0;
    case kCFCharacterSetDecomposable: {
        UChar buf[32];
        UErrorCode err = U_ZERO_ERROR;
        return unorm2_getDecomposition(nfd, (UChar32)cp, buf, 32, &err) >= 0;
    }
    case kCFCharacterSetAlphaNumeric:
        return (mask & (U_GC_L_MASK | U_GC_M_MASK | U_GC_N_MASK)) != 0;
    case kCFCharacterSetPunctuation:
        return (mask & U_GC_P_MASK) != 0;
    case kCFCharacterSetCapitalizedLetter:
        return cat == U_TITLECASE_LETTER;
    case kCFCharacterSetSymbol:
        return (mask & U_GC_S_MASK) != 0;
    case kCFCharacterSetNewline:
        return (cp >= 0xa && cp <= 0xd) || cp == 0x85 || cp == 0x2028 || cp == 0x2029;
    default:
        return false;
    }
}

} // namespace

namespace cf_extra {
extern "C" {

CFStringRef CFURLCreateStringByAddingPercentEscapes(CFAllocatorRef allocator, CFStringRef originalString,
                                                   CFStringRef charactersToLeaveUnescaped,
                                                   CFStringRef legalURLCharactersToBeEscaped,
                                                   CFStringEncoding encoding)
{
    if (!as_string(originalString))
        return nullptr;
    if (charactersToLeaveUnescaped && !as_string(charactersToLeaveUnescaped))
        return nullptr;
    if (legalURLCharactersToBeEscaped && !as_string(legalURLCharactersToBeEscaped))
        return nullptr;

    const UniChar *u = CFStringGetCharactersPtr(originalString);
    CFIndex n = CFStringGetLength(originalString);
    std::vector<UniChar> out;
    out.reserve((size_t)n);

    for (CFIndex i = 0; i < n;) {
        UniChar ch = u[i];
        bool should_escape = !is_url_legal_char(ch);
        if (should_escape) {
            if (charactersToLeaveUnescaped && string_has_unit(charactersToLeaveUnescaped, ch))
                should_escape = false;
        } else if (legalURLCharactersToBeEscaped && string_has_unit(legalURLCharactersToBeEscaped, ch)) {
            should_escape = true;
        }
        if (!should_escape) {
            out.push_back(ch);
            ++i;
            continue;
        }
        CFIndex span = 1;
        if (encoding == kCFStringEncodingUTF8 && ch >= 0xd800 && ch <= 0xdbff &&
            i + 1 < n && u[i + 1] >= 0xdc00 && u[i + 1] <= 0xdfff)
            span = 2;
        UInt8 bytes[16];
        CFIndex used = 0;
        if (!encode_units(u + i, span, encoding, bytes, sizeof(bytes), used))
            return nullptr;
        for (CFIndex j = 0; j < used; ++j)
            append_hex_escape(out, bytes[j]);
        i += span;
    }
    return CFStringCreateWithCharacters(allocator, out.empty() ? nullptr : out.data(), (CFIndex)out.size());
}

CFStringRef CFURLCreateStringByReplacingPercentEscapesUsingEncoding(CFAllocatorRef allocator,
                                                                   CFStringRef origString,
                                                                   CFStringRef charsToLeaveEscaped,
                                                                   CFStringEncoding encoding)
{
    if (!as_string(origString))
        return nullptr;
    if (charsToLeaveEscaped && !as_string(charsToLeaveEscaped))
        return nullptr;
    if (!charsToLeaveEscaped)
        return CFStringCreateCopy(allocator, origString);

    const UniChar *u = CFStringGetCharactersPtr(origString);
    CFIndex n = CFStringGetLength(origString);
    std::vector<UniChar> out;
    out.reserve((size_t)n);
    const bool escape_all = CFStringGetLength(charsToLeaveEscaped) == 0;

    for (CFIndex i = 0; i < n;) {
        if (u[i] != '%') {
            out.push_back(u[i++]);
            continue;
        }
        std::vector<UInt8> run;
        while (i < n && u[i] == '%') {
            if (i + 2 >= n)
                return nullptr;
            int hi = cf_hex_value(u[i + 1]), lo = cf_hex_value(u[i + 2]);
            if (hi < 0 || lo < 0)
                return nullptr;
            run.push_back((UInt8)(hi * 16 + lo));
            i += 3;
        }
        if (encoding == kCFStringEncodingUTF8) {
            std::vector<uint32_t> scalars;
            std::vector<size_t> offsets;
            if (!decode_utf8_strict(run, scalars, offsets))
                return nullptr;
            for (size_t k = 0; k < scalars.size(); ++k) {
                uint32_t cp = scalars[k];
                if (!escape_all && string_has_code_point(charsToLeaveEscaped, cp)) {
                    for (size_t b = offsets[k]; b < offsets[k + 1]; ++b)
                        append_hex_escape(out, run[b]);
                } else {
                    append_code_point_units(out, cp);
                }
            }
        } else {
            CFRef decoded(CFStringCreateWithBytes(nullptr, run.data(), (CFIndex)run.size(), encoding, false));
            if (!decoded || (run.size() > 0 && CFStringGetLength((CFStringRef)decoded.p) == 0))
                return nullptr;
            const UniChar *du = CFStringGetCharactersPtr((CFStringRef)decoded.p);
            CFIndex dn = CFStringGetLength((CFStringRef)decoded.p);
            CFIndex pos = 0;
            while (pos < dn) {
                CFIndex start = pos;
                uint32_t cp = decode_unit_at(du, dn, pos);
                if (!escape_all && string_has_code_point(charsToLeaveEscaped, cp)) {
                    UInt8 bytes[16];
                    CFIndex used = 0;
                    if (!encode_units(du + start, pos - start, encoding, bytes, sizeof(bytes), used))
                        return nullptr;
                    for (CFIndex j = 0; j < used; ++j)
                        append_hex_escape(out, bytes[j]);
                } else {
                    for (CFIndex j = start; j < pos; ++j)
                        out.push_back(du[j]);
                }
            }
        }
    }
    return CFStringCreateWithCharacters(allocator, out.empty() ? nullptr : out.data(), (CFIndex)out.size());
}

CFStringRef CFURLCreateStringByReplacingPercentEscapes(CFAllocatorRef allocator, CFStringRef originalString,
                                                      CFStringRef charactersToLeaveEscaped)
{
    return CFURLCreateStringByReplacingPercentEscapesUsingEncoding(allocator, originalString,
                                                                  charactersToLeaveEscaped,
                                                                  kCFStringEncodingUTF8);
}

CFURLRef CFURLCreateWithBytes(CFAllocatorRef allocator, const UInt8 *URLBytes, CFIndex length,
                              CFStringEncoding encoding, CFURLRef baseURL)
{
    if (length < 0 || (!URLBytes && length))
        return nullptr;
    CFStringRef str = CFStringCreateWithBytes(allocator, URLBytes, length, encoding, false);
    if (!str)
        return nullptr;
    CFURLRef url = CFURLCreateWithString(allocator, str, baseURL);
    CFRelease(str);
    return url;
}

CFStringRef CFURLCopyStrictPath(CFURLRef anURL, Boolean *isAbsolute)
{
    if (!cf_lookup(anURL, CF_URL, false)) {
        if (isAbsolute)
            *isAbsolute = false;
        return nullptr;
    }
    CFStringRef path = CFURLCopyPath(anURL);
    if (!path || CFStringGetLength(path) == 0) {
        if (path) CFRelease(path);
        if (isAbsolute)
            *isAbsolute = false;
        return nullptr;
    }
    const UniChar *u = CFStringGetCharactersPtr(path);
    CFIndex len = CFStringGetLength(path);
    for (CFIndex i = 0; i < len; ++i) {
        if (u[i] == '?' || u[i] == '#') {
            CFStringRef cut = CFStringCreateWithSubstring(nullptr, path, CFRangeMake(0, i));
            CFRelease(path);
            path = cut;
            if (!path || (len = CFStringGetLength(path)) == 0) {
                if (path) CFRelease(path);
                if (isAbsolute)
                    *isAbsolute = false;
                return nullptr;
            }
            break;
        }
    }
    if (CFStringGetCharacterAtIndex(path, 0) == '/') {
        if (isAbsolute)
            *isAbsolute = true;
        CFStringRef stripped = CFStringCreateWithSubstring(nullptr, path,
                                                           CFRangeMake(1, CFStringGetLength(path) - 1));
        CFRelease(path);
        return stripped;
    }
    if (isAbsolute)
        *isAbsolute = false;
    return path;
}

CFTypeID CFCharacterSetGetTypeID(void)
{
    return (CFTypeID)kind_char_set;
}

CFCharacterSetRef CFCharacterSetCreateWithCharactersInString(CFAllocatorRef alloc, CFStringRef theString)
{
    if (!as_string(theString))
        return nullptr;
    const UniChar *u = CFStringGetCharactersPtr(theString);
    CFIndex n = CFStringGetLength(theString), i = 0;
    std::vector<uint32_t> points;
    points.reserve((size_t)n);
    while (i < n)
        points.push_back(decode_unit_at(u, n, i));
    std::sort(points.begin(), points.end());
    std::vector<Range> ranges;
    for (uint32_t cp : points) {
        if (!ranges.empty() && (ranges.back().second == cp || ranges.back().second + 1 == cp)) {
            if (cp > ranges.back().second)
                ranges.back().second = cp;
        } else {
            ranges.emplace_back(cp, cp);
        }
    }
    return reinterpret_cast<CFCharacterSetRef>(create_char_set(alloc, std::move(ranges)));
}

Boolean CFCharacterSetIsCharacterMember(CFCharacterSetRef theSet, UniChar theChar)
{
    return char_set_member(as_char_set(theSet), (uint32_t)theChar) ? true : false;
}

Boolean CFCharacterSetIsLongCharacterMember(CFCharacterSetRef theSet, UTF32Char theChar)
{
    return char_set_member(as_char_set(theSet), (uint32_t)theChar) ? true : false;
}

CFCharacterSetRef CFCharacterSetCreateInvertedSet(CFAllocatorRef alloc, CFCharacterSetRef theSet)
{
    char_set_object *src = as_char_set(theSet);
    if (!src)
        return nullptr;
    return reinterpret_cast<CFCharacterSetRef>(create_char_set(alloc, make_inverted(*src->ranges)));
}

CFCharacterSetRef CFCharacterSetGetPredefined(CFCharacterSetPredefinedSet theSetIdentifier)
{
    // kCFCharacterSetIllegal (12) has scheme-specific semantics; return NULL rather than guess.
    if (theSetIdentifier < 1 || theSetIdentifier > 15 || theSetIdentifier == kCFCharacterSetIllegal)
        return nullptr;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static CFCharacterSetRef cache[16] = {};
    pthread_mutex_lock(&mu);
    CFCharacterSetRef result = cache[theSetIdentifier];
    if (!result) {
        UErrorCode err = U_ZERO_ERROR;
        const UNormalizer2 *nfd = unorm2_getNFDInstance(&err);
        std::vector<Range> ranges;
        for (uint32_t cp = 0; cp <= 0x10ffff; ++cp) {
            bool member = predefined_predicate(theSetIdentifier, cp, nfd);
            if (member) {
                if (!ranges.empty() && ranges.back().second + 1 == cp)
                    ranges.back().second = cp;
                else
                    ranges.emplace_back(cp, cp);
            }
        }
        char_set_object *obj = create_char_set(nullptr, std::move(ranges));
        if (obj) {
            // Pin one reference for process lifetime so callers may treat the
            // returned instance as CF-owned while our own tests can CFRelease copies.
            cache[theSetIdentifier] = (CFCharacterSetRef)CFRetain(obj);
            result = (CFCharacterSetRef)obj;
        }
    }
    pthread_mutex_unlock(&mu);
    return result;
}

Boolean CFStringFindCharacterFromSet(CFStringRef theString, CFCharacterSetRef theSet, CFRange rangeToSearch,
                                     CFStringCompareFlags searchOptions, CFRange *result)
{
    if (!as_string(theString))
        return false;
    char_set_object *set = as_char_set(theSet);
    if (!set)
        return false;
    if (searchOptions & ~(CFStringCompareFlags)(kCFCompareBackwards | kCFCompareAnchored))
        return false;
    CFIndex slen = CFStringGetLength(theString);
    if (rangeToSearch.location < 0 || rangeToSearch.length <= 0 ||
        rangeToSearch.location > slen || rangeToSearch.length > slen - rangeToSearch.location)
        return false;
    const UniChar *u = CFStringGetCharactersPtr(theString);
    const CFIndex loc = rangeToSearch.location, end = rangeToSearch.location + rangeToSearch.length;
    const bool backwards = (searchOptions & kCFCompareBackwards) != 0;
    const bool anchored = (searchOptions & kCFCompareAnchored) != 0;

    if (!backwards) {
        for (CFIndex i = loc; i < end;) {
            CFIndex start = i;
            uint32_t cp = decode_unit_at(u, end, i);
            bool hit = char_set_member(set, cp);
            if (hit || anchored) {
                if (hit && result)
                    *result = CFRangeMake(start, i - start);
                return hit ? true : false;
            }
        }
    } else {
        CFIndex cursor = end;
        while (cursor > loc) {
            CFIndex last = cursor - 1;
            uint32_t cp = u[last];
            CFIndex start = last;
            if (cp >= 0xdc00 && cp <= 0xdfff && last - 1 >= loc && u[last - 1] >= 0xd800 && u[last - 1] <= 0xdbff) {
                start = last - 1;
                cp = 0x10000 + ((u[start] - 0xd800) << 10) + (cp - 0xdc00);
            }
            bool hit = char_set_member(set, cp);
            if (hit || anchored) {
                if (hit && result)
                    *result = CFRangeMake(start, cursor - start);
                return hit ? true : false;
            }
            if (anchored)
                break;
            cursor = start;
        }
    }
    // Not found: leave *result untouched, matching CFStringFindWithOptions and CF.
    return false;
}

CFPropertyListRef CFPropertyListCreateWithData(CFAllocatorRef allocator, CFDataRef data, CFOptionFlags options,
                                              CFPropertyListFormat *format, CFErrorRef *error)
{
    // Never fabricate a CFError object. Clear caller's slot to NULL on all paths.
    if (error)
        *error = NULL;
    if (!cf_lookup(data, CF_DATA, false) || !valid_mutability(options))
        return NULL;
    CFIndex length = CFDataGetLength(data);
    if (length <= 0 || length > 64 * 1024 * 1024)
        return NULL;
    std::string reason;
    CFPropertyListRef plist = parse_xml_plist(allocator, CFDataGetBytePtr(data), length, options, reason);
    if (!plist)
        return NULL;
    if (format)
        *format = kCFPropertyListXMLFormat_v1_0;
    return plist;
}

CFPropertyListRef CFPropertyListCreateFromXMLData(CFAllocatorRef allocator, CFDataRef xmlData,
                                                  CFOptionFlags mutabilityOption, CFStringRef *errorString)
{
    if (errorString)
        *errorString = NULL;
    if (!cf_lookup(xmlData, CF_DATA, false) || !valid_mutability(mutabilityOption))
        return NULL;
    CFIndex length = CFDataGetLength(xmlData);
    std::string reason;
    CFPropertyListRef plist = parse_xml_plist(allocator, CFDataGetBytePtr(xmlData), length,
                                             mutabilityOption, reason);
    if (!plist) {
        if (errorString) {
            if (reason.empty())
                reason = "invalid XML property list";
            *errorString = CFStringCreateWithCString(allocator, reason.c_str(), kCFStringEncodingASCII);
        }
        return NULL;
    }
    return plist;
}

CFDataRef CFPropertyListCreateXMLData(CFAllocatorRef allocator, CFPropertyListRef propertyList)
{
    return CFPropertyListCreateData(allocator, propertyList, kCFPropertyListXMLFormat_v1_0, 0, NULL);
}

CFDataRef CFPropertyListCreateData(CFAllocatorRef allocator, CFPropertyListRef propertyList,
                                  CFPropertyListFormat format, CFOptionFlags options, CFErrorRef *error)
{
    (void)options; // SDK documents options as unused (callers pass 0).
    if (error)
        *error = NULL;
    if (format != kCFPropertyListXMLFormat_v1_0 || !propertyList)
        return NULL;
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                      "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                      "<plist version=\"1.0\">\n";
    std::vector<CFTypeRef> stack;
    if (!serialize_plist_value((CFTypeRef)propertyList, xml, 1, stack))
        return NULL;
    xml += "</plist>\n";
    if (xml.size() > 64 * 1024 * 1024)
        return NULL;
    return CFDataCreate(allocator, (const UInt8 *)xml.data(), (CFIndex)xml.size());
}

Boolean CFPropertyListIsValid(CFPropertyListRef plist, CFPropertyListFormat format)
{
    if (format != kCFPropertyListOpenStepFormat && format != kCFPropertyListXMLFormat_v1_0 &&
        format != kCFPropertyListBinaryFormat_v1_0)
        return false;
    std::vector<CFTypeRef> stack;
    return is_valid_plist_rec((CFTypeRef)plist, format, stack) ? true : false;
}

} // extern "C"
} // namespace cf_extra
