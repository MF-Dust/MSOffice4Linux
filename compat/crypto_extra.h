// Narrow CommonCrypto (libSystem.B.dylib) and offline libresolv.9.dylib wrappers.
// Backed by OpenSSL 4 EVP / EVP_MAC / PBKDF2 and BIND ns_name_* primitives.
#pragma once

#include <cstddef>
#include <cstdint>

namespace guest_crypto {

using CCStatus = int32_t;
using CCCryptorStatus = int32_t;
using CCOperation = uint32_t;
using CCAlgorithm = uint32_t;
using CCOptions = uint32_t;
using CC_LONG = uint32_t;
using CCHmacAlgorithm = uint32_t;
using CCPBKDFAlgorithm = uint32_t;
using CCPseudoRandomAlgorithm = uint32_t;
using CCCryptorRef = void *;

CCCryptorStatus wrap_CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options,
                             const void *key, size_t keyLength, const void *iv,
                             const void *dataIn, size_t dataInLength,
                             void *dataOut, size_t dataOutAvailable, size_t *dataOutMoved);
CCCryptorStatus wrap_CCCryptorCreate(CCOperation op, CCAlgorithm alg, CCOptions options,
                                     const void *key, size_t keyLength, const void *iv,
                                     CCCryptorRef *cryptorRef);
CCCryptorStatus wrap_CCCryptorUpdate(CCCryptorRef cryptorRef, const void *dataIn,
                                     size_t dataInLength, void *dataOut,
                                     size_t dataOutAvailable, size_t *dataOutMoved);
CCCryptorStatus wrap_CCCryptorFinal(CCCryptorRef cryptorRef, void *dataOut,
                                    size_t dataOutAvailable, size_t *dataOutMoved);
size_t wrap_CCCryptorGetOutputLength(CCCryptorRef cryptorRef, size_t inputLength, bool final);
CCCryptorStatus wrap_CCCryptorRelease(CCCryptorRef cryptorRef);
CCCryptorStatus wrap_CCCryptorReset(CCCryptorRef cryptorRef, const void *iv);

unsigned char *wrap_CC_MD4(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_MD4_Init(void *c);
int wrap_CC_MD4_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_MD4_Final(unsigned char *md, void *c);

unsigned char *wrap_CC_MD5(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_MD5_Init(void *c);
int wrap_CC_MD5_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_MD5_Final(unsigned char *md, void *c);

unsigned char *wrap_CC_SHA1(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_SHA1_Init(void *c);
int wrap_CC_SHA1_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_SHA1_Final(unsigned char *md, void *c);

unsigned char *wrap_CC_SHA224(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_SHA224_Init(void *c);
int wrap_CC_SHA224_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_SHA224_Final(unsigned char *md, void *c);

unsigned char *wrap_CC_SHA256(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_SHA256_Init(void *c);
int wrap_CC_SHA256_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_SHA256_Final(unsigned char *md, void *c);

unsigned char *wrap_CC_SHA384(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_SHA384_Init(void *c);
int wrap_CC_SHA384_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_SHA384_Final(unsigned char *md, void *c);

unsigned char *wrap_CC_SHA512(const void *data, CC_LONG len, unsigned char *md);
int wrap_CC_SHA512_Init(void *c);
int wrap_CC_SHA512_Update(void *c, const void *data, CC_LONG len);
int wrap_CC_SHA512_Final(unsigned char *md, void *c);

void wrap_CCHmac(CCHmacAlgorithm algorithm, const void *key, size_t keyLength,
                 const void *data, size_t dataLength, void *macOut);
void wrap_CCHmacInit(void *ctx, CCHmacAlgorithm algorithm, const void *key, size_t keyLength);
void wrap_CCHmacUpdate(void *ctx, const void *data, size_t dataLength);
void wrap_CCHmacFinal(void *ctx, void *macOut);

int wrap_CCKeyDerivationPBKDF(CCPBKDFAlgorithm algorithm, const char *password,
                              size_t passwordLen, const uint8_t *salt, size_t saltLen,
                              CCPseudoRandomAlgorithm prf, unsigned int rounds,
                              uint8_t *derivedKey, size_t derivedKeyLen);

int wrap_res_9_dn_expand(const uint8_t *msg, const uint8_t *eomorig, const uint8_t *src,
                         char *dst, int dstsiz);
int wrap_res_9_dn_skipname(const uint8_t *comp_dn, const uint8_t *eom);

} // namespace guest_crypto
