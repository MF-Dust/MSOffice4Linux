// Minimal self-contained CommonCrypto guest header for cryptoextra tests.
// Constants, typedefs and struct layouts verified against macOS SDK headers
// (snapshot in ../sdk_constants_snapshot.json). Not installed into compat/include.
#ifndef CRYPTOEXTRA_COMMONCRYPTO_H
#define CRYPTOEXTRA_COMMONCRYPTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t CCStatus;
typedef int32_t CCCryptorStatus;

typedef uint32_t CCOperation;
typedef uint32_t CCAlgorithm;
typedef uint32_t CCOptions;

enum { kCCEncrypt = 0, kCCDecrypt = 1 };
enum { kCCAlgorithmAES128 = 0, kCCAlgorithmAES = 0, kCCAlgorithmDES = 1,
       kCCAlgorithm3DES = 2, kCCAlgorithmCAST = 3, kCCAlgorithmRC4 = 4,
       kCCAlgorithmRC2 = 5, kCCAlgorithmBlowfish = 6 };
enum { kCCOptionPKCS7Padding = 0x0001, kCCOptionECBMode = 0x0002 };
enum { kCCKeySizeAES128 = 16, kCCKeySizeAES192 = 24, kCCKeySizeAES256 = 32 };
enum { kCCBlockSizeAES128 = 16 };
enum {
    kCCSuccess = 0,
    kCCParamError = -4300,
    kCCBufferTooSmall = -4301,
    kCCMemoryFailure = -4302,
    kCCAlignmentError = -4303,
    kCCDecodeError = -4304,
    kCCUnimplemented = -4305,
    kCCOverflow = -4306,
    kCCCallSequenceError = -4309,
    kCCKeySizeError = -4310
};

typedef struct _CCCryptor *CCCryptorRef;

CCCryptorStatus CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options,
                        const void *key, size_t keyLength, const void *iv,
                        const void *dataIn, size_t dataInLength,
                        void *dataOut, size_t dataOutAvailable, size_t *dataOutMoved);
CCCryptorStatus CCCryptorCreate(CCOperation op, CCAlgorithm alg, CCOptions options,
                                const void *key, size_t keyLength, const void *iv,
                                CCCryptorRef *cryptorRef);
CCCryptorStatus CCCryptorUpdate(CCCryptorRef cryptorRef, const void *dataIn,
                                size_t dataInLength, void *dataOut,
                                size_t dataOutAvailable, size_t *dataOutMoved);
CCCryptorStatus CCCryptorFinal(CCCryptorRef cryptorRef, void *dataOut,
                               size_t dataOutAvailable, size_t *dataOutMoved);
size_t CCCryptorGetOutputLength(CCCryptorRef cryptorRef, size_t inputLength, bool final);
CCCryptorStatus CCCryptorRelease(CCCryptorRef cryptorRef);
CCCryptorStatus CCCryptorReset(CCCryptorRef cryptorRef, const void *iv);

typedef uint32_t CC_LONG;
typedef uint64_t CC_LONG64;

#define CC_MD4_DIGEST_LENGTH 16
#define CC_MD5_DIGEST_LENGTH 16
#define CC_SHA1_DIGEST_LENGTH 20
#define CC_SHA224_DIGEST_LENGTH 28
#define CC_SHA256_DIGEST_LENGTH 32
#define CC_SHA384_DIGEST_LENGTH 48
#define CC_SHA512_DIGEST_LENGTH 64

typedef struct CC_MD4state_st {
    CC_LONG A, B, C, D;
    CC_LONG Nl, Nh;
    CC_LONG data[16];
    int num;
} CC_MD4_CTX;

typedef struct CC_MD5state_st {
    CC_LONG A, B, C, D;
    CC_LONG Nl, Nh;
    CC_LONG data[16];
    int num;
} CC_MD5_CTX;

typedef struct CC_SHA1state_st {
    CC_LONG h0, h1, h2, h3, h4;
    CC_LONG Nl, Nh;
    CC_LONG data[16];
    int num;
} CC_SHA1_CTX;

typedef struct CC_SHA256state_st {
    CC_LONG count[2];
    CC_LONG hash[8];
    CC_LONG wbuf[16];
} CC_SHA256_CTX;

typedef struct CC_SHA512state_st {
    CC_LONG64 count[2];
    CC_LONG64 hash[8];
    CC_LONG64 wbuf[16];
} CC_SHA512_CTX;

#define DIGEST_DECL(SUFFIX, CTX) \
    unsigned char *CC_##SUFFIX(const void *data, CC_LONG len, unsigned char *md); \
    int CC_##SUFFIX##_Init(CTX *c); \
    int CC_##SUFFIX##_Update(CTX *c, const void *data, CC_LONG len); \
    int CC_##SUFFIX##_Final(unsigned char *md, CTX *c);

DIGEST_DECL(MD4, CC_MD4_CTX)
DIGEST_DECL(MD5, CC_MD5_CTX)
DIGEST_DECL(SHA1, CC_SHA1_CTX)
DIGEST_DECL(SHA224, CC_SHA256_CTX)
DIGEST_DECL(SHA256, CC_SHA256_CTX)
DIGEST_DECL(SHA384, CC_SHA512_CTX)
DIGEST_DECL(SHA512, CC_SHA512_CTX)
#undef DIGEST_DECL

enum {
    kCCHmacAlgSHA1 = 0,
    kCCHmacAlgMD5 = 1,
    kCCHmacAlgSHA256 = 2,
    kCCHmacAlgSHA384 = 3,
    kCCHmacAlgSHA512 = 4,
    kCCHmacAlgSHA224 = 5
};
typedef uint32_t CCHmacAlgorithm;
#define CC_HMAC_CONTEXT_SIZE 96
typedef struct { uint32_t ctx[CC_HMAC_CONTEXT_SIZE]; } CCHmacContext;

void CCHmac(CCHmacAlgorithm algorithm, const void *key, size_t keyLength,
            const void *data, size_t dataLength, void *macOut);
void CCHmacInit(CCHmacContext *ctx, CCHmacAlgorithm algorithm,
                const void *key, size_t keyLength);
void CCHmacUpdate(CCHmacContext *ctx, const void *data, size_t dataLength);
void CCHmacFinal(CCHmacContext *ctx, void *macOut);

enum { kCCPBKDF2 = 2 };
typedef uint32_t CCPBKDFAlgorithm;
enum {
    kCCPRFHmacAlgSHA1 = 1,
    kCCPRFHmacAlgSHA224 = 2,
    kCCPRFHmacAlgSHA256 = 3,
    kCCPRFHmacAlgSHA384 = 4,
    kCCPRFHmacAlgSHA512 = 5
};
typedef uint32_t CCPseudoRandomAlgorithm;

int CCKeyDerivationPBKDF(CCPBKDFAlgorithm algorithm, const char *password,
                         size_t passwordLen, const uint8_t *salt, size_t saltLen,
                         CCPseudoRandomAlgorithm prf, unsigned int rounds,
                         uint8_t *derivedKey, size_t derivedKeyLen);

#ifdef __cplusplus
}
#endif
#endif
