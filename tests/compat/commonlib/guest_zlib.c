// Mach-O guest tests for /usr/lib/libz.1.dylib bindings.
#include "min_libc.h"
#include "min_zlib.h"

static void fill_payload(unsigned char *buf, unsigned long n) {
    const char *prefix = "方案 C 中文压缩测试 \x00 数据块 UTF-8 文本重复段落与边界字符 \x00\n";
    unsigned long plen = cl_strlen(prefix);
    for (unsigned long i = 0; i < n; ++i) {
        if (i < plen * 20) {
            buf[i] = (unsigned char)prefix[i % plen];
        } else if (i % 4096 < 64) {
            buf[i] = 0; // embedded NUL regions
        } else {
            // Deterministic pseudo-random tail mixed with repeating patterns.
            unsigned long x = (i * 2654435761UL) ^ (i >> 3);
            buf[i] = (unsigned char)(x & 0xff);
        }
    }
}

static int test_roundtrip(const char *tmp) {
    (void)tmp;
    const unsigned long n = 65536;
    unsigned char *src = (unsigned char *)malloc(n);
    unsigned char *back = (unsigned char *)malloc(n + 64);
    unsigned long cap = compressBound(n) + 1024;
    unsigned char *comp = (unsigned char *)malloc(cap);
    unsigned char *comp2 = (unsigned char *)malloc(cap);
    if (!src || !back || !comp || !comp2) return 11;
    fill_payload(src, n);
    memset(back, 0xAA, n + 64);

    unsigned long clen = cap;
    if (compress2(comp, &clen, src, n, 6) != Z_OK) return 12;
    if (clen == 0 || clen >= n) return 13;
    unsigned long blen = n + 64;
    if (uncompress(back, &blen, comp, clen) != Z_OK) return 14;
    if (blen != n || memcmp(src, back, n) != 0) return 15;
    if (crc32(0, src, (unsigned int)n) != crc32(0, back, (unsigned int)blen)) return 16;
    if (adler32(1, src, (unsigned int)n) != adler32(1, back, (unsigned int)blen)) return 17;
    // Incremental checksums must equal one-shot checksums.
    unsigned long crc_split = crc32(crc32(0, src, 1234), src + 1234, (unsigned int)(n - 1234));
    if (crc_split != crc32(0, src, (unsigned int)n)) return 18;
    unsigned long ad_split = adler32(adler32(1, src, 777), src + 777, (unsigned int)(n - 777));
    if (ad_split != adler32(1, src, (unsigned int)n)) return 19;

    // compress() wrapper (default compression level).
    unsigned long clen2 = cap;
    if (compress(comp2, &clen2, src, n) != Z_OK) return 20;
    unsigned long blen2 = n;
    if (uncompress(back, &blen2, comp2, clen2) != Z_OK || blen2 != n || memcmp(src, back, n) != 0) return 21;

    // Empty input boundary: 0 input bytes compress to a valid zlib header and decompress to 0.
    unsigned long eclen = cap;
    if (compress2(comp, &eclen, src, 0, Z_DEFAULT_COMPRESSION) != Z_OK || eclen < 8) return 22;
    unsigned long eblen = 128;
    memset(back, 0x5A, 16);
    if (uncompress(back, &eblen, comp, eclen) != Z_OK || eblen != 0 || back[0] != 0x5A) return 23;

    const char *ver = zlibVersion();
    if (!ver || ver[0] != '1') return 24;
    unsigned long flags = zlibCompileFlags();
    printf("ZLIB_ROUNDTRIP_DETAIL ver=%s complen=%lu crc=%lu flags=0x%lx\n", ver, clen, crc32(0, src, (unsigned int)n), flags);
    free(src); free(back); free(comp); free(comp2);
    return 0;
}

