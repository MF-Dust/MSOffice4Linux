// D20 CoreText prototype: Fontconfig (matching/fallback) -> FreeType (faces/metrics)
// -> HarfBuzz via hb-ft (UTF-16 shaping, glyph clusters/advances) -> ICU (line breaks).
// Coordinates follow Quartz user space (origin bottom-left, y up); CTLine glyph
// positions are relative to the line's baseline origin (0, 0) with advance along +x.
#include "coretext_min.h"
extern "C" {
#include "cf_internal.h"
#include "cgcontext_internal.h"
}
#include <algorithm>
#include <cairo-ft.h>
#include <cairo.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <hb-ft.h>
#include <hb.h>
#include <map>
#include <new>
#include <pthread.h>
#include <string>
#include <unicode/ubrk.h>
#include <unicode/ustring.h>
#include <utility>
#include <vector>

namespace {

pthread_once_t ft_once = PTHREAD_ONCE_INIT;
pthread_mutex_t ft_lib_lock = PTHREAD_MUTEX_INITIALIZER;
FT_Library ft_library = nullptr;
pthread_once_t fc_once = PTHREAD_ONCE_INIT;

void init_ft(void) {
    if (FT_Init_FreeType(&ft_library) != 0)
        ft_library = nullptr;
}

void init_fc(void) { FcInit(); }

void ensure_font_libs(void) {
    pthread_once(&ft_once, init_ft);
    pthread_once(&fc_once, init_fc);
}

struct MutexGuard {
    pthread_mutex_t *m;
    explicit MutexGuard(pthread_mutex_t *mu) : m(mu) { pthread_mutex_lock(m); }
    ~MutexGuard() { pthread_mutex_unlock(m); }
    MutexGuard(const MutexGuard &) = delete;
    MutexGuard &operator=(const MutexGuard &) = delete;
};

std::string cf_to_utf8(CFStringRef s) {
    if (!s || !cf_lookup(s, CF_STRING, false))
        return std::string();
    CFIndex len = CFStringGetLength(s);
    if (len < 0 || len > 16 * 1024 * 1024)
        return std::string();
    std::vector<UniChar> units(static_cast<size_t>(len));
    if (len)
        CFStringGetCharacters(s, CFRangeMake(0, len), units.data());
    std::string out;
    out.resize(static_cast<size_t>(len) * 4 + 8);
    int32_t written = 0;
    UErrorCode err = U_ZERO_ERROR;
    u_strToUTF8(out.data(), static_cast<int32_t>(out.size()), &written,
                reinterpret_cast<const UChar *>(units.data()), static_cast<int32_t>(len), &err);
    if (U_FAILURE(err)) {
        out.clear();
        for (CFIndex i = 0; i < len; ++i) {
            uint32_t c = units[static_cast<size_t>(i)];
            if (c < 0x80) {
                out.push_back(static_cast<char>(c));
            } else if (c < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (c >> 6)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xE0 | (c >> 12)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
        }
        return out;
    }
    out.resize(static_cast<size_t>(written));
    return out;
}

CFStringRef cf_string_from_utf8(const char *bytes) {
    if (!bytes)
        return nullptr;
    return CFStringCreateWithCString(nullptr, bytes, kCFStringEncodingUTF8);
}

bool ci_contains(const std::string &haystack, const std::string &needle) {
    if (needle.empty() || haystack.empty())
        return false;
    auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                          [](char a, char b) {
                              return std::tolower(static_cast<unsigned char>(a)) ==
                                     std::tolower(static_cast<unsigned char>(b));
                          });
    return it != haystack.end();
}

// ---------- CTFont ----------

struct FontImpl {
    std::string requested, family, psname, fullname, path;
    int index = 0;
    bool matched_fallback = false;
    double size = 12.0;
    CGAffineTransform matrix;
    FT_Face face = nullptr;
    pthread_mutex_t lock;
    unsigned units_per_em = 1;

    FontImpl() : matrix(CGAffineTransformMake(1, 0, 0, 1, 0, 0)) {
        pthread_mutex_init(&lock, nullptr);
    }
    ~FontImpl() {
        if (face) {
            MutexGuard lib_guard(&ft_lib_lock);
            FT_Done_Face(face);
        }
        pthread_mutex_destroy(&lock);
    }
};

struct FontObj {
    struct cf_object base;
    FontImpl *impl;
};

void finalize_font(void *p) {
    FontObj *o = static_cast<FontObj *>(p);
    delete o->impl;
    o->impl = nullptr;
}

FontImpl *borrow_font_impl(CTFontRef ref) {
    FontObj *o = static_cast<FontObj *>(cf_lookup(ref, CT_FONT, false));
    return (o && o->impl && o->impl->face) ? o->impl : nullptr;
}

double font_scale(const FontImpl *f) {
    return f->units_per_em ? f->size / static_cast<double>(f->units_per_em) : 0.0;
}

void font_vertical_metrics(const FontImpl *f, double &ascent, double &descent, double &leading) {
    FontImpl *mutable_f = const_cast<FontImpl *>(f);
    MutexGuard guard(&mutable_f->lock);
    double asc = f->face->ascender;
    double desc = f->face->descender < 0 ? -f->face->descender : f->face->descender;
    double line_h = f->face->height;
    double scale = font_scale(f);
    ascent = asc * scale;
    descent = desc * scale;
    double lead = (line_h - asc - desc) * scale;
    leading = lead > 0 ? lead : 0;
    if (ascent <= 0)
        ascent = f->size * 0.8;
}

FT_UInt face_glyph_index(FontImpl *f, uint32_t cp) {
    MutexGuard guard(&f->lock);
    return FT_Get_Char_Index(f->face, cp);
}

CTFontRef create_font_from_pattern(FcPattern *match, const std::string &requested,
                                  double size, const CGAffineTransform *matrix,
                                  bool matched_fallback) {
    if (!match || !ft_library)
        return nullptr;
    FcChar8 *file = nullptr, *family = nullptr, *fullname = nullptr, *psname = nullptr;
    int index = 0;
    if (FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch || !file)
        return nullptr;
    FcPatternGetInteger(match, FC_INDEX, 0, &index);
    FcPatternGetString(match, FC_FAMILY, 0, &family);
    FcPatternGetString(match, FC_FULLNAME, 0, &fullname);
    FcPatternGetString(match, FC_POSTSCRIPT_NAME, 0, &psname);
    if (!family)
        family = file;

    FontObj *o = static_cast<FontObj *>(std::calloc(1, sizeof(FontObj)));
    if (!o)
        return nullptr;
    o->impl = new (std::nothrow) FontImpl();
    if (!o->impl) {
        std::free(o);
        return nullptr;
    }
    FontImpl *f = o->impl;
    f->path = reinterpret_cast<const char *>(file);
    f->index = index;
    f->size = size;
    if (matrix)
        f->matrix = *matrix;
    f->requested = requested;
    f->matched_fallback = matched_fallback;
    f->family = family ? reinterpret_cast<const char *>(family) : requested;
    f->fullname = fullname ? reinterpret_cast<const char *>(fullname) : f->family;
    if (psname) {
        f->psname = reinterpret_cast<const char *>(psname);
    } else {
        f->psname = f->fullname;
        f->psname.erase(std::remove(f->psname.begin(), f->psname.end(), ' '), f->psname.end());
    }
    {
        MutexGuard lib_guard(&ft_lib_lock);
        int ft_err = FT_New_Face(ft_library, f->path.c_str(), index, &f->face);
        if (ft_err != 0 || !f->face) {
            delete f;
            o->impl = nullptr;
            std::free(o);
            return nullptr;
        }
    }
    f->units_per_em = f->face->units_per_EM ? static_cast<unsigned>(f->face->units_per_EM) : 1000u;
    MutexGuard guard(&f->lock);
    FT_Set_Char_Size(f->face, 0, static_cast<FT_F26Dot6>(f->units_per_em * 64), 72, 72);
    cf_publish(&o->base, CT_FONT, finalize_font);
    return reinterpret_cast<CTFontRef>(o);
}

CTFontRef create_named_font(const std::string &name_utf8, double size,
                           const CGAffineTransform *matrix) {
    ensure_font_libs();
    if (!ft_library)
        return nullptr;
    FcPattern *pat = FcPatternCreate();
    if (!pat)
        return nullptr;
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8 *>(name_utf8.c_str()));
    FcPatternAddDouble(pat, FC_SIZE, size);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult result = FcResultNoMatch;
    FcPattern *match = FcFontMatch(nullptr, pat, &result);
    FcPatternDestroy(pat);
    if (!match)
        return nullptr;
    FcChar8 *fam = nullptr, *full = nullptr, *ps = nullptr;
    FcPatternGetString(match, FC_FAMILY, 0, &fam);
    FcPatternGetString(match, FC_FULLNAME, 0, &full);
    FcPatternGetString(match, FC_POSTSCRIPT_NAME, 0, &ps);
    std::string fam_s = fam ? reinterpret_cast<const char *>(fam) : "";
    std::string full_s = full ? reinterpret_cast<const char *>(full) : "";
    std::string ps_s = ps ? reinterpret_cast<const char *>(ps) : "";
    bool matched = ci_contains(fam_s, name_utf8) || ci_contains(full_s, name_utf8) ||
                   ci_contains(ps_s, name_utf8) || ci_contains(name_utf8, fam_s);
    CTFontRef out = create_font_from_pattern(match, name_utf8, size, matrix, !matched);
    FcPatternDestroy(match);
    return out;
}

CTFontRef create_fallback_font(uint32_t cp, double size) {
    ensure_font_libs();
    if (!ft_library)
        return nullptr;
    FcCharSet *cs = FcCharSetCreate();
    if (!cs)
        return nullptr;
    FcCharSetAddChar(cs, static_cast<FcChar32>(cp));
    FcPattern *pat = FcPatternCreate();
    if (!pat) {
        FcCharSetDestroy(cs);
        return nullptr;
    }
    FcPatternAddCharSet(pat, FC_CHARSET, cs);
    FcCharSetDestroy(cs);
    FcPatternAddDouble(pat, FC_SIZE, size);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);

    FcResult sort_result = FcResultNoMatch;
    FcFontSet *set = FcFontSort(nullptr, pat, FcFalse, nullptr, &sort_result);
    FcPatternDestroy(pat);
    if (!set)
        return nullptr;

    CTFontRef out = nullptr;
    int count = set->nfont < 16 ? set->nfont : 16;
    for (int i = 0; i < count && !out; ++i) {
        FcPattern *m = set->fonts[i];
        FcCharSet *mcs = nullptr;
        if (FcPatternGetCharSet(m, FC_CHARSET, 0, &mcs) != FcResultMatch || !mcs ||
            !FcCharSetHasChar(mcs, static_cast<FcChar32>(cp)))
            continue;
        FcChar8 *fam = nullptr;
        std::string fam_s;
        if (FcPatternGetString(m, FC_FAMILY, 0, &fam) == FcResultMatch && fam)
            fam_s = reinterpret_cast<const char *>(fam);
        CTFontRef candidate = create_font_from_pattern(m, fam_s, size, nullptr, false);
        if (candidate) {
            FontImpl *fi = borrow_font_impl(candidate);
            FT_UInt g = fi ? face_glyph_index(fi, cp) : 0;
            if (g != 0)
                out = candidate;
            else
                CFRelease(candidate);
        }
    }
    FcFontSetDestroy(set);
    return out;
}

// ---------- CFAttributedString ----------

struct AttrSpan {
    CFIndex loc, len;
    CFDictionaryRef attrs; // owned (+1) or NULL for empty attribute set
};

struct AttrImpl {
    std::vector<uint16_t> chars;
    std::vector<AttrSpan> spans;
    CFStringRef cached_str = nullptr;
    bool is_mutable = false;
    CFIndex maxLength = 0;
};

struct AttrObj {
    struct cf_object base;
    AttrImpl *impl;
};

void finalize_attr_string(void *p) {
    AttrObj *o = static_cast<AttrObj *>(p);
    AttrImpl *a = o->impl;
    if (a) {
        for (const AttrSpan &s : a->spans)
            if (s.attrs)
                CFRelease(s.attrs);
        if (a->cached_str)
            CFRelease(a->cached_str);
        delete a;
    }
    o->impl = nullptr;
}

AttrObj *attr_from_handle(CFAttributedStringRef ref) {
    AttrObj *o = static_cast<AttrObj *>(cf_lookup(ref, CF_ATTR_STRING, true));
    if (o && o->impl)
        return o;
    if (o)
        CFRelease(o);
    return nullptr;
}

