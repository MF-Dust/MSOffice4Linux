// Private element storage shared by the standalone path and pen operations.
#pragma once
#include "cf_internal.h"
#include "coregraphics_internal.h"

struct path_entry {
    CGPathElementType type;
    CGPoint points[3];
};

struct CGPath {
    struct cf_object base;
    bool mutable_path, fixed_capacity;
    CGPoint current, subpath_start;
    size_t count, capacity;
    struct path_entry *entries;
};

// Internal builders propagate failures instead of publishing a partial copy.
bool cg_path_emit(CGMutablePathRef, CGPathElementType, const CGPoint *, const CGAffineTransform *);
