// Device path -> stable device uid, and HUD theme atlas digests.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc {

void sha256(const void* data, size_t size, uint8_t digest[32]);

struct sha256_ctx {
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t total;
    uint32_t used;
};
void sha256_init(sha256_ctx& c);
void sha256_update(sha256_ctx& c, const void* data, size_t size);
void sha256_final(sha256_ctx& c, uint8_t digest[32]);

}