AttrObj *mutable_attr_from_handle(CFMutableAttributedStringRef ref) {
    AttrObj *o = attr_from_handle(reinterpret_cast<CFAttributedStringRef>(ref));
    if (o && o->impl->is_mutable)
        return o;
    if (o)
        CFRelease(o);
    return nullptr;
}

bool spans_attrs_equal(CFDictionaryRef a, CFDictionaryRef b) {
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    return CFEqual(a, b) != 0;
}

void attr_span_set_dict(AttrSpan &s, CFDictionaryRef owned_dict) {
    if (owned_dict && CFDictionaryGetCount(owned_dict) == 0) {
        CFRelease(owned_dict);
        owned_dict = nullptr;
    }
    if (s.attrs)
        CFRelease(s.attrs);
    s.attrs = owned_dict;
}

void normalize_attr_spans(AttrImpl *a) {
    std::vector<AttrSpan> out;
    for (const AttrSpan &s : a->spans) {
        if (s.len <= 0) {
            if (s.attrs)
                CFRelease(s.attrs);
            continue;
        }
        if (!out.empty() && out.back().loc + out.back().len == s.loc &&
            spans_attrs_equal(out.back().attrs, s.attrs)) {
            out.back().len += s.len;
            if (s.attrs)
                CFRelease(s.attrs);
        } else {
            out.push_back(s);
        }
    }
    a->spans.swap(out);
}

void split_attr_spans_at(AttrImpl *a, CFIndex pos) {
    CFIndex total = static_cast<CFIndex>(a->chars.size());
    if (pos <= 0 || pos >= total)
        return;
    std::vector<AttrSpan> out;
    for (const AttrSpan &s : a->spans) {
        if (s.loc < pos && pos < s.loc + s.len) {
            CFDictionaryRef copy = s.attrs ? static_cast<CFDictionaryRef>(CFRetain(s.attrs)) : nullptr;
            out.push_back({s.loc, pos - s.loc, s.attrs});
            out.push_back({pos, s.loc + s.len - pos, copy});
        } else {
            out.push_back(s);
        }
    }
    a->spans.swap(out);
}

CFDictionaryRef make_modified_attrs(CFDictionaryRef base, CFDictionaryRef changes,
                                   CFStringRef single_key, CFTypeRef single_value,
                                   bool clear_base) {
    CFMutableDictionaryRef m = CFDictionaryCreateMutable(
        nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!m)
        return nullptr;
    if (!clear_base && base) {
        CFIndex n = CFDictionaryGetCount(base);
        if (n > 0) {
            std::vector<const void *> keys(static_cast<size_t>(n)), vals(static_cast<size_t>(n));
            CFDictionaryGetKeysAndValues(base, keys.data(), vals.data());
            for (CFIndex i = 0; i < n; ++i)
                CFDictionarySetValue(m, keys[static_cast<size_t>(i)], vals[static_cast<size_t>(i)]);
        }
    }
    if (changes) {
        CFIndex n = CFDictionaryGetCount(changes);
        if (n > 0) {
            std::vector<const void *> keys(static_cast<size_t>(n)), vals(static_cast<size_t>(n));
            CFDictionaryGetKeysAndValues(changes, keys.data(), vals.data());
            for (CFIndex i = 0; i < n; ++i)
                CFDictionarySetValue(m, keys[static_cast<size_t>(i)], vals[static_cast<size_t>(i)]);
        }
    }
    if (single_key) {
        if (single_value)
            CFDictionarySetValue(m, single_key, single_value);
        else
            CFDictionaryRemoveValue(m, single_key);
    }
    CFIndex n = CFDictionaryGetCount(m);
    CFDictionaryRef out = nullptr;
    if (n > 0) {
        std::vector<const void *> keys(static_cast<size_t>(n)), vals(static_cast<size_t>(n));
        CFDictionaryGetKeysAndValues(m, keys.data(), vals.data());
        out = CFDictionaryCreate(nullptr, keys.data(), vals.data(), n,
                                 &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    }
    CFRelease(m);
    return out;
}

CFMutableAttributedStringRef create_attr_object(const uint16_t *chars, CFIndex len,
                                                CFDictionaryRef attrs, bool is_mutable,
                                                CFIndex maxLength) {
    if (len < 0 || (len > 0 && !chars))
        return nullptr;
    if (attrs && !cf_lookup(attrs, CF_DICTIONARY, false))
        return nullptr;
    AttrObj *o = static_cast<AttrObj *>(std::calloc(1, sizeof(AttrObj)));
    if (!o)
        return nullptr;
    o->impl = new (std::nothrow) AttrImpl();
    if (!o->impl) {
        std::free(o);
        return nullptr;
    }
    AttrImpl *a = o->impl;
    a->chars.assign(chars, chars + len);
    a->is_mutable = is_mutable;
    a->maxLength = maxLength;
    if (len > 0) {
        CFDictionaryRef copy = nullptr;
        if (attrs)
            copy = static_cast<CFDictionaryRef>(CFRetain(attrs));
        a->spans.push_back({0, len, copy});
    }
    cf_publish(&o->base, CF_ATTR_STRING, finalize_attr_string);
    return reinterpret_cast<CFMutableAttributedStringRef>(o);
}

bool valid_subrange(CFRange r, CFIndex total) {
    return r.location >= 0 && r.length >= 0 && r.location <= total &&
           r.length <= total - r.location;
}

const AttrSpan *find_attr_span(const AttrImpl *a, CFIndex pos, CFIndex *span_index) {
    CFIndex lo = 0, hi = static_cast<CFIndex>(a->spans.size());
    while (lo < hi) {
        CFIndex mid = lo + (hi - lo) / 2;
        const AttrSpan &s = a->spans[static_cast<size_t>(mid)];
        if (pos < s.loc)
            hi = mid;
        else if (pos >= s.loc + s.len)
            lo = mid + 1;
        else {
            if (span_index)
                *span_index = mid;
            return &s;
        }
    }
    if (span_index)
        *span_index = -1;
    return nullptr;
}

// ---------- CTParagraphStyle ----------

struct ParaSetting {
    CTParagraphStyleSpecifier spec;
    size_t size;
    std::vector<uint8_t> bytes;
};

struct ParaImpl {
    std::vector<ParaSetting> settings;
};

struct ParaObj {
    struct cf_object base;
    ParaImpl *impl;
};

void finalize_para(void *p) {
    ParaObj *o = static_cast<ParaObj *>(p);
    delete o->impl;
    o->impl = nullptr;
}

ParaObj *para_from_handle(CFTypeRef ref) {
    ParaObj *o = static_cast<ParaObj *>(cf_lookup(ref, CT_PARA_STYLE, true));
    if (o && o->impl)
        return o;
    if (o)
        CFRelease(o);
    return nullptr;
}

void get_para_values(CFDictionaryRef attrs, uint8_t &alignment, uint8_t &break_mode,
                     double &line_spacing, double &line_height_multiple) {
    alignment = kCTTextAlignmentLeft;
    break_mode = kCTLineBreakByWordWrapping;
    line_spacing = 0;
    line_height_multiple = 0;
    if (!attrs)
        return;
    const void *ps_val = CFDictionaryGetValue(attrs, kCTParagraphStyleAttributeName);
    ParaObj *po = ps_val ? para_from_handle(ps_val) : nullptr;
    if (!po)
        return;
    for (const ParaSetting &s : po->impl->settings) {
        if (s.spec == kCTParagraphStyleSpecifierAlignment && s.size == sizeof(CTTextAlignment)) {
            alignment = *reinterpret_cast<const uint8_t *>(s.bytes.data());
        } else if (s.spec == kCTParagraphStyleSpecifierLineBreakMode && s.size == sizeof(CTLineBreakMode)) {
            break_mode = *reinterpret_cast<const uint8_t *>(s.bytes.data());
        } else if (s.spec == kCTParagraphStyleSpecifierLineSpacing &&
                   (s.size == sizeof(double) || s.size == sizeof(float))) {
            double v = 0;
            if (s.size == sizeof(double)) {
                std::memcpy(&v, s.bytes.data(), sizeof(v));
            } else {
                float f = 0;
                std::memcpy(&f, s.bytes.data(), sizeof(f));
                v = f;
            }
            if (std::isfinite(v) && v >= 0)
                line_spacing = v;
        } else if (s.spec == kCTParagraphStyleSpecifierLineHeightMultiple &&
                   (s.size == sizeof(double) || s.size == sizeof(float))) {
            double v = 0;
            if (s.size == sizeof(double))
                std::memcpy(&v, s.bytes.data(), sizeof(v));
            else {
                float f = 0;
                std::memcpy(&f, s.bytes.data(), sizeof(f));
                v = f;
            }
            if (std::isfinite(v) && v > 0)
                line_height_multiple = v;
        }
    }
    CFRelease(po);
}

double attr_kern_value(CFDictionaryRef attrs) {
    if (!attrs)
        return 0;
    const void *v = CFDictionaryGetValue(attrs, kCTKernAttributeName);
    if (!v || !cf_lookup(v, CF_NUMBER, false))
        return 0;
    double k = 0;
    if (CFNumberGetValue(static_cast<CFNumberRef>(v), kCFNumberDoubleType, &k) && std::isfinite(k))
        return k;
    return 0;
}

// ---------- Shaping engine ----------

struct LayoutScratch {
    CTFontRef default_font = nullptr;
    std::vector<CTFontRef> owned_fonts; // fonts owned (+1) and kept alive for scratch lifetime
    std::map<std::pair<uint32_t, long>, CTFontRef> fb_cache; // non-owning keys into owned_fonts

    explicit LayoutScratch(double default_size) {
        default_font = create_named_font("Helvetica", default_size, nullptr);
        if (default_font)
            owned_fonts.push_back(default_font);
    }
    ~LayoutScratch() {
        for (CTFontRef f : owned_fonts)
            CFRelease(f);
    }

    CTFontRef intern_new(CTFontRef f) {
        if (f)
            owned_fonts.push_back(f);
        return f;
    }

    CTFontRef intern_borrowed(CTFontRef f) {
        if (f) {
            CFRetain(f);
            owned_fonts.push_back(f);
        }
        return f;
    }

    CTFontRef font_for_span(CFDictionaryRef attrs) {
        if (attrs) {
            const void *fv = CFDictionaryGetValue(attrs, kCTFontAttributeName);
            if (fv && borrow_font_impl(static_cast<CTFontRef>(fv)))
                return intern_borrowed(static_cast<CTFontRef>(fv));
        }
        return default_font;
    }

    CTFontRef fallback_for(uint32_t cp, double size) {
        long size_key = static_cast<long>(size * 64.0 + (size >= 0 ? 0.5 : -0.5));
        auto key = std::make_pair(cp, size_key);
        auto it = fb_cache.find(key);
        if (it != fb_cache.end())
            return it->second;
        CTFontRef f = intern_new(create_fallback_font(cp, size));
        fb_cache.emplace(key, f);
        return f;
    }
};

struct ShapedGlyphSet {
    std::vector<CGGlyph> glyphs;
    std::vector<CGPoint> positions; // line-relative baseline origin
    std::vector<CGSize> advances;
    std::vector<CFIndex> indices;   // UTF-16 cluster start index (absolute in string)
    CFRange range = {0, 0};
    CTFontRef font = nullptr;       // kept alive by LayoutScratch during build
    CFDictionaryRef span_attrs = nullptr; // borrowed from AttrImpl
    double width = 0, ascent = 0, descent = 0, leading = 0;
    bool rtl = false;
};

struct LineLayoutData {
    std::vector<ShapedGlyphSet> segments;
    double width = 0, ascent = 0, descent = 0, leading = 0;
    CFIndex start = 0, end = 0;
};

void shape_segment(const uint16_t *text, CFIndex text_len, CFIndex seg_start, CFIndex seg_end,
                   FontImpl *font, double kern, double pen_x, ShapedGlyphSet &out) {
    unsigned upem = font->units_per_em;
    double factor = font_scale(font);
    font_vertical_metrics(font, out.ascent, out.descent, out.leading);

    MutexGuard guard(&font->lock);
    FT_Set_Char_Size(font->face, 0, static_cast<FT_F26Dot6>(upem * 64), 72, 72);
    hb_font_t *hb = hb_ft_font_create_referenced(font->face);
    if (!hb)
        return;
    hb_font_set_scale(hb, static_cast<int>(upem), static_cast<int>(upem));
    hb_ft_font_set_load_flags(hb, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
    hb_font_set_scale(hb, static_cast<int>(upem), static_cast<int>(upem));

    hb_buffer_t *buf = hb_buffer_create();
    if (!buf) {
        hb_font_destroy(hb);
        return;
    }
    hb_buffer_add_utf16(buf, text, static_cast<int>(text_len),
                        static_cast<unsigned>(seg_start), static_cast<int>(seg_end - seg_start));
    hb_buffer_guess_segment_properties(buf);
    hb_shape(hb, buf, nullptr, 0);

    unsigned count = 0;
    hb_glyph_info_t *infos = hb_buffer_get_glyph_infos(buf, &count);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &count);
    hb_direction_t dir = hb_buffer_get_direction(buf);
    out.rtl = (dir == HB_DIRECTION_RTL);

    double x = pen_x;
    out.glyphs.reserve(count);
    out.positions.reserve(count);
    out.advances.reserve(count);
    out.indices.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        double dx = static_cast<double>(pos[i].x_advance) * factor;
        double dy = static_cast<double>(pos[i].y_advance) * factor;
        if (out.rtl && dx < 0)
            dx = -dx;
        double adv_w = dx + kern;
        CFIndex cl = static_cast<CFIndex>(infos[i].cluster);
        if (cl < seg_start)
            cl = seg_start;
        if (cl > seg_end)
            cl = seg_end;
        out.glyphs.push_back(static_cast<CGGlyph>(infos[i].codepoint));
        out.positions.push_back({x + static_cast<double>(pos[i].x_offset) * factor,
                                 static_cast<double>(pos[i].y_offset) * factor});
        out.advances.push_back({adv_w, dy});
        out.indices.push_back(cl);
        out.width += adv_w;
        x += adv_w;
    }

    hb_buffer_destroy(buf);
    hb_font_destroy(hb);
}

