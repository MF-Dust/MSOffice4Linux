// Self-contained RFC 1319 MD2 (CommonCrypto CC_MD2_Init/Update/Final/CC_MD2 ABI).
// Algorithm is RFC 1319 (public specification). The RFC 1319 permutation table
// below is cross-checked against Heimdal lib/hcrypto/md2.c, whose BSD-3-Clause
// notice is retained below for the table source.
/*
 * Copyright (c) 2006 Kungliga Tekniska Högskolan
 * (Royal Institute of Technology, Stockholm, Sweden).
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 * 3. Neither the name of the Institute nor the names of its contributors may be
 *    used to endorse or promote products derived from this software without
 *    specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE INSTITUTE AND CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE INSTITUTE OR CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#include "md2_compat.h"
#include <cstddef>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace guest_md2 {
namespace {

constexpr unsigned char kS[256] = {
    41, 46, 67, 201, 162, 216, 124, 1, 61, 54, 84, 161, 236, 240, 6, 19, 98, 167, 5, 243, 192, 199, 115, 140, 152, 147, 43, 217, 188, 76, 130, 202, 30, 155, 87, 60, 253, 212, 224, 22, 103, 66, 111, 24, 138, 23, 229, 18, 190, 78, 196, 214, 218, 158, 222, 73, 160, 251, 245, 142, 187, 47, 238, 122, 169, 104, 121, 145, 21, 178, 7, 63, 148, 194, 16, 137, 11, 34, 95, 33, 128, 127, 93, 154, 90, 144, 50, 39, 53, 62, 204, 231, 191, 247, 151, 3, 255, 25, 48, 179, 72, 165, 181, 209, 215, 94, 146, 42, 172, 86, 170, 198, 79, 184, 56, 210, 150, 164, 125, 182, 118, 252, 107, 226, 156, 116, 4, 241, 69, 157, 112, 89, 100, 113, 135, 32, 134, 91, 207, 101, 230, 45, 168, 2, 27, 96, 37, 173, 174, 176, 185, 246, 28, 70, 97, 105, 52, 64, 126, 15, 85, 71, 163, 35, 221, 81, 175, 58, 195, 92, 249, 206, 186, 197, 234, 38, 44, 83, 13, 110, 133, 40, 132, 9, 211, 223, 205, 244, 65, 129, 77, 82, 106, 220, 55, 200, 108, 193, 171, 250, 36, 225, 123, 8, 12, 189, 177, 74, 120, 136, 149, 139, 227, 99, 232, 109, 233, 203, 213, 254, 59, 0, 29, 57, 242, 239, 183, 14, 102, 88, 208, 228, 166, 119, 114, 248, 235, 117, 75, 10, 49, 68, 80, 180, 143, 237, 31, 26, 219, 153, 141, 51, 159, 17, 131, 20
};

struct Md2State {
    unsigned char state[16];    // X[0..15]
    unsigned char checksum[16]; // C[0..15]
    unsigned char buf[16];
    size_t used = 0;
};

void compress_block(Md2State &st, const unsigned char *p, bool update_checksum) {
    unsigned char x[48];
    if (update_checksum) {
        unsigned char l = st.checksum[15];
        for (int i = 0; i < 16; ++i) {
            st.checksum[i] ^= kS[p[i] ^ l];
            l = st.checksum[i];
        }
    }
    for (int i = 0; i < 16; ++i) {
        x[i] = st.state[i];
        x[i + 16] = p[i];
        x[i + 32] = static_cast<unsigned char>(x[i] ^ p[i]);
    }
    unsigned int t = 0;
    for (unsigned int round = 0; round < 18; ++round) {
        for (int j = 0; j < 48; ++j) {
            x[j] ^= kS[t];
            t = x[j];
        }
        t = (t + round) & 0xff;
    }
    std::memcpy(st.state, x, 16);
    volatile unsigned char *wipe = x;
    for (int i = 0; i < 48; ++i) wipe[i] = 0;
}

void update_bytes(Md2State &st, const unsigned char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        size_t take = 16 - st.used;
        if (take > len - off)
            take = len - off;
        std::memcpy(st.buf + st.used, data + off, take);
        st.used += take;
        off += take;
        if (st.used == 16) {
            compress_block(st, st.buf, true);
            st.used = 0;
        }
    }
}

void finalize_digest(Md2State &st, unsigned char out[16]) {
    const size_t padlen = 16 - st.used;
    unsigned char pad[16];
    std::memset(pad, static_cast<int>(padlen), padlen);
    update_bytes(st, pad, padlen); // now st.used == 0, all padded blocks checksummed
    unsigned char csum[16];
    std::memcpy(csum, st.checksum, 16);
    // Final checksum block transforms state without further checksum change.
    compress_block(st, csum, false);
    std::memcpy(out, st.state, 16);
    volatile unsigned char *w = reinterpret_cast<volatile unsigned char *>(&st);
    for (size_t i = 0; i < sizeof(st); ++i) w[i] = 0;
}

std::mutex g_mu;
std::unordered_map<void *, Md2State> g_ctxs;

} // namespace

int wrap_Init(void *ctx) {
    if (!ctx)
        return 0;
    try {
        std::lock_guard<std::mutex> lk(g_mu);
        Md2State s{};
        g_ctxs[ctx] = s;
        return 1;
    } catch (...) {
        return 0;
    }
}

int wrap_Update(void *ctx, const void *data, uint32_t len) {
    if (!ctx || (len > 0 && !data))
        return 0;
    if (len == 0)
        return 1;
    try {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_ctxs.find(ctx);
        if (it == g_ctxs.end())
            return 0;
        update_bytes(it->second, static_cast<const unsigned char *>(data), len);
        return 1;
    } catch (...) {
        return 0;
    }
}

int wrap_Final(unsigned char *md, void *ctx) {
    if (!md || !ctx)
        return 0;
    try {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_ctxs.find(ctx);
        if (it == g_ctxs.end())
            return 0;
        finalize_digest(it->second, md);
        g_ctxs.erase(it); // consumes context; repeated Final returns 0 without writing
        return 1;
    } catch (...) {
        return 0;
    }
}

unsigned char *wrap_OneShot(const void *data, uint32_t len, unsigned char *md) {
    if (!md || (len > 0 && !data))
        return nullptr;
    Md2State st{};
    if (len > 0)
        update_bytes(st, static_cast<const unsigned char *>(data), len);
    finalize_digest(st, md);
    return md;
}

} // namespace guest_md2
