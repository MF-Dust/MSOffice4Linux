// Pointer dictionaries with independently owned keys and values.
#include "cf_internal.h"
#include <stdlib.h>

struct entry {
    const void *key, *value;
    CFHashCode hash; // Zero marks a free slot. Raw keys and values may be NULL.
};

struct __CFDictionary {
    struct cf_object object;
    CFAllocatorRef allocator;
    CFDictionaryKeyCallBacks keys;
    CFDictionaryValueCallBacks values;
    struct entry *slots;
    size_t capacity;
    CFIndex count;
    bool mutable_dict;
    unsigned active;
};

static const void *copy_string(CFAllocatorRef allocator, const void *key)
{
    return CFStringCreateCopy(allocator, key);
}

const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks = {
    0, cf_retain_type, cf_release_type, CFCopyDescription, CFEqual, CFHash
};
const CFDictionaryKeyCallBacks kCFCopyStringDictionaryKeyCallBacks = {
    0, copy_string, cf_release_type, CFCopyDescription, CFEqual, CFHash
};
const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks = {
    0, cf_retain_type, cf_release_type, CFCopyDescription, CFEqual
};

CFTypeID CFDictionaryGetTypeID(void)
{
    return CF_DICTIONARY;
}

// Pin the dictionary across guest callbacks, including hashing and comparison.
// Allow nested reads but never move or free slots under an active operation.
static CFMutableDictionaryRef enter(CFDictionaryRef dict, bool edit)
{
    CFMutableDictionaryRef d = cf_lookup(dict, CF_DICTIONARY, true);
    if (d && edit && (!d->mutable_dict || d->active)) {
        CFRelease(d);
        return NULL;
    }
    if (d && d->mutable_dict)
        ++d->active;
    return d;
}

static void leave(CFMutableDictionaryRef d)
{
    if (d && d->mutable_dict)
        --d->active;
    CFRelease(d);
}

static CFHashCode hash_key(CFDictionaryRef d, const void *key)
{
    // A custom equality without a hash still needs to find equivalent keys
    // at different addresses. In that case use one collision chain.
    CFHashCode hash = d->keys.hash ? d->keys.hash(key) : d->keys.equal ? 0 : (uintptr_t)key;
    hash ^= hash >> 32;
    hash ^= hash >> 16;
    hash ^= hash >> 4;
    return hash ? hash : 1;
}

static bool same(CFDictionaryEqualCallBack equal, const void *a, const void *b)
{
    return a == b || (equal && equal(a, b));
}

// Capacity is a power of two. The load limit guarantees a free slot.
static struct entry *find_entry(CFDictionaryRef d, const void *key, CFHashCode hash)
{
    if (!d->count)
        return NULL;
    size_t mask = d->capacity - 1;
    for (size_t i = hash & mask; d->slots[i].hash; i = (i + 1) & mask) {
        struct entry *e = d->slots + i;
        if (e->hash == hash && same(d->keys.equal, e->key, key))
            return e;
    }
    return NULL;
}

static void insert_new(struct entry *slots, size_t capacity, struct entry item)
{
    size_t i = item.hash & (capacity - 1);
    while (slots[i].hash)
        i = (i + 1) & (capacity - 1);
    slots[i] = item;
}

#define MAX_SLOTS (PTRDIFF_MAX / sizeof(struct entry))

static bool reserve(CFMutableDictionaryRef d, size_t needed)
{
    if (needed <= d->capacity * 3 / 4)
        return true;
    size_t capacity = d->capacity ? d->capacity : 8;
    while (needed > capacity * 3 / 4) {
        if (capacity > MAX_SLOTS / 2)
            return false;
        capacity *= 2;
    }
    struct entry *slots = calloc(capacity, sizeof(*slots));
    if (!slots)
        return false;
    // Cached hashes keep rehashing free of guest calls and ownership changes.
    for (size_t i = 0; i < d->capacity; ++i)
        if (d->slots[i].hash)
            insert_new(slots, capacity, d->slots[i]);
    free(d->slots);
    d->slots = slots;
    d->capacity = capacity;
    return true;
}

static void release_pair(CFDictionaryRef d, struct entry item)
{
    if (d->values.release)
        d->values.release(d->allocator, item.value);
    if (d->keys.release)
        d->keys.release(d->allocator, item.key);
}

static void clear_dictionary(void *object)
{
    CFMutableDictionaryRef d = object;
    struct entry *slots = d->slots;
    size_t capacity = d->capacity;
    d->slots = NULL;
    d->capacity = d->count = 0;
    for (size_t i = 0; i < capacity; ++i)
        if (slots[i].hash)
            release_pair(d, slots[i]);
    free(slots);
}

enum operation { ADD, REPLACE, SET };

