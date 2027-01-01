#include "cf_internal.h"
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct cf_object *objects[256];

static struct cf_object **bucket(const void *key)
{
    return &objects[((uintptr_t)key >> 4) % (sizeof(objects) / sizeof(objects[0]))];
}

void cf_publish(struct cf_object *obj, enum cf_kind kind, void (*finalize)(void *))
{
    struct cf_object **head = bucket(obj);
    pthread_mutex_lock(&lock);
    *obj = (struct cf_object){kind, 1, *head, finalize};
    *head = obj;
    pthread_mutex_unlock(&lock);
}

// Compare addresses only until a live entry matches. Never read through an
// unrecognized guest handle, even to determine the object's type.
static struct cf_object **find_locked(const void *key)
{
    struct cf_object **link = bucket(key);
    while (*link && *link != key)
        link = &(*link)->next;
    return link;
}

void *cf_lookup(const void *key, enum cf_kind kind, bool retain)
{
    if (!key)
        return NULL;
    if ((kind == CF_NUMBER || kind == CF_BOOLEAN) && cf_numeric_constant_kind(key) == kind)
        return (void *)key;
    if ((kind == CG_SPACE || kind == CG_COLOR || kind == CF_STRING) && cg_constant_kind(key) == kind)
        return (void *)key;
    pthread_mutex_lock(&lock);
    struct cf_object *obj = *find_locked(key);
    if (obj && ((kind != CF_ANY && obj->kind != kind) || (retain && obj->refs == LONG_MAX)))
        obj = NULL;
    if (obj && retain)
        ++obj->refs;
    pthread_mutex_unlock(&lock);
    return obj;
}

void cf_release(const void *key, enum cf_kind kind)
{
    if (!key)
        return;
    pthread_mutex_lock(&lock);
    struct cf_object **link = find_locked(key);
    struct cf_object *obj = *link;
    bool last = obj && (kind == CF_ANY || obj->kind == kind) && --obj->refs == 0;
    if (last)
        *link = obj->next;
    pthread_mutex_unlock(&lock);
    // A finalizer may release other objects or call back into guest code.
    if (last) {
        if (obj->finalize)
            obj->finalize(obj);
        free(obj);
    }
}

// Framework constants have process lifetime and never enter the heap registry.
static enum cf_kind constant_kind(CFTypeRef key)
{
    if (key == kCFAllocatorSystemDefault || key == kCFAllocatorMalloc || key == kCFAllocatorNull)
        return CF_ALLOCATOR;
    enum cf_kind kind = cf_numeric_constant_kind(key);
    return kind ? kind : cg_constant_kind(key);
}

CFTypeRef CFRetain(CFTypeRef key)
{
    return constant_kind(key) ? key : cf_lookup(key, CF_ANY, true);
}

void CFRelease(CFTypeRef key)
{
    cf_release(key, CF_ANY);
}

CFIndex CFGetRetainCount(CFTypeRef key)
{
    if (constant_kind(key))
        return LONG_MAX;
    pthread_mutex_lock(&lock);
    const struct cf_object *obj = *find_locked(key);
    CFIndex refs = obj ? obj->refs : 0;
    pthread_mutex_unlock(&lock);
    return refs;
}

CFTypeID CFGetTypeID(CFTypeRef key)
{
    enum cf_kind kind = constant_kind(key);
    if (kind)
        return kind;
    const struct cf_object *obj = cf_lookup(key, CF_ANY, false);
    return obj ? obj->kind : 0;
}
