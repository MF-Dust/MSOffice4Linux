#include "crypto_extra.h"

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/params.h>
#include <openssl/provider.h>

#include <arpa/nameser.h>

#include <cerrno>
#include <climits>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace guest_crypto {
namespace {

constexpr CCCryptorStatus kSuccess = 0;             // kCCSuccess
constexpr CCCryptorStatus kParamError = -4300;      // kCCParamError
constexpr CCCryptorStatus kBufferTooSmall = -4301;  // kCCBufferTooSmall
constexpr CCCryptorStatus kMemoryFailure = -4302;   // kCCMemoryFailure
constexpr CCCryptorStatus kAlignmentError = -4303;  // kCCAlignmentError
constexpr CCCryptorStatus kDecodeError = -4304;     // kCCDecodeError
constexpr CCCryptorStatus kUnimplemented = -4305;   // kCCUnimplemented

constexpr CCOperation kOpEncrypt = 0;               // kCCEncrypt
constexpr CCOperation kOpDecrypt = 1;               // kCCDecrypt
constexpr CCAlgorithm kAlgAES = 0;                  // kCCAlgorithmAES / kCCAlgorithmAES128
constexpr CCOptions kOptPKCS7 = 0x0001;             // kCCOptionPKCS7Padding
constexpr CCOptions kOptECB = 0x0002;               // kCCOptionECBMode
constexpr CCOptions kAllowedOptions = kOptPKCS7 | kOptECB;
constexpr size_t kAesBlock = 16;                    // kCCBlockSizeAES128

using CipherCtxPtr = std::unique_ptr<EVP_CIPHER_CTX, void (*)(EVP_CIPHER_CTX *)>;

bool valid_aes_params(CCOperation op, CCAlgorithm alg, CCOptions options,
                      const void *key, size_t keyLength, size_t *keyLenOut = nullptr) {
    if (op != kOpEncrypt && op != kOpDecrypt)
        return false;
    if (alg != kAlgAES)
        return false;
    if ((options & ~kAllowedOptions) != 0)
        return false;
    if (key == nullptr)
        return false;
    if (keyLength != 16 && keyLength != 24 && keyLength != 32)
        return false;
    if (keyLenOut != nullptr)
        *keyLenOut = keyLength;
    return true;
}

const EVP_CIPHER *aes_cipher(size_t keyLength, bool ecb) {
    if (ecb) {
        if (keyLength == 16) return EVP_aes_128_ecb();
        if (keyLength == 24) return EVP_aes_192_ecb();
        if (keyLength == 32) return EVP_aes_256_ecb();
        return nullptr;
    }
    if (keyLength == 16) return EVP_aes_128_cbc();
    if (keyLength == 24) return EVP_aes_192_cbc();
    if (keyLength == 32) return EVP_aes_256_cbc();
    return nullptr;
}

EVP_CIPHER_CTX *make_aes_ctx(CCOperation op, CCOptions options,
                             const void *key, size_t keyLength, const void *iv) {
    bool ecb = (options & kOptECB) != 0;
    const EVP_CIPHER *cipher = aes_cipher(keyLength, ecb);
    if (cipher == nullptr)
        return nullptr;
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr)
        return nullptr;
    uint8_t zeroIv[kAesBlock] = {0};
    const unsigned char *ivPtr = ecb
        ? nullptr
        : static_cast<const unsigned char *>(iv != nullptr ? iv : zeroIv);
    int ok = EVP_CipherInit_ex(ctx, cipher, nullptr, static_cast<const unsigned char *>(key),
                              ivPtr, op == kOpEncrypt ? 1 : 0);
    if (ok == 1)
        ok = EVP_CIPHER_CTX_set_padding(ctx, (options & kOptPKCS7) != 0 ? 1 : 0);
    if (ok != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return nullptr;
    }
    return ctx;
}

