// Shared by the native Linux runner and the transitional Mach-O vImage framework.
#include "vimage_internal.h"
#include <limits.h>
#include <math.h>

enum operation { PREMULTIPLY, UNPREMULTIPLY, REFLECT, PERMUTE };

static vImage_Error transform(const vImage_Buffer *input, const vImage_Buffer *dst,
                              vImage_Flags flags, enum operation op, const uint8_t *map)
{
    if (!input || !dst)
        return kvImageNullPointerArgument;
    if (flags & ~(kvImageDoNotTile | kvImageGetTempBufferSize))
        return kvImageUnknownFlagsBit;
    if ((flags & kvImageGetTempBufferSize) || !dst->width || !dst->height)
        return kvImageNoError;
    vImage_Buffer src = *input;
    if (dst->width > src.width || dst->height > src.height)
        return kvImageRoiLargerThanInputBuffer;

    void *snapshot = NULL;
    vImage_Error error = prepare(&src, dst, 4, op != REFLECT, &snapshot);
    if (error)
        return error;
    for (size_t y = 0; y < dst->height; ++y) {
        uint8_t *out = row(dst, y);
        if (op == REFLECT) {
            memcpy(out, row(&src, src.height - 1 - y), dst->width * 4);
            continue;
        }
        const uint8_t *in = row(&src, y);
        if (op == PERMUTE) {
            for (size_t x = 0; x < dst->width; ++x, in += 4, out += 4) {
                // Read all four channels before overwriting an in-place pixel.
                uint8_t pixel[] = {in[map[0]], in[map[1]], in[map[2]], in[map[3]]};
                memcpy(out, pixel, sizeof(pixel));
            }
            continue;
        }
        for (size_t x = 0; x < dst->width; ++x, in += 4, out += 4) {
            unsigned alpha = in[3];
            out[3] = alpha;
            for (int c = 0; c < 3; ++c)
                out[c] = op == PREMULTIPLY ? premultiply8(in[c], alpha) : unpremultiply8(in[c], alpha);
        }
    }
    free(snapshot);
    return kvImageNoError;
}

vImage_Error vImagePremultiplyData_RGBA8888(const vImage_Buffer *src, const vImage_Buffer *dst,
                                           vImage_Flags flags)
{
    return transform(src, dst, flags, PREMULTIPLY, NULL);
}

vImage_Error vImageUnpremultiplyData_RGBA8888(const vImage_Buffer *src, const vImage_Buffer *dst,
                                             vImage_Flags flags)
{
    return transform(src, dst, flags, UNPREMULTIPLY, NULL);
}

vImage_Error vImageVerticalReflect_ARGB8888(const vImage_Buffer *src, const vImage_Buffer *dst,
                                           vImage_Flags flags)
{
    return transform(src, dst, flags, REFLECT, NULL);
}

vImage_Error vImagePermuteChannels_ARGB8888(const vImage_Buffer *src, const vImage_Buffer *dst,
                                           const uint8_t map[4], vImage_Flags flags)
{
    if (!src || !dst || !map)
        return kvImageNullPointerArgument;

    // Keep the validated indices stable even if map aliases the output.
    uint8_t order[4];
    bool seen[4] = {false};
    for (int c = 0; c < 4; ++c) {
        uint8_t index = map[c];
        if (index >= 4 || seen[index])
            return kvImageInvalidParameter;
        seen[index] = true;
        order[c] = index;
    }
    return transform(src, dst, flags, PERMUTE, order);
}

