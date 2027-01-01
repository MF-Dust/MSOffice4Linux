// Freestanding Mach-O guest test driver for CommonCrypto and offline libresolv.
#include <CommonCrypto.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "expected_vectors.h"

extern int printf(const char *fmt, ...);
extern int fflush(void *stream);
extern int memcmp(const void *a, const void *b, size_t n);
extern void *memcpy(void *dst, const void *src, size_t n);
extern void *memset(void *dst, int c, size_t n);
extern int strcmp(const char *a, const char *b);

extern int res_9_dn_expand(const unsigned char *msg, const unsigned char *eomorig,
                           const unsigned char *src, char *dst, int dstsiz);
extern int res_9_dn_skipname(const unsigned char *comp_dn, const unsigned char *eom);

#define CHECK(c)                                                                                     \
    do {                                                                                             \
        if (!(c)) {                                                                                  \
            printf("CHECK_FAIL line=%d: %s\n", __LINE__, #c);                                         \
            return -1;                                                                               \
        }                                                                                            \
    } while (0)

static void fill_bytes(uint8_t *buf, size_t n, unsigned int seed) {
    for (size_t j = 0; j < n; ++j)
        buf[j] = (uint8_t)((j * 131u + seed * 17u + (j >> 3) * 7u) & 0xffu);
}

static int is_all_byte(const uint8_t *p, size_t n, uint8_t b) {
    for (size_t i = 0; i < n; ++i)
        if (p[i] != b)
            return 0;
    return 1;
}

static int case_aes_one_shot_matrix(void) {
    static uint8_t input[8192], out[8192], dec[8192];
    for (int i = 0; i < kAesVecCount; ++i) {
        const AesVec *v = &kAesVecs[i];
        fill_bytes(input, v->dataLen, v->seed);
        const void *ivp = v->ivIsNull ? NULL : (const void *)v->iv;
        memset(out, 0xa5, sizeof(out));
        size_t moved = 999;
        int rc = CCCrypt(v->op, kCCAlgorithmAES, v->options, v->key, v->keyLen, ivp,
                         v->dataLen ? input : NULL, v->dataLen, out, sizeof(out), &moved);
        CHECK(rc == v->expectStatus);
        if (v->expectStatus != kCCSuccess) {
            CHECK(moved == 0);
            CHECK(is_all_byte(out, sizeof(out), 0xa5));
            continue;
        }
        CHECK(moved == v->expectedLen);
        CHECK(memcmp(out, v->expected, v->expectedLen) == 0);
        CHECK(is_all_byte(out + moved, sizeof(out) - moved, 0xa5));

        memset(dec, 0x5a, sizeof(dec));
        size_t dmoved = 0;
        CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, v->options, v->key, v->keyLen, ivp,
                      v->expected, v->expectedLen, dec, sizeof(dec), &dmoved) == kCCSuccess);
        CHECK(dmoved == v->dataLen);
        CHECK(memcmp(dec, input, v->dataLen) == 0);
        CHECK(is_all_byte(dec + dmoved, sizeof(dec) - dmoved, 0x5a));
    }
    return 0;
}

static int case_aes_iv_and_mode_semantics(void) {
    static const uint8_t key[16] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    uint8_t zeroIv[16] = {0}, randIv[16], data[32], a[64], b[64], c[64];
    for (int i = 0; i < 16; ++i) randIv[i] = (uint8_t)(0xf0 - i * 3);
    for (int i = 0; i < 32; ++i) data[i] = (uint8_t)(i * 7 + 1);
    size_t ma = 0, mb = 0, mc = 0;
    for (int opt = 0; opt <= 3; opt += 1) {
        if (opt == 2) continue; // skip combination tested explicitly below
        CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, (CCOptions)opt, key, 16, NULL, data, 32, a, sizeof(a), &ma) == 0);
        CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, (CCOptions)opt, key, 16, zeroIv, data, 32, b, sizeof(b), &mb) == 0);
        CHECK(ma == mb && memcmp(a, b, ma) == 0);
    }
    // ECB ignores non-NULL IV entirely.
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 16, NULL, data, 32, a, sizeof(a), &ma) == 0);
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 16, randIv, data, 32, b, sizeof(b), &mb) == 0);
    CHECK(ma == mb && memcmp(a, b, ma) == 0);
    // CBC with non-zero IV differs from zero IV.
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0, key, 16, randIv, data, 32, c, sizeof(c), &mc) == 0);
    CHECK(mc == ma && memcmp(a, c, ma) != 0);
    return 0;
}