// EVP_CipherUpdate takes int lengths; feed in bounded chunks to avoid truncation.
bool cipher_update_chunks(EVP_CIPHER_CTX *ctx, const uint8_t *dataIn, size_t len,
                          std::vector<uint8_t> &out) {
    size_t offset = 0;
    constexpr size_t kChunk = 1u << 16; // 64 KiB per OpenSSL int-length call
    std::vector<uint8_t> chunkBuf(kChunk + 2 * kAesBlock);
    while (offset < len) {
        size_t n = len - offset < kChunk ? len - offset : kChunk;
        int produced = 0;
        if (EVP_CipherUpdate(ctx, chunkBuf.data(), &produced, dataIn + offset, static_cast<int>(n)) != 1)
            return false;
        if (produced > 0) {
            size_t oldSize = out.size();
            out.resize(oldSize + static_cast<size_t>(produced));
            std::memcpy(out.data() + oldSize, chunkBuf.data(), static_cast<size_t>(produced));
        }
        offset += n;
    }
    return true;
}

// Stream cryptor handles: validated through a live-handle set before dereference.
struct CryptorHandle {
    EVP_CIPHER_CTX *ctx;
    uint32_t op;
    uint32_t options;
    size_t keyLength;
    uint8_t key[32];
    size_t totalIn;
    size_t totalOut;
    bool finalized;
};

std::mutex g_cryptorMu;
std::unordered_set<void *> g_liveCryptors;

CryptorHandle *find_cryptor_locked(CCCryptorRef ref) {
    if (ref == nullptr)
        return nullptr;
    auto it = g_liveCryptors.find(static_cast<void *>(ref));
    return it == g_liveCryptors.end() ? nullptr : static_cast<CryptorHandle *>(*it);
}

// Default-provider digest handles (fetched once; process lifetime).
const EVP_MD *default_md(const char *name) {
    if (std::strcmp(name, "MD5") == 0) {
        static const EVP_MD *md = EVP_MD_fetch(nullptr, "MD5", nullptr);
        return md;
    }
    if (std::strcmp(name, "SHA1") == 0) {
        static const EVP_MD *md = EVP_MD_fetch(nullptr, "SHA1", nullptr);
        return md;
    }
    if (std::strcmp(name, "SHA224") == 0) {
        static const EVP_MD *md = EVP_MD_fetch(nullptr, "SHA224", nullptr);
        return md;
    }
    if (std::strcmp(name, "SHA256") == 0) {
        static const EVP_MD *md = EVP_MD_fetch(nullptr, "SHA256", nullptr);
        return md;
    }
    if (std::strcmp(name, "SHA384") == 0) {
        static const EVP_MD *md = EVP_MD_fetch(nullptr, "SHA384", nullptr);
        return md;
    }
    if (std::strcmp(name, "SHA512") == 0) {
        static const EVP_MD *md = EVP_MD_fetch(nullptr, "SHA512", nullptr);
        return md;
    }
    return nullptr;
}

// MD4 lives in OpenSSL's legacy provider. Load it into a private OSSL_LIB_CTX so
// host global provider selection is never altered. Handles kept for process life.
const EVP_MD *md4_md() {
    static OSSL_LIB_CTX *s_libctx = nullptr;
    static OSSL_PROVIDER *s_legacy = nullptr;
    static EVP_MD *s_md = nullptr;
    static std::once_flag s_once;
    std::call_once(s_once, []() {
        s_libctx = OSSL_LIB_CTX_new();
        if (s_libctx == nullptr)
            return;
        s_legacy = OSSL_PROVIDER_load(s_libctx, "legacy");
        if (s_legacy == nullptr)
            return;
        s_md = EVP_MD_fetch(s_libctx, "MD4", nullptr);
    });
    return s_md;
}

std::mutex g_digestMu;
std::unordered_map<void *, EVP_MD_CTX *> g_digestCtxs;

