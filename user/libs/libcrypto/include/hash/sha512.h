// sha512.h
// last updated: 17/11/2026
#pragma once
#include <mbedtls/sha512.h>
#include <triesta_types.h>
#define SHA512_BLOCK_SIZE 128
#define SHA512_HASH_SIZE  64
typedef struct sha512_ctx
{
    mbedtls_sha512_context ctx_;
} sha512_ctx;
void sha512_init(sha512_ctx *ctx);
void sha512_update(sha512_ctx *ctx, const u8 *data, usize len);
void sha512_final(sha512_ctx *ctx, u8 hash[SHA512_HASH_SIZE]);
void sha512(const u8 *data, usize len, u8 hash[SHA512_HASH_SIZE]);

// end