#pragma once
// Self-contained RFC 1319 MD2 for CommonCrypto symbols no longer provided by host OpenSSL 4.
#include <cstdint>

namespace guest_md2 {
int wrap_Init(void *ctx);
int wrap_Update(void *ctx, const void *data, uint32_t len);
int wrap_Final(unsigned char *md, void *ctx);
unsigned char *wrap_OneShot(const void *data, uint32_t len, unsigned char *md);
}