int digest_init_side(void *key, const EVP_MD *md) {
    if (key == nullptr || md == nullptr)
        return 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (ctx == nullptr)
        return 0;
    if (EVP_DigestInit_ex(ctx, md, nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        return 0;
    }
    try {
        std::lock_guard<std::mutex> lock(g_digestMu);
        auto it = g_digestCtxs.find(key);
        if (it != g_digestCtxs.end()) {
            EVP_MD_CTX_free(it->second);
            g_digestCtxs.erase(it);
        }
        g_digestCtxs.emplace(key, ctx);
    } catch (...) {
        EVP_MD_CTX_free(ctx);
        return 0;
    }
    return 1;
}

int digest_update_side(void *key, const void *data, CC_LONG len) {
    if (key == nullptr || (data == nullptr && len != 0))
        return 0;
    try {
        std::lock_guard<std::mutex> lock(g_digestMu);
        auto it = g_digestCtxs.find(key);
        if (it == g_digestCtxs.end())
            return 0;
        if (len == 0)
            return 1;
        static const uint8_t dummy = 0;
        return EVP_DigestUpdate(it->second, data != nullptr ? data : &dummy, len) == 1 ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

int digest_final_side(unsigned char *mdOut, void *key) {
    if (key == nullptr || mdOut == nullptr)
        return 0;
    EVP_MD_CTX *ctx = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_digestMu);
        auto it = g_digestCtxs.find(key);
        if (it == g_digestCtxs.end())
            return 0;
        ctx = it->second;
        g_digestCtxs.erase(it);
    }
    unsigned char tmp[EVP_MAX_MD_SIZE];
    unsigned int outLen = 0;
    int ok = EVP_DigestFinal_ex(ctx, tmp, &outLen);
    EVP_MD_CTX_free(ctx);
    if (ok != 1)
        return 0;
    std::memcpy(mdOut, tmp, outLen);
    return 1;
}

unsigned char *digest_once_side(const EVP_MD *md, const void *data, CC_LONG len, unsigned char *out) {
    if (md == nullptr || out == nullptr || (data == nullptr && len != 0))
        return nullptr;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (ctx == nullptr)
        return nullptr;
    unsigned char tmp[EVP_MAX_MD_SIZE];
    unsigned int outLen = 0;
    static const uint8_t dummy = 0;
    int ok = EVP_DigestInit_ex(ctx, md, nullptr);
    if (ok == 1 && len != 0)
        ok = EVP_DigestUpdate(ctx, data != nullptr ? data : &dummy, len);
    if (ok == 1)
        ok = EVP_DigestFinal_ex(ctx, tmp, &outLen);
    EVP_MD_CTX_free(ctx);
    if (ok != 1 || outLen > EVP_MAX_MD_SIZE)
        return nullptr;
    std::memcpy(out, tmp, outLen);
    return out;
}

const char *hmac_digest_name(CCHmacAlgorithm alg, size_t *outLen) {
    switch (alg) {
    case 0: if (outLen) *outLen = 20; return "SHA1";    // kCCHmacAlgSHA1
    case 1: if (outLen) *outLen = 16; return "MD5";     // kCCHmacAlgMD5
    case 2: if (outLen) *outLen = 32; return "SHA256";  // kCCHmacAlgSHA256
    case 3: if (outLen) *outLen = 48; return "SHA384";  // kCCHmacAlgSHA384
    case 4: if (outLen) *outLen = 64; return "SHA512";  // kCCHmacAlgSHA512
    case 5: if (outLen) *outLen = 28; return "SHA224";  // kCCHmacAlgSHA224
    default: return nullptr;
    }
}

EVP_MAC *hmac_mac_algo() {
    static EVP_MAC *mac = EVP_MAC_fetch(nullptr, "HMAC", nullptr);
    return mac;
}

struct HmacEntry {
    EVP_MAC_CTX *ctx;
    size_t outLen;
};

std::mutex g_hmacMu;
std::unordered_map<void *, HmacEntry> g_hmacCtxs;

void destroy_hmac_entry(HmacEntry &e) {
    if (e.ctx != nullptr)
        EVP_MAC_CTX_free(e.ctx);
    e.ctx = nullptr;
}

} // namespace

