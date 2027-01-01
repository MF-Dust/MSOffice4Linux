// Ordered pointer collections. Only the callbacks know how to own each value.
#define _GNU_SOURCE
#include "cf_internal.h"
#include <stdlib.h>
#include <string.h>

struct __CFArray {
    struct cf_object object;
    CFAllocatorRef allocator;
    CFArrayCallBacks callbacks;
    const void **values;
    CFIndex count, capacity;
    bool mutable_array;
    unsigned active;
};

#define MAX_COUNT ((CFIndex)(PTRDIFF_MAX / sizeof(void *)))

static const void *retain_type(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    return CFRetain(value);
}

static void release_type(CFAllocatorRef allocator, const void *value)
{
    (void)allocator;
    CFRelease(value);
}

const CFArrayCallBacks kCFTypeArrayCallBacks = {
    0, retain_type, release_type, CFCopyDescription, CFEqual
};

CFTypeID CFArrayGetTypeID(void)
{
    return CF_ARRAY;
}

// Pin every array whose contents are used across a callback. Nested reads
// are fine, but a nested edit could move storage or release a borrowed item.
// Immutable arrays never need to write this counter, even on concurrent reads.
static CFMutableArrayRef enter(CFArrayRef array, bool edit)
{
    CFMutableArrayRef a = cf_lookup(array, CF_ARRAY, true);
    if (a && edit && (!a->mutable_array || a->active)) {
        CFRelease(a);
        return NULL;
    }
    if (a && a->mutable_array)
        ++a->active;
    return a;
}

static void leave(CFMutableArrayRef a)
{
    if (a && a->mutable_array)
        --a->active;
    CFRelease(a);
}

static bool valid_range(CFArrayRef a, CFRange r)
{
    return r.location >= 0 && r.location <= a->count && r.length >= 0 &&
           r.length <= a->count - r.location;
}

static void release_values(CFArrayRef a, CFIndex start, CFIndex count)
{
    if (a->callbacks.release)
        for (CFIndex i = 0; i < count; ++i)
            a->callbacks.release(a->allocator, a->values[start + i]);
}

static void finalize_array(void *object)
{
    CFArrayRef a = object;
    release_values(a, 0, a->count);
    free(a->values);
}

static bool reserve(CFMutableArrayRef a, CFIndex extra)
{
    if (extra > MAX_COUNT - a->count)
        return false;
    CFIndex needed = a->count + extra;
    if (needed <= a->capacity)
        return true;
    CFIndex capacity = a->capacity ? a->capacity * 2 : 4;
    if (capacity < needed || capacity > MAX_COUNT)
        capacity = needed;
    const void **values = realloc(a->values, capacity * sizeof(*values));
    if (!values)
        return false;
    a->values = values;
    a->capacity = capacity;
    return true;
}

// Storage is reserved before borrowing the input, including for self-append.
// Keep the tail invisible until all retains have succeeded.
static bool append_reserved(CFMutableArrayRef a, const void *const *values, CFIndex count)
{
    for (CFIndex i = 0; i < count; ++i)
        if (!values[i])
            return false;
    for (CFIndex i = 0; i < count; ++i) {
        const void *item = values[i];
        if (a->callbacks.retain) {
            item = a->callbacks.retain(a->allocator, item);
            if (!item) {
                release_values(a, a->count, i);
                return false;
            }
        }
        a->values[a->count + i] = item;
    }
    a->count += count;
    return true;
}

static CFMutableArrayRef create_array(CFAllocatorRef allocator, bool mutable_array, CFIndex hint,
                                      const void *const *values, CFIndex count, const CFArrayCallBacks *callbacks)
{
    if (hint < 0 || hint > MAX_COUNT || count < 0 || count > MAX_COUNT || (!values && count) ||
        (size_t)count > (UINTPTR_MAX - (uintptr_t)values) / sizeof(*values) ||
        (callbacks && callbacks->version))
        return NULL;
    CFMutableArrayRef a = CFAllocatorAllocate(allocator, sizeof(*a), 0);
    if (!a)
        return NULL;
    *a = (struct __CFArray){.allocator = allocator ? allocator : CFAllocatorGetDefault(),
                            .mutable_array = mutable_array};
    if (callbacks)
        a->callbacks = *callbacks;
    // A capacity hint does not limit growth. Allocate only for actual items.
    if (!reserve(a, count) || !append_reserved(a, values, count)) {
        finalize_array(a);
        free(a);
        return NULL;
    }
    cf_publish(&a->object, CF_ARRAY, finalize_array);
    return a;
}

CFArrayRef CFArrayCreate(CFAllocatorRef allocator, const void **values, CFIndex count,
                         const CFArrayCallBacks *callbacks)
{
    return create_array(allocator, false, 0, values, count, callbacks);
}

CFMutableArrayRef CFArrayCreateMutable(CFAllocatorRef allocator, CFIndex capacity, const CFArrayCallBacks *callbacks)
{
    return create_array(allocator, true, capacity, NULL, 0, callbacks);
}