static int case_aes_param_errors(void) {
    uint8_t key[16] = {0}, iv[16] = {0}, in[32] = {0}, out[128];
    size_t moved = 123;
    memset(out, 0x77, sizeof(out));
    const CCAlgorithm badAlgs[] = {kCCAlgorithmDES, kCCAlgorithm3DES, kCCAlgorithmRC4, 99u};
    for (size_t i = 0; i < sizeof(badAlgs) / sizeof(badAlgs[0]); ++i) {
        CHECK(CCCrypt(kCCEncrypt, badAlgs[i], 0, key, 16, iv, in, 16, out, sizeof(out), &moved) == kCCParamError);
    }
    const size_t badKeyLens[] = {0, 15, 17, 20, 23, 25, 31, 33};
    for (size_t i = 0; i < sizeof(badKeyLens) / sizeof(badKeyLens[0]); ++i) {
        CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0, key, badKeyLens[i], iv, in, 16, out, sizeof(out), &moved) == kCCParamError);
    }
    CHECK(CCCrypt(2, kCCAlgorithmAES, 0, key, 16, iv, in, 16, out, sizeof(out), &moved) == kCCParamError);
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0x0004, key, 16, iv, in, 16, out, sizeof(out), &moved) == kCCParamError);
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0x8000, key, 16, iv, in, 16, out, sizeof(out), &moved) == kCCParamError);
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0, NULL, 16, iv, in, 16, out, sizeof(out), &moved) == kCCParamError);
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0, key, 16, iv, NULL, 16, out, sizeof(out), &moved) == kCCParamError);
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, 0, key, 16, iv, in, 15, out, sizeof(out), &moved) == kCCAlignmentError);
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, in, 0, out, sizeof(out), &moved) == kCCDecodeError);
    CHECK(moved == 0 && is_all_byte(out, sizeof(out), 0x77));
    return 0;
}

static int case_aes_buffer_too_small_one_shot(void) {
    uint8_t key[16] = {1}, iv[16] = {2}, in[100], ref[256], out[256], dec[256];
    for (int i = 0; i < 100; ++i) in[i] = (uint8_t)(i * 3 + 7);
    size_t refLen = 0;
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, in, 100, ref, sizeof(ref), &refLen) == 0);
    CHECK(refLen == 112);

    memset(out, 0xa5, sizeof(out));
    size_t moved = 0;
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, in, 100, out, refLen - 1, &moved) == kCCBufferTooSmall);
    CHECK(moved == refLen);
    CHECK(is_all_byte(out, sizeof(out), 0xa5));

    // dataOut == NULL with ample nominal capacity still fails cleanly without writing.
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, in, 100, NULL, 999, &moved) == kCCBufferTooSmall);
    CHECK(moved == refLen);

    // Retry larger buffer after failure must succeed and match reference.
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, in, 100, out, refLen, &moved) == kCCSuccess);
    CHECK(moved == refLen && memcmp(out, ref, refLen) == 0);

    // Decryption capacity too small: no partial plaintext written, retry succeeds.
    memset(dec, 0x5a, sizeof(dec));
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, ref, refLen, dec, 99, &moved) == kCCBufferTooSmall);
    CHECK(moved == 100 && is_all_byte(dec, sizeof(dec), 0x5a));
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, ref, refLen, dec, 100, &moved) == kCCSuccess);
    CHECK(moved == 100 && memcmp(dec, in, 100) == 0);
    return 0;
}

static int case_aes_bad_padding_no_leak(void) {
    uint8_t key[16] = {0x42}, iv[16] = {0x24}, pt[31] = {0}, ct[64], bad[64], out[64];
    for (int i = 0; i < 31; ++i) pt[i] = (uint8_t)(i + 10);
    size_t ctLen = 0;
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, pt, 31, ct, sizeof(ct), &ctLen) == 0);
    CHECK(ctLen == 32);
    // CBC: P2 = D(C2) XOR C1; flipping C1[15] flips last pad byte P2[15] from 0x01 to 0xfe (invalid).
    memcpy(bad, ct, ctLen);
    bad[15] ^= 0xff;
    memset(out, 0x5a, sizeof(out));
    size_t moved = 77;
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, bad, ctLen, out, sizeof(out), &moved) == kCCDecodeError);
    CHECK(moved == 0 && is_all_byte(out, sizeof(out), 0x5a));

    // Stream decrypt: Final reports kCCDecodeError and writes nothing into Final's buffer.
    CCCryptorRef ref = NULL;
    CHECK(CCCryptorCreate(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, &ref) == 0);
    uint8_t sbuf[128];
    size_t sm = 0;
    CHECK(CCCryptorUpdate(ref, bad, ctLen, sbuf, sizeof(sbuf), &sm) == kCCSuccess);
    memset(sbuf, 0x3c, sizeof(sbuf));
    CHECK(CCCryptorFinal(ref, sbuf, sizeof(sbuf), &sm) == kCCDecodeError);
    CHECK(sm == 0 && is_all_byte(sbuf, sizeof(sbuf), 0x3c));
    CHECK(CCCryptorRelease(ref) == 0);
    return 0;
}