CCCryptorStatus wrap_CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options,
                             const void *key, size_t keyLength, const void *iv,
                             const void *dataIn, size_t dataInLength,
                             void *dataOut, size_t dataOutAvailable, size_t *dataOutMoved) {
    try {
        if (dataOutMoved != nullptr)
            *dataOutMoved = 0;
        if (!valid_aes_params(op, alg, options, key, keyLength))
            return kParamError;
        if (dataInLength != 0 && dataIn == nullptr)
            return kParamError;
        if ((options & kOptPKCS7) == 0) {
            if (dataInLength % kAesBlock != 0)
                return kAlignmentError;
        } else if (op == kOpDecrypt) {
            if (dataInLength % kAesBlock != 0)
                return kAlignmentError;
            if (dataInLength == 0)
                return kDecodeError;
        }
        size_t upper = dataInLength;
        if ((options & kOptPKCS7) != 0 && op == kOpEncrypt) {
            if (dataInLength > SIZE_MAX - 2 * kAesBlock)
                return kParamError;
            upper = (dataInLength / kAesBlock + 1) * kAesBlock;
        }

        CipherCtxPtr ctx(make_aes_ctx(op, options, key, keyLength, iv), EVP_CIPHER_CTX_free);
        if (ctx == nullptr)
            return kMemoryFailure;
        std::vector<uint8_t> out;
        out.reserve(upper);
        bool ok = cipher_update_chunks(ctx.get(), static_cast<const uint8_t *>(dataIn), dataInLength, out);
        size_t finalStart = out.size();
        out.resize(finalStart + kAesBlock);
        int finalBytes = 0;
        if (ok) {
            ok = EVP_CipherFinal_ex(ctx.get(), out.data() + finalStart, &finalBytes) == 1;
        }
        if (!ok) {
            if (op == kOpDecrypt && (options & kOptPKCS7) != 0)
                return kDecodeError;
            return kParamError;
        }
        out.resize(finalStart + static_cast<size_t>(finalBytes));

        if (out.size() > dataOutAvailable || (!out.empty() && dataOut == nullptr)) {
            if (dataOutMoved != nullptr)
                *dataOutMoved = out.size();
            return kBufferTooSmall;
        }
        if (!out.empty())
            std::memcpy(dataOut, out.data(), out.size());
        if (dataOutMoved != nullptr)
            *dataOutMoved = out.size();
        return kSuccess;
    } catch (...) {
        return kMemoryFailure;
    }
}

CCCryptorStatus wrap_CCCryptorCreate(CCOperation op, CCAlgorithm alg, CCOptions options,
                                     const void *key, size_t keyLength, const void *iv,
                                     CCCryptorRef *cryptorRef) {
    try {
        if (cryptorRef == nullptr)
            return kParamError;
        *cryptorRef = nullptr;
        size_t keyLen = 0;
        if (!valid_aes_params(op, alg, options, key, keyLength, &keyLen))
            return kParamError;
        EVP_CIPHER_CTX *ctx = make_aes_ctx(op, options, key, keyLength, iv);
        if (ctx == nullptr)
            return kMemoryFailure;
        CryptorHandle *h = new (std::nothrow) CryptorHandle{ctx, op, options, keyLen, {0}, 0, 0, false};
        if (h == nullptr) {
            EVP_CIPHER_CTX_free(ctx);
            return kMemoryFailure;
        }
        std::memcpy(h->key, key, keyLen);
        try {
            std::lock_guard<std::mutex> lock(g_cryptorMu);
            g_liveCryptors.insert(static_cast<void *>(h));
        } catch (...) {
            delete h;
            EVP_CIPHER_CTX_free(ctx);
            return kMemoryFailure;
        }
        *cryptorRef = static_cast<CCCryptorRef>(h);
        return kSuccess;
    } catch (...) {
        return kMemoryFailure;
    }
}