static bool put(CFMutableDictionaryRef d, const void *key, const void *value, enum operation op)
{
    CFHashCode hash = hash_key(d, key);
    struct entry *slot = find_entry(d, key, hash);
    if ((slot && op == ADD) || (!slot && op == REPLACE))
        return true;

    // Both inputs may be borrowed from the old pair. Match Darling's
    // value-then-key retention, including replacement by an equivalent key.
    if (d->values.retain) {
        value = d->values.retain(d->allocator, value);
        if (!value)
            return false;
    }
    if (d->keys.retain) {
        key = d->keys.retain(d->allocator, key);
        if (!key)
            goto undo_value;
    }
    struct entry item = {key, value, hash};
    if (slot) {
        struct entry old = *slot;
        *slot = item;
        release_pair(d, old);
    } else {
        if (!reserve(d, d->count + 1)) {
            if (d->keys.retain && d->keys.release)
                d->keys.release(d->allocator, key);
            goto undo_value;
        }
        insert_new(d->slots, d->capacity, item);
        ++d->count;
    }
    return true;

undo_value:
    if (d->values.retain && d->values.release)
        d->values.release(d->allocator, value);
    return false;
}

static CFMutableDictionaryRef create(CFAllocatorRef allocator, bool mutable_dict, CFIndex hint,
                                     const CFDictionaryKeyCallBacks *keys, const CFDictionaryValueCallBacks *values)
{
    if (hint < 0 || (size_t)hint > MAX_SLOTS || (keys && keys->version) || (values && values->version))
        return NULL;
    CFMutableDictionaryRef d = CFAllocatorAllocate(allocator, sizeof(*d), 0);
    if (!d)
        return NULL;
    *d = (struct __CFDictionary){.allocator = allocator ? allocator : CFAllocatorGetDefault(),
                                 .mutable_dict = mutable_dict};
    if (keys)
        d->keys = *keys;
    if (values)
        d->values = *values;
    cf_publish(&d->object, CF_DICTIONARY, clear_dictionary);
    return d;
}

static bool fits(const void **items, CFIndex count)
{
    return (size_t)count <= (UINTPTR_MAX - (uintptr_t)items) / sizeof(*items);
}

CFDictionaryRef CFDictionaryCreate(CFAllocatorRef allocator, const void **keys, const void **values, CFIndex count,
                                   const CFDictionaryKeyCallBacks *kc, const CFDictionaryValueCallBacks *vc)
{
    if (count < 0 || (count && (!keys || !values)) || !fits(keys, count) || !fits(values, count))
        return NULL;
    CFMutableDictionaryRef d = create(allocator, false, count, kc, vc);
    if (!d)
        return NULL;
    bool ok = reserve(d, count);
    for (CFIndex i = 0; ok && i < count; ++i)
        ok = put(d, keys[i], values[i], ADD);
    if (!ok) {
        CFRelease(d);
        return NULL;
    }
    return d;
}

CFMutableDictionaryRef CFDictionaryCreateMutable(CFAllocatorRef allocator, CFIndex capacity,
                                                 const CFDictionaryKeyCallBacks *kc, const CFDictionaryValueCallBacks *vc)
{
    return create(allocator, true, capacity, kc, vc);
}

static CFMutableDictionaryRef copy_dictionary(CFAllocatorRef allocator, bool mutable_dict,
                                              CFIndex hint, CFDictionaryRef source)
{
    CFMutableDictionaryRef src = enter(source, false);
    if (!src)
        return NULL;
    CFMutableDictionaryRef d = create(allocator, mutable_dict, hint, &src->keys, &src->values);
    bool ok = d && reserve(d, src->count);
    for (size_t i = 0; ok && i < src->capacity; ++i) {
        const struct entry *e = src->slots + i;
        if (e->hash)
            ok = put(d, e->key, e->value, ADD);
    }
    leave(src);
    if (!ok) {
        CFRelease(d);
        return NULL;
    }
    return d;
}

CFDictionaryRef CFDictionaryCreateCopy(CFAllocatorRef allocator, CFDictionaryRef source)
{
    return copy_dictionary(allocator, false, 0, source);
}

CFMutableDictionaryRef CFDictionaryCreateMutableCopy(CFAllocatorRef allocator, CFIndex capacity, CFDictionaryRef source)
{
    return copy_dictionary(allocator, true, capacity, source);
}

CFIndex CFDictionaryGetCount(CFDictionaryRef d)
{
    return cf_lookup(d, CF_DICTIONARY, false) ? d->count : 0;
}

Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef dict, const void *key, const void **value)
{
    CFMutableDictionaryRef d = enter(dict, false);
    const struct entry *e = d && d->count ? find_entry(d, key, hash_key(d, key)) : NULL;
    bool found = e != NULL;
    if (found && value && fits(value, 1))
        *value = e->value;
    leave(d);
    return found;
}

const void *CFDictionaryGetValue(CFDictionaryRef d, const void *key)
{
    const void *value = NULL;
    CFDictionaryGetValueIfPresent(d, key, &value);
    return value;
}

Boolean CFDictionaryContainsKey(CFDictionaryRef d, const void *key)
{
    return CFDictionaryGetValueIfPresent(d, key, NULL);
}

CFIndex CFDictionaryGetCountOfKey(CFDictionaryRef d, const void *key)
{
    return CFDictionaryContainsKey(d, key);
}

