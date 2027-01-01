// Comparison and search share counted UTF-16 and Unicode folding. Only
// search needs a map from folded boundaries back to the original string.
#include "cf_internal.h"
#include <stdlib.h>
#include <string.h>
#include <unicode/uchar.h>
#include <unicode/unorm2.h>
#include <unicode/uscript.h>
#include <unicode/ustring.h>

static const CFStringCompareFlags folds = kCFCompareCaseInsensitive | kCFCompareNonliteral |
                                          kCFCompareDiacriticInsensitive | kCFCompareWidthInsensitive;

struct folded {
    UniChar *units;
    CFIndex *offsets;
    CFIndex length, capacity;
};

static bool needs_folding(CFStringRef a, CFStringRef b, CFStringCompareFlags options)
{
    // Only ASCII has equal UTF-8 and UTF-16 lengths. Its folds never
    // expand, so both algorithms can compare the original units directly.
    return (options & folds) && (a->byte_count != a->length || b->byte_count != b->length);
}

// Record the source boundary on each side of a folded character. A match
// cannot begin or end inside an expansion such as sharp s -> ss.
static bool append(struct folded *out, const UniChar *units, int32_t count,
                   CFIndex start, CFIndex end, bool map)
{
    if (count > out->capacity - out->length) {
        const CFIndex limit = PTRDIFF_MAX / sizeof(CFIndex) - 1;
        if (count > limit - out->length)
            return false;
        CFIndex capacity = out->capacity > limit / 2 ? limit : 2 * out->capacity;
        if (capacity < out->length + count)
            capacity = out->length + count;
        if (capacity < 64)
            capacity = 64;
        UniChar *data = realloc(out->units, capacity * sizeof(*data));
        if (!data)
            return false;
        out->units = data;
        if (map) {
            CFIndex *offsets = realloc(out->offsets, (capacity + 1) * sizeof(*offsets));
            if (!offsets)
                return false;
            out->offsets = offsets;
        }
        out->capacity = capacity;
    }
    memcpy(out->units + out->length, units, count * sizeof(*units));
    if (map) {
        CFIndex *offsets = out->offsets + out->length;
        offsets[0] = start;
        for (int32_t i = 1; i < count; ++i)
            offsets[i] = count == 2 && end - start == 2 && U16_IS_LEAD(units[0]) ? start + 1 : kCFNotFound;
        offsets[count] = end;
    }
    out->length += count;
    return true;
}

static UniChar ascii_lower(UniChar unit)
{
    return unit >= 'A' && unit <= 'Z' ? unit + ('a' - 'A') : unit;
}

static bool is_mark(UChar32 c)
{
    return (U_GET_GC_MASK(c) & U_GC_M_MASK) != 0;
}

// Limit accent removal to Latin, Greek, Cyrillic and ASCII bases. Applying
// it to every script would also remove vowels and other meaningful marks.
static bool accent_base(UChar32 c)
{
    if (c < 128)
        return true;
    int script = u_getIntPropertyValue(c, UCHAR_SCRIPT);
    return script == USCRIPT_LATIN || script == USCRIPT_GREEK || script == USCRIPT_CYRILLIC;
}

// Per-scalar NFD can leave adjacent combining marks out of canonical order.
// Reordering does not change the total length. Only expose boundaries that
// still refer to contiguous parts of the input after a run has moved.
static bool reorder(struct folded *out, const UNormalizer2 *nfd)
{
    if (out->length > INT32_MAX)
        return false;
    UErrorCode status = U_ZERO_ERROR;
    if (unorm2_isNormalized(nfd, out->units, out->length, &status))
        return U_SUCCESS(status);
    UniChar *ordered = malloc(out->length * sizeof(*ordered));
    if (!ordered)
        return false;
    int32_t size = unorm2_normalize(nfd, out->units, out->length, ordered, out->length, &status);
    if (U_FAILURE(status) || size != out->length) {
        free(ordered);
        return false;
    }
    if (out->offsets) {
        CFIndex run = 0;
        for (CFIndex i = 0; i <= size; ) {
            CFIndex start = i;
            if (i < size) {
                UChar32 c;
                U16_NEXT(ordered, i, size, c);
                if (u_getCombiningClass(c))
                    continue;
            }
            if (start > run && memcmp(ordered + run, out->units + run, (start - run) * sizeof(*ordered)))
                for (CFIndex j = run + 1; j < start; ++j)
                    out->offsets[j] = kCFNotFound;
            if (start == size)
                break;
            run = i;
        }
    }
    free(out->units);
    out->units = ordered;
    return true;
}