CCCryptorStatus wrap_CCCryptorUpdate(CCCryptorRef cryptorRef, const void *dataIn,
                                     size_t dataInLength, void *dataOut,
                                     size_t dataOutAvailable, size_t *dataOutMoved) {
    try {
        if (dataOutMoved != nullptr)
            *dataOutMoved = 0;
        std::lock_guard<std::mutex> lock(g_cryptorMu);
        CryptorHandle *h = find_cryptor_locked(cryptorRef);
        if (h == nullptr || h->finalized)
            return kParamError;
        if (dataInLength != 0 && dataIn == nullptr)
            return kParamError;

        // Speculative run on duplicated EVP state; commit only if caller buffer suffices.
        CipherCtxPtr tmp(EVP_CIPHER_CTX_dup(h->ctx), EVP_CIPHER_CTX_free);
        if (tmp == nullptr)
            return kMemoryFailure;
        std::vector<uint8_t> out;
        bool ok = cipher_update_chunks(tmp.get(), static_cast<const uint8_t *>(dataIn), dataInLength, out);
        if (!ok) {
            h->finalized = true;
            return kParamError;
        }
        if (out.size() > dataOutAvailable || (!out.empty() && dataOut == nullptr)) {
            if (dataOutMoved != nullptr)
                *dataOutMoved = out.size();
            return kBufferTooSmall;
        }
        EVP_CIPHER_CTX_free(h->ctx);
        h->ctx = tmp.release();
        h->totalIn += dataInLength;
        h->totalOut += out.size();
        if (!out.empty())
            std::memcpy(dataOut, out.data(), out.size());
        if (dataOutMoved != nullptr)
            *dataOutMoved = out.size();
        return kSuccess;
    } catch (...) {
        return kMemoryFailure;
    }
}

CCCryptorStatus wrap_CCCryptorFinal(CCCryptorRef cryptorRef, void *dataOut,
                                    size_t dataOutAvailable, size_t *dataOutMoved) {
    try {
        if (dataOutMoved != nullptr)
            *dataOutMoved = 0;
        std::lock_guard<std::mutex> lock(g_cryptorMu);
        CryptorHandle *h = find_cryptor_locked(cryptorRef);
        if (h == nullptr || h->finalized)
            return kParamError;
        if ((h->options & kOptPKCS7) == 0 && (h->totalIn % kAesBlock) != 0) {
            h->finalized = true;
            return kAlignmentError;
        }

        CipherCtxPtr tmp(EVP_CIPHER_CTX_dup(h->ctx), EVP_CIPHER_CTX_free);
        if (tmp == nullptr)
            return kMemoryFailure;
        uint8_t buf[64];
        int produced = 0;
        int ok = EVP_CipherFinal_ex(tmp.get(), buf, &produced);
        if (ok != 1) {
            h->finalized = true;
            if (h->op == kOpDecrypt && (h->options & kOptPKCS7) != 0)
                return kDecodeError;
            return kAlignmentError;
        }
        size_t n = static_cast<size_t>(produced);
        if (n > dataOutAvailable || (n > 0 && dataOut == nullptr)) {
            if (dataOutMoved != nullptr)
                *dataOutMoved = n;
            return kBufferTooSmall;
        }
        EVP_CIPHER_CTX_free(h->ctx);
        h->ctx = tmp.release();
        h->finalized = true;
        if (n > 0)
            std::memcpy(dataOut, buf, n);
        if (dataOutMoved != nullptr)
            *dataOutMoved = n;
        return kSuccess;
    } catch (...) {
        return kMemoryFailure;
    }
}