vImage_Error vImageHistogramCalculation_ARGB8888(const vImage_Buffer *src, vImagePixelCount *bins[4],
                                                vImage_Flags flags)
{
    if (!src || !bins)
        return kvImageNullPointerArgument;
    if (flags & ~(kvImageDoNotTile | kvImageLeaveAlphaUnchanged | kvImageGetTempBufferSize))
        return kvImageUnknownFlagsBit;
    int first = (flags & kvImageLeaveAlphaUnchanged) ? 1 : 0;
    for (int c = first; c < 4; ++c)
        if (!bins[c])
            return kvImageNullPointerArgument;
    if (flags & kvImageGetTempBufferSize)
        return kvImageNoError;
    vImage_Error error = validate(src, 4);
    if (error)
        return error;
    for (int c = first; c < 4; ++c)
        memset(bins[c], 0, 256 * sizeof(vImagePixelCount));
    if (!src->width)
        return kvImageNoError;
    for (size_t y = 0; y < src->height; ++y) {
        const uint8_t *p = row(src, y);
        for (size_t x = 0; x < src->width; ++x, p += 4)
            for (int c = first; c < 4; ++c)
                ++bins[c][p[c]];
    }
    return kvImageNoError;
}

static vImage_Error check_roi(const vImage_Buffer *src, const vImage_Buffer *dst,
                              size_t left, size_t top)
{
    if (left > src->width)
        return kvImageInvalidOffset_X;
    if (top > src->height)
        return kvImageInvalidOffset_Y;
    if (dst->width > src->width - left || dst->height > src->height - top)
        return kvImageRoiLargerThanInputBuffer;
    return kvImageNoError;
}

// [begin, end) is inside the image. Count missing samples on each side
// separately so that extending even a very wide kernel takes constant time.
struct box_span {
    size_t begin, end, before, after;
};

static struct box_span box_span(size_t center, size_t length, size_t radius)
{
    size_t right = length - 1 - center;
    return (struct box_span){
        center < radius ? 0 : center - radius,
        right < radius ? length : center + radius + 1,
        center < radius ? radius - center : 0,
        right < radius ? radius - right : 0
    };
}

// A column holds at most UINT32_MAX bytes worth of samples. A whole
// kernel can contain almost 2^64 samples, each with value up to 255.
typedef unsigned __int128 box_sum;

static void box_channel(const vImage_Buffer *src, const vImage_Buffer *dst, size_t left, size_t top,
                        uint32_t kh, uint32_t kw, vImage_Flags edge, int c, uint8_t background,
                        uint64_t *columns, box_sum *prefix)
{
    uint64_t area = (uint64_t)kw * kh;
    size_t begin = box_span(top, src->height, kh / 2).begin, end = begin;
    memset(columns, 0, src->width * sizeof(*columns));
    prefix[0] = 0;
    for (size_t y = 0; y < dst->height; ++y) {
        struct box_span ys = box_span(top + y, src->height, kh / 2);
        // Slide the vertical window over real rows only.
        while (begin < ys.begin) {
            const uint8_t *p = row(src, begin++) + c;
            for (size_t i = 0; i < src->width; ++i)
                columns[i] -= p[4 * i];
        }
        while (end < ys.end) {
            const uint8_t *p = row(src, end++) + c;
            for (size_t i = 0; i < src->width; ++i)
                columns[i] += p[4 * i];
        }

        // Horizontal prefix sums give each box in one subtraction. Extend
        // vertically first so the horizontal extension also covers corners.
        const uint8_t *first = row(src, 0) + c, *last = row(src, src->height - 1) + c;
        for (size_t i = 0; i < src->width; ++i) {
            uint64_t value = columns[i];
            if (edge == kvImageEdgeExtend)
                value += ys.before * first[4 * i] + ys.after * last[4 * i];
            prefix[i + 1] = prefix[i] + value;
        }
        const uint8_t *center = row(src, top + y) + left * 4 + c;
        uint8_t *out = row(dst, y) + c;
        for (size_t x = 0; x < dst->width; ++x) {
            struct box_span xs = box_span(left + x, src->width, kw / 2);
            uint64_t inside = (xs.end - xs.begin) * (ys.end - ys.begin);
            if (edge == kvImageCopyInPlace && inside < area) {
                out[4 * x] = center[4 * x];
                continue;
            }
            box_sum sum = prefix[xs.end] - prefix[xs.begin];
            if (edge == kvImageEdgeExtend) {
                sum += xs.before * prefix[1];
                sum += xs.after * (prefix[src->width] - prefix[src->width - 1]);
            } else if (edge == kvImageBackgroundColorFill) {
                sum += (box_sum)(area - inside) * background;
            }
            uint64_t count = edge == kvImageTruncateKernel ? inside : area;
            // Round only once, after both axes.
            out[4 * x] = (uint8_t)((sum + count / 2) / count);
        }
    }
}

