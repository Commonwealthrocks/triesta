// random.h
// last updated: 18/11/2026
#pragma once
#include "types.h"
struct sha256_ctx
{
    u32 state_[8];
    u64 bitlen_;
    u8 buf_[64];
    u32 buf_len_;
};
void csprng__init(void);
void csprng__add_entropy(const void *data, u32 len);
void csprng__add_entropy_u64(u64 sample);
void csprng__fetch_bytes(void *buf, u64 len);
void sha256__init(struct sha256_ctx *ctx);
void sha256__update(struct sha256_ctx *ctx, const void *data, u32 len);
void sha256__final(struct sha256_ctx *ctx, u8 out_digest[32]);

// end