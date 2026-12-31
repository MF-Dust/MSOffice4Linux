// Private helpers for the shared operations and the standalone converter.
#pragma once
#include "include/Accelerate/Accelerate.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *row(const vImage_Buffer *b, size_t y)
{
    return (uint8_t *)b->data + y * b->rowBytes;
}

static vImage_Error validate_layout(const vImage_Buffer *b, size_t pixel_size)
{
    if (!b->width || !b->height)
        return kvImageNoError;
    if (b->width > b->rowBytes / pixel_size ||
        b->height > SIZE_MAX / b->rowBytes ||
        b->height * b->rowBytes > UINTPTR_MAX - (uintptr_t)b->data)
        return kvImageInvalidRowBytes;
    return kvImageNoError;
}

static vImage_Error validate(const vImage_Buffer *b, size_t pixel_size)
{
    if (b->width && b->height && !b->data)
        return kvImageNullPointerArgument;
    return validate_layout(b, pixel_size);
}

// The destination may be a subview of the source. Neighbourhood operations
// need the original pixels even if both descriptors point at the same bytes.
static vImage_Error prepare(vImage_Buffer *src, const vImage_Buffer *dst, size_t pixel_size,
                            bool pointwise, void **snapshot)
{
    vImage_Error error = validate(src, pixel_size);
    if (error)
        return error;
    error = validate(dst, pixel_size);
    if (error)
        return error;

    uintptr_t a = (uintptr_t)src->data, b = (uintptr_t)dst->data;
    if ((pointwise && a == b && src->rowBytes == dst->rowBytes) ||
        a + src->height * src->rowBytes <= b || b + dst->height * dst->rowBytes <= a)
        return kvImageNoError;

    size_t stride = src->width * pixel_size;
    uint8_t *copy = malloc(src->height * stride);
    if (!copy)
        return kvImageMemoryAllocationError;
    for (size_t y = 0; y < src->height; ++y)
        memcpy(copy + y * stride, row(src, y), stride);
    *snapshot = src->data = copy;
    src->rowBytes = stride;
    return kvImageNoError;
}

static inline uint8_t premultiply8(unsigned value, unsigned alpha)
{
    return (value * alpha + 127) / 255;
}

static inline uint8_t unpremultiply8(unsigned value, unsigned alpha)
{
    unsigned result = alpha ? (value * 255 + alpha / 2) / alpha : 0;
    return result > 255 ? 255 : result;
}