CFArrayRef cf_array_freeze(CFMutableArrayRef a)
{
    a->mutable_array = false;
    return a;
}

CFStringRef CFStringCreateByCombiningStrings(CFAllocatorRef allocator, CFArrayRef a, CFStringRef separator)
{
    // No element callbacks run while borrowing the array's storage.
    if (!cf_lookup(a, CF_ARRAY, false))
        return NULL;
    return cf_string_join(allocator, a->values, a->count, separator);
}

static CFMutableArrayRef copy_array(CFAllocatorRef allocator, bool mutable_array, CFIndex hint, CFArrayRef source)
{
    CFMutableArrayRef a = enter(source, false);
    if (!a)
        return NULL;
    CFMutableArrayRef copy = create_array(allocator, mutable_array, hint, a->values, a->count, &a->callbacks);
    leave(a);
    return copy;
}

CFArrayRef CFArrayCreateCopy(CFAllocatorRef allocator, CFArrayRef source)
{
    return copy_array(allocator, false, 0, source);
}

CFMutableArrayRef CFArrayCreateMutableCopy(CFAllocatorRef allocator, CFIndex capacity, CFArrayRef source)
{
    return copy_array(allocator, true, capacity, source);
}

CFIndex CFArrayGetCount(CFArrayRef a)
{
    return cf_lookup(a, CF_ARRAY, false) ? a->count : 0;
}

const void *CFArrayGetValueAtIndex(CFArrayRef a, CFIndex index)
{
    return index >= 0 && index < CFArrayGetCount(a) ? a->values[index] : NULL;
}

void CFArrayGetValues(CFArrayRef a, CFRange range, const void **values)
{
    if (values && cf_lookup(a, CF_ARRAY, false) && valid_range(a, range) && range.length &&
        (size_t)range.length <= (UINTPTR_MAX - (uintptr_t)values) / sizeof(*values))
        memcpy(values, a->values + range.location, range.length * sizeof(*values));
}

static bool equal_values(CFArrayRef a, const void *left, const void *right)
{
    return left == right || (a->callbacks.equal && a->callbacks.equal(left, right));
}

CFIndex CFArrayGetFirstIndexOfValue(CFArrayRef array, CFRange range, const void *value)
{
    CFMutableArrayRef a = enter(array, false);
    CFIndex found = kCFNotFound;
    if (a && value && valid_range(a, range)) {
        for (CFIndex i = range.location; i < range.location + range.length; ++i) {
            if (equal_values(a, a->values[i], value)) {
                found = i;
                break;
            }
        }
    }
    leave(a);
    return found;
}

Boolean CFArrayContainsValue(CFArrayRef a, CFRange range, const void *value)
{
    return CFArrayGetFirstIndexOfValue(a, range, value) != kCFNotFound;
}

void CFArrayApplyFunction(CFArrayRef array, CFRange range, CFArrayApplierFunction apply, void *context)
{
    CFMutableArrayRef a = enter(array, false);
    if (a && apply && valid_range(a, range))
        for (CFIndex i = range.location; i < range.location + range.length; ++i)
            apply(a->values[i], context);
    leave(a);
}

void CFArrayAppendArray(CFMutableArrayRef array, CFArrayRef source, CFRange range)
{
    CFMutableArrayRef a = enter(array, true);
    if (!a)
        return;
    CFMutableArrayRef other = enter(source, false);
    if (other && valid_range(other, range) && range.length && reserve(a, range.length))
        append_reserved(a, other->values + range.location, range.length);
    leave(other);
    leave(a);
}

static bool put_value(CFMutableArrayRef array, CFIndex index, const void *value, bool replace)
{
    CFMutableArrayRef a = enter(array, true);
    if (!a)
        return false;
    bool ok = false;
    if (!value || index < 0 || index > a->count)
        goto done;
    replace = replace && index < a->count;
    if (!replace && !reserve(a, 1))
        goto done;
    // The new value may be borrowed from the slot being replaced.
    if (a->callbacks.retain)
        value = a->callbacks.retain(a->allocator, value);
    if (!value)
        goto done;
    if (replace) {
        const void *old = a->values[index];
        a->values[index] = value;
        if (a->callbacks.release)
            a->callbacks.release(a->allocator, old);
    } else {
        memmove(a->values + index + 1, a->values + index, (a->count - index) * sizeof(*a->values));
        a->values[index] = value;
        ++a->count;
    }
    ok = true;
done:
    leave(a);
    return ok;
}

bool cf_array_append(CFMutableArrayRef a, const void *value)
{
    return put_value(a, CFArrayGetCount(a), value, false);
}

void CFArrayAppendValue(CFMutableArrayRef a, const void *value)
{
    cf_array_append(a, value);
}

void CFArrayInsertValueAtIndex(CFMutableArrayRef a, CFIndex index, const void *value)
{
    put_value(a, index, value, false);
}

void CFArraySetValueAtIndex(CFMutableArrayRef a, CFIndex index, const void *value)
{
    put_value(a, index, value, true);
}