static int run_stream(int encryptOp, unsigned int options, const uint8_t *key, size_t keyLen,
                      const uint8_t *iv, const uint8_t *input, size_t inLen, uint8_t *outBuf, size_t *outLen) {
    CCCryptorRef ref = NULL;
    if (CCCryptorCreate(encryptOp ? kCCEncrypt : kCCDecrypt, kCCAlgorithmAES, options, key, keyLen, iv, &ref) != 0)
        return -1;
    const size_t chunks[] = {1, 7, 17, 64, 3, 129, 2, 33, 100};
    const size_t nChunks = sizeof(chunks) / sizeof(chunks[0]);
    size_t off = 0, total = 0, ci = 0;
    uint8_t tmp[512];
    while (off < inLen) {
        size_t n = chunks[ci++ % nChunks];
        if (n > inLen - off) n = inLen - off;
        size_t cap = CCCryptorGetOutputLength(ref, n, false);
        if (cap > sizeof(tmp)) return -2;
        size_t moved = 0;
        if (CCCryptorUpdate(ref, input + off, n, tmp, cap, &moved) != kCCSuccess)
            return -3;
        if (moved > cap) return -4;
        memcpy(outBuf + total, tmp, moved);
        total += moved;
        off += n;
    }
    size_t fcap = CCCryptorGetOutputLength(ref, 0, true);
    if (fcap > sizeof(tmp)) return -5;
    size_t fmoved = 0;
    if (CCCryptorFinal(ref, tmp, fcap, &fmoved) != kCCSuccess)
        return -6;
    if (fmoved > fcap) return -7;
    memcpy(outBuf + total, tmp, fmoved);
    total += fmoved;
    if (CCCryptorRelease(ref) != kCCSuccess)
        return -8;
    *outLen = total;
    return 0;
}

static int case_aes_stream_irregular(void) {
    static uint8_t pt[8192], oneShot[8192], sEnc[8192], sDec[8192];
    struct { size_t keyLen; unsigned int options; size_t len; } cases[] = {
        {16, kCCOptionPKCS7Padding, 4097},
        {24, 0, 4096},
        {32, kCCOptionPKCS7Padding, 1000},
        {32, kCCOptionECBMode | kCCOptionPKCS7Padding, 777},
        {16, kCCOptionECBMode, 320},
    };
    uint8_t key[32], iv[16];
    for (int i = 0; i < 32; ++i) key[i] = (uint8_t)(i * 11 + 5);
    for (int i = 0; i < 16; ++i) iv[i] = (uint8_t)(i * 3 + 1);
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        size_t n = cases[c].len, oneLen = 0, seLen = 0, sdLen = 0;
        fill_bytes(pt, n, (unsigned int)(c * 97 + 13));
        const void *ivp = (cases[c].options & kCCOptionECBMode) ? NULL : iv;
        CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, cases[c].options, key, cases[c].keyLen, ivp, pt, n, oneShot, sizeof(oneShot), &oneLen) == 0);
        { int rrc = run_stream(1, cases[c].options, key, cases[c].keyLen, ivp, pt, n, sEnc, &seLen); if (rrc) { printf("stream enc fail c=%zu rrc=%d\n", c, rrc); return -2; } }
        CHECK(seLen == oneLen && memcmp(sEnc, oneShot, oneLen) == 0);
        { int rrc = run_stream(0, cases[c].options, key, cases[c].keyLen, ivp, oneShot, oneLen, sDec, &sdLen); if (rrc) { printf("stream dec fail c=%zu rrc=%d\n", c, rrc); return -2; } }
        CHECK(sdLen == n && memcmp(sDec, pt, n) == 0);
    }
    return 0;
}