size_t wrap_CCCryptorGetOutputLength(CCCryptorRef cryptorRef, size_t inputLength, bool final) {
    try {
        std::lock_guard<std::mutex> lock(g_cryptorMu);
        CryptorHandle *h = find_cryptor_locked(cryptorRef);
        if (h == nullptr || h->finalized)
            return 0;
        if (inputLength > SIZE_MAX - 2 * kAesBlock)
            return SIZE_MAX;
        // Exact pending bytes inside OpenSSL EVP (for PKCS7 decrypt this can be 0..31
        // bytes because the last full block is retained until padding verification).
        size_t pending = h->totalIn - h->totalOut;
        size_t maxUpdate = (pending + inputLength) / kAesBlock * kAesBlock;
        size_t extra = final ? kAesBlock : 0;
        return maxUpdate + extra;
    } catch (...) {
        return 0;
    }
}

CCCryptorStatus wrap_CCCryptorRelease(CCCryptorRef cryptorRef) {
    try {
        if (cryptorRef == nullptr)
            return kParamError;
        CryptorHandle *h = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_cryptorMu);
            auto it = g_liveCryptors.find(static_cast<void *>(cryptorRef));
            if (it == g_liveCryptors.end())
                return kParamError;
            h = static_cast<CryptorHandle *>(*it);
            g_liveCryptors.erase(it);
        }
        EVP_CIPHER_CTX_free(h->ctx);
        delete h;
        return kSuccess;
    } catch (...) {
        return kParamError;
    }
}

CCCryptorStatus wrap_CCCryptorReset(CCCryptorRef cryptorRef, const void *iv) {
    try {
        std::lock_guard<std::mutex> lock(g_cryptorMu);
        CryptorHandle *h = find_cryptor_locked(cryptorRef);
        if (h == nullptr)
            return kParamError;
        if ((h->options & kOptECB) != 0)
            return kUnimplemented;
        EVP_CIPHER_CTX *ctx = make_aes_ctx(h->op, h->options, h->key, h->keyLength, iv);
        if (ctx == nullptr)
            return kMemoryFailure;
        EVP_CIPHER_CTX_free(h->ctx);
        h->ctx = ctx;
        h->totalIn = 0;
        h->totalOut = 0;
        h->finalized = false;
        return kSuccess;
    } catch (...) {
        return kMemoryFailure;
    }
}

#define DEFINE_DIGEST_ENTRYPOINTS(SUFFIX, MDNAME)                                                        \
    unsigned char *wrap_CC_##SUFFIX(const void *data, CC_LONG len, unsigned char *md) {                 \
        try {                                                                                            \
            return digest_once_side(default_md(MDNAME), data, len, md);                                 \
        } catch (...) { return nullptr; }                                                                \
    }                                                                                                    \
    int wrap_CC_##SUFFIX##_Init(void *c) {                                                               \
        try { return digest_init_side(c, default_md(MDNAME)); } catch (...) { return 0; }                \
    }                                                                                                    \
    int wrap_CC_##SUFFIX##_Update(void *c, const void *data, CC_LONG len) {                             \
        return digest_update_side(c, data, len);                                                         \
    }                                                                                                    \
    int wrap_CC_##SUFFIX##_Final(unsigned char *md, void *c) {                                          \
        return digest_final_side(md, c);                                                                 \
    }

DEFINE_DIGEST_ENTRYPOINTS(MD5, "MD5")
DEFINE_DIGEST_ENTRYPOINTS(SHA1, "SHA1")
DEFINE_DIGEST_ENTRYPOINTS(SHA224, "SHA224")
DEFINE_DIGEST_ENTRYPOINTS(SHA256, "SHA256")
DEFINE_DIGEST_ENTRYPOINTS(SHA384, "SHA384")
DEFINE_DIGEST_ENTRYPOINTS(SHA512, "SHA512")
#undef DEFINE_DIGEST_ENTRYPOINTS

unsigned char *wrap_CC_MD4(const void *data, CC_LONG len, unsigned char *md) {
    try {
        return digest_once_side(md4_md(), data, len, md);
    } catch (...) {
        return nullptr;
    }
}