static int test_corrupt(const char *tmp) {
    (void)tmp;
    const unsigned long n = 65536;
    unsigned char *src = (unsigned char *)malloc(n);
    unsigned char *comp = (unsigned char *)malloc(compressBound(n) + 1024);
    unsigned char *back = (unsigned char *)malloc(n + 16);
    if (!src || !comp || !back) return 11;
    fill_payload(src, n);
    unsigned long clen = compressBound(n) + 1024;
    if (compress2(comp, &clen, src, n, 9) != Z_OK) return 12;

    // 1) Truncated to half with uncompress: must fail with non-Z_OK.
    unsigned long blen = n;
    int rc_trunc = uncompress(back, &blen, comp, clen / 2);
    if (rc_trunc == Z_OK) return 13;

    // 2) Truncated to half with streaming inflate: must never reach Z_STREAM_END cleanly.
    z_stream st;
    unsigned char *raw = (unsigned char *)&st;
    for (unsigned long i = 0; i < sizeof(st); ++i) raw[i] = 0;
    if (inflateInit_(&st, zlibVersion(), (int)sizeof(st)) != Z_OK) return 14;
    st.next_in = comp;
    st.avail_in = (unsigned int)(clen / 2);
    unsigned long out_total = 0;
    int last_rc = Z_OK;
    for (int i = 0; i < 4096; ++i) {
        st.next_out = back;
        st.avail_out = (unsigned int)n;
        int r = inflate(&st, Z_NO_FLUSH);
        out_total += n - st.avail_out;
        last_rc = r;
        if (r == Z_STREAM_END || r == Z_DATA_ERROR) break;
        if (st.avail_in == 0) {
            // Feed one more call with empty input to observe terminal status.
            r = inflate(&st, Z_FINISH);
            last_rc = r;
            break;
        }
    }
    if (last_rc == Z_OK || last_rc == Z_STREAM_END) return 15;
    if (inflateEnd(&st) != Z_OK) return 16;

    // 3) Tampered final checksum byte: header/length valid, Adler-32 mismatch -> Z_DATA_ERROR.
    unsigned char saved = comp[clen - 1];
    comp[clen - 1] = (unsigned char)(saved ^ 0xFF);
    unsigned long blen3 = n;
    int rc_crc = uncompress(back, &blen3, comp, clen);
    comp[clen - 1] = saved;
    if (rc_crc != Z_DATA_ERROR) {
        printf("rc_crc unexpected %d\n", rc_crc);
        return 17;
    }

    // 4) Tampered middle bytes (multiple positions) -> non-Z_OK, no crash.
    int non_ok = 0;
    for (unsigned long off = clen / 3; off < clen / 3 + 16; ++off) {
        comp[off] ^= 0x5A;
        unsigned long blen4 = n;
        int r = uncompress(back, &blen4, comp, clen);
        comp[off] ^= 0x5A;
        if (r != Z_OK) ++non_ok;
    }
    if (non_ok == 0) return 18;

    printf("ZLIB_CORRUPT_DETAIL trunc_rc=%d infl_last_rc=%d crc_rc=%d mid_non_ok=%d partial_out=%lu\n", rc_trunc, last_rc, rc_crc, non_ok, out_total);
    free(src); free(comp); free(back);
    return 0;
}

// Streams `src` (length n) through deflate with `init_kind` and tiny output chunks.
static int stream_deflate(unsigned char *src, unsigned long n, unsigned char *comp, unsigned long *out_len, int use_init2) {
    z_stream st;
    for (unsigned long i = 0; i < sizeof(st); ++i) ((unsigned char *)&st)[i] = 0;
    int rc;
    if (use_init2) {
        rc = deflateInit2_(&st, 6, Z_DEFLATED, MAX_WBITS + 16, DEF_MEM_LEVEL, Z_DEFAULT_STRATEGY, zlibVersion(), (int)sizeof(st));
    } else {
        rc = deflateInit_(&st, 6, ZLIB_VERSION, (int)sizeof(st));
    }
    if (rc != Z_OK) return 101;
    if (deflateTune(&st, 16, 8, 32, 4) != Z_OK) { deflateEnd(&st); return 102; }

    unsigned long total_out = 0;
    // Feed 3 input segments; change level/strategy via deflateParams between segment 0 and 1.
    unsigned long seg0 = n / 3;
    st.next_in = src;
    st.avail_in = (unsigned int)seg0;
    while (st.avail_in > 0) {
        st.next_out = comp + total_out;
        st.avail_out = 173;
        rc = deflate(&st, Z_NO_FLUSH);
        total_out += 173 - st.avail_out;
        if (rc != Z_OK) { deflateEnd(&st); return 103; }
    }
    unsigned long bound_hint = deflateBound(&st, n - seg0);
    if (bound_hint < (n - seg0)) { deflateEnd(&st); return 104; }
    st.next_out = comp + total_out;
    st.avail_out = 4096;
    int prc = deflateParams(&st, 9, Z_DEFAULT_STRATEGY);
    total_out += 4096 - st.avail_out;
    if (prc != Z_OK) { deflateEnd(&st); return 105; }

    st.next_in = src + seg0;
    st.avail_in = (unsigned int)(n - seg0);
    unsigned long seg2_start_out = total_out;
    for (;;) {
        st.next_out = comp + total_out;
        st.avail_out = 211;
        rc = deflate(&st, Z_FINISH);
        total_out += 211 - st.avail_out;
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK) { deflateEnd(&st); return 106; }
        if (total_out - seg2_start_out > compressBound(n) * 2) { deflateEnd(&st); return 107; }
    }
    if (st.total_in != n) { deflateEnd(&st); return 108; }
    if (deflateEnd(&st) != Z_OK) return 109;

    // Verify deflateReset allows reuse of the same stream struct cleanly.
    for (unsigned long i = 0; i < sizeof(st); ++i) ((unsigned char *)&st)[i] = 0;
    if (deflateInit_(&st, 6, ZLIB_VERSION, (int)sizeof(st)) != Z_OK) return 110;
    unsigned char small_out[512];
    st.next_in = src;
    st.avail_in = 64;
    st.next_out = small_out;
    st.avail_out = sizeof(small_out);
    if (deflate(&st, Z_FINISH) != Z_STREAM_END) { deflateEnd(&st); return 111; }
    unsigned long first_total = st.total_out;
    if (deflateReset(&st) != Z_OK) { deflateEnd(&st); return 112; }
    if (st.total_out != 0 || st.total_in != 0) { deflateEnd(&st); return 113; }
    st.next_in = src;
    st.avail_in = 64;
    st.next_out = small_out;
    st.avail_out = sizeof(small_out);
    if (deflate(&st, Z_FINISH) != Z_STREAM_END || st.total_out != first_total) { deflateEnd(&st); return 114; }
    if (deflateEnd(&st) != Z_OK) return 115;

    *out_len = total_out;
    return 0;
}

