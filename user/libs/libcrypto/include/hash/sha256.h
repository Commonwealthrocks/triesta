// sha256.h
// last updated: 17/11/2026
#pragma once
#include <mbedtls/sha256.h>
#include <triesta_types.h>
#define SHA256_BLOCK_SIZE 64
#define SHA256_HASH_SIZE  32
typedef struct sha256_ctx
{
    mbedtls_sha256_context ctx_;
} sha256_ctx;
void sha256_init(sha256_ctx *ctx);
void sha256_update(sha256_ctx *ctx, const u8 *data, usize len);
void sha256_final(sha256_ctx *ctx, u8 hash[SHA256_HASH_SIZE]);
void sha256(const u8 *data, usize len, u8 hash[SHA256_HASH_SIZE]);

// end