static CFIndex count_values(CFDictionaryRef dict, const void *value, bool first_only)
{
    CFMutableDictionaryRef d = enter(dict, false);
    CFIndex count = 0;
    for (size_t i = 0; d && i < d->capacity; ++i) {
        const struct entry *e = d->slots + i;
        if (e->hash && same(d->values.equal, e->value, value)) {
            ++count;
            if (first_only)
                break;
        }
    }
    leave(d);
    return count;
}

CFIndex CFDictionaryGetCountOfValue(CFDictionaryRef d, const void *value)
{
    return count_values(d, value, false);
}

Boolean CFDictionaryContainsValue(CFDictionaryRef d, const void *value)
{
    return count_values(d, value, true) != 0;
}

void CFDictionaryGetKeysAndValues(CFDictionaryRef d, const void **keys, const void **values)
{
    if (!cf_lookup(d, CF_DICTIONARY, false) || !fits(keys, d->count) || !fits(values, d->count))
        return;
    for (size_t i = 0; i < d->capacity; ++i) {
        const struct entry *e = d->slots + i;
        if (e->hash) {
            if (keys)
                *keys++ = e->key;
            if (values)
                *values++ = e->value;
        }
    }
}

void CFDictionaryApplyFunction(CFDictionaryRef dict, CFDictionaryApplierFunction apply, void *context)
{
    CFMutableDictionaryRef d = enter(dict, false);
    if (d && apply)
        for (size_t i = 0; i < d->capacity; ++i)
            if (d->slots[i].hash)
                apply(d->slots[i].key, d->slots[i].value, context);
    leave(d);
}

static void edit(CFMutableDictionaryRef dict, const void *key, const void *value, enum operation op)
{
    CFMutableDictionaryRef d = enter(dict, true);
    if (d)
        put(d, key, value, op);
    leave(d);
}

void CFDictionaryAddValue(CFMutableDictionaryRef d, const void *key, const void *value)
{
    edit(d, key, value, ADD);
}

void CFDictionaryReplaceValue(CFMutableDictionaryRef d, const void *key, const void *value)
{
    edit(d, key, value, REPLACE);
}

void CFDictionarySetValue(CFMutableDictionaryRef d, const void *key, const void *value)
{
    edit(d, key, value, SET);
}

// Close a gap only with entries whose probe sequence crosses it. Distances
// are modulo the table size, including clusters that wrap past slot zero.
static void erase(CFMutableDictionaryRef d, struct entry *slot)
{
    struct entry old = *slot;
    size_t mask = d->capacity - 1, gap = slot - d->slots;
    for (size_t i = (gap + 1) & mask; d->slots[i].hash; i = (i + 1) & mask) {
        size_t home = d->slots[i].hash & mask;
        if (((gap - home) & mask) < ((i - home) & mask)) {
            d->slots[gap] = d->slots[i];
            gap = i;
        }
    }
    d->slots[gap] = (struct entry){0};
    --d->count;
    release_pair(d, old);
}

void CFDictionaryRemoveValue(CFMutableDictionaryRef dict, const void *key)
{
    CFMutableDictionaryRef d = enter(dict, true);
    if (d && d->count) {
        struct entry *slot = find_entry(d, key, hash_key(d, key));
        if (slot)
            erase(d, slot);
    }
    leave(d);
}

void CFDictionaryRemoveAllValues(CFMutableDictionaryRef dict)
{
    CFMutableDictionaryRef d = enter(dict, true);
    if (d)
        clear_dictionary(d);
    leave(d);
}

bool cf_dictionary_equal(CFDictionaryRef first, CFDictionaryRef second)
{
    CFMutableDictionaryRef a = enter(first, false), b = enter(second, false);
    bool equal = a && b && a->count == b->count && a->keys.equal == b->keys.equal &&
                 a->values.equal == b->values.equal;
    for (size_t i = 0; equal && i < a->capacity; ++i) {
        const struct entry *e = a->slots + i;
        if (e->hash) {
            const struct entry *other = find_entry(b, e->key, hash_key(b, e->key));
            equal = other && same(a->values.equal, e->value, other->value);
        }
    }
    leave(b);
    leave(a);
    return equal;
}

CFStringRef cf_dictionary_description(CFDictionaryRef dict)
{
    CFMutableDictionaryRef d = enter(dict, false);
    if (!d)
        return NULL;
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    bool ok = data && cf_append_text(data, u"{", 1);
    bool first = true;
    for (size_t i = 0; ok && i < d->capacity; ++i) {
        const struct entry *e = d->slots + i;
        if (!e->hash)
            continue;
        ok = (first || cf_append_text(data, u", ", 2)) &&
             cf_append_description(data, d->keys.copyDescription, e->key) &&
             cf_append_text(data, u" = ", 3) &&
             cf_append_description(data, d->values.copyDescription, e->value);
        first = false;
    }
    CFStringRef result = NULL;
    if (ok && cf_append_text(data, u"}", 1))
        result = CFStringCreateWithCharacters(NULL, (const UniChar *)CFDataGetBytePtr(data),
                                               CFDataGetLength(data) / sizeof(UniChar));
    CFRelease(data);
    leave(d);
    return result;
}