static bool fold_text(struct folded *out, const UniChar *text, CFIndex length,
                      CFStringCompareFlags options, bool map)
{
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2 *nfd = unorm2_getNFDInstance(&status);
    const UNormalizer2 *nfkc = unorm2_getNFKCInstance(&status);
    if (U_FAILURE(status))
        return false;
    bool canonical = options & kCFCompareNonliteral;
    bool accents = options & kCFCompareDiacriticInsensitive;
    bool strip = false;
    for (CFIndex i = 0; i < length; ) {
        CFIndex start = i;
        UChar32 c;
        U16_NEXT(text, i, length, c);
        if (c < 128) {
            UniChar unit = options & kCFCompareCaseInsensitive ? ascii_lower(c) : c;
            if (!append(out, &unit, 1, start, i, map))
                return false;
            strip = accents;
            continue;
        }
        if (strip && is_mark(c)) {
            if (map)
                out->offsets[out->length] = i;
            continue;
        }

        // Each call processes just one scalar. ICU reports overflow instead
        // of letting a truncated expansion participate in a comparison.
        UChar wide[8], lower[16], decomposed[32];
        const UChar *units = text + start;
        int32_t count = i - start;
        if (options & kCFCompareWidthInsensitive) {
            int type = u_getIntPropertyValue(c, UCHAR_DECOMPOSITION_TYPE);
            if (type == U_DT_WIDE || type == U_DT_NARROW) {
                count = unorm2_getRawDecomposition(nfkc, c, wide, 8, &status);
                if (U_FAILURE(status) || count <= 0)
                    return false;
                units = wide;
            }
        }
        if (options & kCFCompareCaseInsensitive) {
            count = u_strFoldCase(lower, 16, units, count, U_FOLD_CASE_DEFAULT, &status);
            if (U_FAILURE(status) || count <= 0)
                return false;
            units = lower;
        }
        strip = accents && accent_base(units[0]);
        if (canonical || strip) {
            count = unorm2_normalize(nfd, units, count, decomposed, 32, &status);
            if (U_FAILURE(status) || count <= 0)
                return false;
            units = decomposed;
            if (strip)
                while (count > 1 && is_mark(units[count - 1]))
                    --count;
        }
        if (!append(out, units, count, start, i, map))
            return false;
    }

    return !canonical || reorder(out, nfd);
}

static CFComparisonResult order(CFIndex a, CFIndex b)
{
    return (a > b) - (a < b);
}

static bool digit(UniChar c)
{
    return c >= '0' && c <= '9';
}

struct digit_run {
    CFIndex first, end;
};

// Skip padding before comparing significant lengths and then digits.
// Even a run longer than a machine integer needs no temporary storage.
static struct digit_run read_digits(const UniChar *s, CFIndex i, CFIndex length)
{
    while (i < length && s[i] == '0')
        ++i;
    CFIndex first = i;
    while (i < length && digit(s[i]))
        ++i;
    return (struct digit_run){first, i};
}

static CFComparisonResult compare_units(const UniChar *a, CFIndex n, const UniChar *b, CFIndex m,
                                        CFStringCompareFlags options)
{
    CFIndex i = 0, j = 0;
    while (i < n && j < m) {
        if ((options & kCFCompareNumerically) && digit(a[i]) && digit(b[j])) {
            struct digit_run x = read_digits(a, i, n), y = read_digits(b, j, m);
            CFComparisonResult result = order(x.end - x.first, y.end - y.first);
            if (result)
                return result;
            for (CFIndex k = 0; k < x.end - x.first; ++k)
                if (a[x.first + k] != b[y.first + k])
                    return order(a[x.first + k], b[y.first + k]);
            if ((options & kCFCompareForcedOrdering) && x.end - i != y.end - j)
                return order(x.end - i, y.end - j);
            i = x.end;
            j = y.end;
            continue;
        }
        // Literal order is unsigned UTF-16 unit order. Unicode folds
        // compare scalars, retaining isolated surrogates at range edges.
        UChar32 x, y;
        if (options & folds) {
            U16_NEXT(a, i, n, x);
            U16_NEXT(b, j, m, y);
        } else {
            x = a[i++];
            y = b[j++];
        }
        if (x != y && (options & kCFCompareCaseInsensitive) && x < 128 && y < 128) {
            x = ascii_lower(x);
            y = ascii_lower(y);
        }
        if (x != y)
            return order(x, y);
    }
    return order(n - i, m - j);
}