static int case_aes_stream_buffer_retry(void) {
    uint8_t key[16] = {9}, iv[16] = {8}, pt[64], expected[128], out[256], tmp[128];
    for (int i = 0; i < 64; ++i) pt[i] = (uint8_t)(i + 1);
    size_t expLen = 0;
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, pt, 64, expected, sizeof(expected), &expLen) == 0);

    // 1. Update retry after kCCBufferTooSmall vs clean parallel run.
    // Clean two-run comparison: run A with injected small-buffer failure, run B clean.
    uint8_t accA[256], accB[256];
    CCCryptorRef ra = NULL, rb = NULL;
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, &ra) == 0);
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, &rb) == 0);
    size_t aLen = 0, bLen = 0, mA = 0, mB = 0;
    CHECK(CCCryptorUpdate(ra, pt, 10, tmp, sizeof(tmp), &mA) == 0);
    memcpy(accA + aLen, tmp, mA); aLen += mA;
    CHECK(CCCryptorUpdate(rb, pt, 10, tmp, sizeof(tmp), &mB) == 0);
    memcpy(accB + bLen, tmp, mB); bLen += mB;

    uint8_t tiny[128];
    memset(tiny, 0x6b, sizeof(tiny));
    size_t tm = 0;
    CHECK(CCCryptorUpdate(ra, pt + 10, 37, tiny, 2, &tm) == kCCBufferTooSmall);
    CHECK(tm >= 16 && is_all_byte(tiny, sizeof(tiny), 0x6b));
    size_t needCap = CCCryptorGetOutputLength(ra, 37, false);
    CHECK(CCCryptorUpdate(ra, pt + 10, 37, accA + aLen, sizeof(accA) - aLen, &mA) == kCCSuccess);
    CHECK(mA <= needCap);
    aLen += mA;
    CHECK(CCCryptorUpdate(rb, pt + 10, 37, accB + bLen, sizeof(accB) - bLen, &mB) == kCCSuccess);
    bLen += mB;

    CHECK(CCCryptorUpdate(ra, pt + 47, 17, accA + aLen, sizeof(accA) - aLen, &mA) == 0); aLen += mA;
    CHECK(CCCryptorUpdate(rb, pt + 47, 17, accB + bLen, sizeof(accB) - bLen, &mB) == 0); bLen += mB;
    CHECK(CCCryptorFinal(ra, accA + aLen, sizeof(accA) - aLen, &mA) == 0); aLen += mA;
    CHECK(CCCryptorFinal(rb, accB + bLen, sizeof(accB) - bLen, &mB) == 0); bLen += mB;
    CHECK(CCCryptorRelease(ra) == 0 && CCCryptorRelease(rb) == 0);
    CHECK(aLen == bLen && aLen == expLen && memcmp(accA, expected, expLen) == 0 && memcmp(accB, expected, expLen) == 0);

    // 2. Final retry after kCCBufferTooSmall.
    CCCryptorRef rf = NULL;
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 16, iv, &rf) == 0);
    size_t fm = 0;
    CHECK(CCCryptorUpdate(rf, pt, 16, tmp, sizeof(tmp), &fm) == 0); // 0 bytes for exact 1-block + buffered
    uint8_t fbuf[64];
    memset(fbuf, 0x2d, sizeof(fbuf));
    size_t needFinal = 0;
    CHECK(CCCryptorFinal(rf, fbuf, 4, &needFinal) == kCCBufferTooSmall);
    CHECK(needFinal == 16 && is_all_byte(fbuf, sizeof(fbuf), 0x2d));
    size_t fcap = CCCryptorGetOutputLength(rf, 0, true);
    CHECK(CCCryptorFinal(rf, fbuf, fcap, &fm) == kCCSuccess);
    CHECK(fm == 16);
    CHECK(CCCryptorRelease(rf) == 0);

    // 3. Reset reuses key with new IV and clears finalized state.
    uint8_t iv2[16], rbuf[128];
    for (int i = 0; i < 16; ++i) iv2[i] = (uint8_t)(0x80 + i);
    CCCryptorRef rr = NULL;
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, 0, key, 16, iv, &rr) == 0);
    size_t rm = 0, totalR = 0;
    CHECK(CCCryptorUpdate(rr, pt, 32, rbuf, sizeof(rbuf), &rm) == 0);
    CHECK(CCCryptorFinal(rr, rbuf + rm, sizeof(rbuf) - rm, &totalR) == 0);
    CHECK(CCCryptorReset(rr, iv2) == kCCSuccess);
    size_t n1 = 0, n2 = 0;
    uint8_t resetOut[128];
    CHECK(CCCryptorUpdate(rr, pt, 32, resetOut, sizeof(resetOut), &n1) == 0);
    CHECK(CCCryptorFinal(rr, resetOut + n1, sizeof(resetOut) - n1, &n2) == 0);
    size_t ref2Len = 0;
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0, key, 16, iv2, pt, 32, out, sizeof(out), &ref2Len) == 0);
    CHECK(n1 + n2 == ref2Len && memcmp(resetOut, out, ref2Len) == 0);
    CHECK(CCCryptorRelease(rr) == 0);
    return 0;
}