vImage_Error vImageBoxConvolve_ARGB8888(const vImage_Buffer *input, const vImage_Buffer *dst, void *temp,
                                       vImagePixelCount left, vImagePixelCount top, uint32_t kh, uint32_t kw,
                                       const Pixel_8888 background, vImage_Flags flags)
{
    if (!input || !dst)
        return kvImageNullPointerArgument;
    const vImage_Flags modes = kvImageCopyInPlace | kvImageTruncateKernel |
                               kvImageBackgroundColorFill | kvImageEdgeExtend;
    if (flags & ~(modes | kvImageDoNotTile | kvImageLeaveAlphaUnchanged | kvImageGetTempBufferSize))
        return kvImageUnknownFlagsBit;
    vImage_Flags edge = flags & modes;
    if (!edge || (edge & (edge - 1)))
        return kvImageInvalidEdgeStyle;
    if (!(kh & 1) || !(kw & 1))
        return kvImageInvalidKernelSize;
    vImage_Error error = check_roi(input, dst, left, top);
    if (error || !dst->width || !dst->height)
        return error;

    // Only columns touched by the ROI and its horizontal margins are needed.
    size_t start = box_span(left, input->width, kw / 2).begin;
    size_t width = box_span(left + dst->width - 1, input->width, kw / 2).end - start;
    const size_t mask = _Alignof(box_sum) - 1;
    const size_t overhead = mask + sizeof(box_sum); // alignment and prefix[0]
    const size_t per_column = sizeof(box_sum) + sizeof(uint64_t);
    if (width > (LONG_MAX - overhead) / per_column)
        return kvImageMemoryAllocationError;
    size_t bytes = overhead + width * per_column;
    if (flags & kvImageGetTempBufferSize)
        return (vImage_Error)bytes;

    vImage_Buffer src = *input;
    void *snapshot = NULL;
    error = prepare(&src, dst, 4, false, &snapshot);
    if (error)
        return error;
    uint8_t *work = temp ? temp : malloc(bytes);
    if (!work) {
        free(snapshot);
        return kvImageMemoryAllocationError;
    }
    box_sum *prefix = (box_sum *)(work + (-(uintptr_t)work & mask));
    uint64_t *columns = (uint64_t *)(prefix + width + 1);
    src.data = (uint8_t *)src.data + start * 4;
    src.width = width;
    left -= start;
    Pixel_8888 color = {0};
    if (edge == kvImageBackgroundColorFill && background)
        memcpy(color, background, sizeof(color));
    for (int c = 0; c < 4; ++c) {
        if (c == 0 && (flags & kvImageLeaveAlphaUnchanged)) {
            for (size_t y = 0; y < dst->height; ++y)
                for (size_t x = 0; x < dst->width; ++x)
                    row(dst, y)[4 * x] = row(&src, top + y)[4 * (left + x)];
        } else {
            box_channel(&src, dst, left, top, kh, kw, edge, c, color[c], columns, prefix);
        }
    }
    if (!temp)
        free(work);
    free(snapshot);
    return kvImageNoError;
}

struct scale_filter {
    size_t first, count;
    double *weights;
};