uint32_t decode_cp_at(const uint16_t *text, CFIndex pos, CFIndex limit, CFIndex &cp_len) {
    uint32_t cp = text[pos];
    cp_len = 1;
    if (cp >= 0xD800 && cp <= 0xDBFF && pos + 1 < limit &&
        text[pos + 1] >= 0xDC00 && text[pos + 1] <= 0xDFFF) {
        cp = 0x10000u + ((cp - 0xD800u) << 10) + (static_cast<uint32_t>(text[pos + 1]) - 0xDC00u);
        cp_len = 2;
    }
    return cp;
}

void layout_range(AttrImpl *a, CFIndex start, CFIndex end, LayoutScratch &scratch,
                  LineLayoutData &data, bool keep_empty_segments) {
    data = LineLayoutData{};
    data.start = start;
    data.end = end;
    if (!a || start >= end || a->chars.empty())
        return;
    const uint16_t *text = a->chars.data();
    CFIndex text_len = static_cast<CFIndex>(a->chars.size());
    CFIndex pos = start;
    double pen_x = 0;
    while (pos < end) {
        const AttrSpan *span = find_attr_span(a, pos, nullptr);
        if (!span)
            break;
        CFIndex span_end = std::min(end, span->loc + span->len);
        if (span_end <= pos)
            break;
        CTFontRef primary_ref = scratch.font_for_span(span->attrs);
        FontImpl *primary = primary_ref ? borrow_font_impl(primary_ref) : nullptr;
        double primary_size = primary ? primary->size : (scratch.default_font ? borrow_font_impl(scratch.default_font)->size : 12.0);
        double kern = attr_kern_value(span->attrs);

        CFIndex p = pos;
        while (p < span_end) {
            CFIndex cp_len = 1;
            uint32_t cp = decode_cp_at(text, p, span_end, cp_len);
            FontImpl *use_font = primary;
            CTFontRef use_ref = primary_ref;
            bool glyph_ok = true;
            bool zero_glyph_ok = (cp < 0x20 || cp == 0x7F);
            if (primary && (zero_glyph_ok || face_glyph_index(primary, cp) != 0)) {
                use_font = primary;
                use_ref = primary_ref;
            } else {
                CTFontRef fb = scratch.fallback_for(cp, primary_size);
                FontImpl *fb_impl = fb ? borrow_font_impl(fb) : nullptr;
                if (fb_impl && face_glyph_index(fb_impl, cp) != 0) {
                    use_font = fb_impl;
                    use_ref = fb;
                } else {
                    // Missing glyph: shape with primary (or fallback) to get .notdef (glyph 0).
                    use_font = primary ? primary : fb_impl;
                    use_ref = primary ? primary_ref : fb;
                    glyph_ok = false;
                }
            }
            if (!use_font || !use_ref) {
                p += cp_len;
                continue;
            }
            CFIndex seg_begin = p;
            p += cp_len;
            while (p < span_end) {
                CFIndex cp2_len = 1;
                uint32_t cp2 = decode_cp_at(text, p, span_end, cp2_len);
                bool same_font = false;
                if (use_font == primary) {
                    bool prim_has = (cp2 < 0x20 || cp2 == 0x7F) || face_glyph_index(primary, cp2) != 0;
                    same_font = prim_has;
                } else {
                    bool fb_has = face_glyph_index(use_font, cp2) != 0;
                    bool prim_has = primary && ((cp2 < 0x20 || cp2 == 0x7F) || face_glyph_index(primary, cp2) != 0);
                    same_font = fb_has && !prim_has;
                }
                if (!same_font)
                    break;
                p += cp2_len;
            }
            ShapedGlyphSet seg;
            seg.font = use_ref;
            seg.span_attrs = span->attrs;
            seg.range = {seg_begin, p - seg_begin};
            shape_segment(text, text_len, seg_begin, p, use_font, kern, pen_x, seg);
            pen_x += seg.width;
            data.width += seg.width;
            data.ascent = std::max(data.ascent, seg.ascent);
            data.descent = std::max(data.descent, seg.descent);
            data.leading = std::max(data.leading, seg.leading);
            if (!seg.glyphs.empty() || keep_empty_segments || glyph_ok)
                data.segments.push_back(std::move(seg));
        }
        pos = span_end;
    }
}

// ---------- CTRun ----------

struct RunImpl {
    CTFontRef font = nullptr; // owned
    CFDictionaryRef attrs = nullptr; // owned, immutable
    std::vector<CGGlyph> glyphs;
    std::vector<CGPoint> positions;
    std::vector<CGSize> advances;
    std::vector<CFIndex> indices;
    CFRange range = {0, 0};
    CTRunStatus status = kCTRunStatusNoStatus;
    double width = 0, ascent = 0, descent = 0, leading = 0;
};

struct RunObj {
    struct cf_object base;
    RunImpl *impl;
};

void finalize_run(void *p) {
    RunObj *o = static_cast<RunObj *>(p);
    if (o->impl) {
        if (o->impl->font)
            CFRelease(o->impl->font);
        if (o->impl->attrs)
            CFRelease(o->impl->attrs);
        delete o->impl;
    }
    o->impl = nullptr;
}

RunImpl *borrow_run_impl(CTRunRef ref) {
    RunObj *o = static_cast<RunObj *>(cf_lookup(ref, CT_RUN, false));
    return (o && o->impl) ? o->impl : nullptr;
}