static int case_aes_handle_safety(void) {
    CHECK(CCCryptorRelease(NULL) == kCCParamError);
    uint8_t key[16] = {0}, iv[16] = {0}, data[16] = {0}, out[64];
    CCCryptorRef r = (CCCryptorRef)(uintptr_t)0x5555;
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, 0, key, 15, iv, &r) == kCCParamError && r == NULL);
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmDES, 0, key, 16, iv, &r) == kCCParamError && r == NULL);
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, 0x10, key, 16, iv, &r) == kCCParamError && r == NULL);

    CCCryptorRef bogus = (CCCryptorRef)(uintptr_t)0x100;
    size_t m = 0;
    CHECK(CCCryptorRelease(bogus) == kCCParamError);
    CHECK(CCCryptorUpdate(bogus, data, 16, out, sizeof(out), &m) == kCCParamError);
    CHECK(CCCryptorFinal(bogus, out, sizeof(out), &m) == kCCParamError);
    CHECK(CCCryptorGetOutputLength(bogus, 16, false) == 0);
    CHECK(CCCryptorReset(bogus, iv) == kCCParamError);

    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, 0, key, 16, iv, &r) == 0);
    CHECK(CCCryptorUpdate(r, data, 16, out, sizeof(out), &m) == 0);
    CHECK(CCCryptorFinal(r, out, sizeof(out), &m) == 0);
    CHECK(CCCryptorUpdate(r, data, 16, out, sizeof(out), &m) == kCCParamError);
    CHECK(CCCryptorFinal(r, out, sizeof(out), &m) == kCCParamError);
    CHECK(CCCryptorRelease(r) == kCCSuccess);
    CHECK(CCCryptorRelease(r) == kCCParamError); // double release: safe, no double free
    CHECK(CCCryptorUpdate(r, data, 16, out, sizeof(out), &m) == kCCParamError);
    CHECK(CCCryptorFinal(r, out, sizeof(out), &m) == kCCParamError);

    // Unaligned non-padded stream: Final returns kCCAlignmentError.
    CCCryptorRef np = NULL;
    CHECK(CCCryptorCreate(kCCDecrypt, kCCAlgorithmAES, 0, key, 16, iv, &np) == 0);
    CHECK(CCCryptorUpdate(np, data, 15, out, sizeof(out), &m) == kCCSuccess);
    CHECK(CCCryptorFinal(np, out, sizeof(out), &m) == kCCAlignmentError);
    CHECK(m == 0);
    CHECK(CCCryptorRelease(np) == kCCSuccess);

    // Reset on ECB is kCCUnimplemented per SDK header note for modern macOS.
    CHECK(CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 16, NULL, &np) == 0);
    CHECK(CCCryptorReset(np, iv) == kCCUnimplemented);
    CHECK(CCCryptorRelease(np) == kCCSuccess);
    return 0;
}

static unsigned char *digest_once(int alg, const void *d, CC_LONG n, unsigned char *md) {
    switch (alg) {
    case 0: return CC_MD4(d, n, md);
    case 1: return CC_MD5(d, n, md);
    case 2: return CC_SHA1(d, n, md);
    case 3: return CC_SHA224(d, n, md);
    case 4: return CC_SHA256(d, n, md);
    case 5: return CC_SHA384(d, n, md);
    case 6: return CC_SHA512(d, n, md);
    default: return NULL;
    }
}

static int digest_init(int alg, void *c) {
    switch (alg) {
    case 0: return CC_MD4_Init((CC_MD4_CTX *)c);
    case 1: return CC_MD5_Init((CC_MD5_CTX *)c);
    case 2: return CC_SHA1_Init((CC_SHA1_CTX *)c);
    case 3: return CC_SHA224_Init((CC_SHA256_CTX *)c);
    case 4: return CC_SHA256_Init((CC_SHA256_CTX *)c);
    case 5: return CC_SHA384_Init((CC_SHA512_CTX *)c);
    case 6: return CC_SHA512_Init((CC_SHA512_CTX *)c);
    default: return 0;
    }
}

static int digest_update(int alg, void *c, const void *d, CC_LONG n) {
    switch (alg) {
    case 0: return CC_MD4_Update((CC_MD4_CTX *)c, d, n);
    case 1: return CC_MD5_Update((CC_MD5_CTX *)c, d, n);
    case 2: return CC_SHA1_Update((CC_SHA1_CTX *)c, d, n);
    case 3: return CC_SHA224_Update((CC_SHA256_CTX *)c, d, n);
    case 4: return CC_SHA256_Update((CC_SHA256_CTX *)c, d, n);
    case 5: return CC_SHA384_Update((CC_SHA512_CTX *)c, d, n);
    case 6: return CC_SHA512_Update((CC_SHA512_CTX *)c, d, n);
    default: return 0;
    }
}

static int digest_final(int alg, unsigned char *md, void *c) {
    switch (alg) {
    case 0: return CC_MD4_Final(md, (CC_MD4_CTX *)c);
    case 1: return CC_MD5_Final(md, (CC_MD5_CTX *)c);
    case 2: return CC_SHA1_Final(md, (CC_SHA1_CTX *)c);
    case 3: return CC_SHA224_Final(md, (CC_SHA256_CTX *)c);
    case 4: return CC_SHA256_Final(md, (CC_SHA256_CTX *)c);
    case 5: return CC_SHA384_Final(md, (CC_SHA512_CTX *)c);
    case 6: return CC_SHA512_Final(md, (CC_SHA512_CTX *)c);
    default: return 0;
    }
}

static uint8_t digest_bytes_for(int alg) {
    switch (alg) {
    case 0: return CC_MD4_DIGEST_LENGTH;
    case 1: return CC_MD5_DIGEST_LENGTH;
    case 2: return CC_SHA1_DIGEST_LENGTH;
    case 3: return CC_SHA224_DIGEST_LENGTH;
    case 4: return CC_SHA256_DIGEST_LENGTH;
    case 5: return CC_SHA384_DIGEST_LENGTH;
    default: return CC_SHA512_DIGEST_LENGTH;
    }
}

