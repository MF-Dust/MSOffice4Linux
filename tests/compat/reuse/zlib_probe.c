/* D9.5 zlib ABI and behavior probe (host C, linked against host libz). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <zlib.h>

#define CHECK(cond, name) do { \
    if (cond) { printf("PASS_%s=1\n", name); } \
    else { printf("PASS_%s=0\n", name); failures++; } \
} while (0)

static int failures = 0;

static int test_init_versions(void) {
    z_stream s;
    memset(&s, 0, sizeof(s));
    int rc_host_deflate = deflateInit_(&s, Z_DEFAULT_COMPRESSION, zlibVersion(), (int)sizeof(z_stream));
    deflateEnd(&s);

    z_stream s2;
    memset(&s2, 0, sizeof(s2));
    int rc_host_inflate = inflateInit_(&s2, zlibVersion(), (int)sizeof(z_stream));
    inflateEnd(&s2);

    memset(&s, 0, sizeof(s));
    int rc_1211_deflate = deflateInit_(&s, Z_DEFAULT_COMPRESSION, "1.2.11", (int)sizeof(z_stream));
    deflateEnd(&s);

    memset(&s2, 0, sizeof(s2));
    int rc_1211_inflate = inflateInit_(&s2, "1.2.11", (int)sizeof(z_stream));
    inflateEnd(&s2);

    memset(&s, 0, sizeof(s));
    int rc_badver = deflateInit_(&s, Z_DEFAULT_COMPRESSION, "2.0.0", (int)sizeof(z_stream));
    const char *bad_msg = s.msg ? s.msg : "(null)";
    deflateEnd(&s);

    memset(&s, 0, sizeof(s));
    int rc_badsize = deflateInit_(&s, Z_DEFAULT_COMPRESSION, zlibVersion(), (int)(sizeof(z_stream) - 8));
    deflateEnd(&s);

    printf("rc_deflateInit_host_ver=%d\n", rc_host_deflate);
    printf("rc_inflateInit_host_ver=%d\n", rc_host_inflate);
    printf("rc_deflateInit_1.2.11=%d\n", rc_1211_deflate);
    printf("rc_inflateInit_1.2.11=%d\n", rc_1211_inflate);
    printf("rc_deflateInit_wrong_major=%d\n", rc_badver);
    printf("wrong_major_msg=%s\n", bad_msg);
    printf("rc_deflateInit_wrong_size=%d\n", rc_badsize);

    CHECK(rc_host_deflate == Z_OK, "init_host_deflate");
    CHECK(rc_host_inflate == Z_OK, "init_host_inflate");
    CHECK(rc_1211_deflate == Z_OK, "init_1211_deflate");
    CHECK(rc_1211_inflate == Z_OK, "init_1211_inflate");
    CHECK(rc_badver == Z_VERSION_ERROR, "init_reject_major2");
    CHECK(rc_badsize == Z_VERSION_ERROR, "init_reject_size");
    return 0;
}

static int stream_roundtrip(const unsigned char *src, size_t src_len) {
    z_stream ds, is;
    memset(&ds, 0, sizeof(ds));
    memset(&is, 0, sizeof(is));
    if (deflateInit(&ds, 6) != Z_OK) return -100;
    size_t cap = src_len + src_len / 8 + 1024;
    unsigned char *comp = malloc(cap);
    size_t off = 0;
    int flush, ret = Z_OK;
    do {
        flush = (off + 4096 >= src_len) ? Z_FINISH : Z_NO_FLUSH;
        size_t chunk = src_len - off;
        if (chunk > 4096) chunk = 4096;
        ds.next_in = (Bytef *)(src + off);
        ds.avail_in = (uInt)chunk;
        off += chunk;
        do {
            ds.next_out = comp + ds.total_out;
            ds.avail_out = 1024; /* force tiny output slices */
            if (ds.avail_out > (uInt)(cap - (size_t)ds.total_out))
                ds.avail_out = (uInt)(cap - (size_t)ds.total_out);
            ret = deflate(&ds, flush);
            if (ret != Z_OK && ret != Z_STREAM_END) { deflateEnd(&ds); free(comp); return ret; }
        } while (ds.avail_out == 0);
    } while (flush != Z_FINISH || ret != Z_STREAM_END);
    size_t comp_len = (size_t)ds.total_out;
    deflateEnd(&ds);

    if (inflateInit(&is) != Z_OK) { free(comp); return -101; }
    unsigned char *back = malloc(src_len + 16);
    memset(back, 0, src_len + 16);
    size_t in_pos = 0;
    ret = Z_OK;
    while (ret != Z_STREAM_END) {
        if (is.avail_in == 0 && in_pos < comp_len) {
            size_t chunk = comp_len - in_pos;
            if (chunk > 3072) chunk = 3072;
            is.next_in = comp + in_pos;
            is.avail_in = (uInt)chunk;
            in_pos += chunk;
        }
        size_t out_before = (size_t)is.total_out;
        if (is.total_out >= src_len + 16) break;
        is.next_out = back + is.total_out;
        uInt room = 513;
        if (src_len + 16 - (size_t)is.total_out < room) room = (uInt)(src_len + 16 - (size_t)is.total_out);
        is.avail_out = room;
        ret = inflate(&is, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) break;
        if (is.total_out == out_before && is.avail_in == 0 && in_pos >= comp_len && ret != Z_STREAM_END) {
            /* ran out of input without stream end */
            break;
        }
    }
    size_t back_len = (size_t)is.total_out;
    inflateEnd(&is);
    int ok = (ret == Z_STREAM_END && back_len == src_len && (src_len == 0 || memcmp(src, back, src_len) == 0));
    free(comp);
    free(back);
    return ok ? 0 : -102;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: zlib_probe TMPDIR\n"); return 2; }
    printf("zlib_header_ZLIB_VERSION=%s\n", ZLIB_VERSION);
    printf("zlib_header_ZLIB_VERNUM=0x%lx\n", (unsigned long)ZLIB_VERNUM);
    printf("zlib_runtime_version=%s\n", zlibVersion());
    printf("sizeof_z_stream=%zu\n", sizeof(z_stream));
    printf("offsetof_next_in=%zu\n", offsetof(z_stream, next_in));
    printf("offsetof_avail_in=%zu\n", offsetof(z_stream, avail_in));
    printf("offsetof_total_in=%zu\n", offsetof(z_stream, total_in));
    printf("offsetof_next_out=%zu\n", offsetof(z_stream, next_out));
    printf("offsetof_avail_out=%zu\n", offsetof(z_stream, avail_out));
    printf("offsetof_total_out=%zu\n", offsetof(z_stream, total_out));
    printf("offsetof_msg=%zu\n", offsetof(z_stream, msg));
    printf("offsetof_state=%zu\n", offsetof(z_stream, state));
    printf("offsetof_zalloc=%zu\n", offsetof(z_stream, zalloc));
    printf("offsetof_zfree=%zu\n", offsetof(z_stream, zfree));
    printf("offsetof_opaque=%zu\n", offsetof(z_stream, opaque));
    printf("offsetof_data_type=%zu\n", offsetof(z_stream, data_type));
    printf("offsetof_adler=%zu\n", offsetof(z_stream, adler));
    printf("offsetof_reserved=%zu\n", offsetof(z_stream, reserved));
    printf("Z_OK=%d\nZ_STREAM_END=%d\nZ_DATA_ERROR=%d\nZ_MEM_ERROR=%d\nZ_BUF_ERROR=%d\nZ_VERSION_ERROR=%d\nZ_STREAM_ERROR=%d\nZ_NEED_DICT=%d\n",
           Z_OK, Z_STREAM_END, Z_DATA_ERROR, Z_MEM_ERROR, Z_BUF_ERROR, Z_VERSION_ERROR, Z_STREAM_ERROR, Z_NEED_DICT);

    test_init_versions();

    const char *utf8 = "方案 C：中文压缩测试 — Objective-C 复用 🎉 方案C：中文压缩测试";
    size_t utf8_len = strlen(utf8);
    unsigned char bin[512];
    for (size_t i = 0; i < sizeof(bin); i++) bin[i] = (unsigned char)((i * 37 + (i % 7 == 0 ? 0 : 1)) & 0xff);
    memset(bin + 100, 0, 60); /* explicit NUL run */

    size_t big_len = 2 * 1024 * 1024 + 777;
    unsigned char *big = malloc(big_len);
    unsigned x = 0x12345678u;
    for (size_t i = 0; i < big_len; i++) {
        x = x * 1664525u + 1013904223u;
        big[i] = (i % 97 < 70) ? (unsigned char)(i & 0x0f) : (unsigned char)(x >> 24);
    }

    /* compress2 / uncompress on UTF-8, binary w/ NUL, and empty */
    const unsigned char *inputs[3] = { (const unsigned char *)utf8, bin, (const unsigned char *)"" };
    size_t lens[3] = { utf8_len, sizeof(bin), 0 };
    const char *names[3] = { "utf8", "binary_nul", "empty" };
    unsigned char comp_buf[65536];
    unsigned char back_buf[65536];
    for (int i = 0; i < 3; i++) {
        uLongf clen = sizeof(comp_buf);
        int c = compress2(comp_buf, &clen, inputs[i], (uLong)lens[i], 9);
        uLongf blen = sizeof(back_buf);
        int u = uncompress(back_buf, &blen, comp_buf, clen);
        int ok = (c == Z_OK && u == Z_OK && blen == lens[i] && (lens[i] == 0 || memcmp(back_buf, inputs[i], lens[i]) == 0));
        printf("compress2_%s_c=%d\nuncompress_%s_u=%d\ncompress2_%s_clen=%lu\nuncompress_%s_blen=%lu\n", names[i], c, names[i], u, names[i], (unsigned long)clen, names[i], (unsigned long)blen);
        CHECK(ok, names[i]);
    }

    /* Truncation and corrupt data */
    uLongf clen = sizeof(comp_buf);
    compress2(comp_buf, &clen, (const Bytef *)utf8, (uLong)utf8_len, 9);
    uLongf blen = sizeof(back_buf);
    int u_trunc = uncompress(back_buf, &blen, comp_buf, clen - 2);
    printf("uncompress_truncated_rc=%d\n", u_trunc);
    CHECK(u_trunc == Z_DATA_ERROR || u_trunc == Z_BUF_ERROR, "uncompress_truncated_error");

    unsigned char corrupt[256];
    uLongf cc = sizeof(corrupt);
    compress2(corrupt, &cc, (const Bytef *)utf8, (uLong)utf8_len, 6);
    corrupt[cc / 2] ^= 0xff;
    uLongf cb = sizeof(back_buf);
    int u_corrupt = uncompress(back_buf, &cb, corrupt, cc);
    printf("uncompress_corrupt_rc=%d\n", u_corrupt);
    CHECK(u_corrupt == Z_DATA_ERROR, "uncompress_corrupt_data_error");

    /* inflate stream truncation: cut last 5 trailer bytes and withhold them */
    z_stream is;
    memset(&is, 0, sizeof(is));
    inflateInit(&is);
    is.next_in = comp_buf;
    is.avail_in = (uInt)(clen - 5);
    unsigned char tmp_out[1024];
    is.next_out = tmp_out;
    is.avail_out = sizeof(tmp_out);
    int inf_rc1 = inflate(&is, Z_NO_FLUSH);
    uLong total_out_before = is.total_out;
    /* Simulate more inflate calls with zero new input */
    int inf_rc2 = inflate(&is, Z_FINISH);
    inflateEnd(&is);
    printf("inflate_truncated_first_rc=%d\ninflate_truncated_second_rc=%d\ninflate_truncated_total_out=%lu\n", inf_rc1, inf_rc2, (unsigned long)total_out_before);
    CHECK(inf_rc2 != Z_STREAM_END, "inflate_truncated_no_end");

    /* Small destination -> Z_BUF_ERROR */
    uLongf small = 4;
    int u_small = uncompress(back_buf, &small, comp_buf, clen);
    printf("uncompress_small_buf_rc=%d\n", u_small);
    CHECK(u_small == Z_BUF_ERROR, "uncompress_small_buf_z_buf_error");

    /* Streaming large multi-block roundtrip */
    int big_rc = stream_roundtrip(big, big_len);
    int empty_stream_rc = stream_roundtrip((const unsigned char *)"", 0);
    free(big);
    printf("stream_large_rc=%d\nstream_empty_rc=%d\n", big_rc, empty_stream_rc);
    CHECK(big_rc == 0, "stream_large_2MiB");
    CHECK(empty_stream_rc == 0, "stream_empty");

    /* crc32 known vectors */
    uLong crc_abc = crc32(0L, Z_NULL, 0);
    crc_abc = crc32(crc_abc, (const Bytef *)"123456789", 9);
    uLong crc_full = crc32(0L, (const Bytef *)utf8, (uInt)strlen(utf8));
    uLong crc_part = crc32(0L, (const Bytef *)utf8, 7);
    crc_part = crc32(crc_part, (const Bytef *)utf8 + 7, (uInt)(strlen(utf8) - 7));
    printf("crc32_123456789=0x%08lx\ncrc32_chunked_equal=%d\n", (unsigned long)crc_abc, crc_full == crc_part);
    CHECK(crc_abc == 0xcbf43926UL, "crc32_known_vector");
    CHECK(crc_full == crc_part, "crc32_chunked");

    /* gz* on non-ASCII path */
    char path[1024];
    snprintf(path, sizeof(path), "%s/中文-テスト-压缩.gz", argv[1]);
    const char *payload = "第一行：zlib gz 非 ASCII 路径测试\n第二行：byte-for-byte 校验\n";
    gzFile gf = gzopen(path, "wb");
    int gw = gf ? (int)gzwrite(gf, payload, (unsigned int)strlen(payload)) : -1;
    int gc = gf ? gzclose(gf) : -1;
    char rbuf[1024];
    memset(rbuf, 0, sizeof(rbuf));
    gzFile gf2 = gzopen(path, "rb");
    int gr = gf2 ? (int)gzread(gf2, rbuf, (unsigned int)(sizeof(rbuf) - 1)) : -1;
    int gc2 = gf2 ? gzclose(gf2) : -1;
    int gz_ok = (gf && gf2 && gw == (int)strlen(payload) && gc == Z_OK && gr == (int)strlen(payload) && gc2 == Z_OK && memcmp(rbuf, payload, strlen(payload)) == 0);
    printf("gz_write=%d\ngz_close=%d\ngz_read=%d\ngz_close2=%d\n", gw, gc, gr, gc2);
    CHECK(gz_ok, "gz_nonascii_roundtrip");

    printf("FAILURES=%d\nRESULT=%s\n", failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