CFDictionaryRef make_run_attrs(CFDictionaryRef span_attrs, CTFontRef font) {
    std::vector<const void *> keys, vals;
    if (span_attrs) {
        CFIndex n = CFDictionaryGetCount(span_attrs);
        if (n > 0) {
            std::vector<const void *> k(static_cast<size_t>(n)), v(static_cast<size_t>(n));
            CFDictionaryGetKeysAndValues(span_attrs, k.data(), v.data());
            for (CFIndex i = 0; i < n; ++i) {
                CFStringRef key = static_cast<CFStringRef>(k[static_cast<size_t>(i)]);
                if (key == kCTFontAttributeName ||
                    (key && CFGetTypeID(key) == CF_STRING &&
                     CFStringCompare(key, kCTFontAttributeName, 0) == kCFCompareEqualTo))
                    continue;
                keys.push_back(key);
                vals.push_back(v[static_cast<size_t>(i)]);
            }
        }
    }
    keys.push_back(kCTFontAttributeName);
    vals.push_back(font);
    return CFDictionaryCreate(nullptr, keys.data(), vals.data(), static_cast<CFIndex>(keys.size()),
                              &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

CTRunRef create_run_from_segment(const ShapedGlyphSet &seg) {
    RunObj *o = static_cast<RunObj *>(std::calloc(1, sizeof(RunObj)));
    if (!o)
        return nullptr;
    o->impl = new (std::nothrow) RunImpl();
    if (!o->impl) {
        std::free(o);
        return nullptr;
    }
    RunImpl *r = o->impl;
    r->font = static_cast<CTFontRef>(CFRetain(seg.font));
    r->attrs = make_run_attrs(seg.span_attrs, seg.font);
    r->glyphs = seg.glyphs;
    r->positions = seg.positions;
    r->advances = seg.advances;
    r->indices = seg.indices;
    r->range = seg.range;
    r->status = seg.rtl ? kCTRunStatusRightToLeft : kCTRunStatusNoStatus;
    r->width = seg.width;
    r->ascent = seg.ascent;
    r->descent = seg.descent;
    r->leading = seg.leading;
    cf_publish(&o->base, CT_RUN, finalize_run);
    return reinterpret_cast<CTRunRef>(o);
}

bool range_in_bounds(CFRange range, CFIndex total, CFIndex &start, CFIndex &count) {
    if (range.location < 0 || range.length < 0 || range.location > total)
        return false;
    start = range.location;
    count = range.length == 0 ? (total - start) : std::min(range.length, total - start);
    return true;
}

// ---------- CTLine ----------

struct ClusterBox {
    CFIndex index;
    double x0, x1;
};

struct LineImpl {
    CFArrayRef runs_array = nullptr; // owned, immutable CFArray of CTRunRef
    std::vector<CTRunRef> run_ptrs;  // borrowed from runs_array
    CFRange range = {0, 0};
    double width = 0, ascent = 0, descent = 0, leading = 0;
    CGRect typographic_bounds = {{0, 0}, {0, 0}};
    CGRect ink_bounds = {{0, 0}, {0, 0}};
    std::vector<ClusterBox> clusters; // sorted by x0 for hit testing
};

struct LineObj {
    struct cf_object base;
    LineImpl *impl;
};

void finalize_line(void *p) {
    LineObj *o = static_cast<LineObj *>(p);
    if (o->impl) {
        if (o->impl->runs_array)
            CFRelease(o->impl->runs_array);
        delete o->impl;
    }
    o->impl = nullptr;
}

LineImpl *borrow_line_impl(CTLineRef ref) {
    LineObj *o = static_cast<LineObj *>(cf_lookup(ref, CT_LINE, false));
    return (o && o->impl) ? o->impl : nullptr;
}

void compute_line_ink_bounds(LineImpl *line) {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool any = false;
    for (CTRunRef run : line->run_ptrs) {
        RunImpl *r = borrow_run_impl(run);
        FontImpl *f = r ? borrow_font_impl(r->font) : nullptr;
        if (!r || !f)
            continue;
        MutexGuard guard(&f->lock);
        double factor = font_scale(f);
        for (size_t i = 0; i < r->glyphs.size(); ++i) {
            if (FT_Load_Glyph(f->face, r->glyphs[i], FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0)
                continue;
            FT_BBox box;
            FT_Outline_Get_CBox(&f->face->glyph->outline, &box);
            if (box.xMax <= box.xMin || box.yMax <= box.yMin)
                continue;
            double gx0 = r->positions[i].x + box.xMin * factor;
            double gx1 = r->positions[i].x + box.xMax * factor;
            double gy0 = r->positions[i].y + box.yMin * factor;
            double gy1 = r->positions[i].y + box.yMax * factor;
            if (!any) {
                x0 = gx0; x1 = gx1; y0 = gy0; y1 = gy1;
                any = true;
            } else {
                x0 = std::min(x0, gx0); x1 = std::max(x1, gx1);
                y0 = std::min(y0, gy0); y1 = std::max(y1, gy1);
            }
        }
    }
    if (any)
        line->ink_bounds = CGRectMake(x0, y0, x1 - x0, y1 - y0);
    else
        line->ink_bounds = line->typographic_bounds;
}

void build_cluster_boxes(LineImpl *line) {
    line->clusters.clear();
    for (CTRunRef run : line->run_ptrs) {
        RunImpl *r = borrow_run_impl(run);
        if (!r)
            continue;
        for (size_t i = 0; i < r->glyphs.size(); ++i) {
            CFIndex idx = r->indices[i];
            double gx = r->positions[i].x;
            double gw = r->advances[i].width > 0 ? r->advances[i].width : 0;
            if (!line->clusters.empty() && line->clusters.back().index == idx) {
                line->clusters.back().x1 = std::max(line->clusters.back().x1, gx + gw);
            } else {
                if (!line->clusters.empty())
                    line->clusters.back().x1 = gx;
                line->clusters.push_back({idx, gx, gx + gw});
            }
        }
    }
    if (!line->clusters.empty()) {
        line->clusters.back().x1 = std::max(line->clusters.back().x1, line->width);
        std::sort(line->clusters.begin(), line->clusters.end(),
                  [](const ClusterBox &a, const ClusterBox &b) { return a.x0 < b.x0; });
    }
}

CTLineRef create_line_for_range(AttrImpl *a, CFIndex start, CFIndex end) {
    LayoutScratch scratch(12.0);
    LineLayoutData data;
    layout_range(a, start, end, scratch, data, false);

    std::vector<CTRunRef> runs;
    runs.reserve(data.segments.size());
    for (const ShapedGlyphSet &seg : data.segments) {
        if (seg.glyphs.empty())
            continue;
        CTRunRef run = create_run_from_segment(seg);
        if (run)
            runs.push_back(run);
    }
    CFArrayRef arr = CFArrayCreate(nullptr, reinterpret_cast<const void **>(runs.data()),
                                   static_cast<CFIndex>(runs.size()), &kCFTypeArrayCallBacks);
    for (CTRunRef run : runs)
        CFRelease(run);
    if (!arr)
        return nullptr;

    LineObj *o = static_cast<LineObj *>(std::calloc(1, sizeof(LineObj)));
    if (!o) {
        CFRelease(arr);
        return nullptr;
    }
    o->impl = new (std::nothrow) LineImpl();
    if (!o->impl) {
        std::free(o);
        CFRelease(arr);
        return nullptr;
    }
    LineImpl *line = o->impl;
    line->runs_array = arr; // owned
    for (CFIndex i = 0, n = CFArrayGetCount(arr); i < n; ++i)
        line->run_ptrs.push_back(static_cast<CTRunRef>(CFArrayGetValueAtIndex(arr, i)));
    line->range = CFRangeMake(start, std::max<CFIndex>(0, end - start));
    line->width = data.width;
    line->ascent = data.ascent;
    line->descent = data.descent;
    line->leading = data.leading;
    line->typographic_bounds = CGRectMake(0, -data.descent, data.width, data.ascent + data.descent);
    compute_line_ink_bounds(line);
    build_cluster_boxes(line);
    cf_publish(&o->base, CT_LINE, finalize_line);
    return reinterpret_cast<CTLineRef>(o);
}

void draw_glyphs_on_context(CTFontRef font_ref, const CGGlyph *glyphs,
                            const CGPoint *positions, size_t count, CGContextRef context) {
    if (!count || !glyphs || !positions)
        return;
    FontImpl *f = borrow_font_impl(font_ref);
    if (!f)
        return;
    CGContextRef ctx = static_cast<CGContextRef>(cf_lookup(context, CG_CONTEXT, true));
    if (!ctx)
        return;
    if (!cg_drawable(ctx)) {
        CFRelease(ctx);
        return;
    }

    CGAffineTransform ctm = ctx->state.ctm;
    if (!std::isfinite(ctm.a) || !std::isfinite(ctm.b) || !std::isfinite(ctm.c) ||
        !std::isfinite(ctm.d) || !std::isfinite(ctm.tx) || !std::isfinite(ctm.ty)) {
        CFRelease(ctx);
        return;
    }

    double min_x = 0, max_x = 0;
    double asc = 0, desc = 0, lead = 0;
    font_vertical_metrics(f, asc, desc, lead);

    cairo_rectangle_int_t area = {0, 0, 0, 0};
    bool have_area = false;
    if (ctx->bitmap.data) {
        min_x = positions[0].x;
        max_x = positions[0].x;
        for (size_t i = 1; i < count; ++i) {
            min_x = std::min(min_x, positions[i].x);
            max_x = std::max(max_x, positions[i].x);
        }
        CGRect local = CGRectMake(min_x - f->size * 0.5, -desc - f->size * 0.5,
                                  (max_x - min_x) + f->size, asc + desc + f->size);
        CGRect dev = CGRectApplyAffineTransform(local, ctm);
        have_area = cg_bitmap_area(&ctx->bitmap, dev.origin.x, dev.origin.y,
                                   dev.origin.x + dev.size.width, dev.origin.y + dev.size.height, &area);
        if (!have_area) {
            CFRelease(ctx);
            return;
        }
        cg_bitmap_transfer(ctx, &area, true);
    }

    cairo_t *cr = ctx->drawing;
    cairo_path_t *pending = nullptr;
    if (cairo_has_current_point(cr)) {
        pending = cairo_copy_path(cr);
        cairo_new_path(cr);
    }

    cairo_save(cr);
    {
        MutexGuard guard(&f->lock);
        cairo_font_face_t *cff = cairo_ft_font_face_create_for_ft_face(f->face, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
        if (cff) {
            cairo_set_font_face(cr, cff);
            cairo_font_options_t *fo = cairo_font_options_create();
            if (fo) {
                cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_OFF);
                cairo_set_font_options(cr, fo);
                cairo_font_options_destroy(fo);
            }
            double sxf = ctm.a != 0 ? ctm.a : 1.0;
            double syf = ctm.d != 0 ? ctm.d : 1.0;
            cairo_matrix_t fm = {f->size * sxf, 0, 0, -f->size * syf, 0, 0};
            cairo_set_font_matrix(cr, &fm);
            cairo_set_source_rgba(cr, ctx->state.fill.red, ctx->state.fill.green,
                                  ctx->state.fill.blue, ctx->state.fill.alpha * ctx->state.alpha);
            std::vector<cairo_glyph_t> cg(count);
            for (size_t i = 0; i < count; ++i) {
                cg[i].index = glyphs[i];
                CGPoint p = CGPointApplyAffineTransform(positions[i], ctm);
                cg[i].x = p.x;
                cg[i].y = p.y;
            }
            cairo_show_glyphs(cr, cg.data(), static_cast<int>(count));
            cairo_font_face_destroy(cff);
        }
    }
    cairo_restore(cr);

    if (pending) {
        cairo_append_path(cr, pending);
        cairo_path_destroy(pending);
    }
    if (ctx->bitmap.data && have_area) {
        cg_finish_draw(ctx, &area);
    } else if (cairo_status(cr) != CAIRO_STATUS_SUCCESS ||
               cairo_surface_status(ctx->surface) != CAIRO_STATUS_SUCCESS) {
        ctx->failed = true;
    }
    CFRelease(ctx);
}

// ---------- CTParagraphStyle helpers in frame layout ----------

struct FrameLinePlan {
    CFIndex start, end;
    double width, ascent, descent, leading;
    double step; // baseline-to-baseline distance below this line
    uint8_t alignment;
    CGPoint origin; // set after frame baseline placement
};

struct PlanResult {
    std::vector<FrameLinePlan> lines;
    CFIndex covered_end = 0;
    double step_uniform = 0;
    double first_ascent = 0, last_descent = 0;
};

bool is_closing_punctuation(uint32_t cp) {
    switch (cp) {
    case 0x002C: case 0x002E: case 0x0021: case 0x003F: case 0x003A: case 0x003B:
    case 0xFF0C: case 0x3002: case 0x3001: case 0xFF01: case 0xFF1F:
    case 0xFF09: case 0x300D: case 0x300F: case 0x3011: case 0x300B:
        return true;
    default:
        return false;
    }
}

void compute_line_plan(AttrImpl *a, CFIndex start, CFIndex limit, double width_limit,
                       LayoutScratch &scratch, PlanResult &out) {
    out = PlanResult{};
    out.covered_end = start;
    if (start >= limit || width_limit <= 0)
        return;

    const uint16_t *u16 = a->chars.data() + start;
    int32_t sub_len = static_cast<int32_t>(limit - start);
    UErrorCode err = U_ZERO_ERROR;
    UBreakIterator *bi = ubrk_open(UBRK_LINE, "zh_CN", reinterpret_cast<const UChar *>(u16),
                                   sub_len, &err);
    std::vector<CFIndex> icu_breaks;
    if (U_SUCCESS(err) && bi) {
        for (int32_t p = ubrk_first(bi); p != UBRK_DONE; p = ubrk_next(bi))
            if (p > 0)
                icu_breaks.push_back(start + static_cast<CFIndex>(p));
        ubrk_close(bi);
    } else if (bi) {
        ubrk_close(bi);
    }
    if (icu_breaks.empty() || icu_breaks.back() < limit)
        icu_breaks.push_back(limit);

    std::vector<CFIndex> cp_breaks;
    for (CFIndex p = start; p < limit;) {
        CFIndex cp_len = 1;
        decode_cp_at(a->chars.data(), p, limit, cp_len);
        p += cp_len;
        cp_breaks.push_back(p);
    }

    CFIndex cur = start;
    double max_step = 0;
    while (cur < limit) {
        const AttrSpan *span = find_attr_span(a, cur, nullptr);
        CFDictionaryRef attrs = span ? span->attrs : nullptr;
        uint8_t alignment = 0, break_mode = 0;
        double line_spacing = 0, line_height_multiple = 0;
        get_para_values(attrs, alignment, break_mode, line_spacing, line_height_multiple);

        const std::vector<CFIndex> &cands = (break_mode == kCTLineBreakByCharWrapping) ? cp_breaks : icu_breaks;
        CFIndex best = -1;
        double best_w = 0, best_a = 0, best_d = 0, best_l = 0;
        for (CFIndex cand : cands) {
            if (cand <= cur || cand > limit)
                continue;
            LineLayoutData d;
            layout_range(a, cur, cand, scratch, d, false);
            if (d.width <= width_limit + 1e-6) {
                best = cand;
                best_w = d.width;
                best_a = d.ascent;
                best_d = d.descent;
                best_l = d.leading;
            } else if (best > 0 && cand > best + 64) {
                break;
            }
        }
        if (best < 0) {
            // Forced break inside a too-long word/single glyph; keep surrogate pairs and kinsoku.
            for (CFIndex cand : cp_breaks) {
                if (cand <= cur || cand > limit)
                    continue;
                LineLayoutData d;
                layout_range(a, cur, cand, scratch, d, false);
                if (d.width <= width_limit + 1e-6) {
                    best = cand;
                    best_w = d.width;
                    best_a = d.ascent;
                    best_d = d.descent;
                    best_l = d.leading;
                } else {
                    break;
                }
            }
            if (best < 0) {
                best = cp_breaks.empty() ? limit : cp_breaks.front();
                LineLayoutData d;
                layout_range(a, cur, best, scratch, d, false);
                best_w = d.width; best_a = d.ascent; best_d = d.descent; best_l = d.leading;
            }
            // Never place a closing punctuation at the beginning of the next line when forced.
            while (best < limit) {
                CFIndex next_len = 1;
                uint32_t next_cp = decode_cp_at(a->chars.data(), best, limit, next_len);
                if (!is_closing_punctuation(next_cp))
                    break;
                best += next_len;
                LineLayoutData d;
                layout_range(a, cur, best, scratch, d, false);
                best_w = d.width; best_a = d.ascent; best_d = d.descent; best_l = d.leading;
            }
        }
        if (best <= cur)
            best = std::min(limit, cur + 1);

        double line_h = (best_a + best_d + best_l) * (line_height_multiple > 0 ? line_height_multiple : 1.0);
        line_h += line_spacing;
        double step = std::max(line_h, best_a + best_d + line_spacing);
        max_step = std::max(max_step, step);
        out.lines.push_back({cur, best, best_w, best_a, best_d, best_l, step, alignment, {0, 0}});
        cur = best;
        out.covered_end = best;
    }
    for (FrameLinePlan &p : out.lines)
        p.step = max_step;
    if (!out.lines.empty()) {
        out.first_ascent = out.lines.front().ascent;
        out.last_descent = out.lines.back().descent;
    }
}

// ---------- CTFramesetter / CTFrame ----------

struct FrameSetterImpl {
    CFAttributedStringRef attr = nullptr; // owned
};

struct FrameSetterObj {
    struct cf_object base;
    FrameSetterImpl *impl;
};

void finalize_framesetter(void *p) {
    FrameSetterObj *o = static_cast<FrameSetterObj *>(p);
    if (o->impl) {
        if (o->impl->attr)
            CFRelease(o->impl->attr);
        delete o->impl;
    }
    o->impl = nullptr;
}

struct FrameImpl {
    CFArrayRef lines_array = nullptr; // owned, immutable
    std::vector<CTLineRef> line_ptrs; // borrowed from lines_array
    std::vector<CGPoint> origins;
    CFRange string_range = {0, 0};
    CFRange visible_range = {0, 0};
    CGPathRef path = nullptr;             // owned
    CFDictionaryRef frame_attrs = nullptr; // owned or NULL
};

struct FrameObj {
    struct cf_object base;
    FrameImpl *impl;
};

void finalize_frame(void *p) {
    FrameObj *o = static_cast<FrameObj *>(p);
    if (o->impl) {
        if (o->impl->lines_array)
            CFRelease(o->impl->lines_array);
        if (o->impl->path)
            CFRelease(o->impl->path);
        if (o->impl->frame_attrs)
            CFRelease(o->impl->frame_attrs);
        delete o->impl;
    }
    o->impl = nullptr;
}

FrameImpl *borrow_frame_impl(CTFrameRef ref) {
    FrameObj *o = static_cast<FrameObj *>(cf_lookup(ref, CT_FRAME, false));
    return (o && o->impl) ? o->impl : nullptr;
}

CTFrameRef build_frame_object(AttrImpl *a, const PlanResult &plans, CGPathRef path,
                             CFDictionaryRef frame_attrs, CGRect bounds) {
    std::vector<CTLineRef> line_refs;
    line_refs.reserve(plans.lines.size());
    for (const FrameLinePlan &lp : plans.lines) {
        CTLineRef line = create_line_for_range(a, lp.start, lp.end);
        if (line)
            line_refs.push_back(line);
    }
    if (line_refs.size() != plans.lines.size()) {
        for (CTLineRef line : line_refs)
            CFRelease(line);
        return nullptr;
    }
    CFArrayRef arr = CFArrayCreate(nullptr, reinterpret_cast<const void **>(line_refs.data()),
                                   static_cast<CFIndex>(line_refs.size()), &kCFTypeArrayCallBacks);
    for (CTLineRef line : line_refs)
        CFRelease(line);
    if (!arr)
        return nullptr;

    FrameObj *o = static_cast<FrameObj *>(std::calloc(1, sizeof(FrameObj)));
    if (!o) {
        CFRelease(arr);
        return nullptr;
    }
    o->impl = new (std::nothrow) FrameImpl();
    if (!o->impl) {
        std::free(o);
        CFRelease(arr);
        return nullptr;
    }
    FrameImpl *f = o->impl;
    f->lines_array = arr;
    for (CFIndex i = 0, n = CFArrayGetCount(arr); i < n; ++i)
        f->line_ptrs.push_back(static_cast<CTLineRef>(CFArrayGetValueAtIndex(arr, i)));

    CFIndex start = plans.lines.empty() ? plans.covered_end : plans.lines.front().start;
    CFIndex end = plans.covered_end;
    f->string_range = CFRangeMake(start, std::max<CFIndex>(0, end - start));
    f->visible_range = f->string_range;
    f->path = static_cast<CGPathRef>(CFRetain(path));
    f->frame_attrs = frame_attrs ? static_cast<CFDictionaryRef>(CFRetain(frame_attrs)) : nullptr;

    double step = !plans.lines.empty() ? plans.lines.front().step : 0;
    double y0 = bounds.origin.y + bounds.size.height - plans.first_ascent;
    for (size_t i = 0; i < f->line_ptrs.size() && i < plans.lines.size(); ++i) {
        LineImpl *li = borrow_line_impl(f->line_ptrs[i]);
        double w = li ? li->width : 0;
        uint8_t alignment = plans.lines[i].alignment;
        double ox = bounds.origin.x;
        if (alignment == kCTTextAlignmentRight)
            ox = bounds.origin.x + std::max(0.0, bounds.size.width - w);
        else if (alignment == kCTTextAlignmentCenter)
            ox = bounds.origin.x + std::max(0.0, (bounds.size.width - w) * 0.5);
        double oy = y0 - static_cast<double>(i) * step;
        f->origins.push_back({ox, oy});
    }
    cf_publish(&o->base, CT_FRAME, finalize_frame);
    return reinterpret_cast<CTFrameRef>(o);
}

} // namespace

extern "C" {
CFStringRef kCTFontAttributeName = nullptr;
CFStringRef kCTForegroundColorAttributeName = nullptr;
CFStringRef kCTForegroundColorFromContextAttributeName = nullptr;
CFStringRef kCTBackgroundColorAttributeName = nullptr;
CFStringRef kCTParagraphStyleAttributeName = nullptr;
CFStringRef kCTKernAttributeName = nullptr;
CFStringRef kCTTrackingAttributeName = nullptr;
CFStringRef kCTUnderlineStyleAttributeName = nullptr;
CFStringRef kCTLigatureAttributeName = nullptr;
CFStringRef kCTLanguageAttributeName = nullptr;
} // extern "C"

__attribute__((constructor)) static void init_coretext_constants(void) {
    kCTFontAttributeName = CFStringCreateWithCString(nullptr, "CTFont", kCFStringEncodingUTF8);
    kCTForegroundColorAttributeName = CFStringCreateWithCString(nullptr, "CTForegroundColor", kCFStringEncodingUTF8);
    kCTForegroundColorFromContextAttributeName = CFStringCreateWithCString(nullptr, "CTForegroundColorFromContext", kCFStringEncodingUTF8);
    kCTBackgroundColorAttributeName = CFStringCreateWithCString(nullptr, "CTBackgroundColor", kCFStringEncodingUTF8);
    kCTParagraphStyleAttributeName = CFStringCreateWithCString(nullptr, "CTParagraphStyle", kCFStringEncodingUTF8);
    kCTKernAttributeName = CFStringCreateWithCString(nullptr, "CTKern", kCFStringEncodingUTF8);
    kCTTrackingAttributeName = CFStringCreateWithCString(nullptr, "CTTracking", kCFStringEncodingUTF8);
    kCTUnderlineStyleAttributeName = CFStringCreateWithCString(nullptr, "CTUnderlineStyle", kCFStringEncodingUTF8);
    kCTLigatureAttributeName = CFStringCreateWithCString(nullptr, "CTLigature", kCFStringEncodingUTF8);
    kCTLanguageAttributeName = CFStringCreateWithCString(nullptr, "CTLanguage", kCFStringEncodingUTF8);
}

extern "C" {

// ================= CFAttributedString =================

CFTypeID CFAttributedStringGetTypeID(void) { return CF_ATTR_STRING; }

CFAttributedStringRef CFAttributedStringCreate(CFAllocatorRef alloc, CFStringRef str,
                                               CFDictionaryRef attributes) {
    (void)alloc;
    CFStringRef retained = static_cast<CFStringRef>(cf_lookup(str, CF_STRING, true));
    if (!retained)
        return nullptr;
    CFIndex len = CFStringGetLength(retained);
    std::vector<uint16_t> units(static_cast<size_t>(std::max<CFIndex>(len, 0)));
    if (len > 0)
        CFStringGetCharacters(retained, CFRangeMake(0, len), units.data());
    CFRelease(retained);
    return reinterpret_cast<CFAttributedStringRef>(
        create_attr_object(units.data(), len, attributes, false, 0));
}

CFAttributedStringRef CFAttributedStringCreateWithSubstring(CFAllocatorRef alloc,
                                                            CFAttributedStringRef aStr,
                                                            CFRange range) {
    (void)alloc;
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    AttrImpl *src = o->impl;
    CFIndex total = static_cast<CFIndex>(src->chars.size());
    CFAttributedStringRef out = nullptr;
    if (valid_subrange(range, total)) {
        out = reinterpret_cast<CFAttributedStringRef>(create_attr_object(
            src->chars.data() + range.location, range.length, nullptr, false, 0));
        AttrObj *dst_o = static_cast<AttrObj *>(cf_lookup(out, CF_ATTR_STRING, false));
        if (dst_o && dst_o->impl) {
            AttrImpl *dst = dst_o->impl;
            for (const AttrSpan &s : dst->spans)
                if (s.attrs)
                    CFRelease(s.attrs);
            dst->spans.clear();
            for (const AttrSpan &s : src->spans) {
                CFIndex lo = std::max(s.loc, range.location);
                CFIndex hi = std::min(s.loc + s.len, range.location + range.length);
                if (hi > lo) {
                    CFDictionaryRef copy = s.attrs ? static_cast<CFDictionaryRef>(CFRetain(s.attrs)) : nullptr;
                    dst->spans.push_back({lo - range.location, hi - lo, copy});
                }
            }
            normalize_attr_spans(dst);
        }
    }
    CFRelease(o);
    return out;
}

CFAttributedStringRef CFAttributedStringCreateCopy(CFAllocatorRef alloc, CFAttributedStringRef aStr) {
    (void)alloc;
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    CFIndex total = static_cast<CFIndex>(o->impl->chars.size());
    CFMutableAttributedStringRef created = create_attr_object(
        o->impl->chars.data(), total, nullptr, false, 0);
    AttrObj *dst_o = created ? static_cast<AttrObj *>(cf_lookup(created, CF_ATTR_STRING, false)) : nullptr;
    if (dst_o && dst_o->impl) {
        for (const AttrSpan &s : dst_o->impl->spans)
            if (s.attrs)
                CFRelease(s.attrs);
        dst_o->impl->spans.clear();
        for (const AttrSpan &s : o->impl->spans) {
            CFDictionaryRef d = s.attrs ? static_cast<CFDictionaryRef>(CFRetain(s.attrs)) : nullptr;
            dst_o->impl->spans.push_back({s.loc, s.len, d});
        }
        normalize_attr_spans(dst_o->impl);
    }
    CFRelease(o);
    return reinterpret_cast<CFAttributedStringRef>(created);
}

CFStringRef CFAttributedStringGetString(CFAttributedStringRef aStr) {
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    AttrImpl *a = o->impl;
    if (!a->cached_str) {
        a->cached_str = CFStringCreateWithCharacters(
            nullptr, a->chars.empty() ? nullptr : a->chars.data(),
            static_cast<CFIndex>(a->chars.size()));
    }
    CFStringRef out = a->cached_str; // borrowed (Get rule), owned by aStr
    CFRelease(o);
    return out;
}

CFIndex CFAttributedStringGetLength(CFAttributedStringRef aStr) {
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return 0;
    CFIndex len = static_cast<CFIndex>(o->impl->chars.size());
    CFRelease(o);
    return len;
}

CFDictionaryRef CFAttributedStringGetAttributes(CFAttributedStringRef aStr, CFIndex loc,
                                                CFRange *effectiveRange) {
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    AttrImpl *a = o->impl;
    CFIndex total = static_cast<CFIndex>(a->chars.size());
    CFDictionaryRef out = nullptr;
    if (loc >= 0 && loc < total) {
        const AttrSpan *s = find_attr_span(a, loc, nullptr);
        if (s) {
            out = s->attrs;
            if (effectiveRange)
                *effectiveRange = CFRangeMake(s->loc, s->len);
        }
    }
    CFRelease(o);
    return out;
}

CFTypeRef CFAttributedStringGetAttribute(CFAttributedStringRef aStr, CFIndex loc,
                                         CFStringRef attrName, CFRange *effectiveRange) {
    if (!attrName || !cf_lookup(attrName, CF_STRING, false))
        return nullptr;
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    AttrImpl *a = o->impl;
    CFIndex total = static_cast<CFIndex>(a->chars.size());
    CFTypeRef out = nullptr;
    if (loc >= 0 && loc < total) {
        CFIndex si = 0;
        const AttrSpan *s = find_attr_span(a, loc, &si);
        if (s) {
            out = s->attrs ? CFDictionaryGetValue(s->attrs, attrName) : nullptr;
            if (effectiveRange) {
                CFIndex lo = s->loc, hi = s->loc + s->len;
                CFIndex n = static_cast<CFIndex>(a->spans.size());
                for (CFIndex i = si - 1; i >= 0; --i) {
                    const AttrSpan &p = a->spans[static_cast<size_t>(i)];
                    const void *pv = p.attrs ? CFDictionaryGetValue(p.attrs, attrName) : nullptr;
                    bool eq = (pv == out) || (pv && out && CFEqual(pv, out));
                    if (!eq)
                        break;
                    lo = p.loc;
                }
                for (CFIndex i = si + 1; i < n; ++i) {
                    const AttrSpan &nx = a->spans[static_cast<size_t>(i)];
                    const void *nv = nx.attrs ? CFDictionaryGetValue(nx.attrs, attrName) : nullptr;
                    bool eq = (nv == out) || (nv && out && CFEqual(nv, out));
                    if (!eq)
                        break;
                    hi = nx.loc + nx.len;
                }
                *effectiveRange = CFRangeMake(lo, hi - lo);
            }
        }
    }
    CFRelease(o);
    return out;
}

CFDictionaryRef CFAttributedStringGetAttributesAndLongestEffectiveRange(
    CFAttributedStringRef aStr, CFIndex loc, CFRange inRange, CFRange *longestEffectiveRange) {
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    CFIndex total = static_cast<CFIndex>(o->impl->chars.size());
    if (!valid_subrange(inRange, total) || loc < inRange.location ||
        loc >= inRange.location + inRange.length) {
        CFRelease(o);
        return nullptr;
    }
    CFRelease(o);
    CFRange eff = {0, 0};
    CFDictionaryRef attrs = CFAttributedStringGetAttributes(aStr, loc, &eff);
    if (longestEffectiveRange) {
        CFIndex lo = std::max(eff.location, inRange.location);
        CFIndex hi = std::min(eff.location + eff.length, inRange.location + inRange.length);
        *longestEffectiveRange = CFRangeMake(lo, std::max<CFIndex>(0, hi - lo));
    }
    return attrs;
}

CFTypeRef CFAttributedStringGetAttributeAndLongestEffectiveRange(
    CFAttributedStringRef aStr, CFIndex loc, CFStringRef attrName, CFRange inRange,
    CFRange *longestEffectiveRange) {
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    CFIndex total = static_cast<CFIndex>(o->impl->chars.size());
    if (!valid_subrange(inRange, total) || loc < inRange.location ||
        loc >= inRange.location + inRange.length || !attrName ||
        !cf_lookup(attrName, CF_STRING, false)) {
        CFRelease(o);
        return nullptr;
    }
    CFRelease(o);
    CFRange eff = {0, 0};
    CFTypeRef val = CFAttributedStringGetAttribute(aStr, loc, attrName, &eff);
    if (longestEffectiveRange) {
        CFIndex lo = std::max(eff.location, inRange.location);
        CFIndex hi = std::min(eff.location + eff.length, inRange.location + inRange.length);
        *longestEffectiveRange = CFRangeMake(lo, std::max<CFIndex>(0, hi - lo));
    }
    return val;
}

CFMutableAttributedStringRef CFAttributedStringCreateMutable(CFAllocatorRef alloc,
                                                            CFIndex maxLength) {
    (void)alloc;
    if (maxLength < 0)
        return nullptr;
    return create_attr_object(nullptr, 0, nullptr, true, maxLength);
}

CFMutableAttributedStringRef CFAttributedStringCreateMutableCopy(CFAllocatorRef alloc,
                                                                CFIndex maxLength,
                                                                CFAttributedStringRef aStr) {
    (void)alloc;
    AttrObj *o = attr_from_handle(aStr);
    if (!o)
        return nullptr;
    CFIndex len = static_cast<CFIndex>(o->impl->chars.size());
    if (maxLength < 0 || (maxLength > 0 && len > maxLength)) {
        CFRelease(o);
        return nullptr;
    }
    CFMutableAttributedStringRef created = create_attr_object(
        o->impl->chars.data(), len, nullptr, true, maxLength);
    AttrObj *dst_o = created ? static_cast<AttrObj *>(cf_lookup(created, CF_ATTR_STRING, false)) : nullptr;
    if (dst_o && dst_o->impl) {
        dst_o->impl->spans.clear();
        for (const AttrSpan &s : o->impl->spans) {
            CFDictionaryRef d = s.attrs ? static_cast<CFDictionaryRef>(CFRetain(s.attrs)) : nullptr;
            dst_o->impl->spans.push_back({s.loc, s.len, d});
        }
        normalize_attr_spans(dst_o->impl);
    }
    CFRelease(o);
    return created;
}

void CFAttributedStringReplaceString(CFMutableAttributedStringRef aStr, CFRange range,
                                     CFStringRef replacement) {
    AttrObj *o = mutable_attr_from_handle(aStr);
    if (!o)
        return;
    AttrImpl *a = o->impl;
    CFIndex len = static_cast<CFIndex>(a->chars.size());
    CFStringRef rep_ret = static_cast<CFStringRef>(cf_lookup(replacement, CF_STRING, true));
    if (!rep_ret || !valid_subrange(range, len)) {
        if (rep_ret)
            CFRelease(rep_ret);
        CFRelease(o);
        return;
    }
    CFIndex rep_len = CFStringGetLength(rep_ret);
    std::vector<uint16_t> rep_units(static_cast<size_t>(std::max<CFIndex>(rep_len, 0)));
    if (rep_len > 0)
        CFStringGetCharacters(rep_ret, CFRangeMake(0, rep_len), rep_units.data());
    CFRelease(rep_ret);

    CFIndex new_len = len - range.length + rep_len;
    if (a->maxLength > 0 && new_len > a->maxLength) {
        CFRelease(o);
        return;
    }

    split_attr_spans_at(a, range.location);
    split_attr_spans_at(a, range.location + range.length);

    // Inherit attributes from the span at range.location (or preceding span).
    CFDictionaryRef inherit = nullptr;
    const AttrSpan *at = find_attr_span(a, range.location < len ? range.location : (len > 0 ? len - 1 : 0), nullptr);
    if (at && at->attrs)
        inherit = static_cast<CFDictionaryRef>(CFRetain(at->attrs));

    std::vector<AttrSpan> next;
    for (const AttrSpan &s : a->spans) {
        if (s.loc + s.len <= range.location || s.loc >= range.location + range.length)
            next.push_back(s);
        else if (s.attrs)
            CFRelease(s.attrs);
    }
    if (rep_len > 0)
        next.push_back({range.location, rep_len, inherit});
    else if (inherit)
        CFRelease(inherit);

    std::sort(next.begin(), next.end(), [](const AttrSpan &x, const AttrSpan &y) { return x.loc < y.loc; });
    a->spans.swap(next);
    normalize_attr_spans(a);

    std::vector<uint16_t> merged;
    merged.reserve(static_cast<size_t>(new_len));
    merged.insert(merged.end(), a->chars.begin(), a->chars.begin() + range.location);
    merged.insert(merged.end(), rep_units.begin(), rep_units.end());
    merged.insert(merged.end(), a->chars.begin() + range.location + range.length, a->chars.end());
    a->chars.swap(merged);
    if (a->cached_str) {
        CFRelease(a->cached_str);
        a->cached_str = nullptr;
    }
    CFRelease(o);
}

static void mutate_attr_range(CFMutableAttributedStringRef aStr, CFRange range,
                              CFDictionaryRef changes, CFStringRef key, CFTypeRef value,
                              bool clear_base) {
    AttrObj *o = mutable_attr_from_handle(aStr);
    if (!o)
        return;
    AttrImpl *a = o->impl;
    CFIndex len = static_cast<CFIndex>(a->chars.size());
    if (!valid_subrange(range, len) || range.length == 0 || (changes && !cf_lookup(changes, CF_DICTIONARY, false))) {
        CFRelease(o);
        return;
    }
    split_attr_spans_at(a, range.location);
    split_attr_spans_at(a, range.location + range.length);
    for (AttrSpan &s : a->spans) {
        if (s.loc >= range.location && s.loc + s.len <= range.location + range.length) {
            CFDictionaryRef nd = make_modified_attrs(s.attrs, changes, key, value, clear_base);
            attr_span_set_dict(s, nd);
        }
    }
    normalize_attr_spans(a);
    CFRelease(o);
}

void CFAttributedStringSetAttributes(CFMutableAttributedStringRef aStr, CFRange range,
                                     CFDictionaryRef replacement, Boolean clearOtherAttributes) {
    mutate_attr_range(aStr, range, replacement, nullptr, nullptr, clearOtherAttributes != 0);
}

void CFAttributedStringSetAttribute(CFMutableAttributedStringRef aStr, CFRange range,
                                    CFStringRef attrName, CFTypeRef value) {
    if (!attrName || !cf_lookup(attrName, CF_STRING, false) || !value)
        return;
    mutate_attr_range(aStr, range, nullptr, attrName, value, false);
}

void CFAttributedStringAddAttribute(CFMutableAttributedStringRef aStr, CFRange range,
                                    CFStringRef attrName, CFTypeRef value) {
    CFAttributedStringSetAttribute(aStr, range, attrName, value);
}

void CFAttributedStringRemoveAttribute(CFMutableAttributedStringRef aStr, CFRange range,
                                       CFStringRef attrName) {
    if (!attrName || !cf_lookup(attrName, CF_STRING, false))
        return;
    mutate_attr_range(aStr, range, nullptr, attrName, nullptr, false);
}

// ================= CTFont =================

uint32_t CTGetCoreTextVersion(void) { return 0x000B0000; }
CFTypeID CTFontGetTypeID(void) { return CT_FONT; }

CTFontRef CTFontCreateWithName(CFStringRef name, CGFloat size, const CGAffineTransform *matrix) {
    if (!name || !cf_lookup(name, CF_STRING, false) || !std::isfinite(size) || size < 0)
        return nullptr;
    if (size == 0)
        size = 12.0;
    std::string utf8 = cf_to_utf8(name);
    return create_named_font(utf8, size, matrix);
}

CGFloat CTFontGetSize(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    return f ? f->size : 0;
}

CGAffineTransform CTFontGetMatrix(CTFontRef font) {
    FontImpl *f = borrow_font_impl(font);
    return f ? f->matrix : CGAffineTransformMake(1, 0, 0, 1, 0, 0);
}

CGFloat CTFontGetAscent(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    if (!f)
        return 0;
    double a = 0, d = 0, l = 0;
    font_vertical_metrics(f, a, d, l);
    return a;
}

CGFloat CTFontGetDescent(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    if (!f)
        return 0;
    double a = 0, d = 0, l = 0;
    font_vertical_metrics(f, a, d, l);
    return d;
}

CGFloat CTFontGetLeading(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    if (!f)
        return 0;
    double a = 0, d = 0, l = 0;
    font_vertical_metrics(f, a, d, l);
    return l;
}

unsigned int CTFontGetUnitsPerEm(CTFontRef font) {
    FontImpl *f = borrow_font_impl(font);
    return f ? f->units_per_em : 0;
}

CFIndex CTFontGetGlyphCount(CTFontRef font) {
    FontImpl *f = borrow_font_impl(font);
    if (!f)
        return 0;
    MutexGuard guard(&f->lock);
    return static_cast<CFIndex>(f->face->num_glyphs);
}

CGRect CTFontGetBoundingBox(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    if (!f)
        return CGRectMake(0, 0, 0, 0);
    double s = font_scale(f);
    MutexGuard guard(&f->lock);
    FT_BBox box = f->face->bbox;
    double w = (box.xMax - box.xMin) * s, h = (box.yMax - box.yMin) * s;
    if (w <= 0 || h <= 0)
        w = h = f->size;
    return CGRectMake(box.xMin * s, box.yMin * s, w, h);
}

CGFloat CTFontGetUnderlinePosition(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    if (!f)
        return 0;
    MutexGuard guard(&f->lock);
    return f->face->underline_position * font_scale(f);
}

CGFloat CTFontGetUnderlineThickness(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    if (!f)
        return 0;
    MutexGuard guard(&f->lock);
    double t = f->face->underline_thickness * font_scale(f);
    return t > 0 ? t : f->size / 16.0;
}

static double measured_glyph_height(FontImpl *f, uint32_t cp) {
    MutexGuard guard(&f->lock);
    FT_UInt g = FT_Get_Char_Index(f->face, cp);
    if (!g || FT_Load_Glyph(f->face, g, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0)
        return 0;
    FT_BBox box;
    FT_Outline_Get_CBox(&f->face->glyph->outline, &box);
    return std::max(0.0, (box.yMax - box.yMin) * font_scale(f));
}

CGFloat CTFontGetXHeight(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    return f ? measured_glyph_height(f, 'x') : 0;
}

CGFloat CTFontGetCapHeight(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    return f ? measured_glyph_height(f, 'H') : 0;
}

CFStringRef CTFontCopyFamilyName(CTFontRef font) {
    FontImpl *f = borrow_font_impl(font);
    return f ? cf_string_from_utf8(f->family.c_str()) : nullptr;
}

CFStringRef CTFontCopyPostScriptName(CTFontRef font) {
    FontImpl *f = borrow_font_impl(font);
    return f ? cf_string_from_utf8(f->psname.c_str()) : nullptr;
}

CFStringRef CTFontCopyFullName(CTFontRef self) {
    FontImpl *f = borrow_font_impl(self);
    return f ? cf_string_from_utf8(f->fullname.c_str()) : nullptr;
}

CFStringRef CTFontCopyDisplayName(CTFontRef font) {
    FontImpl *f = borrow_font_impl(font);
    return f ? cf_string_from_utf8(f->family.c_str()) : nullptr;
}

bool CTFontGetGlyphsForCharacters(CTFontRef font, const UniChar *characters,
                                  CGGlyph *glyphs, CFIndex count) {
    FontImpl *f = borrow_font_impl(font);
    if (!f || count < 0 || (count > 0 && !characters))
        return false;
    if (count == 0)
        return true;
    std::vector<CGGlyph> tmp(static_cast<size_t>(count), 0);
    bool all = true;
    {
        MutexGuard guard(&f->lock);
        for (CFIndex i = 0; i < count; ++i) {
            uint32_t cp = characters[i];
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < count &&
                characters[i + 1] >= 0xDC00 && characters[i + 1] <= 0xDFFF) {
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (static_cast<uint32_t>(characters[i + 1]) - 0xDC00u);
                tmp[static_cast<size_t>(i)] = static_cast<CGGlyph>(FT_Get_Char_Index(f->face, cp));
                tmp[static_cast<size_t>(i + 1)] = 0;
                if (tmp[static_cast<size_t>(i)] == 0)
                    all = false;
                ++i;
                continue;
            }
            CGGlyph g = static_cast<CGGlyph>(FT_Get_Char_Index(f->face, cp));
            tmp[static_cast<size_t>(i)] = g;
            if (g == 0)
                all = false;
        }
    }
    if (glyphs)
        std::memcpy(glyphs, tmp.data(), static_cast<size_t>(count) * sizeof(CGGlyph));
    return all;
}

double CTFontGetAdvancesForGlyphs(CTFontRef font, CTFontOrientation orientation,
                                  const CGGlyph *glyphs, CGSize *advances, CFIndex count) {
    FontImpl *f = borrow_font_impl(font);
    if (!f || count < 0 || (count > 0 && !glyphs))
        return 0;
    if (orientation != kCTFontOrientationDefault && orientation != kCTFontOrientationHorizontal) {
        if (advances)
            std::memset(advances, 0, static_cast<size_t>(count) * sizeof(CGSize));
        return 0;
    }
    double total = 0, s = font_scale(f);
    MutexGuard guard(&f->lock);
    for (CFIndex i = 0; i < count; ++i) {
        double adv = 0;
        if (FT_Load_Glyph(f->face, glyphs[i], FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0)
            adv = f->face->glyph->advance.x * s;
        if (advances)
            advances[i] = CGSizeMake(adv, 0);
        total += adv;
    }
    return total;
}

CGRect CTFontGetBoundingRectsForGlyphs(CTFontRef font, CTFontOrientation orientation,
                                       const CGGlyph *glyphs, CGRect *boundingRects,
                                       CFIndex count) {
    FontImpl *f = borrow_font_impl(font);
    if (!f || count < 0 || (count > 0 && !glyphs) ||
        (orientation != kCTFontOrientationDefault && orientation != kCTFontOrientationHorizontal)) {
        if (boundingRects && count > 0)
            std::memset(boundingRects, 0, static_cast<size_t>(count) * sizeof(CGRect));
        return CGRectMake(0, 0, 0, 0);
    }
    double s = font_scale(f);
    bool any = false;
    double ux0 = 0, uy0 = 0, ux1 = 0, uy1 = 0;
    MutexGuard guard(&f->lock);
    for (CFIndex i = 0; i < count; ++i) {
        CGRect r = CGRectMake(0, 0, 0, 0);
        if (FT_Load_Glyph(f->face, glyphs[i], FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0) {
            FT_BBox box;
            FT_Outline_Get_CBox(&f->face->glyph->outline, &box);
            r = CGRectMake(box.xMin * s, box.yMin * s,
                           (box.xMax - box.xMin) * s, (box.yMax - box.yMin) * s);
            if (r.size.width > 0 && r.size.height > 0) {
                if (!any) {
                    ux0 = r.origin.x; uy0 = r.origin.y;
                    ux1 = r.origin.x + r.size.width; uy1 = r.origin.y + r.size.height;
                    any = true;
                } else {
                    ux0 = std::min(ux0, r.origin.x); uy0 = std::min(uy0, r.origin.y);
                    ux1 = std::max(ux1, r.origin.x + r.size.width); uy1 = std::max(uy1, r.origin.y + r.size.height);
                }
            }
        }
        if (boundingRects)
            boundingRects[i] = r;
    }
    return any ? CGRectMake(ux0, uy0, ux1 - ux0, uy1 - uy0) : CGRectMake(0, 0, 0, 0);
}

// ================= CTRun =================

CFTypeID CTRunGetTypeID(void) { return CT_RUN; }

CFIndex CTRunGetGlyphCount(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return r ? static_cast<CFIndex>(r->glyphs.size()) : 0;
}

CFDictionaryRef CTRunGetAttributes(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return r ? r->attrs : nullptr; // borrowed (Get rule)
}

CTRunStatus CTRunGetStatus(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return r ? r->status : 0;
}

const CGGlyph *CTRunGetGlyphsPtr(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return (r && !r->glyphs.empty()) ? r->glyphs.data() : nullptr;
}

void CTRunGetGlyphs(CTRunRef run, CFRange range, CGGlyph *buffer) {
    RunImpl *r = borrow_run_impl(run);
    if (!r || !buffer)
        return;
    CFIndex start = 0, count = 0;
    if (range_in_bounds(range, static_cast<CFIndex>(r->glyphs.size()), start, count) && count > 0)
        std::memcpy(buffer, r->glyphs.data() + start, static_cast<size_t>(count) * sizeof(CGGlyph));
}

const CGPoint *CTRunGetPositionsPtr(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return (r && !r->positions.empty()) ? r->positions.data() : nullptr;
}

void CTRunGetPositions(CTRunRef run, CFRange range, CGPoint *buffer) {
    RunImpl *r = borrow_run_impl(run);
    if (!r || !buffer)
        return;
    CFIndex start = 0, count = 0;
    if (range_in_bounds(range, static_cast<CFIndex>(r->positions.size()), start, count) && count > 0)
        std::memcpy(buffer, r->positions.data() + start, static_cast<size_t>(count) * sizeof(CGPoint));
}

const CGSize *CTRunGetAdvancesPtr(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return (r && !r->advances.empty()) ? r->advances.data() : nullptr;
}

void CTRunGetAdvances(CTRunRef run, CFRange range, CGSize *buffer) {
    RunImpl *r = borrow_run_impl(run);
    if (!r || !buffer)
        return;
    CFIndex start = 0, count = 0;
    if (range_in_bounds(range, static_cast<CFIndex>(r->advances.size()), start, count) && count > 0)
        std::memcpy(buffer, r->advances.data() + start, static_cast<size_t>(count) * sizeof(CGSize));
}

const CFIndex *CTRunGetStringIndicesPtr(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return (r && !r->indices.empty()) ? r->indices.data() : nullptr;
}

void CTRunGetStringIndices(CTRunRef run, CFRange range, CFIndex *buffer) {
    RunImpl *r = borrow_run_impl(run);
    if (!r || !buffer)
        return;
    CFIndex start = 0, count = 0;
    if (range_in_bounds(range, static_cast<CFIndex>(r->indices.size()), start, count) && count > 0)
        std::memcpy(buffer, r->indices.data() + start, static_cast<size_t>(count) * sizeof(CFIndex));
}

CFRange CTRunGetStringRange(CTRunRef run) {
    RunImpl *r = borrow_run_impl(run);
    return r ? r->range : CFRangeMake(0, 0);
}

double CTRunGetTypographicBounds(CTRunRef run, CFRange range, CGFloat *ascent,
                                 CGFloat *descent, CGFloat *leading) {
    RunImpl *r = borrow_run_impl(run);
    if (!r)
        return 0;
    CFIndex start = 0, count = 0;
    double width = 0;
    if (range_in_bounds(range, static_cast<CFIndex>(r->advances.size()), start, count))
        for (CFIndex i = 0; i < count; ++i)
            width += r->advances[static_cast<size_t>(start + i)].width;
    if (ascent)
        *ascent = r->ascent;
    if (descent)
        *descent = r->descent;
    if (leading)
        *leading = r->leading;
    return width;
}

CGAffineTransform CTRunGetTextMatrix(CTRunRef run) {
    (void)run;
    return CGAffineTransformMake(1, 0, 0, 1, 0, 0);
}

void CTRunDraw(CTRunRef run, CGContextRef context, CFRange range) {
    RunImpl *r = borrow_run_impl(run);
    if (!r || !context)
        return;
    CFIndex start = 0, count = 0;
    if (!range_in_bounds(range, static_cast<CFIndex>(r->glyphs.size()), start, count) || count == 0)
        return;
    draw_glyphs_on_context(r->font, r->glyphs.data() + start, r->positions.data() + start,
                           static_cast<size_t>(count), context);
}

// ================= CTLine =================

CFTypeID CTLineGetTypeID(void) { return CT_LINE; }

CTLineRef CTLineCreateWithAttributedString(CFAttributedStringRef attrString) {
    AttrObj *o = attr_from_handle(attrString);
    if (!o)
        return nullptr;
    CFIndex len = static_cast<CFIndex>(o->impl->chars.size());
    CTLineRef line = create_line_for_range(o->impl, 0, len);
    CFRelease(o);
    return line;
}

CFIndex CTLineGetGlyphCount(CTLineRef line) {
    LineImpl *l = borrow_line_impl(line);
    if (!l)
        return 0;
    CFIndex n = 0;
    for (CTRunRef run : l->run_ptrs)
        n += CTRunGetGlyphCount(run);
    return n;
}

CFArrayRef CTLineGetGlyphRuns(CTLineRef line) {
    LineImpl *l = borrow_line_impl(line);
    return l ? l->runs_array : nullptr; // borrowed (Get rule)
}

CFRange CTLineGetStringRange(CTLineRef line) {
    LineImpl *l = borrow_line_impl(line);
    return l ? l->range : CFRangeMake(0, 0);
}

void CTLineDraw(CTLineRef line, CGContextRef context) {
    LineImpl *l = borrow_line_impl(line);
    if (!l || !context)
        return;
    for (CTRunRef run : l->run_ptrs) {
        RunImpl *r = borrow_run_impl(run);
        if (r && !r->glyphs.empty())
            draw_glyphs_on_context(r->font, r->glyphs.data(), r->positions.data(),
                                   r->glyphs.size(), context);
    }
}

double CTLineGetTypographicBounds(CTLineRef line, CGFloat *ascent, CGFloat *descent,
                                  CGFloat *leading) {
    LineImpl *l = borrow_line_impl(line);
    if (!l) {
        if (ascent)
            *ascent = 0;
        if (descent)
            *descent = 0;
        if (leading)
            *leading = 0;
        return 0;
    }
    if (ascent)
        *ascent = l->ascent;
    if (descent)
        *descent = l->descent;
    if (leading)
        *leading = l->leading;
    return l->width;
}

CGRect CTLineGetBoundsWithOptions(CTLineRef line, CTLineBoundsOptions options) {
    LineImpl *l = borrow_line_impl(line);
    if (!l)
        return CGRectMake(0, 0, 0, 0);
    if (options & kCTLineBoundsUseGlyphPathBounds)
        return l->ink_bounds;
    (void)options;
    return CGRectMake(0, -l->descent, l->width, l->ascent + l->descent);
}

CGRect CTLineGetImageBounds(CTLineRef line, CGContextRef context) {
    (void)context;
    LineImpl *l = borrow_line_impl(line);
    return l ? l->ink_bounds : CGRectMake(0, 0, 0, 0);
}

CFIndex CTLineGetStringIndexForPosition(CTLineRef line, CGPoint position) {
    LineImpl *l = borrow_line_impl(line);
    if (!l)
        return 0;
    CFIndex line_end = l->range.location + l->range.length;
    if (l->clusters.empty())
        return l->range.location;
    if (!std::isfinite(position.x))
        return l->range.location;
    for (const ClusterBox &b : l->clusters) {
        double mid = (b.x0 + b.x1) * 0.5;
        if (position.x < mid)
            return b.index;
    }
    return line_end;
}

CGFloat CTLineGetOffsetForStringIndex(CTLineRef line, CFIndex charIndex,
                                      CGFloat *secondaryOffset) {
    if (secondaryOffset)
        *secondaryOffset = 0;
    LineImpl *l = borrow_line_impl(line);
    if (!l || l->clusters.empty())
        return 0;
    CFIndex line_end = l->range.location + l->range.length;
    if (charIndex <= l->range.location)
        return l->clusters.front().x0;
    if (charIndex >= line_end)
        return l->width;
    double offset = l->clusters.front().x0;
    for (const ClusterBox &b : l->clusters) {
        if (b.index == charIndex)
            return b.x0;
        if (b.index < charIndex)
            offset = b.x0;
        else
            break;
    }
    return offset;
}

// ================= CTParagraphStyle =================

CFTypeID CTParagraphStyleGetTypeID(void) { return CT_PARA_STYLE; }

CTParagraphStyleRef CTParagraphStyleCreate(const CTParagraphStyleSetting *settings,
                                          size_t settingCount) {
    if (settingCount > 0 && !settings)
        return nullptr;
    ParaObj *o = static_cast<ParaObj *>(std::calloc(1, sizeof(ParaObj)));
    if (!o)
        return nullptr;
    o->impl = new (std::nothrow) ParaImpl();
    if (!o->impl) {
        std::free(o);
        return nullptr;
    }
    for (size_t i = 0; i < settingCount; ++i) {
        const CTParagraphStyleSetting &in = settings[i];
        if (!in.value || in.valueSize == 0 || in.valueSize > 1024)
            continue;
        bool replaced = false;
        for (ParaSetting &existing : o->impl->settings) {
            if (existing.spec == in.spec) {
                existing.size = in.valueSize;
                existing.bytes.assign(static_cast<const uint8_t *>(in.value),
                                      static_cast<const uint8_t *>(in.value) + in.valueSize);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            ParaSetting s{in.spec, in.valueSize,
                          std::vector<uint8_t>(static_cast<const uint8_t *>(in.value),
                                               static_cast<const uint8_t *>(in.value) + in.valueSize)};
            o->impl->settings.push_back(std::move(s));
        }
    }
    cf_publish(&o->base, CT_PARA_STYLE, finalize_para);
    return reinterpret_cast<CTParagraphStyleRef>(o);
}

bool CTParagraphStyleGetValueForSpecifier(CTParagraphStyleRef paragraphStyle,
                                          CTParagraphStyleSpecifier spec,
                                          size_t valueBufferSize, void *valueBuffer) {
    if (!valueBuffer)
        return false;
    ParaObj *o = para_from_handle(paragraphStyle);
    if (!o)
        return false;
    bool found = false;
    for (const ParaSetting &s : o->impl->settings) {
        if (s.spec == spec && s.size <= valueBufferSize) {
            std::memcpy(valueBuffer, s.bytes.data(), s.size);
            found = true;
            break;
        }
    }
    CFRelease(o);
    return found;
}

CTParagraphStyleRef CTParagraphStyleCreateCopy(CTParagraphStyleRef paragraphStyle) {
    ParaObj *o = para_from_handle(paragraphStyle);
    if (!o)
        return nullptr;
    std::vector<CTParagraphStyleSetting> settings;
    for (const ParaSetting &s : o->impl->settings)
        settings.push_back({s.spec, s.size, s.bytes.data()});
    CTParagraphStyleRef copy = CTParagraphStyleCreate(
        settings.empty() ? nullptr : settings.data(), settings.size());
    CFRelease(o);
    return copy;
}

// ================= CTFramesetter / CTFrame =================

CFTypeID CTFramesetterGetTypeID(void) { return CT_FRAMESETTER; }

CTFramesetterRef CTFramesetterCreateWithAttributedString(CFAttributedStringRef attrString) {
    AttrObj *a = attr_from_handle(attrString);
    if (!a)
        return nullptr;
    CFRelease(a);
    FrameSetterObj *o = static_cast<FrameSetterObj *>(std::calloc(1, sizeof(FrameSetterObj)));
    if (!o)
        return nullptr;
    o->impl = new (std::nothrow) FrameSetterImpl();
    if (!o->impl) {
        std::free(o);
        return nullptr;
    }
    o->impl->attr = static_cast<CFAttributedStringRef>(CFRetain(attrString));
    cf_publish(&o->base, CT_FRAMESETTER, finalize_framesetter);
    return reinterpret_cast<CTFramesetterRef>(o);
}

static void trim_plans_to_height(PlanResult &plans, double top_y, double bottom_y) {
    if (plans.lines.empty())
        return;
    size_t keep = 0;
    double step = plans.lines.front().step;
    for (size_t i = 0; i < plans.lines.size(); ++i) {
        const FrameLinePlan &lp = plans.lines[i];
        double baseline = top_y - plans.first_ascent - static_cast<double>(i) * step;
        if (baseline - lp.descent < bottom_y - 1e-6)
            break;
        keep = i + 1;
    }
    if (keep == 0) {
        CFIndex start = plans.lines.front().start;
        plans.lines.clear();
        plans.covered_end = start;
        plans.first_ascent = 0;
        plans.last_descent = 0;
    } else {
        plans.lines.resize(keep);
        plans.covered_end = plans.lines.back().end;
        plans.last_descent = plans.lines.back().descent;
    }
}

CTFrameRef CTFramesetterCreateFrame(CTFramesetterRef framesetter, CFRange stringRange,
                                    CGPathRef path, CFDictionaryRef frameAttributes) {
    if (!path || !cf_lookup(path, CG_PATH, false))
        return nullptr;
    if (frameAttributes && !cf_lookup(frameAttributes, CF_DICTIONARY, false))
        return nullptr;
    FrameSetterObj *fso = static_cast<FrameSetterObj *>(cf_lookup(framesetter, CT_FRAMESETTER, true));
    if (!fso || !fso->impl || !fso->impl->attr) {
        if (fso)
            CFRelease(fso);
        return nullptr;
    }
    CFStringRef str_ret = static_cast<CFStringRef>(CFRetain(CFAttributedStringGetString(fso->impl->attr)));
    CFIndex total = str_ret ? CFStringGetLength(str_ret) : 0;
    if (str_ret)
        CFRelease(str_ret);
    CGRect b = CGPathGetBoundingBox(path);
    if (!std::isfinite(b.origin.x) || !std::isfinite(b.origin.y) ||
        !std::isfinite(b.size.width) || !std::isfinite(b.size.height) ||
        b.size.width <= 0 || b.size.height <= 0 || stringRange.location < 0 ||
        stringRange.length < 0 || stringRange.location > total) {
        CFRelease(fso);
        return nullptr;
    }
    CFIndex start = stringRange.location;
    CFIndex avail = stringRange.length == 0 ? (total - start) : std::min(stringRange.length, total - start);
    CFIndex limit = start + avail;

    AttrObj *ao = static_cast<AttrObj *>(cf_lookup(fso->impl->attr, CF_ATTR_STRING, true));
    CFRelease(fso);
    if (!ao)
        return nullptr;
    LayoutScratch scratch(12.0);
    PlanResult plans;
    compute_line_plan(ao->impl, start, limit, b.size.width, scratch, plans);
    trim_plans_to_height(plans, b.origin.y + b.size.height, b.origin.y);

    CTFrameRef out = build_frame_object(ao->impl, plans, path, frameAttributes, b);
    CFRelease(ao);
    return out;
}

CGSize CTFramesetterSuggestFrameSizeWithConstraints(CTFramesetterRef framesetter,
                                                    CFRange stringRange,
                                                    CFDictionaryRef frameAttributes,
                                                    CGSize constraints, CFRange *fitRange) {
    (void)frameAttributes;
    FrameSetterObj *fso = static_cast<FrameSetterObj *>(cf_lookup(framesetter, CT_FRAMESETTER, true));
    if (!fso || !fso->impl || !fso->impl->attr) {
        if (fso)
            CFRelease(fso);
        return CGSizeMake(0, 0);
    }
    CFStringRef str_ret = static_cast<CFStringRef>(CFRetain(CFAttributedStringGetString(fso->impl->attr)));
    CFIndex total = str_ret ? CFStringGetLength(str_ret) : 0;
    if (str_ret)
        CFRelease(str_ret);
    if (stringRange.location < 0 || stringRange.length < 0 || stringRange.location > total) {
        CFRelease(fso);
        return CGSizeMake(0, 0);
    }
    CFIndex start = stringRange.location;
    CFIndex avail = stringRange.length == 0 ? (total - start) : std::min(stringRange.length, total - start);
    CFIndex limit = start + avail;
    double width_limit = constraints.width;
    if (!std::isfinite(width_limit) || width_limit <= 0)
        width_limit = 1e6;

    AttrObj *ao = static_cast<AttrObj *>(cf_lookup(fso->impl->attr, CF_ATTR_STRING, true));
    CFRelease(fso);
    if (!ao)
        return CGSizeMake(0, 0);
    LayoutScratch scratch(12.0);
    PlanResult plans;
    compute_line_plan(ao->impl, start, limit, width_limit, scratch, plans);
    bool limited_height = std::isfinite(constraints.height) && constraints.height > 0;
    if (limited_height)
        trim_plans_to_height(plans, constraints.height, 0);

    double max_w = 0;
    for (const FrameLinePlan &lp : plans.lines)
        max_w = std::max(max_w, lp.width);
    double height = 0;
    if (!plans.lines.empty()) {
        double step = plans.lines.front().step;
        height = plans.first_ascent + static_cast<double>(plans.lines.size() - 1) * step + plans.last_descent;
    }
    if (fitRange)
        *fitRange = CFRangeMake(start, std::max<CFIndex>(0, plans.covered_end - start));
    CFRelease(ao);
    return CGSizeMake(max_w, height);
}

CFTypeID CTFrameGetTypeID(void) { return CT_FRAME; }

CFRange CTFrameGetStringRange(CTFrameRef frame) {
    FrameImpl *f = borrow_frame_impl(frame);
    return f ? f->string_range : CFRangeMake(0, 0);
}

CFRange CTFrameGetVisibleStringRange(CTFrameRef frame) {
    FrameImpl *f = borrow_frame_impl(frame);
    return f ? f->visible_range : CFRangeMake(0, 0);
}

CGPathRef CTFrameGetPath(CTFrameRef frame) {
    FrameImpl *f = borrow_frame_impl(frame);
    return f ? f->path : nullptr; // borrowed (Get rule)
}

CFDictionaryRef CTFrameGetFrameAttributes(CTFrameRef frame) {
    FrameImpl *f = borrow_frame_impl(frame);
    return f ? f->frame_attrs : nullptr; // borrowed (Get rule)
}

CFArrayRef CTFrameGetLines(CTFrameRef frame) {
    FrameImpl *f = borrow_frame_impl(frame);
    return f ? f->lines_array : nullptr; // borrowed (Get rule)
}

void CTFrameGetLineOrigins(CTFrameRef frame, CFRange range, CGPoint *origins) {
    FrameImpl *f = borrow_frame_impl(frame);
    if (!f || !origins)
        return;
    CFIndex count = static_cast<CFIndex>(f->origins.size());
    CFIndex start = range.location < 0 ? 0 : range.location;
    if (start >= count)
        return;
    CFIndex n = (range.length < 0) ? 0 : (range.length == 0 ? count - start : std::min(range.length, count - start));
    for (CFIndex i = 0; i < n; ++i)
        origins[i] = f->origins[static_cast<size_t>(start + i)];
}

void CTFrameDraw(CTFrameRef frame, CGContextRef context) {
    FrameImpl *f = borrow_frame_impl(frame);
    if (!f || !context)
        return;
    for (size_t i = 0; i < f->line_ptrs.size() && i < f->origins.size(); ++i) {
        CGContextSaveGState(context);
        CGContextTranslateCTM(context, f->origins[i].x, f->origins[i].y);
        CTLineDraw(f->line_ptrs[i], context);
        CGContextRestoreGState(context);
    }
}

} // extern "C"