static int case_digest_oneshot_vectors(void) {
    // Verify header context sizes equal SDK Darwin ABI sizes.
    _Static_assert(sizeof(CC_MD4_CTX) == 92, "CC_MD4_CTX size");
    _Static_assert(sizeof(CC_MD5_CTX) == 92, "CC_MD5_CTX size");
    _Static_assert(sizeof(CC_SHA1_CTX) == 96, "CC_SHA1_CTX size");
    _Static_assert(sizeof(CC_SHA256_CTX) == 104, "CC_SHA256_CTX size");
    _Static_assert(sizeof(CC_SHA512_CTX) == 208, "CC_SHA512_CTX size");
    _Static_assert(sizeof(CCHmacContext) == 384, "CCHmacContext size");

    static uint8_t data[1024], md[64];
    for (size_t i = 0; i < kDigestVecCount; ++i) {
        const DigestVec *v = &kDigestVecs[i];
        for (unsigned int j = 0; j < v->dataLen; ++j)
            data[j] = (uint8_t)((j * 19u + v->dataLen * 7u + 11u) & 0xffu);
        memset(md, 0, sizeof(md));
        CHECK(digest_once(v->algIndex, v->dataLen ? data : NULL, (CC_LONG)v->dataLen, md) == md);
        CHECK(v->expectedLen == digest_bytes_for(v->algIndex));
        CHECK(memcmp(md, v->expected, v->expectedLen) == 0);
    }
    return 0;
}

static int case_digest_stream_vectors(void) {
    static uint8_t data[1024], md[64];
    for (size_t i = 0; i < kDigestVecCount; ++i) {
        const DigestVec *v = &kDigestVecs[i];
        for (unsigned int j = 0; j < v->dataLen; ++j)
            data[j] = (uint8_t)((j * 19u + v->dataLen * 7u + 11u) & 0xffu);
        for (int a = 0; a < 7; ++a) {
            if (a != v->algIndex) continue;
            // Use context storage sufficiently large for any supported context.
            uint64_t ctxStorage[32]; // 256 bytes >= largest 208-byte context, aligned to 8
            memset(ctxStorage, 0x5a, sizeof(ctxStorage));
            CHECK(digest_init(a, ctxStorage) == 1);
            const size_t chunks[] = {1, 7, 17, 64, 127, 3};
            size_t off = 0, ci = 0;
            while (off < v->dataLen) {
                size_t n = chunks[ci++ % 6];
                if (n > v->dataLen - off) n = v->dataLen - off;
                CHECK(digest_update(a, ctxStorage, data + off, (CC_LONG)n) == 1);
                off += n;
            }
            memset(md, 0, sizeof(md));
            CHECK(digest_final(a, md, ctxStorage) == 1);
            CHECK(memcmp(md, v->expected, v->expectedLen) == 0);

            // Re-init without Final on same context must discard stale buffered state.
            CHECK(digest_init(a, ctxStorage) == 1);
            CHECK(digest_update(a, ctxStorage, data, 13) == 1);
            CHECK(digest_init(a, ctxStorage) == 1);
            CHECK(digest_update(a, ctxStorage, data, (CC_LONG)v->dataLen) == 1);
            CHECK(digest_final(a, md, ctxStorage) == 1);
            CHECK(memcmp(md, v->expected, v->expectedLen) == 0);
        }
    }
    // Never-initialized context Final returns 0 (no crash).
    uint64_t freshCtx[32];
    memset(freshCtx, 0, sizeof(freshCtx));
    for (int a = 0; a < 7; ++a) {
        CHECK(digest_final(a, md, freshCtx) == 0);
        CHECK(digest_update(a, freshCtx, data, 1) == 0);
    }
    return 0;
}

static int case_hmac_vectors(void) {
    static uint8_t key[256], data[1024], mac[64], mac2[64];
    for (size_t i = 0; i < kHmacVecCount; ++i) {
        const HmacVec *v = &kHmacVecs[i];
        for (size_t k = 0; k < v->keyLen; ++k)
            key[k] = (uint8_t)((k * 7u + v->keyLen * 3u + 1u) & 0xffu);
        for (size_t j = 0; j < v->dataLen; ++j)
            data[j] = (uint8_t)((j * 23u + v->dataLen * 5u + 17u) & 0xffu);
        memset(mac, 0, sizeof(mac));
        CCHmac(v->alg, v->keyLen ? key : NULL, v->keyLen, v->dataLen ? data : NULL, v->dataLen, mac);
        CHECK(memcmp(mac, v->expected, v->expectedLen) == 0);

        CCHmacContext ctx;
        CCHmacInit(&ctx, v->alg, v->keyLen ? key : NULL, v->keyLen);
        size_t off = 0;
        while (off < v->dataLen) {
            size_t n = (v->dataLen - off > 37) ? 37 : (v->dataLen - off);
            CCHmacUpdate(&ctx, data + off, n);
            off += n;
        }
        memset(mac2, 0, sizeof(mac2));
        CCHmacFinal(&ctx, mac2);
        CHECK(memcmp(mac2, v->expected, v->expectedLen) == 0);
    }
    // Invalid HMAC algorithm is a safe no-op; uninitialized Final safe no-op.
    memset(mac, 0x4d, sizeof(mac));
    CCHmac(99u, "k", 1, "d", 1, mac);
    CHECK(is_all_byte(mac, sizeof(mac), 0x4d));
    CCHmacContext untouched;
    memset(&untouched, 0, sizeof(untouched));
    CCHmacFinal(&untouched, mac);
    CHECK(is_all_byte(mac, sizeof(mac), 0x4d));
    return 0;
}