// Map pixel centres and widen the low-pass filter when shrinking. Fold
// out-of-bounds taps onto the nearest edge before normalizing the weights.
static struct scale_filter scale_filter(size_t in, size_t out, size_t index,
                                        unsigned radius, double *weights)
{
    if (in == out || in == 1) {
        weights[0] = 1;
        return (struct scale_filter){in == 1 ? 0 : index, 1, weights};
    }

    double center = (index + 0.5) * in / out - 0.5;
    double stretch = in > out ? (double)in / out : 1.0;
    int64_t low = (int64_t)floor(center - radius * stretch) + 1;
    int64_t high = (int64_t)ceil(center + radius * stretch) - 1;
    size_t first = low < 0 ? 0 : (size_t)low;
    size_t last = high >= (int64_t)in ? in - 1 : (size_t)high;
    size_t count = last - first + 1;
    memset(weights, 0, count * sizeof(*weights));
    double sum = 0;
    for (int64_t i = low; i <= high; ++i) {
        double x = fabs(i - center) / stretch;
        double weight = 1;
        if (x != 0) {
            if (x >= radius || x == floor(x))
                continue;
            double angle = 3.14159265358979323846 * x;
            double window = angle / radius;
            weight = (sin(angle) / angle) * (sin(window) / window);
        }
        size_t sample = i < 0 ? 0 : i >= (int64_t)in ? in - 1 : (size_t)i;
        weights[sample - first] += weight;
        sum += weight;
    }
    for (size_t i = 0; i < count; ++i)
        weights[i] /= sum;
    return (struct scale_filter){first, count, weights};
}

struct scale_axis {
    size_t in, out, src_step, dst_step;
};

// Filter one output line at a time. The second pass reuses its coefficients
// for every line. Keep negative lobes and fractional samples until the end.
static void scale_lines(const uint8_t *src, uint8_t *dst, struct scale_axis across,
                        struct scale_axis down, unsigned radius, struct scale_filter *filters)
{
    double *line = (double *)(filters + across.out);
    double *vertical = line + 4 * across.in;
    double *next = vertical + down.in;
    for (size_t x = 0; x < across.out; ++x) {
        filters[x] = scale_filter(across.in, across.out, x, radius, next);
        next += filters[x].count;
    }
    for (size_t y = 0; y < down.out; ++y) {
        struct scale_filter f = scale_filter(down.in, down.out, y, radius, vertical);
        memset(line, 0, across.in * 4 * sizeof(*line));
        for (size_t k = 0; k < f.count; ++k) {
            const uint8_t *p = src + (f.first + k) * down.src_step;
            for (size_t x = 0; x < across.in; ++x)
                for (int c = 0; c < 4; ++c)
                    line[4 * x + c] += p[x * across.src_step + c] * f.weights[k];
        }
        for (size_t x = 0; x < across.out; ++x) {
            const struct scale_filter *h = &filters[x];
            double pixel[4] = {0};
            for (size_t k = 0; k < h->count; ++k)
                for (int c = 0; c < 4; ++c)
                    pixel[c] += line[4 * (h->first + k) + c] * h->weights[k];
            uint8_t *out = dst + y * down.dst_step + x * across.dst_step;
            for (int c = 0; c < 4; ++c) {
                // Absorb roundoff at exact half-integer samples.
                double v = pixel[c] + 0.5 + 1e-10;
                out[c] = v <= 0 ? 0 : v >= 255 ? 255 : (uint8_t)v;
            }
        }
    }
}

