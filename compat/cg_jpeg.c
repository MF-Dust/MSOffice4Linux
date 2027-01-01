// Strict libjpeg decoder for CGImageCreateWithJPEGDataProvider.
// Output pixels use the opaque RGB32 convention of cgpng.c:
// kCGBitmapByteOrder32Big | kCGImageAlphaNoneSkipLast ([R, G, B, 0xff] in memory).
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <jpeglib.h>

struct cg_jpeg_error {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
};

struct cg_jpeg_source {
    struct jpeg_source_mgr pub;
    const JOCTET *data;
    size_t size;
};

// All mutable decode state lives here (in the outer caller's stack frame),
// never in non-volatile locals of the function that runs setjmp/longjmp.
struct cg_jpeg_job {
    struct jpeg_decompress_struct cinfo;
    struct cg_jpeg_error err;
    struct cg_jpeg_source src;
    uint8_t *pixels;
    uint32_t width, height;
};

static void cg_jpeg_fail_exit(j_common_ptr cinfo)
{
    struct cg_jpeg_error *err = (struct cg_jpeg_error *)cinfo->err;
    longjmp(err->jump, 1);
}

// libjpeg reports truncated scans, unexpected markers and trailing garbage as
// warnings (msg_level < 0) and otherwise synthesizes pixels from partial data.
static void cg_jpeg_strict_emit(j_common_ptr cinfo, int msg_level)
{
    if (msg_level < 0)
        cg_jpeg_fail_exit(cinfo);
}

static void cg_jpeg_init_source(j_decompress_ptr cinfo)
{
    struct cg_jpeg_source *src = (struct cg_jpeg_source *)cinfo->src;
    src->pub.next_input_byte = src->data;
    src->pub.bytes_in_buffer = src->size;
}

static boolean cg_jpeg_fill_input_buffer(j_decompress_ptr cinfo)
{
    // Never feed a synthetic EOI marker: reaching the end of the supplied
    // bytes before libjpeg finishes the scan is a decode failure.
    cg_jpeg_fail_exit((j_common_ptr)cinfo);
    return FALSE;
}

static void cg_jpeg_skip_input_data(j_decompress_ptr cinfo, long num_bytes)
{
    struct jpeg_source_mgr *src = cinfo->src;
    if (num_bytes <= 0)
        return;
    while ((unsigned long)num_bytes > src->bytes_in_buffer) {
        size_t avail = src->bytes_in_buffer;
        num_bytes -= (long)avail;
        src->next_input_byte += avail;
        src->bytes_in_buffer = 0;
        if (!src->fill_input_buffer(cinfo))
            cg_jpeg_fail_exit((j_common_ptr)cinfo);
    }
    src->next_input_byte += (size_t)num_bytes;
    src->bytes_in_buffer -= (size_t)num_bytes;
}

static boolean cg_jpeg_strict_resync(j_decompress_ptr cinfo, int desired)
{
    (void)desired;
    // Losing restart-marker alignment on a non-suspending input means damaged
    // entropy data; do not scan for a later marker and return partial pixels.
    cg_jpeg_fail_exit((j_common_ptr)cinfo);
    return FALSE;
}

static void cg_jpeg_term_source(j_decompress_ptr cinfo)
{
    (void)cinfo;
}

static void cg_jpeg_convert_row(uint8_t *row, size_t width, int comps, bool cmyk, bool adobe)
{
    if (!cmyk) {
        // Expand [R, G, B] in place from the last pixel backwards to [R, G, B, 255].
        (void)comps;
        for (size_t x = width; x > 0; --x) {
            size_t i = x - 1;
            uint8_t r = row[i * 3], g = row[i * 3 + 1], b = row[i * 3 + 2];
            row[i * 4] = r;
            row[i * 4 + 1] = g;
            row[i * 4 + 2] = b;
            row[i * 4 + 3] = 0xff;
        }
    } else if (adobe) {
        // Adobe APP14 CMYK samples are inverted by libjpeg (255 = 0 ink).
        for (size_t x = 0; x < width; ++x) {
            uint8_t *p = row + x * 4;
            p[0] = (uint8_t)((unsigned)p[0] * p[3] / 255);
            p[1] = (uint8_t)((unsigned)p[1] * p[3] / 255);
            p[2] = (uint8_t)((unsigned)p[2] * p[3] / 255);
        }
    } else {
        for (size_t x = 0; x < width; ++x) {
            uint8_t *p = row + x * 4;
            p[0] = (uint8_t)((255u - p[0]) * (255u - p[3]) / 255);
            p[1] = (uint8_t)((255u - p[1]) * (255u - p[3]) / 255);
            p[2] = (uint8_t)((255u - p[2]) * (255u - p[3]) / 255);
        }
    }
}