CFComparisonResult CFStringCompareWithOptions(CFStringRef left, CFStringRef right, CFRange range,
                                              CFStringCompareFlags options)
{
    const UniChar *a = CFStringGetCharactersPtr(left), *b = CFStringGetCharactersPtr(right);
    if (!a || !b || range.location < 0 || range.length < 0 || range.length > left->length - range.location)
        return kCFCompareEqualTo;
    a += range.location;
    CFIndex n = range.length, m = right->length;
    if (!n || !m)
        return order(n, m);

    // Backwards and anchored are search options. Compare the selected
    // range from its start against the entire second argument.
    CFStringCompareFlags primary = options & (folds | kCFCompareNumerically);
    CFComparisonResult result;
    if (needs_folding(left, right, primary)) {
        struct folded x = {0}, y = {0};
        if (fold_text(&x, a, n, primary, false) && fold_text(&y, b, m, primary, false))
            result = compare_units(x.units, x.length, y.units, y.length, primary);
        else
            result = compare_units(a, n, b, m, 0); // No error result. Never sort on a partial fold.
        free(x.units);
        free(y.units);
    } else {
        result = compare_units(a, n, b, m, primary);
    }
    // Delay all tie breakers until later characters and numbers have had
    // a chance to distinguish the strings, e.g. "02a" sorts before "2b".
    if (!result && primary && (options & kCFCompareForcedOrdering))
        result = compare_units(a, n, b, m, (primary & kCFCompareNumerically) | kCFCompareForcedOrdering);
    return result;
}

CFComparisonResult CFStringCompare(CFStringRef left, CFStringRef right, CFStringCompareFlags options)
{
    if (left == right)
        return kCFCompareEqualTo;
    return CFStringCompareWithOptions(left, right, CFRangeMake(0, CFStringGetLength(left)), options);
}

// A cursor counts units scanned from the selected end. Fold once and reuse
// the prefix table for every non-overlapping match in the same range.
struct search {
    CFRange range;
    CFStringCompareFlags options;
    const UniChar *source, *text, *pattern;
    struct folded haystack, needle;
    CFIndex n, m, cursor;
    CFIndex small[64], *prefix;
    bool backwards, ascii_case;
};

static void end_search(struct search *s)
{
    free(s->haystack.offsets);
    free(s->haystack.units);
    free(s->needle.units);
    if (s->prefix != s->small)
        free(s->prefix);
}

static bool match_bounds(const struct search *s, CFIndex start, CFIndex end)
{
    const CFIndex *offsets = s->haystack.offsets;
    if (!offsets)
        return true;
    CFIndex next = offsets[end];
    if (offsets[start] == kCFNotFound || next == kCFNotFound)
        return false;
    // Nonliteral matching cannot leave trailing combining marks behind.
    if ((s->options & kCFCompareNonliteral) && !(s->options & kCFCompareDiacriticInsensitive) &&
        next < s->range.length) {
        UChar32 c;
        U16_NEXT(s->source, next, s->range.length, c);
        return !is_mark(c);
    }
    return true;
}

static bool equal_unit(UniChar a, UniChar b, bool ignore_case)
{
    return a == b || (ignore_case && ascii_lower(a) == ascii_lower(b));
}

static UniChar pattern_unit(const struct search *s, CFIndex i)
{
    return s->pattern[s->backwards ? s->m - 1 - i : i];
}