vImage_Error vImageScale_ARGB8888(const vImage_Buffer *input, const vImage_Buffer *dst,
                                 void *temp, vImage_Flags flags)
{
    if (!input || !dst)
        return kvImageNullPointerArgument;
    if (flags & ~(kvImageHighQualityResampling | kvImageDoNotTile | kvImageGetTempBufferSize |
                  kvImageLeaveAlphaUnchanged | kvImageEdgeExtend))
        return kvImageUnknownFlagsBit;
    if (!input->width || !input->height || !dst->width || !dst->height ||
        input->width > INT_MAX || input->height > INT_MAX ||
        dst->width > INT_MAX || dst->height > INT_MAX)
        return kvImageInvalidParameter;

    // Each cached filter has at most ceil(2 * radius * stretch) taps.
    // Bound both orientations so a query for the largest dimensions covers
    // smaller images too. With INT_MAX sides all sizes fit in 64 bits.
    unsigned radius = flags & kvImageHighQualityResampling ? 5 : 3;
    size_t in = input->width > input->height ? input->width : input->height;
    size_t out = dst->width > dst->height ? dst->width : dst->height;
    size_t taps = 2 * radius * (in > out ? in : out) + out;
    size_t mask = _Alignof(struct scale_filter) - 1;
    size_t bytes = mask + out * sizeof(struct scale_filter) + (5 * in + taps) * sizeof(double);
    if (flags & kvImageGetTempBufferSize) {
        vImage_Error error = validate_layout(input, 4);
        if (!error)
            error = validate_layout(dst, 4);
        return error ? error : (vImage_Error)bytes;
    }

    vImage_Buffer src = *input;
    void *snapshot = NULL;
    bool copy = src.width == dst->width && src.height == dst->height;
    vImage_Error error = prepare(&src, dst, 4, copy, &snapshot);
    if (error)
        return error;
    // This API ignores LeaveAlphaUnchanged. Always process all four bytes.
    if (copy) {
        for (size_t y = 0; y < dst->height; ++y)
            if (row(dst, y) != row(&src, y))
                memcpy(row(dst, y), row(&src, y), 4 * dst->width);
    } else {
        uint8_t *work = temp ? temp : malloc(bytes);
        if (!work) {
            free(snapshot);
            return kvImageMemoryAllocationError;
        }
        struct scale_filter *filters = (struct scale_filter *)(work + (-(uintptr_t)work & mask));
        struct scale_axis x = {src.width, dst->width, 4, 4};
        struct scale_axis y = {src.height, dst->height, src.rowBytes, dst->rowBytes};
        // Minimize the number of intermediate pixels for nonuniform scaling.
        if (x.in * y.out <= y.in * x.out)
            scale_lines(src.data, dst->data, x, y, radius, filters);
        else
            scale_lines(src.data, dst->data, y, x, radius, filters);
        if (!temp)
            free(work);
    }
    free(snapshot);
    return kvImageNoError;
}

vImage_Error vImageDilate_ARGBFFFF(const vImage_Buffer *input, const vImage_Buffer *dst,
                                   vImagePixelCount left, vImagePixelCount top, const float *kernel,
                                   vImagePixelCount kh, vImagePixelCount kw, vImage_Flags flags)
{
    if (!input || !dst)
        return kvImageNullPointerArgument;
    if (flags & ~(kvImageDoNotTile | kvImageLeaveAlphaUnchanged | kvImageGetTempBufferSize))
        return kvImageUnknownFlagsBit;
    if (flags & kvImageGetTempBufferSize)
        return kvImageNoError;
    if (!kernel || !(kh & 1) || !(kw & 1) || kh > SIZE_MAX / sizeof(float) / kw)
        return kvImageInvalidKernelSize;
    vImage_Buffer src = *input;
    vImage_Error error = check_roi(&src, dst, left, top);
    if (error || !dst->width || !dst->height)
        return error;

    void *snapshot = NULL;
    const size_t pixel_size = 4 * sizeof(float);
    error = prepare(&src, dst, pixel_size, false, &snapshot);
    if (error)
        return error;
    int first = (flags & kvImageLeaveAlphaUnchanged) ? 1 : 0;
    for (size_t y = 0; y < dst->height; ++y) {
        for (size_t x = 0; x < dst->width; ++x) {
            float best[4] = {-INFINITY, -INFINITY, -INFINITY, -INFINITY};
            if (first)
                memcpy(best, row(&src, top + y) + (left + x) * pixel_size, sizeof(float));
            for (size_t j = 0; j < kh; ++j) {
                size_t sy = top + y + j - kh / 2;
                for (size_t i = 0; i < kw; ++i) {
                    size_t sx = left + x + i - kw / 2;
                    // Unsigned underflow also selects the zero-valued border.
                    float p[4] = {0};
                    if (sy < src.height && sx < src.width)
                        memcpy(p, row(&src, sy) + sx * pixel_size, sizeof(p));
                    for (int c = first; c < 4; ++c) {
                        float value = p[c] + kernel[j * kw + i];
                        if (value > best[c])
                            best[c] = value;
                    }
                }
            }
            memcpy(row(dst, y) + x * pixel_size, best, sizeof(best));
        }
    }
    free(snapshot);
    return kvImageNoError;
}