static int test_stream_gz(const char *tmp) {
    const unsigned long n = 65536;
    unsigned char *src = (unsigned char *)malloc(n);
    unsigned char *comp = (unsigned char *)malloc(compressBound(n) + 4096);
    unsigned char *back = (unsigned char *)malloc(n + 1024);
    if (!src || !comp || !back) return 11;
    fill_payload(src, n);

    // Part A: streaming deflate + inflate (both init_ and init2_).
    unsigned long clen = 0;
    int rc = stream_deflate(src, n, comp, &clen, 1);
    if (rc != 0) { printf("stream_deflate rc=%d\n", rc); return 20 + rc; }

    z_stream iz;
    for (unsigned long i = 0; i < sizeof(iz); ++i) ((unsigned char *)&iz)[i] = 0;
    if (inflateInit2_(&iz, MAX_WBITS + 32, zlibVersion(), (int)sizeof(iz)) != Z_OK) return 30;
    unsigned long in_pos = 0, out_pos = 0;
    int irc = Z_OK;
    for (int iter = 0; iter < 10000 && irc != Z_STREAM_END; ++iter) {
        if (iz.avail_in == 0 && in_pos < clen) {
            unsigned long chunk = clen - in_pos;
            if (chunk > 97) chunk = 97;
            iz.next_in = comp + in_pos;
            iz.avail_in = (unsigned int)chunk;
            in_pos += chunk;
        }
        iz.next_out = back + out_pos;
        iz.avail_out = 211;
        irc = inflate(&iz, Z_NO_FLUSH);
        out_pos += 211 - iz.avail_out;
        if (irc != Z_OK && irc != Z_STREAM_END && irc != Z_BUF_ERROR) { printf("A irc=%d\n", irc); return 31; }
        if (in_pos == clen && iz.avail_in == 0 && irc != Z_STREAM_END && (211 - iz.avail_out) == 0) return 32;
    }
    if (irc != Z_STREAM_END || out_pos != n || memcmp(src, back, n) != 0) return 33;
    if (inflateEnd(&iz) != Z_OK) return 34;

    // inflateReset reuse on a clean zlib stream.
    z_stream rs;
    for (unsigned long i = 0; i < sizeof(rs); ++i) ((unsigned char *)&rs)[i] = 0;
    unsigned long sclen = compressBound(n) + 1024;
    unsigned char *sc = (unsigned char *)malloc(sclen);
    if (!sc) return 35;
    if (compress2(sc, &sclen, src, n, 6) != Z_OK) return 36;
    if (inflateInit_(&rs, ZLIB_VERSION, (int)sizeof(rs)) != Z_OK) return 37;
    unsigned char tmpb[512];
    rs.next_in = sc; rs.avail_in = (unsigned int)sclen;
    rs.next_out = tmpb; rs.avail_out = sizeof(tmpb);
    // Consume partial then reset and re-read from scratch.
    (void)inflate(&rs, Z_NO_FLUSH);
    if (inflateReset(&rs) != Z_OK || rs.total_out != 0 || rs.total_in != 0) { inflateEnd(&rs); return 38; }
    rs.next_in = NULL; rs.avail_in = 0; // inflateReset preserves caller input cursor fields
    unsigned long out_total2 = 0;
    unsigned long feed = 0;
    int r2 = Z_OK;
    for (int iter = 0; iter < 200000 && r2 != Z_STREAM_END; ++iter) {
        if (rs.avail_in == 0 && feed < sclen) {
            unsigned long ch = sclen - feed > 53 ? 53 : sclen - feed;
            rs.next_in = sc + feed; rs.avail_in = (unsigned int)ch; feed += ch;
        }
        rs.next_out = back + out_total2; rs.avail_out = 512;
        unsigned long before = rs.avail_out;
        r2 = inflate(&rs, Z_NO_FLUSH);
        out_total2 += before - rs.avail_out;
        if (r2 != Z_OK && r2 != Z_STREAM_END && r2 != Z_BUF_ERROR) { printf("B r2=%d feed=%lu avail_in=%u\n", r2, feed, rs.avail_in); return 39; }
        if (feed == sclen && rs.avail_in == 0 && before == rs.avail_out && r2 != Z_STREAM_END) return 40;
    }
    if (out_total2 != n || memcmp(src, back, n) != 0) return 41;
    if (inflateEnd(&rs) != Z_OK) return 42;
    free(sc);

    // Part B: gzFile roundtrip on non-ASCII path.
    char gzpath[2048];
    if (!cl_join_path(gzpath, sizeof(gzpath), tmp, "压缩 测试.gz")) return 43;
    void *gf = gzopen(gzpath, "wb6");
    if (!gf) return 44;
    if (gzwrite(gf, src, 1000) != 1000) return 45;
    if (gzwrite(gf, src + 1000, 23000) != 23000) return 46;
    if (gzwrite(gf, src + 24000, (unsigned int)(n - 24000)) != (int)(n - 24000)) return 47;
    if (gzflush(gf, Z_SYNC_FLUSH) != Z_OK) return 48;
    if (gzclose(gf) != Z_OK) return 49;

    memset(back, 0, n);
    gf = gzopen(gzpath, "rb");
    if (!gf) return 50;
    if (gzseek(gf, 500, 0) != 500) return 51; // SEEK_SET from beginning
    unsigned char skipbuf[500];
    unsigned long sk = 0;
    while (sk < 500) {
        int k = gzread(gf, skipbuf + sk, 500 - (unsigned int)sk);
        if (k <= 0) return 52;
        sk += (unsigned long)k;
    }
    if (memcmp(skipbuf, src + 500, 500) != 0) return 53;
    if (gzseek(gf, 0, 0) != 0) return 54;
    unsigned long total = 0;
    int rn = 0;
    while ((rn = gzread(gf, back + total, 777)) > 0) {
        total += (unsigned long)rn;
        if (total > n + 16) return 55;
    }
    if (rn < 0 || total != n || memcmp(src, back, n) != 0) return 56;
    if (!gzeof(gf)) return 57;
    int gerr = 12345;
    const char *gmsg = gzerror(gf, &gerr);
    if (!gmsg || gerr != Z_OK) return 58;
    if (gzclose(gf) != Z_OK) return 59;

    char missing[2048];
    if (!cl_join_path(missing, sizeof(missing), tmp, "不存在_文件.gz")) return 60;
    void *badgf = gzopen(missing, "rb");
    if (badgf != NULL) return 61;

    printf("ZLIB_STREAM_GZ_DETAIL gz_clen=%lu gzread_total=%lu path_ok=1\n", clen, total);
    free(src); free(comp); free(back);
    return 0;
}