int wrap_CC_MD4_Init(void *c) {
    try { return digest_init_side(c, md4_md()); } catch (...) { return 0; }
}
int wrap_CC_MD4_Update(void *c, const void *data, CC_LONG len) {
    return digest_update_side(c, data, len);
}
int wrap_CC_MD4_Final(unsigned char *md, void *c) {
    return digest_final_side(md, c);
}

void wrap_CCHmac(CCHmacAlgorithm algorithm, const void *key, size_t keyLength,
                 const void *data, size_t dataLength, void *macOut) {
    try {
        size_t expectedLen = 0;
        const char *digestName = hmac_digest_name(algorithm, &expectedLen);
        if (digestName == nullptr || macOut == nullptr)
            return;
        if ((key == nullptr && keyLength != 0) || (data == nullptr && dataLength != 0))
            return;
        static const uint8_t dummy = 0;
        const unsigned char *k = key != nullptr ? static_cast<const unsigned char *>(key) : &dummy;
        const unsigned char *d = data != nullptr ? static_cast<const unsigned char *>(data) : &dummy;
        unsigned char buf[64];
        size_t outLen = 0;
        unsigned char *ok = EVP_Q_mac(nullptr, "HMAC", nullptr, digestName, nullptr, k, keyLength,
                                      d, dataLength, buf, sizeof(buf), &outLen);
        if (ok != nullptr && outLen == expectedLen)
            std::memcpy(macOut, buf, outLen);
    } catch (...) {
    }
}

void wrap_CCHmacInit(void *ctx, CCHmacAlgorithm algorithm, const void *key, size_t keyLength) {
    try {
        if (ctx == nullptr || (key == nullptr && keyLength != 0))
            return;
        const char *digestName = hmac_digest_name(algorithm, nullptr);
        if (digestName == nullptr)
            return;
        size_t expectedLen = 0;
        (void)hmac_digest_name(algorithm, &expectedLen);
        EVP_MAC *macAlgo = hmac_mac_algo();
        if (macAlgo == nullptr)
            return;
        EVP_MAC_CTX *mctx = EVP_MAC_CTX_new(macAlgo);
        if (mctx == nullptr)
            return;
        OSSL_PARAM params[2];
        params[0] = OSSL_PARAM_construct_utf8_string("digest", const_cast<char *>(digestName), 0);
        params[1] = OSSL_PARAM_construct_end();
        static const uint8_t dummy = 0;
        const unsigned char *k = key != nullptr ? static_cast<const unsigned char *>(key) : &dummy;
        if (EVP_MAC_init(mctx, k, keyLength, params) != 1) {
            EVP_MAC_CTX_free(mctx);
            return;
        }
        std::lock_guard<std::mutex> lock(g_hmacMu);
        auto it = g_hmacCtxs.find(ctx);
        if (it != g_hmacCtxs.end()) {
            destroy_hmac_entry(it->second);
            g_hmacCtxs.erase(it);
        }
        g_hmacCtxs.emplace(ctx, HmacEntry{mctx, expectedLen});
    } catch (...) {
    }
}

void wrap_CCHmacUpdate(void *ctx, const void *data, size_t dataLength) {
    try {
        if (ctx == nullptr || (data == nullptr && dataLength != 0))
            return;
        std::lock_guard<std::mutex> lock(g_hmacMu);
        auto it = g_hmacCtxs.find(ctx);
        if (it == g_hmacCtxs.end())
            return;
        static const uint8_t dummy = 0;
        const unsigned char *d = data != nullptr ? static_cast<const unsigned char *>(data) : &dummy;
        (void)EVP_MAC_update(it->second.ctx, d, dataLength);
    } catch (...) {
    }
}

