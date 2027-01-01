// Private object registry for the standalone Core Foundation and Core Graphics.
#pragma once
#include "include/CoreFoundation/CoreFoundation.h"
#include <stdbool.h>

enum cf_kind {
    CF_ANY, CF_ALLOCATOR, CF_STRING, CF_DATA,
    CG_SPACE, CG_PROVIDER, CG_IMAGE, CG_CONSUMER, CG_CONTEXT, CG_COLOR, CG_GRADIENT, CG_PATH,
};

// Known static objects are recognized by address and never finalized.
enum cf_kind cg_constant_kind(CFTypeRef);

// First member of each heap object. Finalizers release owned resources only.
struct cf_object {
    enum cf_kind kind;
    CFIndex refs;
    struct cf_object *next;
    void (*finalize)(void *);
};

void cf_publish(struct cf_object *, enum cf_kind, void (*finalize)(void *));
// A borrowed result is valid while the caller owns a reference.
void *cf_lookup(const void *, enum cf_kind, bool retain);
void cf_release(const void *, enum cf_kind);

// Returns an owned, immutable view. Only mutable input needs a copy.
CFDataRef cf_data_snapshot(CFDataRef);
bool cf_data_is_mutable(CFMutableDataRef);
// Like CFDataAppendBytes, but reports whether the entire append succeeded.
bool cf_data_append(CFMutableDataRef, const UInt8 *bytes, CFIndex length);