static int test_versions(const char *tmp) {
    (void)tmp;
    z_stream s;
    for (unsigned long i = 0; i < sizeof(s); ++i) ((unsigned char *)&s)[i] = 0;
    if (deflateInit_(&s, 6, ZLIB_VERSION, (int)sizeof(s)) != Z_OK) return 11;
    if (deflateEnd(&s) != Z_OK) return 12;

    for (unsigned long i = 0; i < sizeof(s); ++i) ((unsigned char *)&s)[i] = 0;
    if (inflateInit_(&s, ZLIB_VERSION, (int)sizeof(s)) != Z_OK) return 13;
    if (inflateEnd(&s) != Z_OK) return 14;

    // Negative checks: wrong major version or wrong struct size must be Z_VERSION_ERROR.
    for (unsigned long i = 0; i < sizeof(s); ++i) ((unsigned char *)&s)[i] = 0;
    if (deflateInit_(&s, 6, "2.0.0", (int)sizeof(s)) != Z_VERSION_ERROR) return 15;
    for (unsigned long i = 0; i < sizeof(s); ++i) ((unsigned char *)&s)[i] = 0;
    if (deflateInit_(&s, 6, ZLIB_VERSION, (int)sizeof(s) - 8) != Z_VERSION_ERROR) return 16;
    printf("ZLIB_VERSIONS_DETAIL sdk_macro=%s accepted runtime=%s\n", ZLIB_VERSION, zlibVersion());
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *tmp = argv[1];
    const char *sub = argv[2];
    if (cl_streq(sub, "roundtrip")) return test_roundtrip(tmp);
    if (cl_streq(sub, "corrupt")) return test_corrupt(tmp);
    if (cl_streq(sub, "stream_gz")) return test_stream_gz(tmp);
    if (cl_streq(sub, "versions")) return test_versions(tmp);
    return 3;
}