void wrap_CCHmacFinal(void *ctx, void *macOut) {
    try {
        if (ctx == nullptr || macOut == nullptr)
            return;
        EVP_MAC_CTX *mctx = nullptr;
        size_t expectedLen = 0;
        {
            std::lock_guard<std::mutex> lock(g_hmacMu);
            auto it = g_hmacCtxs.find(ctx);
            if (it == g_hmacCtxs.end())
                return;
            mctx = it->second.ctx;
            expectedLen = it->second.outLen;
            g_hmacCtxs.erase(it);
        }
        unsigned char buf[64];
        size_t outLen = 0;
        int ok = EVP_MAC_final(mctx, buf, &outLen, sizeof(buf));
        EVP_MAC_CTX_free(mctx);
        if (ok == 1 && outLen == expectedLen)
            std::memcpy(macOut, buf, outLen);
    } catch (...) {
    }
}

int wrap_CCKeyDerivationPBKDF(CCPBKDFAlgorithm algorithm, const char *password,
                              size_t passwordLen, const uint8_t *salt, size_t saltLen,
                              CCPseudoRandomAlgorithm prf, unsigned int rounds,
                              uint8_t *derivedKey, size_t derivedKeyLen) {
    try {
        if (algorithm != 2) // kCCPBKDF2 = 2
            return kParamError;
        if (rounds == 0 || rounds > 10000000u || rounds > static_cast<unsigned int>(INT_MAX))
            return kParamError;
        if (derivedKey == nullptr || derivedKeyLen == 0 || derivedKeyLen > static_cast<size_t>(INT_MAX))
            return kParamError;
        if ((password == nullptr && passwordLen != 0) || passwordLen > static_cast<size_t>(INT_MAX))
            return kParamError;
        if ((salt == nullptr && saltLen != 0) || saltLen > static_cast<size_t>(INT_MAX))
            return kParamError;
        const EVP_MD *md = nullptr;
        switch (prf) {
        case 1: md = EVP_sha1(); break;     // kCCPRFHmacAlgSHA1
        case 2: md = EVP_sha224(); break;   // kCCPRFHmacAlgSHA224
        case 3: md = EVP_sha256(); break;   // kCCPRFHmacAlgSHA256
        case 4: md = EVP_sha384(); break;   // kCCPRFHmacAlgSHA384
        case 5: md = EVP_sha512(); break;   // kCCPRFHmacAlgSHA512
        default: return kParamError;
        }
        std::vector<uint8_t> tmp(derivedKeyLen);
        int ok = PKCS5_PBKDF2_HMAC(password != nullptr ? password : "", static_cast<int>(passwordLen),
                                   salt != nullptr ? salt : reinterpret_cast<const uint8_t *>(""),
                                   static_cast<int>(saltLen), static_cast<int>(rounds), md,
                                   static_cast<int>(derivedKeyLen), tmp.data());
        if (ok != 1)
            return kParamError;
        std::memcpy(derivedKey, tmp.data(), derivedKeyLen);
        return kSuccess;
    } catch (...) {
        return kMemoryFailure;
    }
}

int wrap_res_9_dn_expand(const uint8_t *msg, const uint8_t *eomorig, const uint8_t *src,
                         char *dst, int dstsiz) {
    if (msg == nullptr || eomorig == nullptr || src == nullptr || dst == nullptr || dstsiz <= 0)
        return -1;
    uintptr_t begin = reinterpret_cast<uintptr_t>(msg);
    uintptr_t end = reinterpret_cast<uintptr_t>(eomorig);
    uintptr_t cur = reinterpret_cast<uintptr_t>(src);
    if (end < begin || cur < begin || cur >= end)
        return -1;
    return ns_name_uncompress(msg, eomorig, src, dst, static_cast<size_t>(dstsiz));
}

int wrap_res_9_dn_skipname(const uint8_t *comp_dn, const uint8_t *eom) {
    if (comp_dn == nullptr || eom == nullptr)
        return -1;
    if (reinterpret_cast<uintptr_t>(comp_dn) >= reinterpret_cast<uintptr_t>(eom))
        return -1;
    const unsigned char *p = comp_dn;
    if (ns_name_skip(&p, eom) != 0)
        return -1;
    return static_cast<int>(p - comp_dn);
}

} // namespace guest_crypto