static int case_pbkdf2_vectors(void) {
    uint8_t dk[128];
    for (size_t i = 0; i < kPbkdfVecCount; ++i) {
        const PbkdfVec *v = &kPbkdfVecs[i];
        memset(dk, 0, sizeof(dk));
        CHECK(CCKeyDerivationPBKDF(kCCPBKDF2, (const char *)v->password, v->pwLen,
                                   v->salt, v->saltLen, v->prf, v->rounds, dk, v->dkLen) == kCCSuccess);
        CHECK(memcmp(dk, v->expected, v->dkLen) == 0);
        CHECK(is_all_byte(dk + v->dkLen, sizeof(dk) - v->dkLen, 0));
    }
    CHECK(CCKeyDerivationPBKDF(kCCPBKDF2, "pw", 2, (const uint8_t *)"salt", 4, kCCPRFHmacAlgSHA256, 0, dk, 20) != kCCSuccess);
    CHECK(CCKeyDerivationPBKDF(kCCPBKDF2, "pw", 2, (const uint8_t *)"salt", 4, kCCPRFHmacAlgSHA256, 10, dk, 0) != kCCSuccess);
    CHECK(CCKeyDerivationPBKDF(kCCPBKDF2, "pw", 2, (const uint8_t *)"salt", 4, kCCPRFHmacAlgSHA256, 10, NULL, 20) != kCCSuccess);
    CHECK(CCKeyDerivationPBKDF(kCCPBKDF2, "pw", 2, (const uint8_t *)"salt", 4, 99u, 10, dk, 20) != kCCSuccess);
    CHECK(CCKeyDerivationPBKDF(1u, "pw", 2, (const uint8_t *)"salt", 4, kCCPRFHmacAlgSHA1, 10, dk, 20) != kCCSuccess);
    CHECK(CCKeyDerivationPBKDF(kCCPBKDF2, "pw", 2, NULL, 4, kCCPRFHmacAlgSHA1, 10, dk, 20) != kCCSuccess);
    return 0;
}

static int case_resolv_expand_and_skip(void) {
    uint8_t msg[256];
    memset(msg, 0, sizeof(msg));
    // Header 0..11 left zero; QNAME at 12: www.example.com (17 bytes: offsets 12..28).
    const unsigned char qname[] = {3, 'w', 'w', 'w', 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0};
    for (int i = 0; i < 17; ++i) msg[12 + i] = qname[i];
    // At 40: compression pointer to 12 (c0 0c).
    msg[40] = 0xc0; msg[41] = 0x0c;
    // At 60: "mail" label + pointer to offset 16 (example label): mail.example.com (7 bytes: 60..66).
    msg[60] = 4; msg[61] = 'm'; msg[62] = 'a'; msg[63] = 'i'; msg[64] = 'l'; msg[65] = 0xc0; msg[66] = 0x10;
    // At 80: pointer to 60 (multi-hop compression chain) -> mail.example.com, 2 bytes consumed.
    msg[80] = 0xc0; msg[81] = 0x3c;
    // At 100: root label.
    msg[100] = 0;
    // At 110: label containing '.' and 0x01: 3 'a' '.' 0x01 then pointer to 16 (example) + com? Use c0 0f? offset 15 is 'm' of www; use explicit com:
    msg[110] = 3; msg[111] = 'a'; msg[112] = '.'; msg[113] = 0x01; msg[114] = 3; msg[115] = 'c'; msg[116] = 'o'; msg[117] = 'm'; msg[118] = 0;

    char out[256];
    CHECK(res_9_dn_expand(msg, msg + 256, msg + 12, out, (int)sizeof(out)) == 17);
    CHECK(strcmp(out, "www.example.com") == 0);
    CHECK(res_9_dn_skipname(msg + 12, msg + 256) == 17);

    CHECK(res_9_dn_expand(msg, msg + 256, msg + 40, out, (int)sizeof(out)) == 2);
    CHECK(strcmp(out, "www.example.com") == 0);
    CHECK(res_9_dn_skipname(msg + 40, msg + 256) == 2);

    CHECK(res_9_dn_expand(msg, msg + 256, msg + 60, out, (int)sizeof(out)) == 7);
    CHECK(strcmp(out, "mail.example.com") == 0);
    CHECK(res_9_dn_skipname(msg + 60, msg + 256) == 7);

    CHECK(res_9_dn_expand(msg, msg + 256, msg + 80, out, (int)sizeof(out)) == 2);
    CHECK(strcmp(out, "mail.example.com") == 0);
    CHECK(res_9_dn_skipname(msg + 80, msg + 256) == 2);

    CHECK(res_9_dn_expand(msg, msg + 256, msg + 100, out, (int)sizeof(out)) == 1);
    CHECK(strcmp(out, ".") == 0);
    CHECK(res_9_dn_skipname(msg + 100, msg + 256) == 1);

    CHECK(res_9_dn_expand(msg, msg + 256, msg + 110, out, (int)sizeof(out)) == 9);
    CHECK(strcmp(out, "a\\.\\001.com") == 0);

    // Small output buffer returns negative, never overflows.
    CHECK(res_9_dn_expand(msg, msg + 256, msg + 12, out, 4) < 0);
    return 0;
}