// Runs inside the setjmp scope. Returns 1 only after a complete scan and EOI.
static int cg_jpeg_run_decode(struct cg_jpeg_job *job, const uint8_t *data, size_t size)
{
    struct jpeg_decompress_struct *cinfo = &job->cinfo;
    if (setjmp(job->err.jump))
        return 0;
    jpeg_create_decompress(cinfo);

    job->src.pub.init_source = cg_jpeg_init_source;
    job->src.pub.fill_input_buffer = cg_jpeg_fill_input_buffer;
    job->src.pub.skip_input_data = cg_jpeg_skip_input_data;
    job->src.pub.resync_to_restart = cg_jpeg_strict_resync;
    job->src.pub.term_source = cg_jpeg_term_source;
    job->src.data = (const JOCTET *)data;
    job->src.size = size;
    cinfo->src = &job->src.pub;

    if (jpeg_read_header(cinfo, TRUE) != JPEG_HEADER_OK)
        return 0;
    if (cinfo->data_precision != 8 || sizeof(JSAMPLE) != 1)
        return 0;

    bool cmyk = cinfo->jpeg_color_space == JCS_CMYK || cinfo->jpeg_color_space == JCS_YCCK;
    cinfo->out_color_space = cmyk ? JCS_CMYK : JCS_RGB;

    jpeg_start_decompress(cinfo);
    size_t width = cinfo->output_width, height = cinfo->output_height;
    size_t stride = width * 4;
    int comps = cinfo->output_components;
    if (!width || !height || width > 32767 || height > 32767 ||
        width * 4 > (size_t)INT_MAX / height || height > (size_t)SIZE_MAX / stride ||
        (!cmyk && comps != 3) || (cmyk && comps != 4))
        return 0;

    job->pixels = malloc(stride * height);
    if (!job->pixels)
        return 0;
    bool adobe = cinfo->saw_Adobe_marker != 0;
    for (size_t y = 0; y < height; ++y) {
        JSAMPROW row[1] = {job->pixels + y * stride};
        if (jpeg_read_scanlines(cinfo, row, 1) != 1)
            return 0;
        cg_jpeg_convert_row(job->pixels + y * stride, width, comps, cmyk, adobe);
    }
    if (!jpeg_finish_decompress(cinfo))
        return 0;

    job->width = (uint32_t)width;
    job->height = (uint32_t)height;
    return 1;
}

int cg_decode_jpeg_rgba(const uint8_t *data, size_t size, uint32_t *w, uint32_t *h,
                        uint8_t **out_rgba, size_t *out_stride)
{
    if (out_rgba)
        *out_rgba = NULL;
    if (!data || !out_rgba || !w || !h || !out_stride || size < 4)
        return 0;
    if (data[0] != 0xff || data[1] != 0xd8)
        return 0;

    struct cg_jpeg_job job;
    memset(&job, 0, sizeof(job));
    job.cinfo.err = jpeg_std_error(&job.err.pub);
    job.err.pub.error_exit = cg_jpeg_fail_exit;
    job.err.pub.emit_message = cg_jpeg_strict_emit;

    int ok = cg_jpeg_run_decode(&job, data, size);
    jpeg_destroy_decompress(&job.cinfo);

    if (!ok) {
        free(job.pixels);
        return 0;
    }
    *w = job.width;
    *h = job.height;
    *out_rgba = job.pixels;
    *out_stride = (size_t)job.width * 4;
    return 1;
}