void CFArrayRemoveValueAtIndex(CFMutableArrayRef array, CFIndex index)
{
    CFMutableArrayRef a = enter(array, true);
    if (a && index >= 0 && index < a->count) {
        const void *old = a->values[index];
        --a->count;
        memmove(a->values + index, a->values + index + 1, (a->count - index) * sizeof(*a->values));
        if (a->callbacks.release)
            a->callbacks.release(a->allocator, old);
    }
    leave(a);
}

void CFArrayRemoveAllValues(CFMutableArrayRef array)
{
    CFMutableArrayRef a = enter(array, true);
    if (a) {
        CFIndex count = a->count;
        a->count = 0;
        release_values(a, 0, count);
    }
    leave(a);
}

struct ordering {
    CFComparatorFunction compare;
    void *context;
};

static int compare_slots(const void *left, const void *right, void *info)
{
    struct ordering *order = info;
    CFComparisonResult result = order->compare(*(const void *const *)left, *(const void *const *)right,
                                               order->context);
    return (result > 0) - (result < 0);
}

void CFArraySortValues(CFMutableArrayRef array, CFRange range, CFComparatorFunction compare, void *context)
{
    CFMutableArrayRef a = enter(array, true);
    if (a && compare && valid_range(a, range) && range.length > 1) {
        // A comparator reading the same array sees the original order.
        size_t bytes = range.length * sizeof(*a->values);
        const void **sorted = malloc(bytes);
        if (sorted) {
            struct ordering order = {compare, context};
            memcpy(sorted, a->values + range.location, bytes);
            qsort_r(sorted, range.length, sizeof(*sorted), compare_slots, &order);
            memcpy(a->values + range.location, sorted, bytes);
            free(sorted);
        }
    }
    leave(a);
}

CFIndex CFArrayBSearchValues(CFArrayRef array, CFRange range, const void *value,
                             CFComparatorFunction compare, void *context)
{
    CFMutableArrayRef a = enter(array, false);
    CFIndex lo = kCFNotFound;
    if (a && value && compare && valid_range(a, range)) {
        lo = range.location;
        CFIndex hi = lo + range.length;
        while (lo < hi) {
            CFIndex mid = lo + (hi - lo) / 2;
            if (compare(a->values[mid], value, context) < 0)
                lo = mid + 1;
            else
                hi = mid;
        }
    }
    leave(a);
    return lo;
}

// A mutable array can participate in a cycle. Track only the current walk,
// so shared subarrays in separate branches are still compared and printed.
struct walk {
    CFArrayRef first, second;
    struct walk *parent;
};
static _Thread_local struct walk *current_walk;

static bool visiting(CFArrayRef first, CFArrayRef second)
{
    for (struct walk *p = current_walk; p; p = p->parent)
        if (p->first == first && p->second == second)
            return true;
    return false;
}

bool cf_array_equal(CFArrayRef first, CFArrayRef second)
{
    if (visiting(first, second))
        return true;
    CFMutableArrayRef a = enter(first, false), b = enter(second, false);
    bool equal = a && b && a->count == b->count && a->callbacks.equal == b->callbacks.equal;
    struct walk walk = {a, b, current_walk};
    current_walk = &walk;
    for (CFIndex i = 0; equal && i < a->count; ++i)
        equal = equal_values(a, a->values[i], b->values[i]);
    current_walk = walk.parent;
    leave(b);
    leave(a);
    return equal;
}

static bool append_text(CFMutableDataRef data, const UniChar *text, CFIndex length)
{
    return text && cf_data_append(data, (const UInt8 *)text, length * sizeof(*text));
}

CFStringRef cf_array_description(CFArrayRef array)
{
    if (visiting(array, NULL))
        return CFStringCreateWithCString(NULL, "(...)", kCFStringEncodingASCII);
    CFMutableArrayRef a = enter(array, false);
    if (!a)
        return NULL;
    struct walk walk = {a, NULL, current_walk};
    current_walk = &walk;
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    // Build the description from counted units. An element may contain NUL
    // or an isolated surrogate and have no C string representation.
    bool ok = data && append_text(data, u"(", 1);
    for (CFIndex i = 0; ok && i < a->count; ++i) {
        if (i && !append_text(data, u", ", 2)) {
            ok = false;
            break;
        }
        if (a->callbacks.copyDescription) {
            CFStringRef desc = a->callbacks.copyDescription(a->values[i]);
            ok = append_text(data, CFStringGetCharactersPtr(desc), CFStringGetLength(desc));
            CFRelease(desc);
        } else {
            ok = append_text(data, u"<pointer>", 9);
        }
    }
    CFStringRef result = NULL;
    if (ok && append_text(data, u")", 1))
        result = CFStringCreateWithCharacters(NULL, (const UniChar *)CFDataGetBytePtr(data),
                                               CFDataGetLength(data) / sizeof(UniChar));
    CFRelease(data);
    current_walk = walk.parent;
    leave(a);
    return result;
}