static bool start_search(struct search *s, CFStringRef text, CFStringRef pattern, CFRange range,
                         CFStringCompareFlags options)
{
    // Numeric comparison and forced ordering apply to sorting only.
    CFStringCompareFlags supported = folds | kCFCompareAnchored | kCFCompareBackwards |
                                     kCFCompareNumerically | kCFCompareForcedOrdering;
    if ((options & ~supported) || !cf_lookup(text, CF_STRING, false) || !cf_lookup(pattern, CF_STRING, false) ||
        range.location < 0 || range.length < 0 || range.length > text->length - range.location)
        return false;
    // Empty inputs are valid for splitting, but never produce a match.
    if (!range.length || !pattern->length)
        return true;
    if (options & kCFCompareDiacriticInsensitive) {
        // An explicitly requested leading mark must remain searchable.
        CFIndex i = 0;
        UChar32 first;
        U16_NEXT(pattern->characters, i, pattern->length, first);
        if (is_mark(first))
            options &= ~kCFCompareDiacriticInsensitive;
    }
    s->source = text->characters + range.location;
    s->range = range;
    s->options = options;
    s->backwards = options & kCFCompareBackwards;
    if (needs_folding(text, pattern, options)) {
        if (!fold_text(&s->needle, pattern->characters, pattern->length, options, false) ||
            !fold_text(&s->haystack, s->source, range.length, options, true))
            return false;
        s->text = s->haystack.units;
        s->n = s->haystack.length;
        s->pattern = s->needle.units;
        s->m = s->needle.length;
    } else {
        s->text = s->source;
        s->n = range.length;
        s->pattern = pattern->characters;
        s->m = pattern->length;
        s->ascii_case = options & kCFCompareCaseInsensitive;
    }
    if (!s->m || s->m > s->n || (options & kCFCompareAnchored))
        return true;

    // Build KMP prefixes in scan order, including for a backwards search.
    s->prefix = s->small;
    if ((size_t)s->m > sizeof(s->small) / sizeof(*s->small)) {
        if ((size_t)s->m > PTRDIFF_MAX / sizeof(*s->prefix))
            return false;
        s->prefix = malloc(s->m * sizeof(*s->prefix));
        if (!s->prefix)
            return false;
    }
    s->prefix[0] = 0;
    for (CFIndex i = 1, j = 0; i < s->m; ++i) {
        UniChar c = pattern_unit(s, i);
        while (j && !equal_unit(pattern_unit(s, j), c, s->ascii_case))
            j = s->prefix[j - 1];
        if (equal_unit(pattern_unit(s, j), c, s->ascii_case))
            ++j;
        s->prefix[i] = j;
    }
    return true;
}

static CFIndex next_position(struct search *s)
{
    if (!s->m || s->m > s->n - s->cursor)
        return kCFNotFound;
    if (s->options & kCFCompareAnchored) {
        CFIndex pos = s->backwards ? s->n - s->cursor - s->m : s->cursor;
        if (!match_bounds(s, pos, pos + s->m))
            return kCFNotFound;
        if (s->ascii_case) {
            for (CFIndex i = 0; i < s->m; ++i)
                if (!equal_unit(s->text[pos + i], s->pattern[i], true))
                    return kCFNotFound;
        } else if (memcmp(s->text + pos, s->pattern, s->m * sizeof(*s->pattern)))
            return kCFNotFound;
        s->cursor += s->m;
        return pos;
    }

    CFIndex j = 0;
    while (s->cursor < s->n) {
        UniChar c = s->text[s->backwards ? s->n - 1 - s->cursor : s->cursor];
        ++s->cursor;
        while (j && !equal_unit(pattern_unit(s, j), c, s->ascii_case))
            j = s->prefix[j - 1];
        if (equal_unit(pattern_unit(s, j), c, s->ascii_case))
            ++j;
        if (j == s->m) {
            CFIndex pos = s->backwards ? s->n - s->cursor : s->cursor - s->m;
            if (match_bounds(s, pos, pos + s->m))
                return pos;
            // A rejected boundary may overlap a valid match.
            j = s->prefix[j - 1];
        }
    }
    return kCFNotFound;
}