static int case_resolv_malformed_safe(void) {
    uint8_t m[128];
    for (int round = 0; round < 50; ++round) {
        // Self-loop pointer at 12 -> points to 12.
        memset(m, 0, sizeof(m));
        m[12] = 0xc0; m[13] = 0x0c;
        char out[128];
        CHECK(res_9_dn_expand(m, m + 64, m + 12, out, (int)sizeof(out)) < 0);

        // Mutual pointer loop: 12 -> 16, 16 -> 12.
        m[12] = 0xc0; m[13] = 0x10; m[16] = 0xc0; m[17] = 0x0c;
        CHECK(res_9_dn_expand(m, m + 64, m + 12, out, (int)sizeof(out)) < 0);

        // Pointer jumping past eomorig.
        m[12] = 0xc0; m[13] = 0xfe;
        CHECK(res_9_dn_expand(m, m + 64, m + 12, out, (int)sizeof(out)) < 0);

        // Truncated label payload.
        memset(m, 0, sizeof(m));
        m[12] = 10; m[13] = 'x';
        CHECK(res_9_dn_expand(m, m + 20, m + 12, out, (int)sizeof(out)) < 0);
        CHECK(res_9_dn_skipname(m + 12, m + 20) < 0);

        // Truncated 2-byte compression pointer.
        m[20] = 0xc0;
        CHECK(res_9_dn_skipname(m + 20, m + 21) < 0);
        CHECK(res_9_dn_expand(m, m + 21, m + 20, out, (int)sizeof(out)) < 0);

        // Invalid extended label byte 0x40 rejected.
        m[30] = 0x40;
        CHECK(res_9_dn_skipname(m + 30, m + 64) < 0);
        CHECK(res_9_dn_expand(m, m + 64, m + 30, out, (int)sizeof(out)) < 0);

        // Bad caller arguments rejected.
        CHECK(res_9_dn_expand(m, m + 64, m + 12, out, 0) < 0);
        CHECK(res_9_dn_expand(m, m + 64, m + 12, NULL, 32) < 0);
        CHECK(res_9_dn_skipname(NULL, m + 64) < 0);
    }
    return 0;
}

int main(void) {
    struct Case { const char *name; int (*fn)(void); } cases[] = {
        {"aes_one_shot_matrix", case_aes_one_shot_matrix},
        {"aes_iv_and_mode_semantics", case_aes_iv_and_mode_semantics},
        {"aes_param_errors", case_aes_param_errors},
        {"aes_buffer_too_small_one_shot", case_aes_buffer_too_small_one_shot},
        {"aes_bad_padding_no_leak", case_aes_bad_padding_no_leak},
        {"aes_stream_irregular", case_aes_stream_irregular},
        {"aes_stream_buffer_retry", case_aes_stream_buffer_retry},
        {"aes_handle_safety", case_aes_handle_safety},
        {"digest_oneshot_vectors", case_digest_oneshot_vectors},
        {"digest_stream_vectors", case_digest_stream_vectors},
        {"hmac_vectors", case_hmac_vectors},
        {"pbkdf2_vectors", case_pbkdf2_vectors},
        {"resolv_expand_and_skip", case_resolv_expand_and_skip},
        {"resolv_malformed_safe", case_resolv_malformed_safe},
    };
    const int n = (int)(sizeof(cases) / sizeof(cases[0]));
    int passed = 0, failed = 0;
    for (int i = 0; i < n; ++i) {
        int rc = cases[i].fn();
        if (rc == 0) {
            printf("GUEST_PASS cryptoextra_%s\n", cases[i].name);
            passed++;
        } else {
            printf("GUEST_FAIL cryptoextra_%s rc=%d\n", cases[i].name, rc);
            failed++;
        }
        fflush(NULL);
    }
    printf("GUEST_SUMMARY cryptoextra_guest passed=%d failed=%d\n", passed, failed);
    fflush(NULL);
    return failed ? 1 : 0;
}
