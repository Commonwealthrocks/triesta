// random.h
// last updated: 02/12/2026
#pragma once
#include "types.h"
struct sha256_ctx
{
    u32 state_[8];
    u64 bitlen_;
    u8 buf_[64];
    u32 buf_len_;
};
struct blake2s_ctx
{
    u32 h_[8];
    u32 t_[2];
    u8 buf_[64];
    u32 buf_len_;
};
void csprng__init(void);
void csprng__reseed_now(void);
void csprng__add_entropy(const void *data, u32 len);
void csprng__add_entropy_u64(u64 sample);
void csprng__fetch_bytes(void *buf, u64 len);
u32 csprng__fetch_entropy_bits(void);
void sha256__init(struct sha256_ctx *ctx);
void sha256__update(struct sha256_ctx *ctx, const void *data, u32 len);
void sha256__final(struct sha256_ctx *ctx, u8 out_digest[32]);
void blake2s256__init(struct blake2s_ctx *ctx);
void blake2s256__update(struct blake2s_ctx *ctx, const void *data, u32 len);
void blake2s256__final(struct blake2s_ctx *ctx, u8 out_digest[32]);

// end