static bool next_match(struct search *s, CFRange *result)
{
    CFIndex pos = next_position(s);
    if (pos == kCFNotFound)
        return false;
    const CFIndex *offsets = s->haystack.offsets;
    CFIndex start = offsets ? offsets[pos] : pos;
    CFIndex end = offsets ? offsets[pos + s->m] : pos + s->m;
    *result = CFRangeMake(s->range.location + start, end - start);
    return true;
}

Boolean CFStringFindWithOptions(CFStringRef text, CFStringRef pattern, CFRange range,
                                CFStringCompareFlags options, CFRange *result)
{
    if (result && sizeof(*result) > UINTPTR_MAX - (uintptr_t)result)
        return false;
    struct search s = {0};
    CFRange found;
    bool ok = start_search(&s, text, pattern, range, options) && next_match(&s, &found);
    end_search(&s);
    if (ok && result)
        *result = found;
    return ok;
}

// The array owns plain CFRange values. Its copies also need live pointers,
// so the callbacks copy each range and never pass it to CFRetain/CFRelease.
static const void *copy_range(CFAllocatorRef allocator, const void *value)
{
    CFRange *copy = CFAllocatorAllocate(allocator, sizeof(*copy), 0);
    if (copy)
        *copy = *(const CFRange *)value;
    return copy;
}

static void release_range(CFAllocatorRef allocator, const void *value)
{
    CFAllocatorDeallocate(allocator, (void *)value);
}

static Boolean equal_range(const void *left, const void *right)
{
    const CFRange *a = left, *b = right;
    return a->location == b->location && a->length == b->length;
}

CFArrayRef CFStringCreateArrayWithFindResults(CFAllocatorRef allocator, CFStringRef text, CFStringRef pattern,
                                             CFRange range, CFStringCompareFlags options)
{
    static const CFArrayCallBacks callbacks = {0, copy_range, release_range, NULL, equal_range};
    struct search s = {0};
    CFMutableArrayRef matches = NULL;
    CFRange hit;
    if (!start_search(&s, text, pattern, range, options))
        goto done;
    while (next_match(&s, &hit)) {
        if (!matches)
            matches = CFArrayCreateMutable(allocator, 0, &callbacks);
        if (!matches || !cf_array_append(matches, &hit)) {
            CFRelease(matches);
            matches = NULL;
            break;
        }
    }
done:
    end_search(&s);
    return matches ? cf_array_freeze(matches) : NULL;
}

CFArrayRef CFStringCreateArrayBySeparatingStrings(CFAllocatorRef allocator, CFStringRef text,
                                                  CFStringRef separator)
{
    struct search s = {0};
    CFRange all = CFRangeMake(0, CFStringGetLength(text)), hit;
    CFMutableArrayRef parts = NULL;
    if (!start_search(&s, text, separator, all, 0))
        goto done;
    parts = CFArrayCreateMutable(allocator, 0, &kCFTypeArrayCallBacks);
    if (!parts)
        goto done;

    CFIndex start = 0;
    for (;;) {
        bool found = next_match(&s, &hit);
        CFIndex end = found ? hit.location : all.length;
        CFStringRef part = !found && !start ? CFRetain(text) :
                           CFStringCreateWithCharacters(allocator, text->characters + start, end - start);
        bool ok = part && cf_array_append(parts, part);
        CFRelease(part);
        if (!ok) {
            CFRelease(parts);
            parts = NULL;
            break;
        }
        if (!found)
            break;
        start = hit.location + hit.length;
    }
done:
    end_search(&s);
    return parts ? cf_array_freeze(parts) : NULL;
}

CFRange CFStringFind(CFStringRef s, CFStringRef pattern, CFStringCompareFlags options)
{
    CFRange result = CFRangeMake(kCFNotFound, 0);
    CFStringFindWithOptions(s, pattern, CFRangeMake(0, CFStringGetLength(s)), options, &result);
    return result;
}

Boolean CFStringHasPrefix(CFStringRef s, CFStringRef prefix)
{
    return CFStringFind(s, prefix, kCFCompareAnchored).location != kCFNotFound;
}

Boolean CFStringHasSuffix(CFStringRef s, CFStringRef suffix)
{
    return CFStringFind(s, suffix, kCFCompareAnchored | kCFCompareBackwards).location != kCFNotFound;
}
